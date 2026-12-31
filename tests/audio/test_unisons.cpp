// SPDX-License-Identifier: AGPL-3.0-or-later
// Two notes of one key on two strings of a track are two notes (ADR-0486):
// they strike, bend, join and end apart, from the sequence to the sampler, in
// playback and in the offline render alike.
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/track_sound.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <format>
#include <iterator>
#include <memory>
#include <numbers>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

namespace audio = ghostnote::audio;
namespace core = ghostnote::core;

constexpr double kRate = 48000.0;

// Each string sounds one sine of its own, 12 and 19 semitones over the key,
// so that the level at either frequency is that string's alone: the strings
// are never compared by their sum, which can cancel.
constexpr double semitonesOf(int string) {
    return string == 1 ? 12.0 : 19.0;
}

std::shared_ptr<const audio::SfzBank> twoStringBank() {
    auto program = audio::parseSfz(
        "<control> label_cc20=StringNumber set_cc20=0\n"
        "<global> ampeg_release=0.02 amp_veltrack=0 volume=-12\n" // clear of the mix limit
        "<region> sample=*sine transpose=12 locc20=1 hicc20=1\n"
        "<region> sample=*sine transpose=19 locc20=2 hicc20=2\n",
        [](std::string_view) -> std::expected<std::string, std::string> {
            return std::unexpected(std::string("no includes"));
        });
    REQUIRE(program);
    auto bank = audio::SfzBank::load(*std::move(program), {}, "two strings");
    REQUIRE(bank);
    return *bank;
}

// A note of the scene: on `string`, from `start` to `end` milliseconds.
struct Written {
    int string = 1;
    int start = 0;
    int end = 0;
    core::BendCurve bend{};
    int fret = -1; // by default that of the scene's E4
};

// One measure of 4/4 at quarter = 150 (1.6 s), each note in a voice of its
// own, its attack and length set by hand to the millisecond.
core::Song scene(const std::vector<Written>& notes) {
    core::Song song;
    song.addTrack(
        core::Track("Guitar", {.kind = core::InstrumentKind::Fretted, .midiProgram = 27},
                    {core::Staff(core::Clef::Treble8vb, core::Tuning::preset("guitar"))}));
    song.appendMeasures(1);
    song.setStartTempo(core::Tempo(150.0));
    core::Staff& staff = song.track(0).staff(0);
    auto& voices = staff.measure(0).voices;
    REQUIRE(notes.size() <= voices.size());
    for (std::size_t v = 0; v < notes.size(); ++v) {
        core::Note note = staff.frettedNote(
            notes[v].string, notes[v].fret >= 0 ? notes[v].fret : (notes[v].string == 1 ? 0 : 5));
        note.effects.bend = notes[v].bend;
        const auto ticks = [](int ms) {
            return ms * 6 / 5; // 480 a quarter of 400 ms
        };
        note.effects.timing.startOffset = static_cast<std::int16_t>(ticks(notes[v].start));
        note.effects.timing.playedLength =
            static_cast<std::uint16_t>(ticks(notes[v].end - notes[v].start));
        voices[v].beats.push_back(
            {.duration = core::Duration(core::NoteValue::Whole), .notes = {note}});
    }
    return song;
}

// Of a note from 0 to 1200 ms: from 252 ms up 100 cents, there at 456, back
// at 648.
core::BendCurve bendAndBack() {
    return core::BendCurve({{0, 0}, {21, 0}, {38, 100}, {54, 0}, {100, 0}});
}

// The left channel of `song` from `from` seconds on, rendered.
std::vector<float> rendered(const core::Song& song, std::shared_ptr<const audio::SoundBank> bank,
                            double from = 0.0) {
    const audio::Sequence sequence(song);
    audio::RenderOptions options{.sampleRate = kRate, .tail = 0.2, .bank = std::move(bank)};
    if (from > 0.0) {
        options.range = std::pair{from, sequence.duration()};
    }
    audio::OfflineRenderer renderer(song, sequence, std::move(options));
    const std::vector<float> stereo = renderer.renderRest();
    std::vector<float> left(stereo.size() / 2);
    for (std::size_t i = 0; i < left.size(); ++i) {
        left[i] = stereo[2 * i];
    }
    return left;
}

// How loud `string` sounds `cents` over its E4 from `from` to `to` seconds.
double level(std::span<const float> sound, int string, double from, double to, double cents = 0.0) {
    const auto first = static_cast<std::size_t>(from * kRate);
    const auto last = std::min(sound.size(), static_cast<std::size_t>(to * kRate));
    const double key = 64.0 + semitonesOf(string) + (cents / 100.0);
    const double turn = 2.0 * std::numbers::pi * 440.0 * std::exp2((key - 69.0) / 12.0) / kRate;
    const auto count = static_cast<double>(last - first);
    std::complex<double> sum;
    for (std::size_t i = first; i < last; ++i) {
        const auto n = static_cast<double>(i - first);
        const double window = 1.0 - std::cos(2.0 * std::numbers::pi * n / count);
        sum += static_cast<double>(sound[i]) * window * std::polar(1.0, -turn * n);
    }
    return std::abs(sum) / count;
}

// The level a string alone sounds at, to compare with.
double alone(const std::shared_ptr<const audio::SfzBank>& bank, int string) {
    return level(rendered(scene({{.string = string, .end = 800}}), bank), string, 0.1, 0.7);
}

auto sounds(double reference) {
    return Catch::Matchers::WithinRel(reference, 0.25);
}

bool silent(double heard, double reference) {
    return heard < 0.02 * reference;
}

// What the player hands the device, `block` frames at a time, for `seconds`.
std::vector<float> played(audio::Player& player, double seconds, std::size_t block) {
    std::vector<float> left(static_cast<std::size_t>(std::llround(seconds * kRate)));
    std::vector<float> right(left.size());
    for (std::size_t at = 0; at < left.size(); at += block) {
        const std::size_t n = std::min(block, left.size() - at);
        player.render(std::span(left).subspan(at, n), std::span(right).subspan(at, n));
    }
    return left;
}

using audio::EventKind;
using audio::NoteEvent;

std::vector<NoteEvent> eventsOf(const core::Song& song, EventKind kind) {
    const audio::Sequence sequence(song);
    std::vector<NoteEvent> events;
    std::ranges::copy_if(sequence.trackEvents(0), std::back_inserter(events),
                         [kind](const NoteEvent& event) { return event.kind == kind; });
    return events;
}

// A sound that writes down what it is told: "on 64#2", "off 64#2", "glide
// 64#2 100", with a frame's worth of time between them for each render().
class Told final : public audio::InstrumentSound {
public:
    explicit Told(std::vector<std::string>& log) : log_(&log) {}
    void noteOn(audio::NoteStrike note) noexcept override { say("on", note); }
    void noteOff(audio::NoteRef note) noexcept override { say("off", note); }
    void glide(audio::NoteRef note, double /*cents*/, double /*seconds*/) noexcept override {
        say("glide", note);
    }
    void legato(audio::NoteStrike note, double /*cents*/) noexcept override { say("join", note); }
    void releaseAll() noexcept override { log_->emplace_back("release"); }
    void reset() noexcept override { log_->emplace_back("reset"); }
    void setLevel(float /*gain*/) noexcept override {}
    void render(std::span<float> /*out*/) noexcept override {}
    [[nodiscard]] std::size_t activeVoices() const noexcept override { return 0; }

private:
    void say(std::string_view what, audio::NoteRef note) {
        log_->push_back(std::format("{} {}#{}", what, note.key, note.id));
    }
    std::vector<std::string>* log_;
};

// The strike `id` of `key` on `string`.
audio::NoteStrike strike(int key, int string, std::uint16_t id) {
    return {key, 100, audio::Touch::Normal, string, audio::Attack::Auto, 0, id};
}

void aFrame(audio::TrackSound& sound) {
    std::vector<float> out(1);
    sound.render(out);
}

using Log = std::vector<std::string>;

} // namespace

TEST_CASE("Unisons: two strings of one key strike, bend and end apart", "[audio][unison]") {
    const auto bank = twoStringBank();
    const double first = alone(bank, 1);
    const double second = alone(bank, 2);
    REQUIRE(first > 0.01);
    REQUIRE(second > 0.01);
    const auto sound = rendered(
        scene({{.string = 1, .end = 800}, {.string = 2, .end = 1200, .bend = bendAndBack()}}),
        bank);
    CHECK_THAT(level(sound, 1, 0.02, 0.24), sounds(first));
    CHECK_THAT(level(sound, 2, 0.02, 0.24), sounds(second));
    // At the top of string 2's bend, string 1 is where it was.
    CHECK_THAT(level(sound, 1, 0.41, 0.50), sounds(first));
    CHECK(level(sound, 2, 0.44, 0.47, 100.0) > 0.7 * second);
    CHECK(level(sound, 1, 0.41, 0.50, 100.0) < 0.35 * first);
    CHECK_THAT(level(sound, 1, 0.66, 0.79), sounds(first));
    CHECK_THAT(level(sound, 2, 0.66, 0.79), sounds(second));
    // String 1 let go: string 2 alone, then nothing.
    CHECK(silent(level(sound, 1, 0.85, 1.19), first));
    CHECK_THAT(level(sound, 2, 0.85, 1.19), sounds(second));
    CHECK(silent(level(sound, 1, 1.25, 1.55), first));
    CHECK(silent(level(sound, 2, 1.25, 1.55), second));
}

TEST_CASE("Unisons: the string struck later, and the other let go first", "[audio][unison]") {
    const auto bank = twoStringBank();
    const double first = alone(bank, 1);
    const double second = alone(bank, 2);
    SECTION("string 2 struck at 120 ms leaves string 1 ringing") {
        const auto sound = rendered(
            scene({{.string = 1, .end = 800}, {.string = 2, .start = 120, .end = 1200}}), bank);
        CHECK(silent(level(sound, 2, 0.02, 0.11), second));
        CHECK_THAT(level(sound, 1, 0.2, 0.79), sounds(first));
        CHECK_THAT(level(sound, 2, 0.2, 0.79), sounds(second));
        CHECK(silent(level(sound, 1, 0.85, 1.19), first));
        CHECK_THAT(level(sound, 2, 0.85, 1.19), sounds(second));
        CHECK(silent(level(sound, 2, 1.25, 1.55), second));
    }
    SECTION("string 2 let go first") {
        const auto sound =
            rendered(scene({{.string = 1, .end = 1200}, {.string = 2, .end = 800}}), bank);
        CHECK_THAT(level(sound, 1, 0.1, 0.79), sounds(first));
        CHECK_THAT(level(sound, 2, 0.1, 0.79), sounds(second));
        CHECK_THAT(level(sound, 1, 0.85, 1.19), sounds(first));
        CHECK(silent(level(sound, 2, 0.85, 1.19), second));
        CHECK(silent(level(sound, 1, 1.25, 1.55), first));
    }
}

TEST_CASE("Unisons: a change of program leaves both strings bending and ending apart",
          "[audio][unison][program]") {
    const auto bank = twoStringBank();
    const double first = alone(bank, 1);
    const double second = alone(bank, 2);
    core::Song song = scene({{.string = 1, .end = 800},
                             {.string = 2, .end = 1200, .bend = bendAndBack()},
                             // Struck after the change: on the new program.
                             {.string = 1, .start = 900, .end = 1500}});
    song.setMixChanges(0, {{.measure = 0,
                            .offset = core::Fraction(1, 4), // 400 ms
                            .parameter = core::MixParameter::Program,
                            .value = 25}});
    const auto sound = rendered(song, bank);
    CHECK_THAT(level(sound, 1, 0.41, 0.50), sounds(first));
    CHECK(level(sound, 2, 0.44, 0.47, 100.0) > 0.7 * second);
    CHECK_THAT(level(sound, 2, 0.66, 0.79), sounds(second)); // bent back after the change
    CHECK(silent(level(sound, 1, 0.83, 0.89), first));
    CHECK_THAT(level(sound, 1, 0.92, 1.19), sounds(first));
    CHECK_THAT(level(sound, 2, 0.92, 1.19), sounds(second));
    CHECK_THAT(level(sound, 1, 1.23, 1.49), sounds(first));
    CHECK(silent(level(sound, 2, 1.25, 1.55), second));
}

TEST_CASE("Unisons: a string struck on another program ends the note it rang on the one before",
          "[audio][unison][program]") {
    const auto bank = twoStringBank();
    const double first = alone(bank, 1);
    const double second = alone(bank, 2);
    core::Song song = scene({{.string = 1, .end = 1200},
                             {.string = 2, .end = 1200},
                             {.string = 1, .start = 500, .end = 1200, .fret = 1}});
    song.setMixChanges(0, {{.measure = 0,
                            .offset = core::Fraction(1, 4), // 400 ms
                            .parameter = core::MixParameter::Program,
                            .value = 25}});
    const auto sound = rendered(song, bank);
    CHECK_THAT(level(sound, 1, 0.1, 0.49), sounds(first));
    CHECK_THAT(level(sound, 1, 0.6, 1.19, 100.0), sounds(first));
    CHECK(silent(level(sound, 1, 0.6, 1.19), first));
    CHECK_THAT(level(sound, 2, 0.6, 1.19), sounds(second));
}

TEST_CASE("Unisons: started or looped after one string was struck, its release leaves the other",
          "[audio][unison][player]") {
    const auto bank = twoStringBank();
    const double second = alone(bank, 2);
    const core::Song song =
        scene({{.string = 1, .end = 800}, {.string = 2, .start = 120, .end = 1200}});
    SECTION("a range of the render") {
        const auto sound = rendered(song, bank, 0.06);
        CHECK_THAT(level(sound, 2, 0.10, 0.70), sounds(second));
        CHECK_THAT(level(sound, 2, 0.80, 1.10), sounds(second)); // past string 1's release
    }
    SECTION("a seek and every pass of a loop") {
        const std::size_t block = GENERATE(std::size_t{64}, std::size_t{511});
        audio::Player player(kRate);
        player.setSoundBank(bank);
        player.load(song, audio::Sequence(song));
        player.setLoop(0.06, 1.06);
        player.seek(0.06);
        player.play();
        const auto sound = played(player, 3.0, block);
        for (const double pass : {0.0, 1.0, 2.0}) {
            CAPTURE(pass, block);
            CHECK_THAT(level(sound, 2, pass + 0.10, pass + 0.70), sounds(second));
            CHECK_THAT(level(sound, 2, pass + 0.78, pass + 0.98), sounds(second));
            CHECK(level(sound, 1, pass + 0.10, pass + 0.70) < 0.02 * second);
        }
    }
}

TEST_CASE("Unisons: the player plays what the offline render writes", "[audio][unison][player]") {
    const auto bank = twoStringBank();
    const std::size_t block = GENERATE(std::size_t{64}, std::size_t{128}, std::size_t{480});
    const int start = GENERATE(0, 120);
    const core::Song song =
        scene({{.string = 1, .end = 800},
               {.string = 2, .start = start, .end = 1200 + start, .bend = bendAndBack()}});
    audio::Player player(kRate);
    player.setSoundBank(bank);
    player.load(song, audio::Sequence(song));
    player.play();
    const auto heard = played(player, 1.6, block);
    const auto written = rendered(song, bank);
    REQUIRE(written.size() >= heard.size());
    CHECK(std::ranges::equal(heard, std::span(written).first(heard.size())));
}

TEST_CASE("Unisons: a track heard again strikes both strings, and each ends on its own",
          "[audio][unison][player]") {
    const auto bank = twoStringBank();
    const double first = alone(bank, 1);
    const double second = alone(bank, 2);
    const core::Song song = scene({{.string = 1, .end = 800}, {.string = 2, .end = 1200}});
    core::Song muted = song;
    muted.track(0).setMix({.mute = true});
    audio::Player player(kRate);
    player.setSoundBank(bank);
    player.load(song, audio::Sequence(song));
    player.play();
    static_cast<void>(played(player, 0.2, 128));
    player.updateMix(muted);
    static_cast<void>(played(player, 0.2, 128));
    player.updateMix(song);
    const auto sound = played(player, 1.2, 128); // from 400 ms
    CHECK_THAT(level(sound, 1, 0.1, 0.39), sounds(first));
    CHECK_THAT(level(sound, 2, 0.1, 0.39), sounds(second));
    CHECK(silent(level(sound, 1, 0.45, 0.79), first));
    CHECK_THAT(level(sound, 2, 0.45, 0.79), sounds(second));
    CHECK(silent(level(sound, 2, 0.85, 1.15), second));
}

TEST_CASE("Unisons: a string struck on another fret ends its own note alone", "[audio][unison]") {
    const auto bank = twoStringBank();
    const double first = alone(bank, 1);
    const double second = alone(bank, 2);
    const auto sound = rendered(scene({{.string = 1, .end = 1200},
                                       {.string = 2, .end = 1200},
                                       {.string = 1, .start = 500, .end = 1200, .fret = 1}}),
                                bank);
    CHECK_THAT(level(sound, 1, 0.1, 0.49), sounds(first));
    CHECK_THAT(level(sound, 1, 0.6, 1.19, 100.0), sounds(first));
    CHECK(silent(level(sound, 1, 0.6, 1.19), first));
    CHECK_THAT(level(sound, 2, 0.6, 1.19), sounds(second));
}

TEST_CASE("Unisons: the layers a rig adds follow each string", "[audio][unison][rig]") {
    const auto bank = twoStringBank();
    core::Song song =
        scene({{.string = 1, .end = 800}, {.string = 2, .end = 1200, .bend = bendAndBack()}});
    // An octaver as made: the track, and an octave below it.
    song.setRigs(0, {{.id = 1,
                      .name = "Octave",
                      .blocks = {{.id = 1, .effect = core::Effect::of(core::EffectKind::Octaver)}},
                      .nextBlock = 2}});
    const auto sound = rendered(song, bank);
    for (const double octave : {0.0, -1200.0}) {
        CAPTURE(octave);
        const double first = level(sound, 1, 0.02, 0.24, octave);
        const double second = level(sound, 2, 0.02, 0.24, octave);
        REQUIRE(first > 0.01);
        REQUIRE(second > 0.01);
        CHECK_THAT(level(sound, 1, 0.41, 0.50, octave), sounds(first));
        CHECK(level(sound, 2, 0.44, 0.47, octave + 100.0) > 0.7 * second);
        CHECK(silent(level(sound, 1, 0.85, 1.19, octave), first));
        CHECK_THAT(level(sound, 2, 0.85, 1.19, octave), sounds(second));
    }
}

TEST_CASE("Unisons: every event says which strike it is about", "[audio][unison][sequence]") {
    STATIC_REQUIRE(sizeof(audio::NoteStrike) == 12); // 10 before ADR-0523
    STATIC_REQUIRE(sizeof(NoteEvent) == 32);
    SECTION("two strings of one key") {
        const core::Song song =
            scene({{.string = 1, .end = 800},
                   {.string = 2, .start = 120, .end = 1200, .bend = bendAndBack()}});
        const auto on = eventsOf(song, EventKind::NoteOn);
        const auto off = eventsOf(song, EventKind::NoteOff);
        REQUIRE(on.size() == 2);
        REQUIRE(off.size() == 2);
        CHECK(on[0].note.string == 1);
        CHECK(on[1].note.string == 2);
        CHECK(on[0].note.id != 0);
        CHECK(on[1].note.id != on[0].note.id);
        CHECK(off[0].note.id == on[0].note.id); // let go at 800 ms
        CHECK(off[1].note.id == on[1].note.id);
        const auto pitch = eventsOf(song, EventKind::Pitch);
        REQUIRE_FALSE(pitch.empty());
        CHECK(std::ranges::all_of(
            pitch, [&](const NoteEvent& event) { return event.note.id == on[1].note.id; }));
    }
    SECTION("the bend of a note never reaches the one that took its string") {
        const core::Song song = scene({{.string = 1, .end = 1200, .bend = bendAndBack()},
                                       {.string = 1, .start = 400, .end = 1200}});
        const auto on = eventsOf(song, EventKind::NoteOn);
        const auto off = eventsOf(song, EventKind::NoteOff);
        REQUIRE(on.size() == 2);
        REQUIRE(off.size() == 2);
        CHECK(on[1].note.id != on[0].note.id);
        CHECK(off[0].time == on[1].time);
        CHECK(off[0].note.id == on[0].note.id);
        CHECK(off[1].note.id == on[1].note.id);
        const auto pitch = eventsOf(song, EventKind::Pitch);
        REQUIRE_FALSE(pitch.empty());
        CHECK(std::ranges::all_of(
            pitch, [&](const NoteEvent& event) { return event.note.id == on[0].note.id; }));
    }
    SECTION("a joined note and a tied one keep the strike they sound on") {
        core::Song song = scene({{.string = 1, .end = 100}, {.string = 2, .end = 1200}});
        core::Staff& staff = song.track(0).staff(0);
        core::Note joined = staff.frettedNote(1, 1);
        joined.effects.legatoFromPrevious = true;
        core::Note tied = joined;
        tied.effects = {};
        tied.effects.tiedFromPrevious = true;
        const auto half = core::Duration(core::NoteValue::Half);
        const auto quarter = core::Duration(core::NoteValue::Quarter);
        staff.measure(0).voices[0].beats = {
            {.duration = quarter, .notes = {staff.frettedNote(1, 0)}},
            {.duration = quarter, .notes = {joined}},
            {.duration = half, .notes = {tied}}};
        const auto on = eventsOf(song, EventKind::NoteOn);
        const auto join = eventsOf(song, EventKind::Legato);
        const auto off = eventsOf(song, EventKind::NoteOff);
        REQUIRE(on.size() == 2);
        REQUIRE(join.size() == 1);
        REQUIRE(off.size() == 2);
        REQUIRE(on[0].note.string == 1);
        CHECK(join[0].note.id == on[0].note.id);
        CHECK(join[0].note.string == 1);
        CHECK(off[0].note.id == on[1].note.id);
        CHECK(off[1].note.id == on[0].note.id);
    }
    SECTION("each stroke of a tremolo is a strike, let go before the next") {
        core::Song song = scene({{.string = 1, .end = 1600}, {.string = 2, .end = 1600}});
        song.track(0).staff(0).measure(0).voices[0].beats[0].effects.tremoloPicking =
            core::NoteValue::Sixteenth;
        const audio::Sequence sequence(song);
        std::set<std::uint16_t> held;
        std::set<std::uint16_t> struck;
        for (const NoteEvent& event : sequence.trackEvents(0)) {
            if (event.kind == EventKind::NoteOn) {
                CHECK(held.insert(event.note.id).second);
                CHECK(struck.insert(event.note.id).second);
                CHECK(held.size() <= 2);
            } else if (event.kind == EventKind::NoteOff) {
                CHECK(held.erase(event.note.id) == 1);
            }
        }
        CHECK(struck.size() == 17);
        CHECK(held.empty());
    }
}

TEST_CASE("Unisons: a strike is never named as one still held, however many there are",
          "[audio][unison][sequence]") {
    constexpr std::size_t kMeasures = 420; // 160 strokes each: over 65 535
    core::Song song = scene({{.string = 1, .end = 1600}});
    song.appendMeasures(kMeasures - 1);
    core::Staff& staff = song.track(0).staff(0);
    const auto whole = core::Duration(core::NoteValue::Whole);
    for (std::size_t m = 0; m < kMeasures; ++m) {
        core::Note held = staff.frettedNote(1, 0);
        held.effects.tiedFromPrevious = m > 0;
        staff.measure(m).voices[0].beats = {{.duration = whole, .notes = {held}}};
        core::Beat chord{.duration = whole};
        chord.effects.tremoloPicking = core::NoteValue::ThirtySecond;
        for (int string = 2; string <= 6; ++string) {
            chord.notes.push_back(staff.frettedNote(string, 0));
        }
        staff.measure(m).voices[1].beats = {std::move(chord)};
    }
    const audio::Sequence sequence(song);
    std::vector<bool> held(65536);
    std::size_t strikes = 0;
    bool apart = true;
    for (const NoteEvent& event : sequence.trackEvents(0)) {
        if (event.kind == EventKind::NoteOn) {
            ++strikes;
            apart = apart && event.note.id != 0 && !held[event.note.id];
            held[event.note.id] = true;
        } else if (event.kind == EventKind::NoteOff) {
            apart = apart && held[event.note.id];
            held[event.note.id] = false;
        }
    }
    CHECK(strikes > 65535);
    CHECK(apart);
}

TEST_CASE("Unisons: a sound that knows its notes by key is told of one", "[audio][unison]") {
    Log log;
    const auto sound = audio::soundByKey(std::make_unique<Told>(log));
    SECTION("struck together, one note, let go with the last") {
        sound->noteOn(strike(64, 1, 1));
        sound->noteOn(strike(64, 2, 2));
        aFrame(*sound);
        sound->glide(strike(64, 2, 2), 100.0, 0.1);
        sound->noteOff(strike(64, 1, 1));
        sound->noteOff(strike(64, 2, 2));
        CHECK(log == Log{"on 64#0", "glide 64#0", "off 64#0"});
    }
    SECTION("struck later, let go and struck again") {
        sound->noteOn(strike(64, 1, 1));
        aFrame(*sound);
        sound->noteOn(strike(64, 2, 2));
        sound->noteOff(strike(64, 2, 2));
        sound->noteOff(strike(64, 1, 1));
        CHECK(log == Log{"on 64#0", "off 64#0", "on 64#0", "off 64#0"});
    }
    SECTION("another key on the string leaves the first as it was") {
        sound->noteOn(strike(64, 1, 1));
        aFrame(*sound);
        sound->noteOn(strike(65, 1, 2));
        CHECK(log == Log{"on 64#0", "on 65#0"});
    }
    SECTION("the release of a note struck before a seek is nobody's") {
        sound->noteOn(strike(64, 2, 2));
        sound->noteOff(strike(64, 1, 1));
        CHECK(log == Log{"on 64#0"});
    }
    SECTION("a note joined to one struck before a seek is let go") {
        sound->legato(strike(64, 1, 1), 200.0);
        sound->noteOff(strike(64, 1, 1));
        CHECK(log == Log{"join 64#0", "off 64#0"});
    }
    SECTION("what a loop let go is not held in its next pass") {
        sound->noteOn(strike(64, 1, 7));
        sound->releaseAll();
        aFrame(*sound);
        sound->noteOn(strike(64, 1, 3));
        sound->noteOff(strike(64, 1, 3));
        CHECK(log == Log{"on 64#0", "release", "on 64#0", "off 64#0"});
    }
    SECTION("notes of no identity pass as they are") {
        sound->noteOn({64, 100});
        sound->noteOn({64, 100});
        sound->noteOff(64);
        sound->noteOff(64);
        CHECK(log == Log{"on 64#0", "on 64#0", "off 64#0", "off 64#0"});
    }
}

TEST_CASE("Unisons: striking a string ends what it was playing", "[audio][unison]") {
    Log log;
    const auto sound = audio::soundByString(std::make_unique<Told>(log));
    sound->noteOn(strike(64, 1, 1));
    sound->noteOn(strike(64, 2, 2));
    sound->noteOn({64, 100}); // on no string: nobody ends it
    aFrame(*sound);
    log.clear();
    SECTION("on another key, and on no other string") {
        sound->noteOn(strike(65, 1, 3));
        CHECK(log == Log{"off 64#1", "on 65#3"});
    }
    SECTION("not the string of the same number of another staff") {
        audio::NoteStrike left = strike(50, 1, 3);
        left.staff = 1;
        sound->noteOn(left);
        CHECK(log == Log{"on 50#3"});
    }
    SECTION("nor one struck on it at the same time") {
        sound->noteOn(strike(65, 1, 3));
        log.clear();
        sound->noteOn(strike(66, 1, 4));
        CHECK(log == Log{"on 66#4"});
    }
    SECTION("each note bends, joins and ends by its strike") {
        sound->glide(strike(64, 2, 2), 100.0, 0.1);
        sound->legato(strike(64, 1, 1), 200.0);
        sound->noteOff(strike(64, 2, 2));
        CHECK(log == Log{"glide 64#2", "join 64#1", "off 64#2"});
    }
}
