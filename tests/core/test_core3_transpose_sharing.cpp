// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/clipboard.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/transpose.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

using ghostnote::core::Beat;
using ghostnote::core::Changes;
using ghostnote::core::ChordSymbol;
using ghostnote::core::copyMeasures;
using ghostnote::core::Document;
using ghostnote::core::Duration;
using ghostnote::core::findInstrumentPreset;
using ghostnote::core::FretPosition;
using ghostnote::core::makePaste;
using ghostnote::core::makeTranspose;
using ghostnote::core::Measure;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::SharedOptional;
using ghostnote::core::Song;
using ghostnote::core::Track;
using ghostnote::core::Tuning;

namespace {

Track guitarTrack() {
    return Track::fromPreset(*findInstrumentPreset("electric-guitar"));
}

FretPosition pos(int string, int fret) {
    return {.string = static_cast<std::int8_t>(string), .fret = static_cast<std::int8_t>(fret)};
}

Beat frettedBeat(const Song& song, int string, int fret, bool legatoFromPrevious = false) {
    Note note = song.track(0).staff(0).frettedNote(string, fret);
    note.effects.legatoFromPrevious = legatoFromPrevious;
    return Beat{.duration = Duration(NoteValue::Whole), .notes = {std::move(note)}};
}

} // namespace

TEST_CASE("Shared pasted measures stay shared when transposition gives equal measures",
          "[core][transpose]") {
    Song initial;
    initial.addTrack(guitarTrack());
    initial.appendMeasures(4);
    Beat beat = frettedBeat(initial, 6, 3);
    beat.chord = SharedOptional<ChordSymbol>(ChordSymbol{.name = "G"});
    initial.track(0).staff(0).measure(0).voices[0].beats.push_back(std::move(beat));

    Document doc(std::move(initial));
    const auto clip = copyMeasures(doc.song(), 0, 1);
    for (std::size_t m = 1; m < 4; ++m) {
        doc.execute(makePaste(doc.song(), clip, m));
    }

    const auto& staff = doc.song().track(0).staff(0);
    const Measure* const originalPtr = &staff.sharedMeasure(0).get();
    for (std::size_t m = 1; m < 4; ++m) {
        REQUIRE(staff.sharedMeasure(m).shares(staff.sharedMeasure(0)));
    }
    const Song beforeTranspose = doc.song();

    doc.execute(makeTranspose(doc.song(), {.semitones = 2}));
    const Song afterTranspose = doc.song();

    const Measure* const transposedPtr = &staff.sharedMeasure(0).get();
    CHECK(transposedPtr != originalPtr);
    for (std::size_t m = 0; m < 4; ++m) {
        CHECK(&staff.sharedMeasure(m).get() == transposedPtr);
        const Beat& moved = staff.measure(m).voices[0].beats.at(0);
        CHECK(moved.notes.at(0).position == pos(6, 5));
        CHECK(moved.notes.at(0).pitch.toString() == "A2");
        REQUIRE(moved.chord);
        CHECK(moved.chord->name == "A");
    }

    doc.undo();
    CHECK(doc.song() == beforeTranspose);
    for (std::size_t m = 0; m < 4; ++m) {
        CHECK(&staff.sharedMeasure(m).get() == originalPtr);
    }

    doc.redo();
    CHECK(doc.song() == afterTranspose);
    for (std::size_t m = 0; m < 4; ++m) {
        CHECK(&staff.sharedMeasure(m).get() == transposedPtr);
    }
}

TEST_CASE("Shared measures that transpose differently across a tuning change do not share results",
          "[core][transpose]") {
    Song initial;
    initial.addTrack(guitarTrack());
    initial.appendMeasures(4);
    initial.track(0).staff(0).measure(0).voices[0].beats.push_back(frettedBeat(initial, 6, 0));

    Document doc(std::move(initial));
    const auto clip = copyMeasures(doc.song(), 0, 1);
    doc.execute(makePaste(doc.song(), clip, 2));
    doc.execute(makePaste(doc.song(), clip, 3));

    // Introduce a Drop D tuning change between measure 0 and measures 2..3 while
    // measures 0, 2, and 3 still share the exact same SharedValue<Measure>.
    Song withTuning = doc.song();
    withTuning.track(0).staff(0).measure(1).tuning =
        SharedOptional<Tuning>(Tuning::preset("guitar-drop-d").value());
    Document tunedDoc(std::move(withTuning));

    const auto& staff = tunedDoc.song().track(0).staff(0);
    const Measure* const originalPtr = &staff.sharedMeasure(0).get();
    REQUIRE(&staff.sharedMeasure(2).get() == originalPtr);
    REQUIRE(&staff.sharedMeasure(3).get() == originalPtr);
    const Song beforeTranspose = tunedDoc.song();

    tunedDoc.execute(makeTranspose(tunedDoc.song(), {.semitones = 2}));
    const Song afterTranspose = tunedDoc.song();

    // Measure 0 places F#2 on standard E string (fret 2); measures 2 and 3 place
    // F#2 on Drop D string (fret 4), so 2 and 3 share with each other, not 0.
    CHECK(staff.measure(0).voices[0].beats.at(0).notes.at(0).position == pos(6, 2));
    CHECK(staff.measure(2).voices[0].beats.at(0).notes.at(0).position == pos(6, 4));
    CHECK(staff.measure(3).voices[0].beats.at(0).notes.at(0).position == pos(6, 4));
    CHECK_FALSE(staff.sharedMeasure(0).shares(staff.sharedMeasure(2)));
    CHECK(staff.sharedMeasure(2).shares(staff.sharedMeasure(3)));

    tunedDoc.undo();
    CHECK(tunedDoc.song() == beforeTranspose);
    CHECK(&staff.sharedMeasure(0).get() == originalPtr);
    CHECK(&staff.sharedMeasure(2).get() == originalPtr);
    CHECK(&staff.sharedMeasure(3).get() == originalPtr);

    tunedDoc.redo();
    CHECK(tunedDoc.song() == afterTranspose);
    CHECK_FALSE(staff.sharedMeasure(0).shares(staff.sharedMeasure(2)));
    CHECK(staff.sharedMeasure(2).shares(staff.sharedMeasure(3)));
}

TEST_CASE("Shared measures that transpose differently due to string-following do not share results",
          "[core][transpose]") {
    Song initial;
    initial.addTrack(guitarTrack());
    initial.appendMeasures(6);
    auto& staffMut = initial.track(0).staff(0);
    staffMut.measure(0).voices[0].beats.push_back(frettedBeat(initial, 1, 2));
    staffMut.measure(1).voices[0].beats.push_back(frettedBeat(initial, 1, 2, true));
    staffMut.measure(2).voices[0].beats.push_back(frettedBeat(initial, 1, 0));
    staffMut.measure(4).voices[0].beats.push_back(frettedBeat(initial, 1, 2));

    Document doc(std::move(initial));
    const auto clip = copyMeasures(doc.song(), 1, 1);
    doc.execute(makePaste(doc.song(), clip, 3));
    doc.execute(makePaste(doc.song(), clip, 5));

    const auto& staff = doc.song().track(0).staff(0);
    const Measure* const originalPtr = &staff.sharedMeasure(1).get();
    REQUIRE(&staff.sharedMeasure(3).get() == originalPtr);
    REQUIRE(&staff.sharedMeasure(5).get() == originalPtr);
    const Song beforeTranspose = doc.song();

    // Down a semitone: measure 2's open E4 moves to string 2 fret 4, so the
    // legato copy at measure 3 follows to string 2 fret 6, while measure 1 and
    // measure 5 (after measure 4's normal note on string 1) stay on string 1 fret 1.
    doc.execute(makeTranspose(doc.song(), {.semitones = -1}));
    const Song afterTranspose = doc.song();

    CHECK(staff.measure(1).voices[0].beats.at(0).notes.at(0).position == pos(1, 1));
    CHECK(staff.measure(3).voices[0].beats.at(0).notes.at(0).position == pos(2, 6));
    CHECK(staff.measure(5).voices[0].beats.at(0).notes.at(0).position == pos(1, 1));
    CHECK_FALSE(staff.sharedMeasure(1).shares(staff.sharedMeasure(3)));
    CHECK(staff.sharedMeasure(1).shares(staff.sharedMeasure(5)));

    doc.undo();
    CHECK(doc.song() == beforeTranspose);
    CHECK(&staff.sharedMeasure(1).get() == originalPtr);
    CHECK(&staff.sharedMeasure(3).get() == originalPtr);
    CHECK(&staff.sharedMeasure(5).get() == originalPtr);

    doc.redo();
    CHECK(doc.song() == afterTranspose);
    CHECK_FALSE(staff.sharedMeasure(1).shares(staff.sharedMeasure(3)));
    CHECK(staff.sharedMeasure(1).shares(staff.sharedMeasure(5)));
}

TEST_CASE("Shared chord-only rest measures stay shared and keep sound unchanged",
          "[core][transpose]") {
    Song initial;
    initial.addTrack(guitarTrack());
    initial.addTrack(Track::fromPreset(*findInstrumentPreset("flute")));
    initial.appendMeasures(2);
    initial.track(0).staff(0).measure(0).voices[0].beats.push_back(
        Beat{.duration = Duration(NoteValue::Whole),
             .chord = SharedOptional<ChordSymbol>(ChordSymbol{.name = "Am7"})});

    Document doc(std::move(initial));
    doc.execute(makePaste(doc.song(), copyMeasures(doc.song(), 0, 1, 0, 1), 1));
    const auto& staff = doc.song().track(0).staff(0);
    const Measure* const originalPtr = &staff.sharedMeasure(0).get();
    REQUIRE(&staff.sharedMeasure(1).get() == originalPtr);

    doc.execute(makeTranspose(doc.song(), {.semitones = 2, .tracks = {0}}));
    CHECK(doc.lastChanges() == Changes{.notation = true, .sound = false});
    CHECK(staff.sharedMeasure(0).shares(staff.sharedMeasure(1)));
    CHECK(staff.measure(0).voices[0].beats.at(0).chord->name == "Bm7");

    doc.undo();
    CHECK(doc.lastChanges() == Changes{.notation = true, .sound = false});
    CHECK(&staff.sharedMeasure(0).get() == originalPtr);
    CHECK(&staff.sharedMeasure(1).get() == originalPtr);

    doc.redo();
    CHECK(doc.lastChanges() == Changes{.notation = true, .sound = false});
    CHECK(staff.sharedMeasure(0).shares(staff.sharedMeasure(1)));
}
