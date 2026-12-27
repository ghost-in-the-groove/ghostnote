// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's sound changing during the song (ADR-0208): notes struck after a
// program change sound on its program, those struck before ring on.
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::audio::InstrumentSound;
using ghostnote::audio::NoteRef;
using ghostnote::audio::NoteStrike;
using ghostnote::audio::OfflineRenderer;
using ghostnote::audio::Player;
using ghostnote::audio::Sequence;
using ghostnote::audio::SoundBank;
using ghostnote::audio::SoundChoice;
using ghostnote::audio::Touch;
using ghostnote::audio::TrackSound;
using ghostnote::core::Beat;
using ghostnote::core::Duration;
using ghostnote::core::Fraction;
using ghostnote::core::Instrument;
using ghostnote::core::MixChange;
using ghostnote::core::MixParameter;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;

namespace {

constexpr double kRate = 48000.0;

// The level a held note of `program` sounds at: each program its own.
float levelOf(int program) {
    return 0.01f * static_cast<float>(program + 1);
}

// A test sound of one program: a constant level for every key held, which
// logs what it is asked to play as "on <program> <key>" and "off ...".
class ProgramSound final : public InstrumentSound {
public:
    ProgramSound(int program, std::vector<std::string>& log) : program_(program), log_(log) {}
    void noteOn(NoteStrike note) noexcept override {
        ++held_;
        log_.push_back(std::format("on {} {}", program_, note.key));
    }
    void noteOff(NoteRef note) noexcept override {
        held_ = std::max(held_ - 1, 0);
        log_.push_back(std::format("off {} {}", program_, note.key));
    }
    void glide(NoteRef /*note*/, double /*cents*/, double /*seconds*/) noexcept override {}
    void releaseAll() noexcept override { held_ = 0; }
    void reset() noexcept override { held_ = 0; }
    void setLevel(float /*gain*/) noexcept override {}
    void render(std::span<float> out) noexcept override {
        for (float& sample : out) {
            sample += levelOf(program_) * static_cast<float>(held_);
        }
    }
    [[nodiscard]] std::size_t activeVoices() const noexcept override {
        return static_cast<std::size_t>(held_);
    }

private:
    int program_;
    std::vector<std::string>& log_;
    int held_ = 0;
};

// Makes a ProgramSound for each instrument's program, and lists the programs.
class ProgramBank final : public SoundBank {
public:
    [[nodiscard]] std::unique_ptr<TrackSound>
    make(const Instrument& instrument, double /*sampleRate*/, bool /*driven*/) const override {
        programs.push_back(instrument.midiProgram);
        return std::make_unique<ProgramSound>(instrument.midiProgram, log);
    }
    [[nodiscard]] SoundChoice choose(const Instrument& instrument) const override {
        return {.name = std::format("program {}", instrument.midiProgram), .sources = {this}};
    }

    mutable std::vector<int> programs; ///< of the sounds made, in order
    mutable std::vector<std::string> log;
};

// One measure of 4/4 at quarter = 120 (two seconds): quarter notes C4, D4, E4
// and F4 on a keyboard of program 0. The program becomes 30 an eighth into
// the measure, while C4 sounds, and 50 on the third beat, as D4 ends and E4
// starts.
Song song() {
    Song result;
    result.addTrack(Track("Keys", Instrument{.name = "Keys", .midiProgram = 0}, {Staff{}}));
    result.appendMeasures(1);
    std::vector<Beat>& beats = result.track(0).staff(0).measure(0).voices[0].beats;
    for (const int key : {60, 62, 64, 65}) {
        beats.push_back(Beat{.duration = Duration(NoteValue::Quarter),
                             .notes = {Note{.pitch = Pitch::fromMidi(key)}}});
    }
    result.setMixChanges(
        0,
        {{.measure = 0, .offset = Fraction(1, 8), .parameter = MixParameter::Program, .value = 30},
         {.measure = 0,
          .offset = Fraction(1, 2),
          .parameter = MixParameter::Program,
          .value = 50}});
    return result;
}

std::size_t frame(double seconds) {
    return static_cast<std::size_t>(std::llround(seconds * kRate));
}

// Plays `player` on for `seconds`.
void play(Player& player, double seconds) {
    std::vector<float> left(frame(seconds));
    std::vector<float> right(left.size());
    player.render(left, right);
}

// The notes struck in `log`, without the releases: a seek to where a note
// ends releases it although it was not struck.
std::vector<std::string> struck(const std::vector<std::string>& log) {
    std::vector<std::string> result;
    std::ranges::copy_if(log, std::back_inserter(result),
                         [](const std::string& entry) { return entry.starts_with("on "); });
    return result;
}

} // namespace

TEST_CASE("Program changes: notes after a change sound on its program, those before ring on",
          "[audio][program]") {
    const auto bank = std::make_shared<ProgramBank>();
    const Song keys = song();
    const Sequence sequence(keys);
    OfflineRenderer renderer(keys, sequence, {.sampleRate = kRate, .tail = 0.5, .bank = bank});
    CHECK(bank->programs == std::vector<int>{0, 30, 50}); // the instrument's first

    const std::vector<float> out = renderer.renderRest();
    // C4 rings on its own program through the change, D4 sounds on 30 and
    // E4, struck where the next change is, already on 50.
    const auto at = [&](double seconds) {
        return static_cast<double>(out[2 * frame(seconds)]);
    };
    const double before = at(0.1);
    REQUIRE(before > 0.0);
    CHECK_THAT(at(0.4), WithinAbs(before, 1e-6));
    CHECK_THAT(at(0.75) / before, WithinAbs(static_cast<double>(levelOf(30) / levelOf(0)), 1e-3));
    CHECK_THAT(at(1.25) / before, WithinAbs(static_cast<double>(levelOf(50) / levelOf(0)), 1e-3));
    // A release goes to the sound that struck the key; at one time, the
    // release before the change, the change before the attack.
    CHECK(bank->log == std::vector<std::string>{"on 0 60", "off 0 60", "on 30 62", "off 30 62",
                                                "on 50 64", "off 50 64", "on 50 65", "off 50 65"});
}

TEST_CASE("Program changes: a range starts on the program in force at its start, as a seek does",
          "[audio][program][range]") {
    // From D4, struck after the change to 30, to the end: as the player
    // seeking there plays it (ADR-0210).
    const auto bank = std::make_shared<ProgramBank>();
    const Song keys = song();
    OfflineRenderer renderer(
        keys, Sequence(keys),
        {.sampleRate = kRate, .tail = 0.5, .bank = bank, .range = std::pair{0.5, 2.0}});
    static_cast<void>(renderer.renderRest());
    CHECK(struck(bank->log) == std::vector<std::string>{"on 30 62", "on 50 64", "on 50 65"});
}

TEST_CASE("Program changes: a track without them plays the bank's own sound", "[audio][program]") {
    const auto bank = std::make_shared<ProgramBank>();
    Song keys = song();
    keys.setMixChanges(0, {{.measure = 0, .parameter = MixParameter::Volume, .value = 0.5}});
    OfflineRenderer renderer(keys, Sequence(keys), {.sampleRate = kRate, .bank = bank});
    CHECK(bank->programs == std::vector<int>{0});
    // A change to the program the track plays already needs no other sound.
    keys.setMixChanges(0, {{.measure = 0, .parameter = MixParameter::Program, .value = 0}});
    OfflineRenderer same(keys, Sequence(keys), {.sampleRate = kRate, .bank = bank});
    CHECK(bank->programs == std::vector<int>{0, 0});
}

TEST_CASE("Program changes: the player starts where it lands on the program in force there",
          "[audio][program]") {
    const auto bank = std::make_shared<ProgramBank>();
    const Song keys = song();
    Player player(kRate);
    player.setSoundBank(bank);
    player.load(keys, Sequence(keys));
    CHECK(bank->programs == std::vector<int>{0, 30, 50});
    player.play();

    player.seek(1.5); // F4, after both changes
    play(player, 0.1);
    CHECK(struck(bank->log) == std::vector<std::string>{"on 50 65"});
    bank->log.clear();
    player.seek(0.5); // D4, after the first change
    play(player, 0.1);
    CHECK(struck(bank->log) == std::vector<std::string>{"on 30 62"});
    bank->log.clear();
    player.seek(0.0);
    play(player, 0.1);
    CHECK(struck(bank->log) == std::vector<std::string>{"on 0 60"});

    SECTION("a reload keeps the sounds while the programs stay the same") {
        Song louder = keys;
        louder.track(0).setMix({.volume = 0.5});
        player.load(louder, Sequence(louder));
        CHECK(bank->programs.size() == 3);
        Song other = keys;
        std::vector<MixChange> changes = other.track(0).mixChanges();
        changes.back().value = 51;
        other.setMixChanges(0, changes);
        player.load(other, Sequence(other));
        CHECK(bank->programs == std::vector<int>{0, 30, 50, 0, 30, 51});
    }
    SECTION("a loop starts again on the program of its start") {
        player.setLoop(0.5, 1.5); // D4 and E4: 30, then 50
        player.seek(0.5);
        bank->log.clear();
        play(player, 1.25); // D4, E4, then round to D4
        CHECK(struck(bank->log) == std::vector<std::string>{"on 30 62", "on 50 64", "on 30 62"});
    }
}

// ADR-0222: a track heard again after a mute strikes each note it holds on the
// program that struck it, then plays on in the program in force.
TEST_CASE("Program changes: a track heard again strikes its notes on their own programs",
          "[audio][program][mix]") {
    const auto bank = std::make_shared<ProgramBank>();
    const Song keys = song();
    Song muted = keys;
    muted.track(0).setMix({.mute = true});
    Player player(kRate);
    player.setSoundBank(bank);
    player.load(keys, Sequence(keys));
    player.play();
    play(player, 0.1); // C4 struck on program 0
    player.updateMix(muted);
    play(player, 0.05); // the block it fades out in
    play(player, 0.2);  // the change to program 30 at 0.25 s, while muted
    player.updateMix(keys);
    play(player, 0.3); // C4 struck again, on 0; D4 at 0.5 s, on 30
    CHECK(struck(bank->log) == std::vector<std::string>{"on 0 60", "on 0 60", "on 30 62"});
}
