// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/validation.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace ghostnote::core;

namespace {

const Duration kWhole(NoteValue::Whole);
const Duration kHalf(NoteValue::Half);
const Duration kQuarter(NoteValue::Quarter);
const Duration kEighth(NoteValue::Eighth);
const Duration kDottedQuarter(NoteValue::Quarter, 1);
const Duration kTripletEighth(NoteValue::Eighth, 0, Tuplet(3, 2));
const Duration kTripletQuarter(NoteValue::Quarter, 0, Tuplet(3, 2));

Song makeSong(const char* presetId, std::size_t measures = 2) {
    Song song;
    song.appendMeasures(measures);
    song.addTrack(Track::fromPreset(*findInstrumentPreset(presetId)));
    return song;
}

Fraction sumDurations(const std::vector<Duration>& durs) {
    Fraction total;
    for (const Duration& d : durs) {
        total += d.length();
    }
    return total;
}

std::vector<std::string> beatSummary(const Voice& voice) {
    std::vector<std::string> out;
    Fraction pos;
    for (const Beat& b : voice.beats) {
        out.push_back(pos.toString() + ":" + b.duration.toString() + ":" +
                      (b.isRest() ? "R" : std::to_string(b.notes.size())));
        pos += b.duration.length();
    }
    return out;
}

Caret applyEntry(Document& doc, Entry entry, std::string_view expectedName = {}) {
    REQUIRE(entry.command != nullptr);
    if (!expectedName.empty()) {
        CHECK(entry.command->name() == expectedName);
    }
    doc.execute(std::move(entry.command));
    return entry.caret;
}

} // namespace

TEST_CASE("Piano roll: splitIntoDurations handles standard, dotted, compound and tuplet values",
          "[core][piano-roll]") {
    CHECK(splitIntoDurations(Fraction(0)).empty());
    CHECK(splitIntoDurations(Fraction(-1, 4)).empty());

    CHECK(splitIntoDurations(Fraction(1, 4)) == std::vector<Duration>{kQuarter});
    CHECK(splitIntoDurations(Fraction(3, 8)) == std::vector<Duration>{kDottedQuarter});
    CHECK(splitIntoDurations(Fraction(7, 8)) ==
          std::vector<Duration>{Duration(NoteValue::Half, 2)});
    CHECK(splitIntoDurations(Fraction(15, 16)) ==
          std::vector<Duration>{Duration(NoteValue::Half, 3)});
    CHECK(splitIntoDurations(Fraction(5, 8)) == std::vector<Duration>{kHalf, kEighth});

    // Preserves preferred tuplet when length matches.
    CHECK(splitIntoDurations(Fraction(1, 12), kTripletEighth) ==
          std::vector<Duration>{kTripletEighth});
    const Duration dupletQuarter(NoteValue::Quarter, 0, Tuplet(2, 3));
    CHECK(splitIntoDurations(Fraction(3, 8), dupletQuarter) ==
          std::vector<Duration>{dupletQuarter});

    // Exact sum for compound, tiny dotted, and mixed tuplet fractions.
    for (const Fraction& target :
         {Fraction(1, 12), Fraction(1, 6), Fraction(5, 12), Fraction(7, 12), Fraction(3, 20),
          Fraction(2, 15), Fraction(71, 420), Fraction(9, 256), Fraction(9, 8)}) {
        const std::vector<Duration> parts = splitIntoDurations(target);
        CAPTURE(target.toString());
        REQUIRE_FALSE(parts.empty());
        CHECK(sumDurations(parts) == target);
    }
}

TEST_CASE("Piano roll: addRollNote inserts rests, splits rests, joins chords, and ties barlines",
          "[core][piano-roll]") {
    Document doc(makeSong("piano", 3));
    // Set FF dynamic at measure 0 offset 0 in voice 1; voice 0 notes should inherit it.
    doc.execute(addRollNote(doc.song(), RollPlace{.measure = 0, .voice = 1, .offset = Fraction(0)},
                            48, kQuarter)
                    .command);
    const Caret cDyn{.measure = 0, .voice = 1, .beat = 0};
    doc.execute(setDynamic(doc.song(), cDyn, Dynamic::FF).command);

    // Add note at offset 1/2 in empty voice 0 -> fills [0, 1/2) with Half rest.
    const Caret c1 = applyEntry(
        doc,
        addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(1, 2)}, 60, kQuarter),
        "Add note");
    CHECK(c1.beat == 1);
    {
        const Voice& v0 = doc.song().track(0).staff(0).measure(0).voices[0];
        CHECK(beatSummary(v0) == std::vector<std::string>{"0:2:R", "1/2:4:1"});
        CHECK(v0.beats[1].notes[0].effects.dynamic == Dynamic::FF);
    }

    // Add triplet note inside the leading Half rest at 1/4 -> splits [0, 1/2) cleanly.
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(1, 4)}, 64,
                                kTripletEighth));
    {
        const Voice& v0 = doc.song().track(0).staff(0).measure(0).voices[0];
        CHECK(beatSummary(v0) ==
              std::vector<std::string>{"0:4:R", "1/4:8*3:2:1", "1/3:4*3:2:R", "1/2:4:1"});
        CHECK(v0.startOf(3) == Fraction(1, 2)); // later note never shifted
    }

    // Join existing triplet beat at 1/4 with E4->G4 (preserving existing tuplet & notes).
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(1, 4)}, 67,
                                kTripletEighth));
    {
        const Voice& v0 = doc.song().track(0).staff(0).measure(0).voices[0];
        REQUIRE(v0.beats[1].duration == kTripletEighth);
        REQUIRE(v0.beats[1].notes.size() == 2);
        CHECK(v0.beats[1].notes[0].pitch.midiNumber() == 67);
        CHECK(v0.beats[1].notes[1].pitch.midiNumber() == 64);
    }

    // Adding exact duplicate on same chord returns no-op.
    const Entry dup = addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(1, 4)}, 67,
                                  kTripletEighth);
    CHECK(dup.command == nullptr);
    CHECK_FALSE(dup.refused.has_value());

    // Incompatible sounded beat refuses cleanly.
    CHECK(addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(1, 2)}, 62, kHalf)
              .refused == Refusal::NothingAtCaret);
    CHECK(addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(5, 8)}, 62, kEighth)
              .refused == Refusal::NothingAtCaret);

    // Cross-barline tie from measure 1 offset 3/4 with Half duration -> m1 [3/4,1) + m2 [0,1/4).
    const Staff& staff = doc.song().track(0).staff(0);
    const SharedValue<Measure> untouchedM0 = staff.sharedMeasure(0);
    applyEntry(
        doc, addRollNote(doc.song(), RollPlace{.measure = 1, .offset = Fraction(3, 4)}, 65, kHalf),
        "Add note");
    CHECK(staff.sharedMeasure(0).shares(untouchedM0)); // untouched measure keeps sharing
    const Voice& m1v0 = staff.measure(1).voices[0];
    const Voice& m2v0 = staff.measure(2).voices[0];
    REQUIRE(m1v0.beats.size() == 2);
    CHECK(m1v0.beats[0].isRest());
    CHECK(m1v0.beats[1].duration == kQuarter);
    CHECK_FALSE(m1v0.beats[1].notes[0].effects.tiedFromPrevious);
    REQUIRE(m2v0.beats.size() == 1);
    CHECK(m2v0.beats[0].duration == kQuarter);
    CHECK(m2v0.beats[0].notes[0].effects.tiedFromPrevious);
    CHECK(m2v0.beats[0].notes[0].pitch.midiNumber() == 65);

    // Stops cleanly at song end when extending past last measure.
    applyEntry(
        doc, addRollNote(doc.song(), RollPlace{.measure = 2, .offset = Fraction(3, 4)}, 69, kHalf));
    CHECK(staff.measure(2).voices[0].length() == Fraction(1));

    // Out-of-range MIDI refuses OutOfRange; bad offset throws.
    CHECK(addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(0)}, 128, kQuarter)
              .refused == Refusal::OutOfRange);
    CHECK_THROWS_AS(
        addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(1)}, 60, kQuarter),
        std::out_of_range);
}

TEST_CASE("Piano roll: addRollNote handles percussion and transposing key spelling",
          "[core][piano-roll]") {
    Document drums(makeSong("drum-kit", 1));
    const Caret hit =
        applyEntry(drums, addRollNote(drums.song(), RollPlace{.measure = 0, .offset = Fraction(0)},
                                      36, kQuarter));
    CHECK(
        drums.song().track(0).staff(0).measure(0).voices[0].beats[0].notes[0].pitch.midiNumber() ==
        36);
    CHECK(hit.string >= 1);
    CHECK(addRollNote(drums.song(), RollPlace{.measure = 0, .offset = Fraction(1, 4)}, -1, kQuarter)
              .refused == Refusal::OutOfRange);

    // Bb trumpet (writtenOffset = 2) in concert Bb major (written C major): concert Bb3 (58)
    // is written C4, concert Eb4 (63) is written F4; concert F#4 (66) is written G#4 in C major.
    Song trumpetSong = makeSong("trumpet", 1);
    trumpetSong.measureHeader(0).keySignature = KeySignature(-2, KeyMode::Major); // Bb major
    Document trumpet(std::move(trumpetSong));
    applyEntry(trumpet, addRollNote(trumpet.song(), RollPlace{.measure = 0, .offset = Fraction(0)},
                                    66, kQuarter));
    const Pitch spelled =
        trumpet.song().track(0).staff(0).measure(0).voices[0].beats[0].notes[0].pitch;
    CHECK(spelled.midiNumber() == 66);
    // Written key C major spells 68 as G#4 -> concert F#4.
    CHECK(spelled == Pitch(Step::F, 1, 4));
}

TEST_CASE("Piano roll: moveRollNote preserves string, hand position (ADR-0196), and finger lock",
          "[core][piano-roll]") {
    Document doc(makeSong("electric-guitar", 2));
    // Place anchor chord around fret 9..10 on beat 0 (string 4 fret 9 = B3, string 3 fret 9 = E4)
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.offset = Fraction(0)}, 59, kQuarter, 4));
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.offset = Fraction(0)}, 64, kQuarter, 3));
    // Add E4 on string 1 fret 0 at beat 1 (1/4), then move it down to C4 (60) at 1/2:
    // String 1 (E4 = 64) cannot play C4 (60), so it moves near the hand at fret 9..10 -> string 4
    // fret 10!
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.offset = Fraction(1, 4)}, 64, kQuarter, 1));

    const RollNoteRef ref1{.measure = 0, .beat = 1, .note = 0};
    // No-op when same measure, offset, midiKey.
    CHECK(moveRollNote(doc.song(), ref1, 0, Fraction(1, 4), 64).command == nullptr);

    const Caret moved =
        applyEntry(doc, moveRollNote(doc.song(), ref1, 0, Fraction(1, 2), 60), "Move note");
    CHECK(moved.string == 4);
    const Voice& v0 = doc.song().track(0).staff(0).measure(0).voices[0];
    CHECK(beatSummary(v0) == std::vector<std::string>{"0:4:2", "1/4:4:R", "1/2:4:1"});
    CHECK(v0.beats[2].notes[0].position == FretPosition{.string = 4, .fret = 10});

    // Keeps its string and changes fret when reachable: move C4 (string 4 fret 10) to D4 (62) ->
    // string 4 fret 12.
    const RollNoteRef ref2{.measure = 0, .beat = 2, .note = 0};
    const Caret kept = applyEntry(doc, moveRollNote(doc.song(), ref2, 0, Fraction(1, 2), 62));
    CHECK(kept.string == 4);
    CHECK(doc.song().track(0).staff(0).measure(0).voices[0].beats[2].notes[0].position ==
          FretPosition{.string = 4, .fret = 12});

    // Finger-locked note stays on its string or refuses OffTheNeck / NoString.
    doc.execute(setFingering(doc.song(), kept, std::vector<Finger>{Finger::Ring}).command);
    CHECK(moveRollNote(doc.song(), ref2, 0, Fraction(1, 2), 45).refused == Refusal::OffTheNeck);
    // Moving onto beat 0 where string 4 is occupied -> Refusal::NoString.
    CHECK(moveRollNote(doc.song(), ref2, 0, Fraction(0), 62).refused == Refusal::NoString);

    // Undo restores prior state cleanly.
    const Song afterKeep = doc.song();
    applyEntry(doc, moveRollNote(doc.song(), ref2, 1, Fraction(0), 60));
    CHECK(doc.song().track(0).staff(0).measure(1).voices[0].beats[0].notes[0].effects.fingering ==
          Finger::Ring);
    doc.undo();
    CHECK(doc.song() == afterKeep);
    doc.redo();
    CHECK(doc.song().track(0).staff(0).measure(1).voices[0].beats[0].notes[0].pitch.midiNumber() ==
          60);
}

TEST_CASE("Piano roll: moveRollNote avoids open string for bent notes and preserves tuplets",
          "[core][piano-roll]") {
    Document doc(makeSong("electric-guitar", 1));
    applyEntry(doc,
               addRollNote(doc.song(), RollPlace{.offset = Fraction(0)}, 64, kTripletEighth, 1));
    const Caret c{.beat = 0, .string = 1};
    doc.execute(setBend(doc.song(), c, BendCurve::bend(200)).command);

    // Move bent E4 (64) off string 1? Let's move to G3 (55): string 1 cannot play 55,
    // string 3 fret 0 is open (bent!), so it chooses string 4 fret 5!
    applyEntry(doc,
               moveRollNote(doc.song(), RollNoteRef{.beat = 0, .note = 0}, 0, Fraction(1, 4), 55));
    const Voice& v0 = doc.song().track(0).staff(0).measure(0).voices[0];
    REQUIRE(v0.beats.size() == 2);
    CHECK(v0.beats[1].duration == kTripletEighth);
    CHECK(v0.beats[1].notes[0].position == FretPosition{.string = 4, .fret = 5});
    CHECK_FALSE(v0.beats[1].notes[0].effects.bend.isEmpty());
}

TEST_CASE(
    "Piano roll: resizeRollNote shortens with rests, lengthens with ties, and stops at collisions",
    "[core][piano-roll]") {
    Document doc(makeSong("piano", 3));
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.offset = Fraction(0)}, 60, kHalf));
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.offset = Fraction(3, 4)}, 67, kQuarter));

    const RollNoteRef ref0{.beat = 0, .note = 0};
    // No-op when duration matches.
    CHECK(resizeRollNote(doc.song(), ref0, kHalf).command == nullptr);
    CHECK_THROWS_AS(resizeRollNote(doc.song(), ref0, Fraction(0)), std::invalid_argument);

    // Shorten Half to Quarter -> fills freed tail [1/4, 1/2) with Quarter rest; G4 stays at 3/4.
    applyEntry(doc, resizeRollNote(doc.song(), ref0, kQuarter), "Resize note");
    {
        const Voice& m0v0 = doc.song().track(0).staff(0).measure(0).voices[0];
        CHECK(beatSummary(m0v0) ==
              std::vector<std::string>{"0:4:1", "1/4:4:R", "1/2:4:R", "3/4:4:1"});
        CHECK(m0v0.startOf(3) == Fraction(3, 4));
    }

    // Lengthen asking for Whole (1) stops cleanly at G4 (3/4 -> DottedHalf).
    applyEntry(doc, resizeRollNote(doc.song(), ref0, kWhole), "Resize note");
    CHECK(beatSummary(doc.song().track(0).staff(0).measure(0).voices[0]) ==
          std::vector<std::string>{"0:2.:1", "3/4:4:1"});

    // Already at max available gap -> no-op.
    CHECK(resizeRollNote(doc.song(), ref0, kWhole).command == nullptr);

    // Lengthen G4 across barline into measure 1 with Half (1/2) -> m0 [3/4,1) + m1 [0,1/4) tied.
    const Song beforeCross = doc.song();
    applyEntry(doc, resizeRollNote(doc.song(), RollNoteRef{.beat = 1, .note = 0}, kHalf));
    const Voice& m1v0 = doc.song().track(0).staff(0).measure(1).voices[0];
    REQUIRE(m1v0.beats.size() == 1);
    CHECK(m1v0.beats[0].duration == kQuarter);
    CHECK(m1v0.beats[0].notes[0].effects.tiedFromPrevious);
    // Only issue is measure 1's unfilled tail (the barline tie itself is valid).
    CHECK(validate(doc.song()) ==
          std::vector<Issue>{{.kind = IssueKind::VoiceIncomplete, .measure = 1}});
    Song filled = doc.song();
    REQUIRE(fillWithRests(filled.track(0).staff(0).measure(1).voices[0],
                          filled.measureHeader(1).timeSignature));
    CHECK(validate(filled).empty());

    doc.undo();
    CHECK(doc.song() == beforeCross);
    doc.redo();
    CHECK(doc.song().track(0).staff(0).measure(1).voices[0].beats.size() == 1);

    // Tuplet resize: 4*3:2 shortened to 8*3:2 backfills 8*3:2 rest.
    Document tupletDoc(makeSong("piano", 1));
    applyEntry(tupletDoc, addRollNote(tupletDoc.song(), RollPlace{.offset = Fraction(0)}, 60,
                                      kTripletQuarter));
    applyEntry(tupletDoc,
               resizeRollNote(tupletDoc.song(), RollNoteRef{.beat = 0, .note = 0}, kTripletEighth));
    CHECK(beatSummary(tupletDoc.song().track(0).staff(0).measure(0).voices[0]) ==
          std::vector<std::string>{"0:8*3:2:1", "1/12:8*3:2:R"});
}

TEST_CASE("Piano roll: removeRollNote turns last note to rest and clears tied chains",
          "[core][piano-roll]") {
    Document doc(makeSong("piano", 3));
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(1, 2)}, 60,
                                kWhole));
    applyEntry(
        doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(1, 2)}, 64, kHalf));
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.measure = 1, .offset = Fraction(1, 2)}, 67,
                                kQuarter));

    // Missing note / rest refuses NothingAtCaret.
    CHECK(removeRollNote(doc.song(), RollNoteRef{.beat = 0, .note = 0}).refused ==
          Refusal::NothingAtCaret);
    CHECK(removeRollNote(doc.song(), RollNoteRef{.beat = 9, .note = 0}).refused ==
          Refusal::NothingAtCaret);

    // Remove E4 (note 0 on beat 1) -> keeps C4 and its tie into measure 1.
    applyEntry(doc, removeRollNote(doc.song(), RollNoteRef{.measure = 0, .beat = 1, .note = 0}),
               "Delete note");
    {
        const Voice& m0 = doc.song().track(0).staff(0).measure(0).voices[0];
        const Voice& m1 = doc.song().track(0).staff(0).measure(1).voices[0];
        REQUIRE(m0.beats[1].notes.size() == 1);
        CHECK(m0.beats[1].notes[0].pitch.midiNumber() == 60);
        REQUIRE(m1.beats[0].notes.size() == 1);
    }

    // Remove C4 -> turns beat 1 in m0 and beat 0 in m1 into rests; G4 at m1 offset 1/2 stays at
    // 1/2.
    const Song beforeRemove = doc.song();
    applyEntry(doc, removeRollNote(doc.song(), RollNoteRef{.measure = 0, .beat = 1, .note = 0}),
               "Delete note");
    {
        const Voice& m0 = doc.song().track(0).staff(0).measure(0).voices[0];
        const Voice& m1 = doc.song().track(0).staff(0).measure(1).voices[0];
        CHECK(m0.beats[1].isRest());
        CHECK(m0.beats[1].duration == kHalf);
        CHECK(m1.beats[0].isRest());
        CHECK(m1.beats[0].duration == kHalf);
        CHECK(m1.startOf(1) == Fraction(1, 2));
    }

    doc.undo();
    CHECK(doc.song() == beforeRemove);
}

TEST_CASE("Piano roll: shiftNoteString moves note and ties across strings and handles refusals",
          "[core][piano-roll]") {
    Document doc(makeSong("electric-guitar", 2));
    // Add E3 (52) on string 5 fret 7 across barline (Half at 3/4).
    const Caret c0 =
        applyEntry(doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(3, 4)},
                                    52, kHalf, 5));
    CHECK(c0.string == 5);
    CHECK(shiftNoteString(doc.song(), c0, 0).command == nullptr);

    // Shift up (delta = -1) -> string 4 fret 2 in both measure 0 and measure 1.
    const Caret cUp =
        applyEntry(doc, shiftNoteString(doc.song(), c0, -1), "Move note to another string");
    CHECK(cUp.string == 4);
    const Staff& staff = doc.song().track(0).staff(0);
    CHECK(staff.measure(0).voices[0].beats[1].notes[0].position ==
          FretPosition{.string = 4, .fret = 2});
    CHECK(staff.measure(1).voices[0].beats[0].notes[0].position ==
          FretPosition{.string = 4, .fret = 2});

    // No higher string can reach E3 (G3 = 55 > 52) -> NoString.
    CHECK(shiftNoteString(doc.song(), cUp, -1).refused == Refusal::NoString);

    // Shift down (delta = +1) -> back to string 5 fret 7.
    const Caret cDown = applyEntry(doc, shiftNoteString(doc.song(), cUp, 1));
    CHECK(cDown.string == 5);

    // On a rest -> NothingAtCaret.
    CHECK(shiftNoteString(doc.song(), Caret{.measure = 0, .beat = 0, .string = 5}, -1).refused ==
          Refusal::NothingAtCaret);

    // On a non-fretted staff -> NeedsStrings.
    Song piano = makeSong("piano", 1);
    CHECK(shiftNoteString(piano, Caret{}, -1).refused == Refusal::NeedsStrings);
}

TEST_CASE("Piano roll: setRollNoteVelocity addresses single notes, tied chains, and preserves "
          "velocity on moves",
          "[core][piano-roll][velocity]") {
    Document doc(makeSong("piano", 3));
    // Chord of C4 (60) and E4 (64) at measure 0 offset 3/4, tied across barline (Half duration).
    applyEntry(
        doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(3, 4)}, 60, kHalf));
    applyEntry(
        doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(3, 4)}, 64, kHalf));

    // Chord order on piano is highest first: note 0 = E4 (64), note 1 = C4 (60).
    const RollNoteRef e4Ref{.measure = 0, .beat = 1, .note = 0};
    const RollNoteRef c4ContRef{.measure = 1, .beat = 0, .note = 1};

    CHECK_THROWS_AS(setRollNoteVelocity(doc.song(), e4Ref,
                                        NoteVelocity{.mode = VelocityMode::Value, .value = 0}),
                    std::invalid_argument);
    CHECK_THROWS_AS(setRollNoteVelocity(doc.song(), e4Ref,
                                        NoteVelocity{.mode = VelocityMode::Offset, .value = -128}),
                    std::invalid_argument);
    CHECK_THROWS_AS(setRollNoteVelocity(doc.song(), RollNoteRef{.measure = 9},
                                        NoteVelocity{.mode = VelocityMode::Value, .value = 90}),
                    std::out_of_range);
    CHECK(setRollNoteVelocity(doc.song(), RollNoteRef{.beat = 0, .note = 0},
                              NoteVelocity{.mode = VelocityMode::Value, .value = 90})
              .refused == Refusal::NothingAtCaret);

    const NoteVelocity velVal{.mode = VelocityMode::Value, .value = 115};
    applyEntry(doc, setRollNoteVelocity(doc.song(), e4Ref, velVal), "Change note velocity");
    {
        const Staff& staff = doc.song().track(0).staff(0);
        CHECK(staff.measure(0).voices[0].beats[1].notes[0].effects.velocity == velVal);
        CHECK(staff.measure(1).voices[0].beats[0].notes[0].effects.velocity == velVal);
        // Sibling C4 in chord stayed Dynamic.
        CHECK(staff.measure(0).voices[0].beats[1].notes[1].effects.velocity == NoteVelocity{});
        CHECK(staff.measure(1).voices[0].beats[0].notes[1].effects.velocity == NoteVelocity{});
    }

    // No-op leaves undo count unchanged.
    const std::size_t beforeNoop = doc.undoCount();
    CHECK(setRollNoteVelocity(doc.song(), e4Ref, velVal).command == nullptr);
    CHECK(doc.undoCount() == beforeNoop);

    // Addressing continuation of C4 updates both attack and continuation.
    const NoteVelocity velOff{.mode = VelocityMode::Offset, .value = -20};
    applyEntry(doc, setRollNoteVelocity(doc.song(), c4ContRef, velOff), "Change note velocity");
    {
        const Staff& staff = doc.song().track(0).staff(0);
        CHECK(staff.measure(0).voices[0].beats[1].notes[1].effects.velocity == velOff);
        CHECK(staff.measure(1).voices[0].beats[0].notes[1].effects.velocity == velOff);
    }

    // moveRollNote preserves NoteEffects::velocity, including across barlines.
    applyEntry(doc, moveRollNote(doc.song(), e4Ref, 0, Fraction(0), 67), "Move note");
    {
        const Staff& staff = doc.song().track(0).staff(0);
        CHECK(staff.measure(0).voices[0].beats[0].notes[0].effects.velocity == velVal);
    }
    const RollNoteRef movedG4{.measure = 0, .beat = 0, .note = 0};
    applyEntry(doc, moveRollNote(doc.song(), movedG4, 1, Fraction(3, 4), 69), "Move note");
    {
        const Staff& staff = doc.song().track(0).staff(0);
        CHECK(staff.measure(1).voices[0].beats[2].notes[0].effects.velocity == velVal);
        CHECK(staff.measure(2).voices[0].beats[0].notes[0].effects.velocity == velVal);
    }
}

TEST_CASE("Piano roll: setRollNoteTiming updates tied chain attack only and preserves timing on "
          "moves and resizes",
          "[core][piano-roll][timing]") {
    Document doc(makeSong("piano", 3));
    applyEntry(
        doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(3, 4)}, 60, kHalf));
    applyEntry(
        doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(3, 4)}, 64, kHalf));

    const RollNoteRef e4Ref{.measure = 0, .beat = 1, .note = 0};
    const RollNoteRef c4ContRef{.measure = 1, .beat = 0, .note = 1};

    CHECK_THROWS_AS(setRollNoteTiming(doc.song(), e4Ref, NoteTiming{.startOffset = -7681}),
                    std::invalid_argument);
    CHECK_THROWS_AS(setRollNoteTiming(doc.song(), e4Ref, NoteTiming{.startOffset = 7681}),
                    std::invalid_argument);
    CHECK_THROWS_AS(setRollNoteTiming(doc.song(), e4Ref, NoteTiming{.playedLength = 61441}),
                    std::invalid_argument);
    CHECK_THROWS_AS(
        setRollNoteTiming(doc.song(), RollNoteRef{.measure = 9}, NoteTiming{.startOffset = 60}),
        std::out_of_range);
    CHECK(setRollNoteTiming(doc.song(), RollNoteRef{.beat = 0, .note = 0},
                            NoteTiming{.startOffset = 60})
              .refused == Refusal::NothingAtCaret);

    const NoteTiming e4Timing{.startOffset = 120, .playedLength = 720};
    applyEntry(doc, setRollNoteTiming(doc.song(), e4Ref, e4Timing), "Change note timing");
    {
        const Staff& staff = doc.song().track(0).staff(0);
        CHECK(staff.measure(0).voices[0].beats[1].notes[0].effects.timing == e4Timing);
        CHECK(staff.measure(1).voices[0].beats[0].notes[0].effects.timing == NoteTiming{});
        CHECK(staff.measure(0).voices[0].beats[1].notes[1].effects.timing == NoteTiming{});
        CHECK(staff.measure(1).voices[0].beats[0].notes[1].effects.timing == NoteTiming{});
    }

    const std::size_t beforeNoop = doc.undoCount();
    CHECK(setRollNoteTiming(doc.song(), e4Ref, e4Timing).command == nullptr);
    CHECK(doc.undoCount() == beforeNoop);

    // Addressing continuation updates attack only, leaving continuation default {}.
    const NoteTiming c4Timing{.startOffset = -90, .playedLength = 240};
    applyEntry(doc, setRollNoteTiming(doc.song(), c4ContRef, c4Timing), "Change note timing");
    {
        const Staff& staff = doc.song().track(0).staff(0);
        CHECK(staff.measure(0).voices[0].beats[1].notes[1].effects.timing == c4Timing);
        CHECK(staff.measure(1).voices[0].beats[0].notes[1].effects.timing == NoteTiming{});
    }

    // moveRollNote preserves timing on attack and leaves cross-barline continuation default {}.
    applyEntry(doc, moveRollNote(doc.song(), e4Ref, 0, Fraction(0), 67), "Move note");
    {
        const Staff& staff = doc.song().track(0).staff(0);
        CHECK(staff.measure(0).voices[0].beats[0].notes[0].effects.timing == e4Timing);
    }
    const RollNoteRef movedG4{.measure = 0, .beat = 0, .note = 0};
    applyEntry(doc, moveRollNote(doc.song(), movedG4, 1, Fraction(3, 4), 69), "Move note");
    {
        const Staff& staff = doc.song().track(0).staff(0);
        CHECK(staff.measure(1).voices[0].beats[2].notes[0].effects.timing == e4Timing);
        CHECK(staff.measure(2).voices[0].beats[0].notes[0].effects.timing == NoteTiming{});
    }

    // resizeRollNote keeps timing on attack and keeps continuation default {}.
    const RollNoteRef a4Ref{.measure = 1, .beat = 2, .note = 0};
    applyEntry(doc, resizeRollNote(doc.song(), a4Ref, kQuarter), "Resize note");
    {
        const Staff& staff = doc.song().track(0).staff(0);
        CHECK(staff.measure(1).voices[0].beats[2].notes[0].effects.timing == e4Timing);
    }
}
