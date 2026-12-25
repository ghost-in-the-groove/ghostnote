// SPDX-License-Identifier: AGPL-3.0-or-later
// Moving the caret's note to another string, keeping its pitch: the string
// above or below, the next free one, the notes tied to it along.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace ghostnote::core;

namespace {

const Duration kQuarter(NoteValue::Quarter);
const Duration kWhole(NoteValue::Whole);

// A guitar in standard tuning, 4/4, over `measures` empty measures.
Song guitar(std::size_t measures = 2) {
    Song song;
    song.appendMeasures(measures);
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    return song;
}

Staff& staffOf(Song& song) {
    return song.track(0).staff(0);
}

std::vector<Beat>& beatsOf(Song& song, std::size_t measure) {
    return staffOf(song).measure(measure).voices[0].beats;
}

Caret at(std::size_t measure, std::size_t beat, int string) {
    return Caret{.measure = measure, .beat = beat, .string = string};
}

// The strings and frets of a beat's notes, as "string/fret ...".
std::string places(const Song& song, std::size_t measure, std::size_t beat) {
    std::string out;
    for (const Note& note :
         song.track(0).staff(0).measure(measure).voices[0].beats.at(beat).notes) {
        out += (out.empty() ? "" : " ") + std::to_string(note.position->string) + "/" +
               std::to_string(note.position->fret);
    }
    return out;
}

Caret run(Document& doc, Entry entry) {
    REQUIRE(entry.command != nullptr);
    doc.execute(std::move(entry.command));
    return entry.caret;
}

} // namespace

TEST_CASE("Move to string: the note keeps its pitch and the caret follows it",
          "[core][entry][string]") {
    Song song = guitar();
    Staff& staff = staffOf(song);
    Note e3 = staff.frettedNote(5, 7);
    e3.effects.letRing = true;
    beatsOf(song, 0) = {Beat{.duration = kWhole, .notes = {e3}}};
    Document doc(std::move(song));

    Entry up = moveToString(doc.song(), at(0, 0, 5), CaretMove::StringUp);
    REQUIRE(up.command != nullptr);
    CHECK(up.command->name() == "Change string");
    Caret caret = run(doc, std::move(up));
    CHECK(caret == at(0, 0, 4));
    CHECK(places(doc.song(), 0, 0) == "4/2");
    const Note& moved = doc.song().track(0).staff(0).measure(0).voices[0].beats[0].notes[0];
    CHECK(moved.pitch == e3.pitch);
    CHECK(moved.effects.letRing);

    caret = run(doc, moveToString(doc.song(), caret, CaretMove::StringDown));
    caret = run(doc, moveToString(doc.song(), caret, CaretMove::StringDown));
    CHECK(caret == at(0, 0, 6));
    CHECK(places(doc.song(), 0, 0) == "6/12");
    // No string below the sixth, and none above the third reaches E3.
    CHECK(moveToString(doc.song(), caret, CaretMove::StringDown).refused == Refusal::NoString);
    caret = run(doc, moveToString(doc.song(), caret, CaretMove::StringUp));
    caret = run(doc, moveToString(doc.song(), caret, CaretMove::StringUp));
    CHECK(caret == at(0, 0, 4));
    CHECK(moveToString(doc.song(), caret, CaretMove::StringUp).refused == Refusal::NoString);

    doc.undo();
    CHECK(places(doc.song(), 0, 0) == "5/7");
}

TEST_CASE("Move to string: a string the chord holds is passed over", "[core][entry][string]") {
    Song song = guitar();
    Staff& staff = staffOf(song);
    // B3 on the D string and E4 on the G string: B3 goes to the open B string.
    beatsOf(song, 0) = {
        Beat{.duration = kWhole, .notes = {staff.frettedNote(4, 9), staff.frettedNote(3, 9)}}};
    Document doc(std::move(song));
    const Caret caret = run(doc, moveToString(doc.song(), at(0, 0, 4), CaretMove::StringUp));
    CHECK(caret == at(0, 0, 2));
    CHECK(places(doc.song(), 0, 0) == "2/0 3/9");
}

TEST_CASE("Move to string: the notes tied to it go along, across the barline",
          "[core][entry][string]") {
    Song song = guitar(3);
    Staff& staff = staffOf(song);
    Note held = staff.frettedNote(5, 7);
    Note tied = held;
    tied.effects.tiedFromPrevious = true;
    // E3 picked on the last beat of measure 1, held through measure 2 and on
    // into the first beat of measure 3, which also has G3 on the D string.
    beatsOf(song, 0) = {Beat{.duration = kQuarter}, Beat{.duration = kQuarter},
                        Beat{.duration = kQuarter}, Beat{.duration = kQuarter, .notes = {held}}};
    beatsOf(song, 1) = {Beat{.duration = kWhole, .notes = {tied}}};
    beatsOf(song, 2) = {Beat{.duration = kQuarter, .notes = {tied, staff.frettedNote(4, 5)}},
                        Beat{.duration = kQuarter, .notes = {held}}};
    Document doc(std::move(song));

    // From the middle of the tie: the D string is taken at its end, so the
    // whole tie goes to the low E string.
    Entry entry = moveToString(doc.song(), at(1, 0, 5), CaretMove::StringUp);
    CHECK(entry.refused == Refusal::NoString);
    entry = moveToString(doc.song(), at(1, 0, 5), CaretMove::StringDown);
    REQUIRE(entry.command != nullptr);
    CHECK(entry.command->name() == "Change string");
    CHECK(run(doc, std::move(entry)) == at(1, 0, 6));
    CHECK(places(doc.song(), 0, 3) == "6/12");
    CHECK(places(doc.song(), 1, 0) == "6/12");
    // The chord keeps its notes from the highest string down.
    CHECK(places(doc.song(), 2, 0) == "4/5 6/12");
    CHECK(places(doc.song(), 2, 1) == "5/7"); // picked again: not tied
    CHECK(doc.song()
              .track(0)
              .staff(0)
              .measure(1)
              .voices[0]
              .beats[0]
              .notes[0]
              .effects.tiedFromPrevious);

    // One undo step puts the three back.
    doc.undo();
    CHECK(places(doc.song(), 0, 3) == "5/7");
    CHECK(places(doc.song(), 1, 0) == "5/7");
    CHECK(places(doc.song(), 2, 0) == "5/7 4/5");
}

TEST_CASE("Move to string: a natural harmonic sounds the same key", "[core][entry][string]") {
    // The key a harmonic rings: a partial of the open string, or of the note
    // fretted under an artificial one.
    const auto rings = [](const Note& note) {
        const Harmonic& harmonic = note.effects.harmonic;
        const int partial =
            naturalHarmonicSemitones(static_cast<double>(harmonic.fretTenths) / 10.0).value();
        const int from = harmonic.kind == HarmonicKind::Natural ? note.position->fret : 0;
        return note.pitch.midiNumber() - from + partial;
    };
    // The harmonic at `fret` of `string`, its second half tied on over the barline.
    const auto held = [](int string, int fret) {
        Song song = guitar();
        Note note = staffOf(song).frettedNote(string, fret);
        note.effects.harmonic = harmonicAt(HarmonicKind::Natural, fret).value();
        beatsOf(song, 0) = {Beat{.duration = kWhole, .notes = {note}}};
        note.effects.tiedFromPrevious = true;
        beatsOf(song, 1) = {Beat{.duration = kWhole, .notes = {note}}};
        return song;
    };
    const auto moves = [&](const Song& from, int string, CaretMove side, const char* to,
                           Harmonic harmonic) {
        Document doc(from);
        const int key = rings(from.track(0).staff(0).measure(0).voices[0].beats.at(0).notes.at(0));
        run(doc, moveToString(doc.song(), at(1, 0, string), side));
        for (const std::size_t m : {std::size_t{0}, std::size_t{1}}) {
            CAPTURE(string, m);
            const Note& moved =
                doc.song().track(0).staff(0).measure(m).voices[0].beats.at(0).notes.at(0);
            CHECK(places(doc.song(), m, 0) == to);
            CHECK(moved.effects.harmonic == harmonic);
            CHECK(rings(moved) == key);
            CHECK(moved.pitch.midiNumber() ==
                  doc.song()
                      .track(0)
                      .staff(0)
                      .frettedNoteAt(m, moved.position->string, moved.position->fret)
                      .pitch.midiNumber());
        }
        doc.undo();
        CHECK(doc.song() == from);
    };
    // The 5th fret of a string rings as the 7th of the next higher one.
    moves(held(6, 5), 6, CaretMove::StringUp, "5/7",
          {.kind = HarmonicKind::Natural, .fretTenths = 70});
    moves(held(5, 7), 5, CaretMove::StringDown, "6/5",
          {.kind = HarmonicKind::Natural, .fretTenths = 50});
    // No node of the D string rings G4: the string is stopped at the open G.
    moves(held(3, 12), 3, CaretMove::StringDown, "4/5",
          {.kind = HarmonicKind::Artificial, .fretTenths = 120});
    // The higher strings are above what these ring, or have no node for it.
    CHECK(moveToString(held(3, 12), at(0, 0, 3), CaretMove::StringUp).refused == Refusal::NoString);
    CHECK(moveToString(held(6, 12), at(0, 0, 6), CaretMove::StringUp).refused == Refusal::NoString);
}

TEST_CASE("Move to string: a harmonic marked on a tied note alone goes along with the fret",
          "[core][entry][string]") {
    Song song = guitar();
    Note note = staffOf(song).frettedNote(6, 12);
    beatsOf(song, 0) = {Beat{.duration = kWhole, .notes = {note}}};
    note.effects.tiedFromPrevious = true;
    note.effects.harmonic = harmonicAt(HarmonicKind::Natural, 12).value();
    beatsOf(song, 1) = {Beat{.duration = kWhole, .notes = {note}}};
    const auto noteOf = [](const Document& doc, std::size_t m) -> const Note& {
        return doc.song().track(0).staff(0).measure(m).voices[0].beats.at(0).notes.at(0);
    };
    for (const std::size_t m : {std::size_t{0}, std::size_t{1}}) {
        CAPTURE(m);
        Document doc(song);
        run(doc, moveToString(doc.song(), at(m, 0, 6), CaretMove::StringUp));
        CHECK(places(doc.song(), 0, 0) == "5/7");
        CHECK(places(doc.song(), 1, 0) == "5/7");
        CHECK(noteOf(doc, 0).effects.harmonic == Harmonic{});
        CHECK(noteOf(doc, 1).effects.harmonic ==
              Harmonic{.kind = HarmonicKind::Natural, .fretTenths = 70});
    }

    // No node at the 11th fret, where the 16th of the string below goes.
    Note high = staffOf(song).frettedNote(6, 16);
    REQUIRE_FALSE(naturalHarmonicSemitones(11).has_value());
    beatsOf(song, 0)[0].notes = {high};
    high.effects.tiedFromPrevious = true;
    high.effects.harmonic = harmonicAt(HarmonicKind::Natural, 16).value();
    beatsOf(song, 1)[0].notes = {high};
    CHECK(moveToString(song, at(1, 0, 6), CaretMove::StringUp).refused ==
          Refusal::NoNaturalHarmonic);
}

TEST_CASE("Move to string: what has no note or no strings is refused", "[core][entry][string]") {
    Song song = guitar();
    Staff& staff = staffOf(song);
    beatsOf(song, 0) = {Beat{.duration = kQuarter, .notes = {staff.frettedNote(5, 7)}},
                        Beat{.duration = kQuarter}};
    CHECK(moveToString(song, at(0, 1, 5), CaretMove::StringUp).refused ==
          Refusal::NothingAtCaret); // a rest
    CHECK(moveToString(song, at(0, 2, 5), CaretMove::StringUp).refused ==
          Refusal::NothingAtCaret); // the free slot
    CHECK(moveToString(song, at(0, 0, 4), CaretMove::StringUp).refused ==
          Refusal::NothingAtCaret); // no note on the D string
    CHECK_THROWS_AS(moveToString(song, at(0, 0, 5), CaretMove::NextBeat), std::invalid_argument);

    Song piano;
    piano.appendMeasures(1);
    piano.addTrack(Track::fromPreset(*findInstrumentPreset("piano")));
    piano.track(0).staff(0).measure(0).voices[0].beats = {
        Beat{.duration = kWhole, .notes = {Note{.pitch = Pitch(Step::C, 0, 4)}}}};
    CHECK(moveToString(piano, at(0, 0, 1), CaretMove::StringUp).refused == Refusal::NeedsStrings);
}
