// SPDX-License-Identifier: AGPL-3.0-or-later
// How a strum goes and the marks of a beat beside it (ADR-0478), put at the
// caret: a strum's movement and timing, the hand of a drum stroke, flams and
// drags, and strings plucked or bowed.
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/validation.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <string_view>
#include <utility>
#include <vector>

using namespace ghostnote::core;

namespace {

const Duration kQuarter(NoteValue::Quarter);

Song songOf(std::string_view preset) {
    Song song;
    song.appendMeasures(2);
    song.addTrack(Track::fromPreset(*findInstrumentPreset(preset)));
    return song;
}

Song guitarSong() {
    Song song = songOf("electric-guitar");
    Staff& staff = song.track(0).staff(0);
    staff.measure(0).voices[0].beats = {
        Beat{.duration = kQuarter, .notes = {staff.frettedNote(3, 7), staff.frettedNote(2, 7)}},
        Beat{.duration = kQuarter}, Beat{.duration = kQuarter}, Beat{.duration = kQuarter}};
    return song;
}

// A stroke on the snare drum and three rests.
Song drumSong() {
    Song song = songOf("drum-kit");
    song.track(0).staff(0).measure(0).voices[0].beats = {
        Beat{.duration = kQuarter, .notes = {Note{.pitch = Pitch::fromMidi(38)}}},
        Beat{.duration = kQuarter}, Beat{.duration = kQuarter}, Beat{.duration = kQuarter}};
    return song;
}

// The caret on it: a drum's string is the place of its piece.
Caret onSnare() {
    const Note snare{.pitch = Pitch::fromMidi(38)};
    const auto pieces = drumPieces();
    const auto found = std::ranges::find(pieces, drumLaneKey(snare), &DrumPiece::key);
    REQUIRE(found != pieces.end());
    return {.string = static_cast<int>(found - pieces.begin()) + 1};
}

void run(Document& doc, Entry entry) {
    REQUIRE(entry.command != nullptr);
    doc.execute(std::move(entry.command));
    CHECK(validate(doc.song()).empty());
}

} // namespace

TEST_CASE("Strum: its movement and its time are put with it and go with it",
          "[core][entry][effects]") {
    Document doc(guitarSong());
    const Caret chord{.string = 3};
    const StrumTiming timing{.ticks = 240, .before = 50};
    run(doc, setStrum(doc.song(), chord, Strum::Down, StrumStyle::Arpeggio, timing));
    CHECK(beatEffectsAt(doc.song(), chord).strum == Strum::Down);
    CHECK(beatEffectsAt(doc.song(), chord).strumStyle == StrumStyle::Arpeggio);
    CHECK(beatEffectsAt(doc.song(), chord).strumTiming == timing);
    CHECK(doc.undoName() == "Change beat effects");
    CHECK(setStrum(doc.song(), chord, Strum::Down, StrumStyle::Arpeggio, timing).command ==
          nullptr);

    // Taking the strum off by itself leaves nothing of how it went.
    run(doc, setBeatEffect(doc.song(), chord, &BeatEffects::strum, Strum::None));
    CHECK(beatEffectsAt(doc.song(), chord) == BeatEffects{});
    doc.undo();
    CHECK(beatEffectsAt(doc.song(), chord).strumTiming == timing);
}

TEST_CASE("Strum: a time not set is that of its movement", "[core][effects]") {
    CHECK(StrumTiming{}.ticksOf(StrumStyle::Brush) == 0);
    CHECK(StrumTiming{}.ticksOf(StrumStyle::Arpeggio) == 240);
    CHECK(StrumTiming{}.ticksOf(StrumStyle::Rasgueado) == 120);
    CHECK(StrumTiming{.ticks = 60}.ticksOf(StrumStyle::Arpeggio) == 60);
    CHECK(StrumTiming{.ticks = 480, .before = 100}.isValid());
    CHECK_FALSE(StrumTiming{.ticks = 481}.isValid());
    CHECK_FALSE(StrumTiming{.ticks = 240, .before = 101}.isValid());
}

TEST_CASE("Sticking: the hand of a drum stroke, on drums alone", "[core][entry][effects]") {
    Document doc(drumSong());
    const Caret snare = onSnare();
    run(doc, setSticking(doc.song(), snare, Sticking::Left));
    CHECK(noteEffectsAt(doc.song(), snare).sticking == Sticking::Left);
    doc.undo();
    CHECK(noteEffectsAt(doc.song(), snare).sticking == Sticking::None);

    const Song guitar = guitarSong();
    const Entry refused = setSticking(guitar, Caret{.string = 3}, Sticking::Right);
    CHECK(refused.command == nullptr);
    CHECK(refused.refused == Refusal::NeedsDrums);
}

TEST_CASE("Grace notes: a flam and a drag take the place of those before", "[core][entry]") {
    Document doc(drumSong());
    const Caret snare = onSnare();
    const Duration eighth(NoteValue::Eighth);
    const auto graces = [&doc]() -> const std::vector<Grace>& {
        return doc.song().track(0).staff(0).measure(0).voices[0].beats[0].graces;
    };
    run(doc, setGraceNotes(doc.song(), snare, 1, 0, eighth, false));
    REQUIRE(graces().size() == 1);
    CHECK(graces()[0].notes.at(0).pitch.midiNumber() == 38);
    run(doc, setGraceNotes(doc.song(), snare, 2, 0, eighth, false));
    CHECK(graces().size() == 2);
    CHECK(setGraceNotes(doc.song(), snare, 2, 0, eighth, false).command == nullptr);
    doc.undo();
    CHECK(graces().size() == 1);
}

TEST_CASE("Pizzicato: marks on notes and rests, listed by measure", "[core][entry][effects]") {
    Song song = songOf("violin");
    CHECK(isBowed(song.track(0).instrument()));
    CHECK_FALSE(isBowed(guitarSong().track(0).instrument()));
    const Beat note{.duration = kQuarter, .notes = {Note{.pitch = Pitch::fromMidi(69)}}};
    song.track(0).staff(0).measure(0).voices[0].beats = {note, Beat{.duration = kQuarter}, note,
                                                         note};
    Document doc(std::move(song));
    run(doc, setBeatEffect(doc.song(), Caret{}, &BeatEffects::pizzicato, Pizzicato::Pizzicato));
    run(doc, setBeatEffect(doc.song(), Caret{.beat = 1}, &BeatEffects::pizzicato, Pizzicato::Arco));
    CHECK(doc.song().pizzicatoMarks(0, 0) ==
          std::vector<PizzicatoMark>{{.start = Fraction(0), .pizzicato = Pizzicato::Pizzicato},
                                     {.start = Fraction(1, 4), .pizzicato = Pizzicato::Arco}});
    CHECK(doc.song().pizzicatoMarks(0, 1).empty());
}
