// SPDX-License-Identifier: AGPL-3.0-or-later
// The marks of a beat as the sequencer plays them (ADR-0478): strums that last
// a written time, part of it before the beat; notes that fade; accents written
// with the dynamics; rolls that are not counted; and plucked bowed strings.
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cstddef>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::audio::MixPoint;
using ghostnote::audio::PlayedNote;
using ghostnote::audio::Sequence;
using namespace ghostnote::core;

namespace {

constexpr double kEpsilon = 1e-9;

// Two measures of 4/4 at 120 (two seconds each) on one track.
Song songOf(std::string_view preset) {
    Song song;
    song.addTrack(Track::fromPreset(*findInstrumentPreset(preset)));
    song.appendMeasures(2);
    return song;
}

std::vector<Beat>& voice(Song& song, std::size_t measure = 0) {
    return song.track(0).staff(0).measure(measure).voices[0].beats;
}

// Strings 6, 5 and 4 of a guitar, in half notes, the first strummed as asked.
Song strummed(Strum way, StrumStyle style, StrumTiming timing) {
    Song song = songOf("electric-guitar");
    const Staff& staff = song.track(0).staff(0);
    const Beat chord{
        .duration = Duration(NoteValue::Half),
        .notes = {staff.frettedNote(6, 0), staff.frettedNote(5, 2), staff.frettedNote(4, 2)}};
    voice(song) = {chord, chord};
    voice(song)[1].effects.strum = way;
    voice(song)[1].effects.strumStyle = style;
    voice(song)[1].effects.strumTiming = timing;
    return song;
}

// The starts of the second chord's notes, from the lowest string to the highest.
std::vector<double> starts(const Song& song) {
    std::vector<double> found(3, -1.0);
    const Sequence sequence(song);
    for (const PlayedNote& note : sequence.notes()) {
        if (note.start > 0.1) {
            found[note.key == 40 ? 0 : (note.key == 47 ? 1 : 2)] = note.start;
        }
    }
    return found;
}

void checkStarts(const Song& song, double low, double middle, double high) {
    const std::vector<double> found = starts(song);
    CHECK_THAT(found[0], WithinAbs(low, kEpsilon));
    CHECK_THAT(found[1], WithinAbs(middle, kEpsilon));
    CHECK_THAT(found[2], WithinAbs(high, kEpsilon));
}

Song melody(std::string_view preset, int key, std::size_t notes) {
    Song song = songOf(preset);
    voice(song).assign(notes, Beat{.duration = Duration(NoteValue::Quarter),
                                   .notes = {Note{.pitch = Pitch::fromMidi(key)}}});
    return song;
}

} // namespace

TEST_CASE("Beat symbols: a strum lasts the time written, its strings evenly over it",
          "[audio][sequence][articulation]") {
    // The second chord is at 1 s; an eighth note is a quarter of a second.
    checkStarts(strummed(Strum::Down, StrumStyle::Arpeggio, {}), 1.0, 1.125, 1.25);
    checkStarts(strummed(Strum::Up, StrumStyle::Arpeggio, {}), 1.25, 1.125, 1.0);
    checkStarts(strummed(Strum::Down, StrumStyle::Rasgueado, {}), 1.0, 1.0625, 1.125);
    checkStarts(strummed(Strum::Down, StrumStyle::Brush, {.ticks = 60}), 1.0, 1.03125, 1.0625);
    // A brush with no time of its own takes 10 ms a string.
    checkStarts(strummed(Strum::Down, StrumStyle::Brush, {}), 1.0, 1.01, 1.02);
    // Half before the beat, then all of it: the last string is on the beat.
    checkStarts(strummed(Strum::Down, StrumStyle::Arpeggio, {.ticks = 240, .before = 50}), 0.875,
                1.0, 1.125);
    checkStarts(strummed(Strum::Down, StrumStyle::Arpeggio, {.ticks = 240, .before = 100}), 0.75,
                0.875, 1.0);
}

TEST_CASE("Beat symbols: a strum takes no more than half its chord nor starts before the song",
          "[audio][sequence][articulation]") {
    Song song = strummed(Strum::Down, StrumStyle::Arpeggio, {});
    Beat quick = voice(song)[1];
    quick.duration = Duration(NoteValue::Sixteenth); // 0.125 s
    quick.effects.strumTiming = {.ticks = 480, .before = 100};
    voice(song) = {quick};
    double last = 0.0;
    const Sequence sequence(song);
    for (const PlayedNote& note : sequence.notes()) {
        CHECK(note.start >= 0.0);
        last = std::max(last, note.start);
    }
    CHECK_THAT(last, WithinAbs(0.0625, kEpsilon));
}

TEST_CASE("Beat symbols: a note fades over its length and the next is whole again",
          "[audio][sequence][mix]") {
    Song song = melody("electric-guitar", 57, 4); // half a second each
    voice(song)[1].effects.fade = Fade::In;
    CHECK(Sequence(melody("electric-guitar", 57, 4)).swell(0).empty());
    const auto swellOf = [&song](Fade fade) {
        voice(song)[1].effects.fade = fade;
        const Sequence sequence(song);
        const std::span<const MixPoint> found = sequence.swell(0);
        return std::vector<MixPoint>(found.begin(), found.end());
    };
    CHECK(swellOf(Fade::In) == std::vector<MixPoint>{{.time = 0.5, .value = 0.0, .gradual = true},
                                                     {.time = 1.0, .value = 1.0}});
    CHECK(swellOf(Fade::Out) == std::vector<MixPoint>{{.time = 0.5, .value = 1.0, .gradual = true},
                                                      {.time = 1.0, .value = 0.0},
                                                      {.time = 1.0, .value = 1.0}});
    CHECK(swellOf(Fade::Swell) ==
          std::vector<MixPoint>{{.time = 0.5, .value = 0.0, .gradual = true},
                                {.time = 0.75, .value = 1.0, .gradual = true},
                                {.time = 1.0, .value = 0.0},
                                {.time = 1.0, .value = 1.0}});
    CHECK(Sequence(song).swell(7).empty()); // no such track
}

TEST_CASE("Beat symbols: accents written with the dynamics are heard on their note alone",
          "[audio][sequence]") {
    Song song = melody("electric-guitar", 57, 4);
    voice(song)[0].effects.stress = Stress::Sforzando;
    voice(song)[1].effects.stress = Stress::Sforzato;
    voice(song)[2].effects.stress = Stress::Fortepiano;
    const Sequence sequence(song);
    REQUIRE(sequence.notes().size() == 4);
    const int plain = sequence.notes()[3].velocity;
    CHECK(sequence.notes()[0].velocity > plain);
    CHECK(sequence.notes()[1].velocity > sequence.notes()[0].velocity);
    CHECK(sequence.notes()[2].velocity > plain);
    // The fortepiano falls at once, and the note after it is whole again.
    const std::span<const MixPoint> fall = sequence.swell(0);
    REQUIRE(fall.size() == 3);
    CHECK(fall[0].time > 1.0);
    CHECK(fall[1].time < 1.25);
    CHECK(fall[1].value < 1.0);
    CHECK(fall[2] == MixPoint{.time = 1.5, .value = 1.0});
}

TEST_CASE("Beat symbols: a buzz roll strikes softly in sixty-fourths",
          "[audio][sequence][articulation]") {
    Song song = melody("drum-kit", 38, 2);
    voice(song)[0].effects.buzzRoll = true;
    const Sequence sequence(song);
    REQUIRE(sequence.notes().size() == 17);
    CHECK_THAT(sequence.notes()[1].start, WithinAbs(1.0 / 32.0, kEpsilon));
    CHECK(sequence.notes()[0].velocity < sequence.notes()[16].velocity);
}

TEST_CASE("Beat symbols: plucked strings sound on their program until the bow is back",
          "[audio][sequence][program]") {
    Song song = melody("violin", 69, 4);
    voice(song)[1].effects.pizzicato = Pizzicato::Pizzicato;
    voice(song)[3].effects.pizzicato = Pizzicato::Arco;
    const Sequence sequence(song);
    const std::span<const MixPoint> programs = sequence.mixPoints(0, MixParameter::Program);
    const double own = song.track(0).instrument().midiProgram;
    REQUIRE(programs.size() == 2);
    CHECK(programs[0] == MixPoint{.time = 0.5, .value = double{kPizzicatoProgram}});
    CHECK(programs[1] == MixPoint{.time = 1.5, .value = own});

    // An instrument without a bow has no use for the marks.
    Song guitar = melody("electric-guitar", 57, 2);
    voice(guitar)[0].effects.pizzicato = Pizzicato::Pizzicato;
    CHECK(Sequence(guitar).mixPoints(0, MixParameter::Program).empty());
}
