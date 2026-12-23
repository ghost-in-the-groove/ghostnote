// SPDX-License-Identifier: AGPL-3.0-or-later
// The note edits the caret and the piano roll share (ADR-0407): a per-note
// edit made once over each tie chain, a note moved to another string with the
// notes tied to it, and the readings both editors take a new note's values from.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/percussion_edit.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tie_chain.hpp>
#include <ghostnote/core/transpose.hpp>

#include "note_edits.hpp"
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

using namespace ghostnote::core;
using namespace ghostnote::core::detail;

namespace {

const Duration kWhole(NoteValue::Whole);
const Duration kHalf(NoteValue::Half);
const Duration kQuarter(NoteValue::Quarter);

Song withPreset(const char* preset, std::size_t measures) {
    Song song;
    song.appendMeasures(measures);
    song.addTrack(Track::fromPreset(*findInstrumentPreset(preset)));
    return song;
}

Note pitched(Step step, int octave) {
    return Note{.pitch = Pitch(step, 0, octave)};
}

Note tiedOn(Note note) {
    note.effects.tiedFromPrevious = true;
    return note;
}

std::vector<Beat>& beatsOf(Song& song, std::size_t measure, std::size_t voice = 0) {
    return song.track(0).staff(0).measure(measure).voices[voice].beats;
}

const Note& noteOf(const Song& song, std::size_t measure, std::size_t beat, std::size_t note) {
    return song.track(0).staff(0).measure(measure).voices[0].beats.at(beat).notes.at(note);
}

// A piano, 4/4: C4 struck and tied on once, E4 struck on beat 3 and held over
// the barline through measure 2.
Song tiedPiano() {
    Song song = withPreset("piano", 2);
    const Note c4 = pitched(Step::C, 4);
    const Note e4 = pitched(Step::E, 4);
    beatsOf(song, 0) = {Beat{.duration = kQuarter, .notes = {c4}},
                        Beat{.duration = kQuarter, .notes = {tiedOn(c4)}},
                        Beat{.duration = kHalf, .notes = {e4}}};
    beatsOf(song, 1) = {Beat{.duration = kWhole, .notes = {tiedOn(e4)}}};
    return song;
}

Entry run(Document& doc, Entry entry) {
    REQUIRE(entry.command != nullptr);
    Entry kept{.command = nullptr, .caret = entry.caret, .refused = entry.refused};
    doc.execute(std::move(entry.command));
    return kept;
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

} // namespace

TEST_CASE("Note edits: a velocity reaches every note of each chain named, as one step",
          "[core][note-edits]") {
    Document doc(tiedPiano());
    const Song before = doc.song();
    const NoteVelocity loud{.mode = VelocityMode::Value, .value = 110};
    // A tied note of each chain: the edit goes back to the note struck.
    const std::array notes{std::pair{RollNoteRef{.measure = 0, .beat = 1}, loud},
                           std::pair{RollNoteRef{.measure = 1, .beat = 0}, loud}};
    Entry entry = setRollNoteVelocities(doc.song(), notes);
    REQUIRE(entry.command != nullptr);
    CHECK(entry.command->name() == "Change note velocity");
    run(doc, std::move(entry));

    CHECK(noteOf(doc.song(), 0, 0, 0).effects.velocity == loud);
    CHECK(noteOf(doc.song(), 0, 1, 0).effects.velocity == loud);
    CHECK(noteOf(doc.song(), 0, 2, 0).effects.velocity == loud);
    CHECK(noteOf(doc.song(), 1, 0, 0).effects.velocity == loud);

    doc.undo();
    CHECK(doc.song() == before);
}

TEST_CASE("Note edits: a played timing goes to the note struck, the notes tied on take none",
          "[core][note-edits]") {
    Song song = tiedPiano();
    // A timing left on a tied note is cleared: the chain plays from its head.
    beatsOf(song, 1)[0].notes[0].effects.timing = NoteTiming{.startOffset = 12};
    Document doc(std::move(song));
    const NoteTiming late{.startOffset = 30, .playedLength = 400};
    const std::array notes{std::pair{RollNoteRef{.measure = 1, .beat = 0}, late}};
    Entry entry = setRollNoteTimings(doc.song(), notes);
    REQUIRE(entry.command != nullptr);
    CHECK(entry.command->name() == "Change note timing");
    run(doc, std::move(entry));

    CHECK(noteOf(doc.song(), 0, 2, 0).effects.timing == late);
    CHECK(noteOf(doc.song(), 1, 0, 0).effects.timing == NoteTiming{});
    // The other chain is not touched.
    CHECK(noteOf(doc.song(), 0, 0, 0).effects.timing == NoteTiming{});
}

TEST_CASE("Note edits: a chain named twice takes the last value, and nothing to change is no step",
          "[core][note-edits]") {
    Document doc(tiedPiano());
    const NoteTiming early{.startOffset = -20};
    // The tied note first, then its head: one chain, one measure, one command.
    // A note that is not there is passed over.
    const std::array both{
        std::pair{RollNoteRef{.measure = 0, .beat = 1}, NoteTiming{.startOffset = 9}},
        std::pair{RollNoteRef{.measure = 0, .beat = 7}, early},
        std::pair{RollNoteRef{.measure = 0, .beat = 0}, early}};
    Entry entry = setRollNoteTimings(doc.song(), both);
    REQUIRE(entry.command != nullptr);
    CHECK(dynamic_cast<const ReplaceMeasure*>(entry.command.get()) != nullptr);
    CHECK(entry.caret == Caret{});
    run(doc, std::move(entry));
    CHECK(noteOf(doc.song(), 0, 0, 0).effects.timing == early);
    CHECK(noteOf(doc.song(), 0, 1, 0).effects.timing == NoteTiming{});

    const Entry again = setRollNoteTimings(doc.song(), both);
    CHECK(again.command == nullptr);
    CHECK_FALSE(again.refused.has_value());

    const Entry none = setRollNoteTimings(doc.song(), {});
    CHECK(none.command == nullptr);
    CHECK(none.refused == Refusal::NothingAtCaret);
}

TEST_CASE("Note edits: the caret and the roll set a velocity and a timing alike",
          "[core][note-edits]") {
    const Song song = tiedPiano();
    const NoteVelocity soft{.mode = VelocityMode::Offset, .value = -30};
    const NoteTiming pushed{.startOffset = -15};
    const Caret caret{.measure = 1, .beat = 0, .string = 1};
    const RollNoteRef ref{.measure = 1, .beat = 0, .note = 0};

    Document byCaret(song);
    Document byRoll(song);
    run(byCaret, setNoteVelocity(byCaret.song(), caret, soft));
    run(byRoll, setRollNoteVelocity(byRoll.song(), ref, soft));
    CHECK(byCaret.song() == byRoll.song());
    CHECK(byCaret.undoName() == byRoll.undoName());

    run(byCaret, setNoteTiming(byCaret.song(), caret, pushed));
    run(byRoll, setRollNoteTiming(byRoll.song(), ref, pushed));
    CHECK(byCaret.song() == byRoll.song());
    CHECK(byCaret.undoName() == byRoll.undoName());
}

TEST_CASE("Note edits: the caret and the roll move a note to another string alike",
          "[core][note-edits][string]") {
    Song song = withPreset("electric-guitar", 1);
    Staff& staff = song.track(0).staff(0);
    // G3 on the D string and E3 on the A string, kept from the highest string
    // down as entering frets keeps a chord.
    beatsOf(song, 0) = {
        Beat{.duration = kWhole, .notes = {staff.frettedNote(4, 5), staff.frettedNote(5, 7)}}};
    const Caret onG{.measure = 0, .beat = 0, .string = 4};

    Document byCaret(song);
    Document byRoll(song);
    const Entry caretMove = run(byCaret, moveToString(byCaret.song(), onG, CaretMove::StringDown));
    const Entry rollMove = run(byRoll, shiftNoteString(byRoll.song(), onG, 1));
    CHECK(caretMove.caret == rollMove.caret);
    CHECK(caretMove.caret.string == 6);
    // The moved note goes after the A string's: the chord keeps its order.
    CHECK(places(byCaret.song(), 0, 0) == "5/7 6/15");
    CHECK(places(byRoll.song(), 0, 0) == "5/7 6/15");
    CHECK(byCaret.song() == byRoll.song());
}

TEST_CASE("Note edits: a note moved to another string takes its chain along, string by string",
          "[core][note-edits][string]") {
    Song song = withPreset("electric-guitar", 2);
    Staff& staff = song.track(0).staff(0);
    const Note e3 = staff.frettedNote(5, 7);
    // E3 on the A string on the last quarter, tied over the barline into a
    // chord with D4 on the G string.
    beatsOf(song, 0) = {Beat{.duration = kHalf}, Beat{.duration = kQuarter},
                        Beat{.duration = kQuarter, .notes = {e3}}};
    beatsOf(song, 1) = {Beat{.duration = kWhole, .notes = {staff.frettedNote(3, 7), tiedOn(e3)}}};
    Document doc(std::move(song));

    // Two strings down from the A string: past the low E string there is
    // none, so two strings is refused and one goes to the low E string.
    const Caret onE{.measure = 1, .beat = 0, .string = 5};
    CHECK(moveChainToString(doc.song(), onE, 2, "Move").refused == Refusal::NoString);
    CHECK(moveChainToString(doc.song(), onE, 0, "Move").command == nullptr);
    Entry moved = moveChainToString(doc.song(), onE, 1, "Move");
    REQUIRE(moved.command != nullptr);
    CHECK(moved.command->name() == "Move");
    CHECK(moved.caret.string == 6);
    run(doc, std::move(moved));
    CHECK(places(doc.song(), 0, 2) == "6/12");
    CHECK(places(doc.song(), 1, 0) == "3/7 6/12");
    CHECK(noteOf(doc.song(), 1, 0, 1).effects.tiedFromPrevious);

    // Up from the low E string, the A string is free: one string up.
    const Entry back = moveChainToString(doc.song(), moved.caret, -1, "Move");
    CHECK(back.caret.string == 5);
}

TEST_CASE("Note edits: the dynamic in force is the loudest struck at the latest start",
          "[core][note-edits][dynamics]") {
    Song song = withPreset("piano", 2);
    Note forte = pitched(Step::C, 4);
    forte.effects.dynamic = Dynamic::F;
    Note held = tiedOn(forte);
    held.effects.dynamic = Dynamic::PP; // a tied note only sustains
    Note soft = pitched(Step::E, 4);
    soft.effects.dynamic = Dynamic::P;
    Note loud = pitched(Step::G, 3);
    loud.effects.dynamic = Dynamic::FF;
    beatsOf(song, 0) = {Beat{.duration = kHalf, .notes = {forte}},
                        Beat{.duration = kHalf, .notes = {held}}};
    // In measure 2, two voices strike at the same start: the louder counts.
    beatsOf(song, 1, 0) = {Beat{.duration = kHalf}, Beat{.duration = kHalf, .notes = {soft}}};
    beatsOf(song, 1, 1) = {Beat{.duration = kHalf}, Beat{.duration = kHalf, .notes = {loud}}};
    const Staff& staff = song.track(0).staff(0);

    CHECK(struckDynamic(beatsOf(song, 0)[1].notes) == std::nullopt);
    CHECK(struckDynamic({soft, loud}) == Dynamic::FF);
    CHECK(dynamicInForce(staff, 0, Fraction(1, 2)) == Dynamic::F);
    CHECK(dynamicInForce(staff, 1, Fraction{}) == Dynamic::F);
    CHECK(dynamicInForce(staff, 1, Fraction(1, 2)) == Dynamic::FF);

    const Song empty = withPreset("piano", 1);
    CHECK(dynamicInForce(empty.track(0).staff(0), 0, Fraction{}) == Dynamic::MF);
}

TEST_CASE("Note edits: the written interval of a transposing instrument",
          "[core][note-edits][transpose]") {
    CHECK(floorDiv(-1, 12) == -1);
    CHECK(floorDiv(-12, 12) == -1);
    CHECK(floorDiv(13, 12) == 1);
    CHECK(writtenInterval(2) == Interval{.steps = 1, .semitones = 2});    // B-flat clarinet
    CHECK(writtenInterval(12) == Interval{.steps = 7, .semitones = 12});  // guitar
    CHECK(writtenInterval(-2) == Interval{.steps = -1, .semitones = -2}); // a step down
    CHECK(writtenInterval(14) == Interval{.steps = 8, .semitones = 14});  // tenor saxophone
    CHECK(inverse(writtenInterval(9)) == Interval{.steps = -5, .semitones = -9});
}

namespace {

// A guitar, 4/4: fret 5 of string 3 struck and held on over the barline, by a
// quarter and then a whole measure.
Song heldGuitar() {
    Song song = withPreset("electric-guitar", 3);
    const Staff& staff = song.track(0).staff(0);
    Note struck = staff.frettedNote(3, 5);
    struck.effects.dynamic = Dynamic::FF;
    struck.effects.bend = BendCurve::bend(100);
    const Note held = tiedOn(staff.frettedNote(3, 5));
    beatsOf(song, 0) = {Beat{.duration = kHalf}, Beat{.duration = kQuarter, .notes = {struck}},
                        Beat{.duration = kQuarter, .notes = {held}}};
    beatsOf(song, 1) = {Beat{.duration = kWhole, .notes = {held, staff.frettedNote(5, 2)}}};
    return song;
}

std::vector<int> fretsOfTheNote(const Song& song) {
    return {noteOf(song, 0, 1, 0).position->fret, noteOf(song, 0, 2, 0).position->fret,
            noteOf(song, 1, 0, 0).position->fret};
}

bool stillHeld(const Song& song) {
    const TieChains chains(song, song.track(0).staff(0), 0);
    return chains.from({.measure = 0, .beat = 1}).size() == 3;
}

} // namespace

TEST_CASE("Note edits: a note held over ties changes its pitch whole", "[core][note-edits]") {
    const Song song = heldGuitar();
    const Caret head{.beat = 1, .string = 3};
    const Caret last{.measure = 1, .string = 3};
    for (const Caret& caret : {head, last}) {
        Document doc(song);
        run(doc, shiftPitch(doc.song(), caret, 2));
        CHECK(fretsOfTheNote(doc.song()) == std::vector{7, 7, 7});
        CHECK(stillHeld(doc.song()));
        CHECK(noteOf(doc.song(), 0, 1, 0).effects == noteOf(song, 0, 1, 0).effects);
        CHECK(noteOf(doc.song(), 1, 0, 1) == noteOf(song, 1, 0, 1));
        CHECK(doc.undoName() == "Change pitch");
        doc.undo();
        CHECK(doc.song() == song);

        run(doc, enterFret(doc.song(), caret, 9, kQuarter));
        CHECK(fretsOfTheNote(doc.song()) == std::vector{9, 9, 9});
        CHECK(stillHeld(doc.song()));
        doc.undo();
        CHECK(doc.song() == song);
        CHECK(enterFret(doc.song(), caret, 5, kQuarter).command == nullptr);
        CHECK(shiftPitch(doc.song(), caret, 40).refused == Refusal::OffTheNeck);
    }

    // A note name on a staff without strings does the same.
    Document piano(tiedPiano());
    run(piano, enterPitch(piano.song(), Caret{}, Step::D, kQuarter));
    CHECK(noteOf(piano.song(), 0, 0, 0).pitch == Pitch(Step::D, 0, 5));
    CHECK(noteOf(piano.song(), 0, 1, 0) == tiedOn(pitched(Step::D, 5)));
}

TEST_CASE("Note edits: a note is struck when the one it was tied to goes", "[core][note-edits]") {
    const Song song = heldGuitar();
    Document doc(song);
    // The head: the next one takes the attack, as loud, and holds on.
    run(doc, deleteAtCaret(doc.song(), Caret{.beat = 1, .string = 3}));
    CHECK(noteOf(doc.song(), 0, 2, 0).effects == NoteEffects{.dynamic = Dynamic::FF});
    CHECK(noteOf(doc.song(), 1, 0, 0).effects.tiedFromPrevious);
    doc.undo();
    CHECK(doc.song() == song);

    // One in the middle, over the barline.
    run(doc, deleteNote(doc.song(), Caret{.beat = 2}, 0));
    CHECK(doc.undoName() == "Delete note");
    CHECK_FALSE(noteOf(doc.song(), 1, 0, 0).effects.tiedFromPrevious);
    CHECK(noteOf(doc.song(), 1, 0, 1) == noteOf(song, 1, 0, 1));
    doc.undo();
    CHECK(deleteNote(doc.song(), Caret{.beat = 2}, 1).refused == Refusal::NothingAtCaret);

    // A rest put inside it: struck after the rest, as loud, and held on.
    run(doc, insertRest(doc.song(), Caret{.beat = 2}, kQuarter));
    CHECK(noteOf(doc.song(), 0, 3, 0).effects == NoteEffects{.dynamic = Dynamic::FF});
    CHECK(noteOf(doc.song(), 1, 0, 0).effects.tiedFromPrevious);
    doc.undo();
    CHECK(doc.song() == song);

    // A beat gone: the note after it, held from before the beat, still is.
    Song close = withPreset("piano", 1);
    const Note c4 = pitched(Step::C, 4);
    beatsOf(close, 0) = {Beat{.duration = kQuarter, .notes = {c4}},
                         Beat{.duration = kQuarter, .notes = {tiedOn(c4)}},
                         Beat{.duration = kQuarter, .notes = {tiedOn(c4)}}};
    Document beats(std::move(close));
    run(beats, deleteBeat(beats.song(), Caret{.beat = 1}));
    CHECK(noteOf(beats.song(), 0, 1, 0).effects.tiedFromPrevious);
    run(beats, deleteBeat(beats.song(), Caret{}));
    CHECK_FALSE(noteOf(beats.song(), 0, 0, 0).effects.tiedFromPrevious);
}

TEST_CASE("Note edits: another stroke of a held drum is on every note of it",
          "[core][note-edits]") {
    Song song = withPreset("drum-kit", 1);
    beatsOf(song, 0) = {Beat{.duration = kHalf, .notes = {drumNote(46)}},
                        Beat{.duration = kHalf, .notes = {tiedOn(drumNote(46))}}};
    Document doc(std::move(song));
    run(doc, enterDrum(doc.song(), Caret{}, kQuarter, 42, false));
    CHECK(noteOf(doc.song(), 0, 0, 0) == drumNote(42));
    CHECK(noteOf(doc.song(), 0, 1, 0) == tiedOn(drumNote(42)));
    run(doc, enterDrum(doc.song(), Caret{}, kQuarter, 42, true));
    CHECK(noteOf(doc.song(), 0, 1, 0) == drumNote(42));
}
