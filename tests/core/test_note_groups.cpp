// SPDX-License-Identifier: AGPL-3.0-or-later
// The edits of a group of notes (piano_roll.hpp): one rule for the score, the
// piano roll and the command line, with why when it refuses.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/shared_value.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace ghostnote::core;

namespace {

const Duration kHalf(NoteValue::Half);
const Duration kQuarter(NoteValue::Quarter);

Song withPreset(const char* preset, std::size_t measures) {
    Song song;
    song.appendMeasures(measures);
    song.addTrack(Track::fromPreset(*findInstrumentPreset(preset)));
    return song;
}

std::vector<Beat>& beatsOf(Song& song, std::size_t measure) {
    return song.track(0).staff(0).measure(measure).voices[0].beats;
}

Beat play(Duration duration, std::vector<int> keys, bool tied = false) {
    Beat beat{.duration = duration};
    for (const int key : keys) {
        beat.notes.push_back(
            Note{.pitch = Pitch::fromMidi(key), .effects = {.tiedFromPrevious = tied}});
    }
    return beat;
}

// Each beat of a measure as "duration:keys", a rest as "duration:-".
std::string written(const Song& song, std::size_t measure) {
    std::string out;
    for (const Beat& beat : song.track(0).staff(0).measure(measure).voices[0].beats) {
        out += (out.empty() ? "" : " ") + beat.duration.toString() + ":";
        for (std::size_t i = 0; i < beat.notes.size(); ++i) {
            const Note& note = beat.notes[i];
            out += (i == 0 ? "" : "+") + std::string(note.effects.tiedFromPrevious ? "~" : "") +
                   std::to_string(note.pitch.midiNumber());
        }
        out += beat.isRest() ? "-" : "";
    }
    return out;
}

RollNoteRef at(std::size_t measure, std::size_t beat, std::size_t note = 0) {
    return {.measure = measure, .beat = beat, .note = note};
}

int keyOf(const Song& song, const RollNoteRef& ref) {
    return song.track(ref.track)
        .staff(ref.staff)
        .measure(ref.measure)
        .voices[ref.voice]
        .beats.at(ref.beat)
        .notes.at(ref.note)
        .pitch.midiNumber();
}

NoteGroupEdit run(Document& doc, NoteGroupEdit edit) {
    REQUIRE_FALSE(edit.refused.has_value());
    REQUIRE(edit.command != nullptr);
    doc.execute(std::move(edit.command));
    return edit;
}

} // namespace

TEST_CASE("Note groups: notes in a row move together, none in the way of another",
          "[core][note-groups]") {
    Song song = withPreset("piano", 2);
    beatsOf(song, 0) = {play(kQuarter, {60}), play(kQuarter, {62}), play(kQuarter, {64}),
                        play(kQuarter, {})};
    Document doc(std::move(song));
    const Song before = doc.song();
    // Named out of order, and one twice.
    const std::array notes{at(0, 2), at(0, 0), at(0, 1), at(0, 0)};

    const NoteGroupEdit later =
        run(doc, moveNotes(doc.song(), notes, Fraction(1, 4), 2, "Move them"));
    CHECK(written(doc.song(), 0) == "4:- 4:62 4:64 4:66");
    CHECK(doc.undoName() == "Move them");
    REQUIRE(later.notes.size() == notes.size());
    CHECK(keyOf(doc.song(), later.notes[0].ref) == 66);
    CHECK(keyOf(doc.song(), later.notes[1].ref) == 62);
    CHECK(keyOf(doc.song(), later.notes[2].ref) == 64);
    CHECK(later.notes[3] == later.notes[1]);

    doc.undo();
    CHECK(doc.song() == before);
}

TEST_CASE("Note groups: a tied note goes whole, whichever part of it is named",
          "[core][note-groups]") {
    Song song = withPreset("piano", 3);
    beatsOf(song, 0) = {play(kHalf, {}), play(kHalf, {60})};
    beatsOf(song, 1) = {play(kHalf, {60}, true), play(kHalf, {})};
    Document doc(std::move(song));
    const std::array part{at(1, 0)};

    const NoteGroupEdit moved = run(doc, moveNotes(doc.song(), part, Fraction(1, 2), 0));
    CHECK(written(doc.song(), 0) == "2:- 2:-");
    CHECK(written(doc.song(), 1) == "1:60");
    CHECK(moved.notes.front().ref == at(1, 0));
}

TEST_CASE("Note groups: a note that does not fit whole is refused, not shortened",
          "[core][note-groups]") {
    Song song = withPreset("piano", 3);
    beatsOf(song, 1) = {play(kHalf, {60}), play(kHalf, {})};
    song.track(0).staff(0).measure(2).repeat = MeasureRepeat::One;
    const std::array note{at(1, 0)};

    // Into the measure repeat, before the start and past the end.
    for (const Fraction& by : {Fraction(3, 4), Fraction(-5, 4), Fraction(4)}) {
        const NoteGroupEdit edit = moveNotes(song, note, by, 0);
        CHECK(edit.refused == Refusal::NoRoom);
        CHECK(edit.command == nullptr);
        CHECK(edit.notes.empty());
        CHECK(copyNotes(song, note, by).refused == Refusal::NoRoom);
    }
    song.track(0).staff(0).measure(2).repeat = MeasureRepeat::None;
    CHECK(moveNotes(song, note, Fraction(3, 2), 0).refused == std::nullopt);
    CHECK(moveNotes(song, note, Fraction(7, 4), 0).refused == Refusal::NoRoom);
    CHECK(moveRollNote(song, at(1, 0), 2, Fraction(3, 4), 60).refused == Refusal::NoRoom);
    CHECK(moveNotes(song, note, Fraction{}, 100).refused == Refusal::OutOfRange);
}

TEST_CASE("Note groups: a note joins a chord as long as it, and meets no other",
          "[core][note-groups]") {
    Song song = withPreset("piano", 1);
    beatsOf(song, 0) = {play(kQuarter, {60}), play(kQuarter, {64}), play(kHalf, {67})};
    Document doc(std::move(song));
    const std::array first{at(0, 0)};

    CHECK(moveNotes(doc.song(), first, Fraction(1, 2), 0).refused == Refusal::Occupied);
    // Its own key there.
    CHECK(moveNotes(doc.song(), first, Fraction(1, 4), 4).refused == Refusal::Occupied);
    CHECK(copyNotes(doc.song(), first, Fraction{}).refused == Refusal::Occupied);

    run(doc, copyNotes(doc.song(), first, Fraction(1, 4)));
    CHECK(written(doc.song(), 0) == "4:60 4:64+60 2:67");
    CHECK(doc.undoName() == "Copy notes");
    doc.undo();
    const NoteGroupEdit joined = run(doc, moveNotes(doc.song(), first, Fraction(1, 4), 0));
    CHECK(written(doc.song(), 0) == "4:- 4:64+60 2:67");
    CHECK(joined.notes.front().ref == at(0, 1, 1));
}

TEST_CASE("Note groups: a beat goes whole with its text, and a note of it leaves that behind",
          "[core][note-groups]") {
    Song song = withPreset("piano", 1);
    beatsOf(song, 0) = {play(kQuarter, {64, 60}), play(kQuarter, {})};
    beatsOf(song, 0)[0].text = SharedOptional<std::string>("loud");
    const std::array both{at(0, 0, 0), at(0, 0, 1)};
    const std::array one{at(0, 0, 0)};
    {
        Document doc(song);
        run(doc, moveNotes(doc.song(), both, Fraction(1, 4), 0));
        CHECK(written(doc.song(), 0) == "4:- 4:64+60");
        const std::vector<Beat>& beats = doc.song().track(0).staff(0).measure(0).voices[0].beats;
        CHECK_FALSE(beats[0].text);
        CHECK(beats[1].text == beatsOf(song, 0)[0].text);
    }
    Document doc(song);
    run(doc, moveNotes(doc.song(), one, Fraction(1, 4), 0));
    const std::vector<Beat>& beats = doc.song().track(0).staff(0).measure(0).voices[0].beats;
    CHECK(beats[0].text == beatsOf(song, 0)[0].text);
    CHECK_FALSE(beats[1].text);
}

TEST_CASE("Note groups: lengthening takes the last first and follows the beats it moves",
          "[core][note-groups]") {
    Song song = withPreset("piano", 1);
    beatsOf(song, 0) = {play(kHalf, {60}), play(kQuarter, {62}), play(kQuarter, {})};
    Document doc(std::move(song));
    const std::array notes{at(0, 0), at(0, 1)};

    const NoteGroupEdit shorter = run(doc, resizeNotes(doc.song(), notes, Fraction(-1, 8)));
    CHECK(doc.undoName() == "Resize note");
    REQUIRE(shorter.notes.size() == 2);
    CHECK(keyOf(doc.song(), shorter.notes[0].ref) == 60);
    CHECK(keyOf(doc.song(), shorter.notes[1].ref) == 62);
    const std::vector<Beat>& beats = doc.song().track(0).staff(0).measure(0).voices[0].beats;
    CHECK(beats.at(shorter.notes[0].ref.beat).duration.length() == Fraction(3, 8));
    CHECK(beats.at(shorter.notes[1].ref.beat).duration.length() == Fraction(1, 8));
    doc.undo();

    // However much is taken from them, a 64th stays.
    const NoteGroupEdit least = run(doc, resizeNotes(doc.song(), notes, Fraction(-4)));
    CHECK(doc.song()
              .track(0)
              .staff(0)
              .measure(0)
              .voices[0]
              .beats.at(least.notes[0].ref.beat)
              .duration.length() == Fraction(1, 64));
}

TEST_CASE("Note groups: notes removed leave rests, and a note that is not there is refused",
          "[core][note-groups]") {
    Song song = withPreset("piano", 2);
    beatsOf(song, 0) = {play(kHalf, {64, 60}), play(kHalf, {62})};
    beatsOf(song, 1) = {play(kHalf, {62}, true), play(kHalf, {65})};
    Document doc(std::move(song));
    const std::array notes{at(0, 1), at(0, 0, 0), at(1, 1)};

    const NoteGroupEdit gone = run(doc, removeNotes(doc.song(), notes));
    CHECK(gone.notes.empty());
    CHECK(doc.undoName() == "Delete note");
    CHECK(written(doc.song(), 0) == "2:60 2:-");
    CHECK(written(doc.song(), 1) == "2:- 2:-");

    const std::array missing{at(0, 0, 0), at(0, 1)};
    CHECK(removeNotes(doc.song(), missing).refused == Refusal::NothingAtCaret);
    CHECK(moveNotes(doc.song(), missing, Fraction(1, 4), 0).refused == Refusal::NothingAtCaret);
    CHECK(moveNotes(doc.song(), {}, Fraction(1, 4), 0).refused == Refusal::NothingAtCaret);
    CHECK(resizeNotes(doc.song(), missing, Fraction(1, 4)).refused == Refusal::NothingAtCaret);
    CHECK(shiftNotesToString(doc.song(), missing, 1).refused == Refusal::NothingAtCaret);
}

TEST_CASE("Note groups: a chord goes down a string together, whatever order names it",
          "[core][note-groups]") {
    Song song = withPreset("electric-guitar", 1);
    Document doc(std::move(song));
    // E4 open on string 1 and B3 open on string 2.
    for (const auto& [key, string] : {std::pair{64, 1}, std::pair{59, 2}}) {
        Entry entry = addRollNote(doc.song(), {}, key, kQuarter, string);
        REQUIRE(entry.command != nullptr);
        doc.execute(std::move(entry.command));
    }
    const std::array notes{at(0, 0, 0), at(0, 0, 1)};

    const NoteGroupEdit down = run(doc, shiftNotesToString(doc.song(), notes, 1));
    CHECK(doc.undoName() == "Move note to another string");
    CHECK(down.notes[0].string == 2);
    CHECK(down.notes[1].string == 3);
    CHECK(down.notes[0].caret().string == 2);
    const NoteGroupEdit up = run(doc, shiftNotesToString(doc.song(), notes, -1));
    CHECK(up.notes[0].string == 1);
    CHECK(up.notes[1].string == 2);
    CHECK(shiftNotesToString(doc.song(), std::array{at(0, 0, 0)}, -1).refused == Refusal::NoString);
}

TEST_CASE("replaceMeasures: one step for the measures that differ, sharing what did not change",
          "[core][note-groups]") {
    Document doc(withPreset("piano", 3));
    Song after = doc.song();
    CHECK(replaceMeasures(doc.song(), after, "Nothing") == nullptr);

    beatsOf(after, 0) = {play(kHalf, {60})};
    beatsOf(after, 2) = {play(kHalf, {62})};
    doc.execute(replaceMeasures(doc.song(), after, "Both"));
    CHECK(doc.undoName() == "Both");
    CHECK(doc.song() == after);
    const Staff& staff = doc.song().track(0).staff(0);
    CHECK(staff.sharedMeasure(2).shares(std::as_const(after).track(0).staff(0).sharedMeasure(2)));
    doc.undo();
    CHECK(staff.measure(0).voices[0].beats.empty());

    after.appendMeasures(1);
    CHECK_THROWS_AS(replaceMeasures(doc.song(), after, "Longer"), std::invalid_argument);
}
