// SPDX-License-Identifier: AGPL-3.0-or-later
// Sound banks: where the tracks of a song get their sound (ADR-0043).
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sfz.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/audio/sound_bank_chain.hpp>
#include <ghostnote/audio/synth.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::audio::builtinBank;
using ghostnote::audio::InstrumentSound;
using ghostnote::audio::NoteRef;
using ghostnote::audio::NoteStrike;
using ghostnote::audio::OfflineRenderer;
using ghostnote::audio::Player;
using ghostnote::audio::Sequence;
using ghostnote::audio::SequenceOptions;
using ghostnote::audio::SfzBank;
using ghostnote::audio::SfzLayer;
using ghostnote::audio::SfzTracks;
using ghostnote::audio::SoundBank;
using ghostnote::audio::SoundChoice;
using ghostnote::audio::stackSoundBanks;
using ghostnote::audio::Synth;
using ghostnote::audio::Timbre;
using ghostnote::audio::Touch;
using ghostnote::audio::TrackSound;
using ghostnote::audio::WrappedSound;
using ghostnote::core::Beat;
using ghostnote::core::Duration;
using ghostnote::core::Fraction;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::MixParameter;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;

namespace {

constexpr double kRate = 48000.0;
constexpr float kSteadyLevel = 0.25f;

// A test sound: a constant level for every key held, nothing once released.
// Counts the frames it renders in `rendered`.
class SteadySound final : public InstrumentSound {
public:
    explicit SteadySound(std::atomic<std::int64_t>& rendered) : rendered_(rendered) {}
    void noteOn(NoteStrike /*note*/) noexcept override { ++held_; }
    void noteOff(NoteRef /*note*/) noexcept override { held_ = std::max(held_ - 1, 0); }
    void glide(NoteRef /*note*/, double /*cents*/, double /*seconds*/) noexcept override {}
    void releaseAll() noexcept override { held_ = 0; }
    void reset() noexcept override { held_ = 0; }
    void setLevel(float /*gain*/) noexcept override {}
    void render(std::span<float> out) noexcept override {
        rendered_ += static_cast<std::int64_t>(out.size());
        for (float& sample : out) {
            sample += kSteadyLevel * static_cast<float>(held_);
        }
    }
    [[nodiscard]] std::size_t activeVoices() const noexcept override {
        return static_cast<std::size_t>(held_);
    }

private:
    std::atomic<std::int64_t>& rendered_;
    int held_ = 0;
};

// Makes SteadySounds and counts them.
class SteadyBank final : public SoundBank {
public:
    [[nodiscard]] std::unique_ptr<TrackSound>
    make(const Instrument& instrument, double /*sampleRate*/, bool /*driven*/) const override {
        ++made;
        programs.push_back(instrument.midiProgram);
        return std::make_unique<SteadySound>(rendered);
    }
    [[nodiscard]] SoundChoice choose(const Instrument& instrument) const override {
        return {.name = "steady " + std::to_string(instrument.midiProgram), .sources = {this}};
    }

    mutable std::atomic<int> made{0};
    mutable std::atomic<std::int64_t> rendered{0}; ///< frames its sounds rendered
    mutable std::vector<int> programs;
};

// An SFZ instrument of one generated sample, read from `text`.
std::shared_ptr<const SfzBank> sfzOf(std::string_view text) {
    auto program = ghostnote::audio::parseSfz(
        text, [](std::string_view) -> std::expected<std::string, std::string> {
            return std::unexpected(std::string("no includes here"));
        });
    REQUIRE(program.has_value());
    auto bank = SfzBank::load(*std::move(program), {}, "test");
    REQUIRE(bank.has_value());
    return *std::move(bank);
}

// One measure of 4/4 at quarter = 120 (two seconds) with a quarter note C4 on
// beat 1 of each track, one track for each General MIDI program.
Song song(std::vector<int> programs, const std::string& name = "Part") {
    Song result;
    for (const int program : programs) {
        result.addTrack(Track(name, Instrument{.name = name, .midiProgram = program}, {Staff{}}));
    }
    result.appendMeasures(1);
    for (std::size_t t = 0; t < programs.size(); ++t) {
        result.track(t).staff(0).measure(0).voices[0].beats = {
            Beat{.duration = Duration(NoteValue::Quarter),
                 .notes = {Note{.pitch = Pitch::fromMidi(60)}}},
            Beat{.duration = Duration(NoteValue::Half, 1)}};
    }
    return result;
}

std::size_t frame(double seconds) {
    return static_cast<std::size_t>(std::llround(seconds * kRate));
}

// Plays `player` from the start for `seconds` and returns the left channel.
std::vector<float> playLeft(Player& player, double seconds) {
    std::vector<float> left(frame(seconds));
    std::vector<float> right(left.size());
    player.play();
    player.render(left, right);
    return left;
}

// A test sound with two channels of its own (ADR-0207): the built-in sound of
// its instrument, `leftShare` of it on the left and the rest on the right.
class SplitSound final : public WrappedSound {
public:
    SplitSound(std::unique_ptr<TrackSound> sound, float leftShare)
        : WrappedSound(std::move(sound)), share_(leftShare) {}
    void render(std::span<float> out) noexcept override { inner().render(out); }
    [[nodiscard]] bool stereo() const noexcept override { return true; }
    void renderStereo(std::span<float> left, std::span<float> right) noexcept override {
        scratch_.assign(left.size(), 0.0f); // a test: allocating here is fine
        inner().render(scratch_);
        for (std::size_t i = 0; i < left.size(); ++i) {
            left[i] += share_ * scratch_[i];
            right[i] += (1.0f - share_) * scratch_[i];
        }
    }

private:
    float share_;
    std::vector<float> scratch_;
};

// Makes SplitSounds of the built-in bank's.
class SplitBank final : public SoundBank {
public:
    explicit SplitBank(float leftShare) : share_(leftShare) {}
    [[nodiscard]] std::unique_ptr<TrackSound> make(const Instrument& instrument, double sampleRate,
                                                   bool driven) const override {
        return std::make_unique<SplitSound>(builtinBank()->make(instrument, sampleRate, driven),
                                            share_);
    }
    [[nodiscard]] SoundChoice choose(const Instrument& instrument) const override {
        return {.name = builtinBank()->choose(instrument).name, .sources = {this}};
    }

private:
    float share_;
};

// Three tracks placed left, in the middle and right, the first one swept
// from left to right over its note.
Song placedSong() {
    Song placed = song({25, 33, 0});
    placed.track(0).setMix({.volume = 0.7, .pan = -0.6});
    placed.track(2).setMix({.volume = 0.9, .pan = 1.0});
    placed.setMixChanges(
        0,
        {{.measure = 0, .parameter = MixParameter::Pan, .value = -1.0, .gradual = true},
         {.measure = 0, .offset = Fraction(1, 4), .parameter = MixParameter::Pan, .value = 1.0}});
    return placed;
}

// Plays `player` from the start for `seconds`: both channels, interleaved.
std::vector<float> playBoth(Player& player, double seconds) {
    std::vector<float> left(frame(seconds));
    std::vector<float> right(left.size());
    player.play();
    for (std::size_t done = 0; done < left.size(); done += 512) {
        const std::size_t count = std::min<std::size_t>(512, left.size() - done);
        player.render(std::span(left).subspan(done, count), std::span(right).subspan(done, count));
    }
    std::vector<float> both;
    both.reserve(2 * left.size());
    for (std::size_t i = 0; i < left.size(); ++i) {
        both.push_back(left[i]);
        both.push_back(right[i]);
    }
    return both;
}

} // namespace

TEST_CASE("Sound banks: the built-in bank plays the built-in synthesizer", "[audio][soundbank]") {
    const auto bank = builtinBank();
    REQUIRE(bank != nullptr);
    CHECK(bank == builtinBank());
    const Instrument guitar{.name = "Guitar", .midiProgram = 25};
    const Instrument drums{.name = "Drums", .kind = InstrumentKind::Percussion};
    CHECK(bank->choose(guitar).title() == "guitar");
    CHECK(bank->choose(drums).title() == "drums");
    CHECK(bank->choose(guitar).origin == ghostnote::audio::SoundOrigin::Builtin);
    CHECK(bank->choose(guitar).reason == ghostnote::audio::SoundReason::Own);

    const auto sound = bank->sound(guitar, kRate);
    Synth synth(Timbre::Guitar, kRate);
    std::vector<float> fromBank(4800);
    std::vector<float> fromSynth(4800);
    sound->noteOn({64, 100, Touch::PalmMute});
    synth.noteOn(64, 100, Touch::PalmMute);
    sound->render(std::span(fromBank).first(1000));
    synth.render(std::span(fromSynth).first(1000));
    sound->glide(64, 200.0, 0.01);
    synth.glide(64, 200.0, 0.01);
    sound->render(std::span(fromBank).subspan(1000));
    synth.render(std::span(fromSynth).subspan(1000));
    CHECK(fromBank == fromSynth);
    CHECK(sound->activeVoices() == 1);
    CHECK(std::ranges::any_of(fromBank, [](float sample) { return sample != 0.0f; }));
}

TEST_CASE("Offline rendering: tracks play through the render's sound bank", "[audio][soundbank]") {
    const auto bank = std::make_shared<SteadyBank>();
    const Song two = song({25, 33});
    const Sequence sequence(two);

    SECTION("each track asks the bank for its sound") {
        OfflineRenderer renderer(two, sequence, {.sampleRate = kRate, .tail = 0.5, .bank = bank});
        CHECK(bank->made == 2);
        CHECK(bank->programs == std::vector<int>{25, 33});
        CHECK(renderer.sounds() == std::vector<std::string>{"steady 25", "steady 33"});

        const std::vector<float> out = renderer.renderRest();
        // Two tracks, each held at a constant level for the quarter note.
        const auto during = static_cast<double>(out[2 * frame(0.25)]);
        CHECK(during > 0.0);
        CHECK_THAT(out[2 * frame(0.1)], WithinAbs(during, 1e-6));
        CHECK_THAT(out[(2 * frame(0.4)) + 1], WithinAbs(during, 1e-6));
        CHECK(out[2 * frame(0.6)] == 0.0f);
    }
    SECTION("the metronome keeps the built-in clicks") {
        const Sequence clicking(two, SequenceOptions{.metronome = true});
        OfflineRenderer renderer(two, clicking, {.sampleRate = kRate, .bank = bank});
        CHECK(bank->made == 2);
        CHECK(renderer.sounds().size() == 2);
    }
    SECTION("without a bank, the built-in synthesizer") {
        OfflineRenderer renderer(two, sequence, {.sampleRate = kRate});
        CHECK(bank->made == 0);
        CHECK(renderer.sounds() == std::vector<std::string>{"guitar", "bass"});
    }
    SECTION("a track with nothing to play gets no sound and keeps its place") {
        Song sparse = two;
        sparse.track(0).staff(0).measure(0).voices[0].beats.front().notes.clear();
        const Sequence sparseSequence(sparse);
        OfflineRenderer renderer(sparse, sparseSequence,
                                 {.sampleRate = kRate, .logEvents = true, .bank = bank});
        CHECK(bank->programs == std::vector<int>{33});
        CHECK(renderer.sounds() == std::vector<std::string>{"steady 25", "steady 33"});
        const std::vector<float> out = renderer.renderRest();
        REQUIRE(renderer.log().size() == 2);
        CHECK(renderer.log().front().track == 1);
        CHECK(renderer.log().back().track == 1);

        // The bass sounds as it does alone, and its stem is still track 1.
        const Song bass = song({33});
        CHECK(OfflineRenderer(bass, Sequence(bass), {.sampleRate = kRate, .bank = bank})
                  .renderRest() == out);
        CHECK(
            OfflineRenderer(sparse, sparseSequence, {.sampleRate = kRate, .bank = bank, .track = 1})
                .renderRest() == out);
        const std::vector<float> empty =
            OfflineRenderer(sparse, sparseSequence, {.sampleRate = kRate, .bank = bank, .track = 0})
                .renderRest();
        CHECK(std::ranges::all_of(empty, [](float sample) { return sample == 0.0f; }));
    }
}

TEST_CASE("Playback: a track with nothing to play gets its sound with its first note",
          "[audio][soundbank]") {
    const auto bank = std::make_shared<SteadyBank>();
    Song sparse = song({25, 33});
    Beat& first = sparse.track(0).staff(0).measure(0).voices[0].beats.front();
    first.notes.clear();
    Player player(kRate);
    player.setSoundBank(bank);
    player.load(sparse, Sequence(sparse));
    CHECK(bank->programs == std::vector<int>{33});
    CHECK(playLeft(player, 0.1).back() > 0.0f);

    // The mixer reaches each track by its place in the song, also after a
    // track with nothing to play.
    sparse.track(1).setMix({.mute = true});
    player.updateMix(sparse);
    CHECK(playLeft(player, 0.1).back() == 0.0f);

    // Its first note, prepared and handed over as an edit is: its sound is
    // made then, the bass keeping its own.
    first.notes.push_back(Note{.pitch = Pitch::fromMidi(60)});
    REQUIRE(player.publish(player.preparer()(sparse, Sequence(sparse))));
    CHECK(bank->programs == std::vector<int>{33, 25});
    player.seek(0.0);
    CHECK(playLeft(player, 0.1).back() > 0.0f);

    // Emptied again, it lets its sound go, and makes it anew for a new note.
    first.notes.clear();
    REQUIRE(player.publish(player.preparer()(sparse, Sequence(sparse))));
    player.seek(0.0);
    CHECK(playLeft(player, 0.1).back() == 0.0f);
    first.notes.push_back(Note{.pitch = Pitch::fromMidi(60)});
    REQUIRE(player.publish(player.preparer()(sparse, Sequence(sparse))));
    CHECK(bank->programs == std::vector<int>{33, 25, 25});
}

TEST_CASE("Playback: tracks play through the player's sound bank", "[audio][soundbank]") {
    const auto bank = std::make_shared<SteadyBank>();
    const Song two = song({25, 33});
    Player player(kRate);
    player.setSoundBank(bank);
    player.load(two, Sequence(two));
    CHECK(bank->made == 2);
    const std::vector<float> left = playLeft(player, 0.3);
    CHECK(left[frame(0.2)] > 0.0f);
    CHECK_THAT(left[frame(0.1)], WithinAbs(static_cast<double>(left[frame(0.2)]), 1e-6));

    SECTION("a reload keeps the sounds of unchanged instruments") {
        player.load(two, Sequence(two));
        CHECK(bank->made == 2);
        const Song fretless = song({25, 35});
        player.load(fretless, Sequence(fretless));
        CHECK(bank->made == 3);
        CHECK(bank->programs.back() == 35);
        // Renamed instruments sound the same.
        const Song renamed = song({25, 35}, "Renamed");
        player.load(renamed, Sequence(renamed));
        CHECK(bank->made == 3);
    }
    SECTION("a kept sound stops when the new song takes over") {
        // Reloaded during the held note: playback goes on from the same place,
        // and the note that started before is not struck again.
        player.load(two, Sequence(two));
        std::vector<float> left2(64);
        std::vector<float> right2(64);
        player.render(left2, right2);
        CHECK(std::ranges::all_of(left2, [](float sample) { return sample == 0.0f; }));
    }
    SECTION("a bank that changes the guitars' instrument keeps the other tracks' sounds") {
        const auto withGuitars = [&bank](std::string_view text) {
            const SfzLayer layers[] = {{sfzOf(text), SfzTracks::Guitars}};
            return stackSoundBanks(bank, layers);
        };
        player.setSoundBank(withGuitars("<region> sample=*sine\n"));
        player.load(two, Sequence(two));
        CHECK(bank->made == 2); // the bass still plays the sound it had
        player.setSoundBank(withGuitars("<region> sample=*silence\n"));
        player.load(two, Sequence(two));
        CHECK(bank->made == 2);
        player.setSoundBank(bank);
        player.load(two, Sequence(two));
        CHECK(bank->made == 3);
        CHECK(bank->programs.back() == 25); // the guitar's sound, made again
    }
    SECTION("paused with nothing ringing, the sounds do not run") {
        player.pause();
        std::vector<float> left2(256, 1.0f);
        std::vector<float> right2(256, 1.0f);
        player.render(left2, right2); // the pause releases the note
        const std::int64_t rendered = bank->rendered;
        player.render(left2, right2);
        CHECK(bank->rendered == rendered);
        CHECK(std::ranges::all_of(left2, [](float sample) { return sample == 0.0f; }));
        CHECK(std::ranges::all_of(right2, [](float sample) { return sample == 0.0f; }));
        player.play();
        player.render(left2, right2);
        CHECK(bank->rendered > rendered);
    }
    SECTION("another bank makes new sounds") {
        player.setSoundBank(builtinBank());
        player.load(two, Sequence(two));
        CHECK(bank->made == 2);
        const auto other = std::make_shared<SteadyBank>();
        player.setSoundBank(other);
        player.load(two, Sequence(two));
        CHECK(other->made == 2);
    }
}

TEST_CASE("Sound banks: a stereo sound is as loud as a mono one in the middle",
          "[audio][soundbank]") {
    // ADR-0207: its two channels add up to its mono frames, each goes in at
    // twice the level of its side, and the track's pan balances them, so a
    // sound split evenly mixes exactly as the mono sound does, wherever the
    // track is placed and as its pan moves.
    const Song placed = placedSong();
    const Sequence sequence(placed);
    const auto split = std::make_shared<SplitBank>(0.5f);
    OfflineRenderer mono(placed, sequence, {.sampleRate = kRate, .tail = 0.3});
    OfflineRenderer stereo(placed, sequence, {.sampleRate = kRate, .tail = 0.3, .bank = split});
    const std::vector<float> expected = mono.renderRest();
    CHECK(std::ranges::any_of(expected, [](float sample) { return sample != 0.0f; }));
    CHECK(stereo.renderRest() == expected);

    Player monoPlayer(kRate, 512);
    Player stereoPlayer(kRate, 512);
    stereoPlayer.setSoundBank(split);
    monoPlayer.load(placed, sequence);
    stereoPlayer.load(placed, sequence);
    CHECK(playBoth(stereoPlayer, 1.0) == playBoth(monoPlayer, 1.0));
}

TEST_CASE("Sound banks: a stereo sound keeps its sides apart", "[audio][soundbank]") {
    // All of it on the left: in the middle the right channel stays silent,
    // and the track's pan only balances the two.
    Song one = song({25});
    const Sequence sequence(one);
    const auto left = std::make_shared<SplitBank>(1.0f);
    const auto peaks = [&] {
        OfflineRenderer renderer(one, sequence, {.sampleRate = kRate, .bank = left});
        const std::vector<float> out = renderer.renderRest();
        float onLeft = 0.0f;
        float onRight = 0.0f;
        for (std::size_t i = 0; i < out.size(); i += 2) {
            onLeft = std::max(onLeft, std::abs(out[i]));
            onRight = std::max(onRight, std::abs(out[i + 1]));
        }
        return std::pair{onLeft, onRight};
    };
    const auto [middleLeft, middleRight] = peaks();
    CHECK(middleLeft > 0.05f);
    CHECK(middleRight == 0.0f);
    one.track(0).setMix({.pan = 1.0});
    CHECK(peaks().first == 0.0f);

    Player player(kRate, 512);
    player.setSoundBank(left);
    one.track(0).setMix({});
    player.load(one, sequence);
    const std::vector<float> played = playBoth(player, 0.5);
    float playedRight = 0.0f;
    float playedLeft = 0.0f;
    for (std::size_t i = 0; i < played.size(); i += 2) {
        playedLeft = std::max(playedLeft, std::abs(played[i]));
        playedRight = std::max(playedRight, std::abs(played[i + 1]));
    }
    CHECK(playedLeft > 0.05f);
    CHECK(playedRight == 0.0f);
}
