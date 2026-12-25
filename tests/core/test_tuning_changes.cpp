// SPDX-License-Identifier: AGPL-3.0-or-later
// Tuning changes within a track (ADR-0201).
#include <ghostnote/core/clipboard.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/fretting.hpp>
#include <ghostnote/core/retune.hpp>
#include <ghostnote/core/transpose.hpp>
#include <ghostnote/core/validation.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using ghostnote::core::Beat;
using ghostnote::core::Caret;
using ghostnote::core::Clef;
using ghostnote::core::copyMeasures;
using ghostnote::core::Document;
using ghostnote::core::Duration;
using ghostnote::core::enterFret;
using ghostnote::core::findInstrumentPreset;
using ghostnote::core::FretPosition;
using ghostnote::core::makePaste;
using ghostnote::core::makeRetune;
using ghostnote::core::makeTranspose;
using ghostnote::core::makeTuningChange;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::PasteMode;
using ghostnote::core::RemoveMeasures;
using ghostnote::core::Retune;
using ghostnote::core::SharedOptional;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::core::TuningChange;
using ghostnote::core::validate;

namespace {

Tuning tuning(const char* name) {
    return Tuning::preset(name).value();
}

const Tuning kDropD = tuning("guitar-drop-d");
const Tuning kHalfDown = tuning("guitar-half-step-down");

// A guitar and a flute over `measures` measures; each guitar measure holds a
// whole note A2 at the fifth fret of the low string, in standard tuning.
Song guitar(std::size_t measures) {
    Song song;
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    song.addTrack(Track::fromPreset(*findInstrumentPreset("flute")));
    song.appendMeasures(measures);
    for (std::size_t m = 0; m < measures; ++m) {
        song.track(0).staff(0).measure(m).voices[0].beats.push_back(
            Beat{.duration = Duration(NoteValue::Whole),
                 .notes = {song.track(0).staff(0).frettedNote(6, 5)}});
    }
    return song;
}

const Staff& staffOf(const Song& song) {
    return song.track(0).staff(0);
}

const Note& noteOf(const Song& song, std::size_t measure) {
    return staffOf(song).measure(measure).voices[0].beats.at(0).notes.at(0);
}

FretPosition at(int string, int fret) {
    return {.string = static_cast<std::int8_t>(string), .fret = static_cast<std::int8_t>(fret)};
}

Document changed(const Song& song, const TuningChange& what) {
    Document doc{Song(song)};
    doc.execute(makeTuningChange(doc.song(), what));
    return doc;
}

} // namespace

TEST_CASE("The tuning in force is the last change at or before a measure", "[core][tuning]") {
    Song song = guitar(4);
    song.track(0).staff(0).measure(2).tuning = SharedOptional<Tuning>(kDropD);
    const Staff& staff = staffOf(song);

    CHECK(*staff.tuningAt(0) == tuning("guitar"));
    CHECK(*staff.tuningAt(1) == tuning("guitar"));
    CHECK(*staff.tuningAt(2) == kDropD);
    CHECK(*staff.tuningAt(3) == kDropD);
    CHECK(staff.frettedNoteAt(3, 6, 0).pitch.toString() == "D2");
    CHECK(staff.frettedNoteAt(1, 6, 0).pitch.toString() == "E2");
    CHECK(staff.frettedNote(6, 0).pitch.toString() == "E2"); // the staff's own
    CHECK_THROWS_AS(staff.tuningAt(4), std::out_of_range);
    CHECK(song.track(1).staff(0).tuningAt(3) == nullptr); // the flute has no strings
}

TEST_CASE("A tuning change retunes the measures to the next change as one undo step",
          "[core][tuning]") {
    const Song song = guitar(4);

    SECTION("keeping the pitches") {
        Document doc = changed(song, {.track = 0, .measure = 1, .tuning = kDropD});
        CHECK(doc.undoName() == "Change tuning");
        CHECK(doc.undoCount() == 1);
        CHECK(*staffOf(doc.song()).measure(1).tuning == kDropD);
        CHECK(*staffOf(doc.song()).tuning() == tuning("guitar")); // the staff's own stays
        CHECK(noteOf(doc.song(), 0).position == at(6, 5));
        for (std::size_t m = 1; m < 4; ++m) {
            CHECK(noteOf(doc.song(), m).pitch.toString() == "A2");
            CHECK(noteOf(doc.song(), m).position == at(6, 7));
        }
        CHECK(validate(doc.song()).empty());
        doc.undo();
        CHECK(doc.song() == song);
    }
    SECTION("keeping the frets") {
        Document doc =
            changed(song, {.track = 0, .measure = 2, .tuning = kDropD, .keep = Retune::Frets});
        CHECK(noteOf(doc.song(), 1).pitch.toString() == "A2");
        CHECK(noteOf(doc.song(), 2).pitch.toString() == "G2");
        CHECK(noteOf(doc.song(), 3).position == at(6, 5));
        CHECK(validate(doc.song()).empty());
    }
    SECTION("up to the next change, which keeps its tuning") {
        Document doc = changed(song, {.track = 0, .measure = 2, .tuning = kHalfDown});
        doc.execute(makeTuningChange(doc.song(), {.track = 0, .measure = 1, .tuning = kDropD}));
        CHECK(*staffOf(doc.song()).tuningAt(1) == kDropD);
        CHECK(*staffOf(doc.song()).tuningAt(3) == kHalfDown);
        CHECK(noteOf(doc.song(), 1).position == at(6, 7));
        CHECK(noteOf(doc.song(), 2).position == at(6, 6)); // A2 six frets above Eb2
        CHECK(validate(doc.song()).empty());
    }
}

TEST_CASE("Choosing the tuning in force before a change takes the change away", "[core][tuning]") {
    const Song song = guitar(3);
    Document doc = changed(song, {.track = 0, .measure = 1, .tuning = kDropD});
    const Song dropped = doc.song();

    SECTION("by none") {
        doc.execute(makeTuningChange(doc.song(), {.track = 0, .measure = 1}));
        CHECK(doc.song() == song);
    }
    SECTION("by the tuning before it") {
        doc.execute(
            makeTuningChange(doc.song(), {.track = 0, .measure = 1, .tuning = tuning("guitar")}));
        CHECK(doc.song() == song);
    }
    SECTION("nothing to change is no edit") {
        CHECK(makeTuningChange(dropped, {.track = 0, .measure = 1, .tuning = kDropD}) == nullptr);
        CHECK(makeTuningChange(dropped, {.track = 0, .measure = 2, .tuning = kDropD}) == nullptr);
        CHECK(makeTuningChange(song, {.track = 0, .measure = 2}) == nullptr);
        CHECK(makeTuningChange(song, {.track = 0, .measure = 0}) == nullptr);
    }
}

TEST_CASE("A tuning change at the first measure is the staff's own tuning", "[core][tuning]") {
    Document doc = changed(guitar(3), {.track = 0, .measure = 2, .tuning = kHalfDown});
    doc.execute(makeTuningChange(doc.song(), {.track = 0, .measure = 0, .tuning = kDropD}));
    CHECK(*staffOf(doc.song()).tuning() == kDropD);
    CHECK(!staffOf(doc.song()).measure(0).tuning);
    CHECK(noteOf(doc.song(), 0).position == at(6, 7));
    CHECK(noteOf(doc.song(), 1).position == at(6, 7));
    CHECK(noteOf(doc.song(), 2).position == at(6, 6)); // under its own change still
    CHECK(validate(doc.song()).empty());
}

TEST_CASE("Retuning a staff with tuning changes", "[core][tuning]") {
    Document doc = changed(guitar(3), {.track = 0, .measure = 2, .tuning = kHalfDown});

    SECTION("changes the measures before the first change") {
        doc.execute(makeRetune(doc.song(), {.track = 0, .tuning = kDropD}));
        CHECK(noteOf(doc.song(), 1).position == at(6, 7));
        CHECK(noteOf(doc.song(), 2).position == at(6, 6));
        CHECK(validate(doc.song()).empty());
    }
    SECTION("moves every measure for a capo") {
        doc.execute(makeRetune(doc.song(), {.track = 0, .tuning = tuning("guitar"), .capo = 2}));
        CHECK(noteOf(doc.song(), 1).position == at(6, 3));
        CHECK(noteOf(doc.song(), 2).position == at(6, 4)); // F2 under the capo
        CHECK(validate(doc.song()).empty());
    }
    SECTION("drops the changes for another number of strings") {
        const Tuning seven = tuning("guitar-7");
        doc.execute(makeRetune(doc.song(), {.track = 0, .tuning = seven}));
        CHECK(!staffOf(doc.song()).measure(2).tuning);
        CHECK(*staffOf(doc.song()).tuningAt(2) == seven);
        CHECK(validate(doc.song()).empty());
    }
}

TEST_CASE("Only a change of a fretted staff's strings, as many as it has, is taken",
          "[core][tuning]") {
    const Song song = guitar(2);
    CHECK_THROWS_AS(makeTuningChange(song, {.track = 1, .measure = 1, .tuning = kDropD}),
                    std::invalid_argument); // the flute has no strings
    CHECK_THROWS_AS(
        makeTuningChange(song, {.track = 0, .measure = 1, .tuning = tuning("guitar-7")}),
        std::invalid_argument);
    CHECK_THROWS_AS(makeTuningChange(song, {.track = 0, .measure = 2, .tuning = kDropD}),
                    std::out_of_range);
    CHECK_THROWS_AS(makeTuningChange(song, {.track = 2, .measure = 1, .tuning = kDropD}),
                    std::out_of_range);
}

TEST_CASE("Removing measures keeps the tuning in force after them", "[core][tuning]") {
    Document doc = changed(guitar(5), {.track = 0, .measure = 2, .tuning = kDropD});
    const Song before = doc.song();

    SECTION("the change removed moves to the measure after the gap") {
        doc.execute(std::make_unique<RemoveMeasures>(1, 2));
        CHECK(doc.song().measureCount() == 3);
        CHECK(*staffOf(doc.song()).measure(1).tuning == kDropD);
        CHECK(noteOf(doc.song(), 1).position == at(6, 7));
        CHECK(validate(doc.song()).empty());
        doc.undo();
        CHECK(doc.song() == before);
        CHECK(staffOf(doc.song()).sharedMeasure(3).shares(staffOf(before).sharedMeasure(3)));
    }
    SECTION("unless the tuning before the gap is the same") {
        doc.execute(makeTuningChange(doc.song(), {.track = 0, .measure = 3, .tuning = kHalfDown}));
        doc.execute(makeTuningChange(doc.song(), {.track = 0, .measure = 1, .tuning = kHalfDown}));
        doc.execute(std::make_unique<RemoveMeasures>(2, 2)); // the drop D and the open G
        CHECK(!staffOf(doc.song()).measure(2).tuning);
        CHECK(*staffOf(doc.song()).tuningAt(2) == kHalfDown);
        CHECK(validate(doc.song()).empty());
    }
    SECTION("or the measure after it has its own") {
        doc.execute(makeTuningChange(doc.song(), {.track = 0, .measure = 3, .tuning = kHalfDown}));
        doc.execute(std::make_unique<RemoveMeasures>(2, 1));
        CHECK(*staffOf(doc.song()).measure(2).tuning == kHalfDown);
        CHECK(validate(doc.song()).empty());
    }
    SECTION("at the end nothing moves") {
        doc.execute(std::make_unique<RemoveMeasures>(2, 3));
        CHECK(doc.song().measureCount() == 2);
        CHECK(validate(doc.song()).empty());
        doc.undo();
        CHECK(doc.song() == before);
    }
    SECTION("and the clef in force, which a measure removed changed too") {
        Song song = before;
        song.track(0).staff(0).measure(2).clef = Clef::Bass8vb;
        Document both{Song(song)};
        for (const std::size_t first : {std::size_t{1}, std::size_t{0}}) {
            both.execute(std::make_unique<RemoveMeasures>(first, 3 - first));
            CHECK(staffOf(both.song()).measure(first).clef == Clef::Bass8vb);
            CHECK(*staffOf(both.song()).tuningAt(first) == kDropD);
            CHECK(staffOf(both.song()).clefAt(first + 1) == Clef::Bass8vb);
            both.undo();
            CHECK(both.song() == song);
        }
        // Back under the clef from before the gap, nothing moves.
        song.track(0).staff(0).measure(3).clef = Clef::Treble8vb;
        song.removeMeasures(2, 2);
        CHECK_FALSE(staffOf(song).measure(2).clef);
        CHECK(staffOf(song).clefAt(2) == Clef::Treble8vb);
    }
    SECTION("at the start the effective tuning becomes the starting tuning") {
        for (const std::size_t count : {std::size_t{2}, std::size_t{3}}) {
            doc.execute(std::make_unique<RemoveMeasures>(0, count));
            const Staff& staff = staffOf(doc.song());
            CHECK(staff.tuning() == kDropD);
            CHECK_FALSE(staff.measure(0).tuning);
            CHECK(validate(doc.song()).empty());
            const Song after = doc.song();
            doc.undo();
            CHECK(doc.song() == before);
            doc.redo();
            CHECK(doc.song() == after);
            doc.undo();
        }
    }
}

TEST_CASE("Edits at the caret play frets under the tuning in force", "[core][tuning]") {
    Document doc = changed(guitar(3), {.track = 0, .measure = 1, .tuning = kDropD});

    SECTION("a fret typed") {
        auto entry =
            enterFret(doc.song(), Caret{.measure = 2, .string = 6}, 0, Duration(NoteValue::Whole));
        REQUIRE(entry.command);
        doc.execute(std::move(entry.command));
        CHECK(noteOf(doc.song(), 2).pitch.toString() == "D2");
    }
    SECTION("transposing") {
        doc.execute(makeTranspose(doc.song(), {.semitones = 2}));
        CHECK(noteOf(doc.song(), 0).position == at(6, 7));
        CHECK(noteOf(doc.song(), 2).position == at(6, 9));
        CHECK(validate(doc.song()).empty());
    }
    SECTION("choosing strings and frets") {
        auto fretted = ghostnote::core::chooseFrets(doc.song(), {});
        if (fretted.command) {
            doc.execute(std::move(fretted.command));
        }
        CHECK(validate(doc.song()).empty());
    }
}

TEST_CASE("Validation checks frets against the tuning in force", "[core][tuning]") {
    Song song = guitar(2);
    song.track(0).staff(0).measure(1).tuning = SharedOptional<Tuning>(kDropD);
    const auto issues = validate(song);
    REQUIRE(issues.size() == 1); // A2 at the fifth fret plays G2 in drop D
    CHECK(issues[0].kind == ghostnote::core::IssueKind::FretMismatch);
    CHECK(issues[0].measure == 1);
}

TEST_CASE("Pasted music finds strings under the tuning where it lands", "[core][tuning]") {
    Document doc = changed(guitar(3), {.track = 0, .measure = 1, .tuning = kDropD});
    const auto clip = copyMeasures(doc.song(), 0, 1, 0, 1);

    SECTION("over a measure that keeps its change") {
        doc.execute(makePaste(doc.song(), clip, 1, 0, PasteMode::Replace));
        CHECK(*staffOf(doc.song()).measure(1).tuning == kDropD);
        CHECK(noteOf(doc.song(), 1).position == at(6, 7));
        CHECK(validate(doc.song()).empty());
    }
    SECTION("into new measures, without the change") {
        const auto changedClip = copyMeasures(doc.song(), 1, 1, 0, 1);
        doc.execute(makePaste(doc.song(), changedClip, 0, 0, PasteMode::Insert));
        CHECK(!staffOf(doc.song()).measure(0).tuning);
        CHECK(noteOf(doc.song(), 0).position == at(6, 5));
        CHECK(*staffOf(doc.song()).measure(2).tuning == kDropD);
        CHECK(validate(doc.song()).empty());
    }
    SECTION("under the same tuning, shared") {
        doc.execute(
            makePaste(doc.song(), copyMeasures(doc.song(), 2, 1, 0, 1), 1, 0, PasteMode::Replace));
        CHECK(*staffOf(doc.song()).measure(1).tuning == kDropD);
        CHECK(noteOf(doc.song(), 1).position == at(6, 7));
    }
}
