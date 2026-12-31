// SPDX-License-Identifier: AGPL-3.0-or-later
// What every sound of a track must pass on, and what sounds made of others do
// with it (ADR-0043, ADR-0207, ADR-0208): a note goes on whole, and a mono
// sound among stereo ones is heard in the middle.
#include <ghostnote/audio/drive.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/audio/track_sound.hpp>
#include <ghostnote/core/instrument.hpp>

#include "playback.hpp"
#include "program_set.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

using ghostnote::audio::Attack;
using ghostnote::audio::InstrumentSound;
using ghostnote::audio::NoteRef;
using ghostnote::audio::NoteStrike;
using ghostnote::audio::SoundBank;
using ghostnote::audio::SoundChoice;
using ghostnote::audio::Stroke;
using ghostnote::audio::Touch;
using ghostnote::audio::TrackSound;
using ghostnote::core::Instrument;

namespace {

// What the sounds of a test were asked.
struct Asked {
    std::vector<NoteStrike> struck{};
    std::vector<int> released{};
    std::vector<int> programs{};
    std::vector<std::int64_t> positions{};
};

// A steady level while a key is held: as one channel, or all of it on the
// left as two.
class Tone final : public InstrumentSound {
public:
    Tone(float level, bool stereo, Asked& asked) : level_(level), stereo_(stereo), asked_(&asked) {}

    void noteOn(NoteStrike note) noexcept override {
        asked_->struck.push_back(note);
        ++held_;
    }
    void noteOff(NoteRef note) noexcept override {
        asked_->released.push_back(note.key);
        held_ = std::max(held_ - 1, 0);
    }
    void glide(NoteRef /*note*/, double /*cents*/, double /*seconds*/) noexcept override {}
    void changeProgram(int program) noexcept override { asked_->programs.push_back(program); }
    void position(std::int64_t frame) noexcept override { asked_->positions.push_back(frame); }
    void releaseAll() noexcept override { held_ = 0; }
    void reset() noexcept override { held_ = 0; }
    void setLevel(float gain) noexcept override { level_ *= gain; }
    void render(std::span<float> out) noexcept override {
        for (float& sample : out) {
            sample += level_ * static_cast<float>(held_);
        }
    }
    [[nodiscard]] bool stereo() const noexcept override { return stereo_; }
    void renderStereo(std::span<float> left, std::span<float> right) noexcept override {
        if (stereo_) {
            render(left);
        } else {
            InstrumentSound::renderStereo(left, right);
        }
    }
    [[nodiscard]] std::size_t activeVoices() const noexcept override {
        return static_cast<std::size_t>(held_);
    }

private:
    float level_;
    bool stereo_;
    Asked* asked_;
    int held_ = 0;
};

// Program 0 plays a mono sound and every other one a stereo sound.
class MixedBank final : public SoundBank {
public:
    [[nodiscard]] std::unique_ptr<TrackSound>
    make(const Instrument& instrument, double /*sampleRate*/, bool /*driven*/) const override {
        const bool stereo = instrument.midiProgram != 0;
        return std::make_unique<Tone>(stereo ? 0.25f : 0.5f, stereo, stereo ? wide : narrow);
    }
    [[nodiscard]] SoundChoice choose(const Instrument& /*instrument*/) const override {
        return {.name = "mixed", .sources = {this}};
    }

    mutable Asked narrow;
    mutable Asked wide;
};

constexpr std::size_t kFrames = 700; // more than a sound renders at once

struct Channels {
    std::vector<float> left = std::vector<float>(kFrames, 0.0f);
    std::vector<float> right = std::vector<float>(kFrames, 0.0f);

    [[nodiscard]] bool are(float onLeft, float onRight) const {
        return std::ranges::all_of(left, [onLeft](float x) { return x == onLeft; }) &&
               std::ranges::all_of(right, [onRight](float x) { return x == onRight; });
    }
};

Channels channelsOf(TrackSound& sound) {
    Channels made;
    sound.renderStereo(made.left, made.right);
    return made;
}

} // namespace

TEST_CASE("Track sounds: a mono sound asked for two channels is in the middle of them",
          "[audio][soundbank]") {
    Asked asked;
    Tone tone(0.5f, false, asked);
    tone.noteOn({60, 100});
    CHECK(channelsOf(tone).are(0.25f, 0.25f));
}

TEST_CASE("Track sounds: a track of a mono and a stereo program is stereo, and the mono one is "
          "heard in the middle",
          "[audio][soundbank][program]") {
    const MixedBank bank;
    const std::array programs{0, 48};
    const auto set =
        ghostnote::audio::detail::soundFor(bank, Instrument{.midiProgram = 0}, programs, 48000.0);
    REQUIRE(set->stereo());
    set->noteOn({60, 100});
    CHECK(channelsOf(*set).are(0.25f, 0.25f));
    set->changeProgram(48);
    set->noteOn({64, 100});
    CHECK(channelsOf(*set).are(0.5f, 0.25f)); // the first rings on beside it
    set->noteOff(60);
    CHECK(bank.narrow.released == std::vector<int>{60});
    CHECK(bank.wide.released.empty());
    CHECK(channelsOf(*set).are(0.25f, 0.0f));

    // Two channels or one, the same sound.
    std::vector<float> mono(kFrames, 0.0f);
    set->render(mono);
    CHECK(std::ranges::all_of(mono, [](float x) { return x == 0.25f; }));
}

TEST_CASE("Track sounds: one heard through a drive, or one of several, is told everything",
          "[audio][soundbank]") {
    // By hand, so that a field a sound loses on the way is seen.
    Stroke stroke = Attack::Slap;
    stroke.setPreset(3);
    const NoteStrike note(40, 90, Touch::PalmMute, 5, stroke);

    SECTION("a drive") {
        Asked asked;
        const auto driven =
            ghostnote::audio::drivenSound(std::make_unique<Tone>(0.5f, true, asked),
                                          ghostnote::audio::DriveKind::Overdrive, 48000.0);
        driven->position(480);
        driven->changeProgram(12);
        driven->noteOn(note);
        CHECK(asked.positions == std::vector<std::int64_t>{480});
        CHECK(asked.programs == std::vector<int>{12});
        CHECK(asked.struck == std::vector<NoteStrike>{note});
        // An amplifier has one input: what comes out is in the middle.
        CHECK_FALSE(driven->stereo());
        const Channels made = channelsOf(*driven);
        CHECK(made.left == made.right);
        CHECK(std::ranges::any_of(made.left, [](float x) { return x != 0.0f; }));
    }
    SECTION("the sounds of several programs") {
        const MixedBank bank;
        const std::array programs{0, 48};
        const auto set = ghostnote::audio::detail::soundFor(bank, Instrument{.midiProgram = 0},
                                                            programs, 48000.0);
        set->position(960);
        set->noteOn(note);
        CHECK(bank.narrow.struck == std::vector<NoteStrike>{note});
        CHECK(bank.wide.struck.empty());
        CHECK(bank.narrow.positions == std::vector<std::int64_t>{960});
        CHECK(bank.wide.positions == std::vector<std::int64_t>{960});
    }
}

TEST_CASE("Track sounds: a note held over a jump is struck again as it was", "[audio][soundbank]") {
    Stroke stroke = Attack::Pop;
    stroke.setPreset(2);
    const NoteStrike note(52, 70, Touch::Harmonic, 4, stroke);
    ghostnote::audio::detail::HeldNotes held;
    held.follow({.note = note});
    // A hammer-on leaves the note its attack and takes a velocity of its own.
    NoteStrike joined(52, 60);
    joined.written = 64;
    held.follow({.cents = 200, .note = joined, .kind = ghostnote::audio::EventKind::Legato});
    Asked asked;
    Tone tone(0.5f, false, asked);
    held.strike(tone, false);
    REQUIRE(asked.struck.size() == 1);
    NoteStrike expected(52, 60, Touch::Harmonic, 4, stroke);
    expected.written = 64;
    CHECK(asked.struck.front() == expected);
}
