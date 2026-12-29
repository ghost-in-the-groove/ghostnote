// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/string_choice.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <initializer_list>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

using namespace ghostnote::core;

namespace {

const Duration kQuarter(NoteValue::Quarter);

struct Place {
    int string;
    int fret;
};

/// A guitar in standard tuning over two measures of 4/4 in C major, whose first
/// voice has one quarter a chord given.
Song guitar(std::initializer_list<std::vector<Place>> chords = {}) {
    Song song;
    song.appendMeasures(2);
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    Staff& staff = song.track(0).staff(0);
    for (const std::vector<Place>& chord : chords) {
        Beat beat{.duration = kQuarter};
        for (const Place& place : chord) {
            beat.notes.push_back(staff.frettedNote(place.string, place.fret));
        }
        staff.measure(0).voices[0].beats.push_back(std::move(beat));
    }
    return song;
}

Caret at(std::size_t beat, int string = 1) {
    return Caret{.beat = beat, .string = string};
}

/// Steps from C0 of a note as the guitar writes it ("E5": the first string open).
int written(std::string_view name) {
    return static_cast<int>(std::string_view("CDEFGAB").find(name[0])) + 7 * (name[1] - '0');
}

StringPlan plan(const Song& song, const Caret& caret, std::string_view name, bool add,
                const StringRules& rules = {}) {
    return planWritten(song, caret, written(name), add ? PitchMode::AddToChord : PitchMode::Replace,
                       TypingMode::Overwrite, rules);
}

std::string text(const StringPlan& found) {
    return std::to_string(found.position.string) + ":" + std::to_string(found.position.fret);
}

/// The strings and frets of a beat of the first voice, "1:0 2:1".
std::string frets(const Song& song, std::size_t beat) {
    std::string all;
    for (const Note& note : song.track(0).staff(0).measure(0).voices[0].beats.at(beat).notes) {
        all += (all.empty() ? "" : " ") + std::to_string(note.position->string) + ":" +
               std::to_string(note.position->fret);
    }
    return all;
}

/// Writes `name` where the caret is and says where the caret goes.
Caret write(Document& doc, const Caret& caret, std::string_view name, bool add = false,
            const StringRules& rules = {}) {
    Entry entry = enterWritten(doc.song(), caret, written(name), kQuarter,
                               add ? PitchMode::AddToChord : PitchMode::Replace,
                               TypingMode::Overwrite, rules);
    REQUIRE(entry.command != nullptr);
    doc.execute(std::move(entry.command));
    return entry.caret;
}

const std::vector<Place> kAMinor{{1, 0}, {2, 1}, {3, 2}, {4, 2}, {5, 0}};

} // namespace

TEST_CASE("String choice: a note goes where the hand is, not on the caret's string",
          "[core][entry][strings]") {
    CHECK(text(plan(guitar(), at(0, 6), "E5", false)) == "1:0");
    CHECK(text(plan(guitar(), at(0, 6), "E5", false, {.proposal = StringProposal::Caret})) ==
          "6:24");
    // Up the neck it stays there: no way down for a note the hand has under it.
    const Song high = guitar({{{3, 9}}});
    CHECK(text(plan(high, at(1), "D5", false)) == "3:7");
    CHECK(text(plan(high, at(1), "C5", false)) == "4:10");
    // Only the last four beats with stopped notes say where the hand is.
    const Song back = guitar({{{3, 9}}, {{1, 1}}, {{1, 0}}});
    CHECK(text(plan(back, at(3), "D5", false)) == "2:3");
}

TEST_CASE("String choice: a scale stays in one position", "[core][entry][strings]") {
    Document doc(guitar());
    Caret caret = at(0, 4);
    for (const std::string_view name : {"E4", "F4", "G4", "A4"}) {
        const std::size_t beat = caret.beat;
        caret = write(doc, caret, name);
        caret.beat = beat + 1;
    }
    CHECK(frets(doc.song(), 0) + " " + frets(doc.song(), 1) + " " + frets(doc.song(), 2) + " " +
              frets(doc.song(), 3) ==
          "4:2 4:3 3:0 3:2");
}

TEST_CASE("String choice: the hand can be asked to start up the neck", "[core][entry][strings]") {
    const Song empty = guitar();
    CHECK(text(plan(empty, at(0), "E5", false, {.string = 3})) == "3:9");
    CHECK(text(plan(empty, at(0), "D5", false, {.handFret = 9})) == "3:7");
}

TEST_CASE("String choice: a note joining a chord takes a free string within reach",
          "[core][entry][strings]") {
    const Song chord = guitar({{{3, 2}, {4, 2}}});
    const StringPlan found = plan(chord, at(0), "E5", true);
    CHECK(found.fit == StringFit::Good);
    CHECK(text(found) == "1:0");

    // Every string near is taken: far from the hand, and it says so.
    const Song low = guitar({{{4, 2}}});
    const StringPlan far = plan(low, at(0), "F4", true);
    CHECK(far.fit == StringFit::Stretched);
    CHECK(text(far) == "5:8");
    CHECK(far.stretch == 6);

    // None that reaches it is free: the only free one would be past the neck.
    const StringPlan none = plan(guitar({kAMinor}), at(0), "F5", true);
    CHECK(none.fit == StringFit::NoRoom);
    CHECK(none.position.string == 0);
    CHECK(enterWritten(guitar({kAMinor}), at(0), written("F5"), kQuarter, PitchMode::AddToChord)
              .refused == Refusal::NoString);
}

TEST_CASE("String choice: what a chord may lose is a rule", "[core][entry][strings]") {
    const Song chord = guitar({kAMinor});
    const StringPlan replaced = plan(chord, at(0), "F5", true, {.taken = TakenString::Replace});
    CHECK(replaced.fit == StringFit::Replaces);
    CHECK(text(replaced) == "1:1");
    Document doc(guitar({kAMinor}));
    CHECK(write(doc, at(0), "F5", true, {.taken = TakenString::Replace}) == at(0, 1));
    CHECK(frets(doc.song(), 0) == "1:1 2:1 3:2 4:2 5:0");

    // Another note makes room, with the same sound on its new string.
    const Song low = guitar({{{4, 2}}});
    const StringPlan moved = plan(low, at(0), "F4", true, {.taken = TakenString::Regroup});
    CHECK(moved.fit == StringFit::Regrouped);
    CHECK(text(moved) == "4:3");
    REQUIRE(moved.others.size() == 1);
    CHECK(moved.others[0] == FretPosition{.string = 5, .fret = 7});

    // As many as it takes for a hand to hold the chord.
    const Song far = guitar({{{4, 12}, {3, 0}, {2, 0}}});
    const StringPlan held = plan(far, at(0), "G5", true, {.taken = TakenString::Regroup});
    CHECK(held.fit == StringFit::Regrouped);
    CHECK(held.stretch <= 4);
    // Left where they are, it is said that no hand does.
    CHECK(plan(far, at(0), "G5", true).fit == StringFit::Stretched);
}

TEST_CASE("String choice: a tapped beat has both hands to reach its frets",
          "[core][entry][strings]") {
    // The third fret of the last string under the fifteenth of the first.
    Song song = guitar({{{1, 15}}});
    const StringPlan one = plan(song, at(0), "G3", true, {.string = 6});
    CHECK(one.fit == StringFit::Stretched);
    CHECK(one.stretch == 12);

    Beat& beat = song.track(0).staff(0).measure(0).voices[0].beats[0];
    beat.effects.bassTechnique = BassTechnique::Tap;
    const StringPlan both = plan(song, at(0), "G3", true, {.string = 6});
    CHECK(both.fit == StringFit::Good);
    CHECK(text(both) == "6:3");
    CHECK(both.stretch == 0);

    // The fretting hand's own notes are as far apart as ever, and tapping with
    // that hand is no help.
    beat.notes.push_back(song.track(0).staff(0).frettedNote(4, 9));
    CHECK(plan(song, at(0), "G3", true, {.string = 6}).stretch == 6);
    beat.effects.bassTechnique = BassTechnique::LeftTap;
    CHECK(plan(song, at(0), "G3", true, {.string = 6}).stretch == 12);
}

TEST_CASE("String choice: the string asked for wins", "[core][entry][strings]") {
    SECTION("free, and too high for most necks") {
        CHECK(plan(guitar(), at(0), "E5", false, {.string = 6}).fit == StringFit::Good);
        const StringPlan high = plan(guitar(), at(0), "G5", false, {.string = 6});
        CHECK(high.fit == StringFit::HighFret);
        CHECK(text(high) == "6:27");
    }
    SECTION("it does not reach the note: as if none were asked for") {
        CHECK(text(plan(guitar(), at(0), "A4", false, {.string = 1})) == "3:2");
    }
    SECTION("taken: the note there makes room") {
        Document doc(guitar({{{4, 2}}}));
        write(doc, at(0), "F4", true, {.string = 4});
        CHECK(frets(doc.song(), 0) == "4:3 5:7");
        doc.undo();
        CHECK(frets(doc.song(), 0) == "4:2");
    }
    SECTION("taken by a note tied on: that one stays on its string and gives way") {
        Song song = guitar({{{4, 2}}, {{4, 2}}});
        song.track(0).staff(0).measure(0).voices[0].beats[1].notes[0].effects.tiedFromPrevious =
            true;
        CHECK(plan(song, at(0), "F4", true, {.string = 4}).fit == StringFit::Replaces);
        Document doc(std::move(song));
        write(doc, at(0), "F4", true, {.string = 4});
        CHECK(frets(doc.song(), 0) == "4:3");
        CHECK(frets(doc.song(), 1) == "4:3");
    }
}

TEST_CASE("String choice: a string another voice sounds on is left to it",
          "[core][entry][strings]") {
    Song song = guitar({{{1, 0}}, {{1, 0}}});
    Staff& staff = song.track(0).staff(0);
    // A half note under both beats, on the string A4 would take.
    staff.measure(0).voices[1].beats = {
        Beat{.duration = Duration(NoteValue::Half), .notes = {staff.frettedNote(3, 0)}}};
    CHECK(text(plan(song, at(1), "A4", false)) == "4:7");
    CHECK(text(plan(song, at(2), "A4", false)) == "3:2");
    CHECK(plan(song, at(1), "A4", false, {.string = 3}).fit == StringFit::OtherVoice);
    // The only string that reaches it.
    staff.measure(0).voices[1].beats[0].notes = {staff.frettedNote(6, 0)};
    CHECK(plan(song, at(1), "F3", false).fit == StringFit::OtherVoice);
}

TEST_CASE("String choice: a staff's own tuning and capo", "[core][entry][strings]") {
    Song song = guitar();
    Staff& staff = song.track(0).staff(0);
    staff.setTuning(*staff.tuningAt(0), 3);
    CHECK_FALSE(plan(song, at(0), "E3", false).possible()); // under the capo
    CHECK(text(plan(song, at(0), "A3", false)) == "6:2");

    Song flute;
    flute.appendMeasures(1);
    flute.addTrack(Track::fromPreset(*findInstrumentPreset("flute")));
    CHECK(plan(flute, at(0), "A4", false).fit == StringFit::OutOfReach);
}

TEST_CASE("Entry: a note goes to the string named", "[core][entry][strings]") {
    Document doc(guitar({{{3, 2}, {4, 2}}}));
    CHECK(moveToString(doc.song(), at(0, 3), 4).refused == Refusal::Occupied);
    CHECK(moveToString(doc.song(), at(0, 3), 1).refused == Refusal::NoString);
    CHECK(moveToString(doc.song(), at(0, 3), 9).refused == Refusal::NoString);
    CHECK(moveToString(doc.song(), at(0, 3), 3).command == nullptr);
    Entry moved = moveToString(doc.song(), at(0, 3), 5);
    REQUIRE(moved.command != nullptr);
    doc.execute(std::move(moved.command));
    CHECK(moved.caret == at(0, 5));
    CHECK(frets(doc.song(), 0) == "4:2 5:12");
}
