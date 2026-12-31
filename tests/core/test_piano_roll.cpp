// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/percussion_edit.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/string_choice.hpp>
#include <ghostnote/core/validation.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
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
              .refused == Refusal::Occupied);
    CHECK(addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(5, 8)}, 62, kEighth)
              .refused == Refusal::Occupied);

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

TEST_CASE("Piano roll: a note goes to the string the staff would write it on",
          "[core][piano-roll][strings]") {
    const auto fretted = [](int string, int fret) {
        return Note{.pitch = Pitch::fromMidi(
                        Tuning::standardGuitar().openString(string).midiNumber() + fret),
                    .position = FretPosition{.string = static_cast<std::int8_t>(string),
                                             .fret = static_cast<std::int8_t>(fret)}};
    };
    const auto placeOf = [](const Document& doc, std::size_t measure, std::size_t beat) {
        return *doc.song()
                    .track(0)
                    .staff(0)
                    .measure(measure)
                    .voices[0]
                    .beats.at(beat)
                    .notes.front()
                    .position;
    };

    SECTION("not on the one another voice sounds on") {
        Song song = makeSong("electric-guitar", 1);
        song.track(0).staff(0).measure(0).voices[1].beats = {
            Beat{.duration = kWhole, .notes = {fretted(1, 5)}}};
        Document doc(std::move(song));
        applyEntry(doc, addRollNote(doc.song(), RollPlace{}, 67, kQuarter)); // G4
        CHECK(placeOf(doc, 0, 0) == FretPosition{.string = 2, .fret = 8});
    }
    SECTION("where the hand was left") {
        Song song = makeSong("electric-guitar", 1);
        song.track(0).staff(0).measure(0).voices[0].beats = {
            Beat{.duration = kQuarter, .notes = {fretted(3, 9)}}};
        Document doc(std::move(song));
        applyEntry(
            doc, addRollNote(doc.song(), RollPlace{.offset = Fraction(1, 4)}, 62, kQuarter)); // D4
        CHECK(placeOf(doc, 0, 1) == FretPosition{.string = 3, .fret = 7});
        const StringPlan staff = planString(doc.song(), {.beat = 2}, Pitch::fromMidi(62), false);
        CHECK(staff.position == FretPosition{.string = 3, .fret = 7});
    }
    SECTION("where the hand goes next, with nothing before") {
        Song song = makeSong("electric-guitar", 2);
        song.track(0).staff(0).measure(1).voices[0].beats = {
            Beat{.duration = kQuarter, .notes = {fretted(3, 9)}}};
        Document doc(std::move(song));
        applyEntry(doc, addRollNote(doc.song(), RollPlace{}, 62, kQuarter));
        CHECK(placeOf(doc, 0, 0) == FretPosition{.string = 3, .fret = 7});
        CHECK(planString(doc.song(), {}, Pitch::fromMidi(62), false).position ==
              FretPosition{.string = 3, .fret = 7});
    }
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

TEST_CASE("Piano roll: quantizePlayedStarts snaps straight, partial strength, swing, and tied "
          "chains without changing written notation",
          "[core][piano-roll][timing]") {
    Document doc(makeSong("piano", 4));
    const Duration kSixteenth(NoteValue::Sixteenth);

    // Measure 0: beats at 0 (offset +30, custom playedLength=300), 1/8 (offset -50), 1/4..1/2
    // triplet eighths (480, 640, 800 ticks), Quarter rest at 1/2, and 3/4 tied across barline into
    // measure 1 [0, 1/4) with startOffset = +45 on attack.
    applyEntry(
        doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(0)}, 60, kEighth));
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(1, 8)}, 62,
                                kEighth));
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(1, 4)}, 64,
                                kTripletEighth));
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(1, 3)}, 65,
                                kTripletEighth));
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(5, 12)}, 66,
                                kTripletEighth));
    applyEntry(
        doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(3, 4)}, 67, kHalf));

    const RollNoteRef n0{.measure = 0, .beat = 0, .note = 0};
    const RollNoteRef n1{.measure = 0, .beat = 1, .note = 0};
    const RollNoteRef n2{.measure = 0, .beat = 2, .note = 0};
    const RollNoteRef n3{.measure = 0, .beat = 3, .note = 0};
    const RollNoteRef n4{.measure = 0, .beat = 4, .note = 0};
    // Beat 5 is the quarter rest filling [1/2, 3/4).
    const RollNoteRef n5Attack{.measure = 0, .beat = 6, .note = 0};
    const RollNoteRef n5Cont{.measure = 1, .beat = 0, .note = 0};

    applyEntry(
        doc, setRollNoteTiming(doc.song(), n0, NoteTiming{.startOffset = 30, .playedLength = 300}));
    applyEntry(doc, setRollNoteTiming(doc.song(), n1, NoteTiming{.startOffset = -50}));
    applyEntry(doc, setRollNoteTiming(doc.song(), n5Attack, NoteTiming{.startOffset = 45}));

    // Invalid option validation.
    CHECK_THROWS_AS(
        quantizePlayedStarts(doc.song(), std::array{n0}, QuantizeOptions{.grid = Fraction(0)}),
        std::invalid_argument);
    CHECK_THROWS_AS(
        quantizePlayedStarts(doc.song(), std::array{n0}, QuantizeOptions{.grid = Fraction(-1, 16)}),
        std::invalid_argument);
    CHECK_THROWS_AS(
        quantizePlayedStarts(doc.song(), std::array{n0}, QuantizeOptions{.strength = -0.01}),
        std::invalid_argument);
    CHECK_THROWS_AS(
        quantizePlayedStarts(doc.song(), std::array{n0}, QuantizeOptions{.strength = 1.01}),
        std::invalid_argument);
    CHECK_THROWS_AS(
        quantizePlayedStarts(doc.song(), std::array{n0},
                             QuantizeOptions{.strength = std::numeric_limits<double>::quiet_NaN()}),
        std::invalid_argument);
    CHECK_THROWS_AS(
        quantizePlayedStarts(doc.song(), std::array{n0},
                             QuantizeOptions{.swing = std::numeric_limits<double>::infinity()}),
        std::invalid_argument);
    CHECK_THROWS_AS(
        quantizePlayedStarts(doc.song(), std::array{n0}, QuantizeOptions{.swing = -0.1}),
        std::invalid_argument);
    CHECK_THROWS_AS(quantizePlayedStarts(doc.song(), std::array{n0}, QuantizeOptions{.swing = 1.1}),
                    std::invalid_argument);

    // Empty refs and invalid-only refs.
    CHECK(quantizePlayedStarts(doc.song(), {}).command == nullptr);
    const RollNoteRef restRef{.measure = 0, .beat = 5, .note = 0};
    const RollNoteRef oobMeasure{.measure = 99, .beat = 0, .note = 0};
    CHECK(quantizePlayedStarts(doc.song(), std::array{restRef, oobMeasure}).refused ==
          Refusal::NothingAtCaret);

    // strength == 0 is a zero-copy no-op on valid refs, but still refuses invalid-only refs.
    CHECK(quantizePlayedStarts(doc.song(), std::array{n0}, QuantizeOptions{.strength = 0.0})
              .command == nullptr);
    CHECK(quantizePlayedStarts(doc.song(), std::array{restRef}, QuantizeOptions{.strength = 0.0})
              .refused == Refusal::NothingAtCaret);

    // Partial strength (0.5) on 16th grid (120 ticks): n0 (+30 -> +15), n1 (-50 -> -25).
    const Song beforePartial = doc.song();
    const SharedValue<Measure> untouchedM2 = doc.song().track(0).staff(0).sharedMeasure(2);
    const SharedValue<Measure> untouchedM1 = doc.song().track(0).staff(0).sharedMeasure(1);
    const std::vector<std::string> writtenSummaryBefore =
        beatSummary(doc.song().track(0).staff(0).measure(0).voices[0]);

    // Include restRef + continuation ref n5Cont to verify filtering & backward chain walk.
    const std::array partialRefs{restRef, n0, n1, n5Cont, n5Attack};
    applyEntry(doc,
               quantizePlayedStarts(doc.song(), partialRefs,
                                    QuantizeOptions{.grid = Fraction(1, 16), .strength = 0.5}),
               "Quantize played starts");
    {
        const Staff& staff = doc.song().track(0).staff(0);
        // Measure 1 (continuation only) and measure 2 remained shared!
        CHECK(staff.sharedMeasure(1).shares(untouchedM1));
        CHECK(staff.sharedMeasure(2).shares(untouchedM2));
        CHECK(beatSummary(staff.measure(0).voices[0]) == writtenSummaryBefore);

        CHECK(staff.measure(0).voices[0].beats[0].notes[0].effects.timing ==
              NoteTiming{.startOffset = 15, .playedLength = 300});
        CHECK(staff.measure(0).voices[0].beats[1].notes[0].effects.timing ==
              NoteTiming{.startOffset = -25});
        CHECK(staff.measure(0).voices[0].beats[6].notes[0].effects.timing ==
              NoteTiming{.startOffset = 23});
        CHECK(staff.measure(1).voices[0].beats[0].notes[0].effects.timing == NoteTiming{});
    }
    doc.undo();
    CHECK(doc.song() == beforePartial);
    doc.redo();
    CHECK(doc.song().track(0).staff(0).measure(0).voices[0].beats[0].notes[0].effects.timing ==
          NoteTiming{.startOffset = 15, .playedLength = 300});

    // Full strength (1.0) on 16th grid: snaps n0->0, n1->0, n2 (480->480 => 0), n3 (640->600 =>
    // -40), n4 (800->840 => +40), n5Attack->0. Note n0 keeps playedLength=300!
    const std::array allRefs{n0, n1, n2, n3, n4, n5Cont};
    applyEntry(doc,
               quantizePlayedStarts(doc.song(), allRefs,
                                    QuantizeOptions{.grid = Fraction(1, 16), .strength = 1.0}),
               "Quantize played starts");
    {
        const Voice& v0 = doc.song().track(0).staff(0).measure(0).voices[0];
        CHECK(beatSummary(v0) == writtenSummaryBefore);
        CHECK(v0.beats[0].notes[0].effects.timing ==
              NoteTiming{.startOffset = 0, .playedLength = 300});
        CHECK(v0.beats[1].notes[0].effects.timing == NoteTiming{});
        CHECK(v0.beats[2].notes[0].effects.timing == NoteTiming{});
        CHECK(v0.beats[3].notes[0].effects.timing == NoteTiming{.startOffset = -40});
        CHECK(v0.beats[4].notes[0].effects.timing == NoteTiming{.startOffset = 40});
        CHECK(v0.beats[6].notes[0].effects.timing == NoteTiming{});
    }

    // Already on grid -> zero-copy no-op!
    const std::size_t undoBeforeNoop = doc.undoCount();
    CHECK(quantizePlayedStarts(doc.song(), std::array{n0, n1, n5Attack},
                               QuantizeOptions{.grid = Fraction(1, 16), .strength = 1.0})
              .command == nullptr);
    CHECK(doc.undoCount() == undoBeforeNoop);

    // Unused variable check: make sure kSixteenth isn't unused — test 16th swing in measure 2!
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.measure = 2, .offset = Fraction(0)}, 60,
                                kSixteenth));
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.measure = 2, .offset = Fraction(1, 16)}, 62,
                                kSixteenth));
    const RollNoteRef m2n0{.measure = 2, .beat = 0, .note = 0};
    const RollNoteRef m2n1{.measure = 2, .beat = 1, .note = 0};
    applyEntry(doc, quantizePlayedStarts(
                        doc.song(), std::array{m2n0, m2n1},
                        QuantizeOptions{.grid = Fraction(1, 16), .strength = 1.0, .swing = 1.0}));
    CHECK(doc.song().track(0).staff(0).measure(2).voices[0].beats[0].notes[0].effects.timing ==
          NoteTiming{});
    CHECK(doc.song().track(0).staff(0).measure(2).voices[0].beats[1].notes[0].effects.timing ==
          NoteTiming{.startOffset = 40}); // 120/3 = +40 ticks for 2:1 16th swing
}

TEST_CASE("Piano roll: quantizePlayedStarts handles swing ratios, incomplete measure pairs, and "
          "startOffset clamping",
          "[core][piano-roll][timing]") {
    // 7/16 measure: 3 eighth-note grid slots (0, 1/8, 1/4) + 1/16 left.
    // Pair 0..1 (0..1/4) fits inside 7/16 (480 <= 840) -> k=1 swings.
    // Pair 2..3 (1/4..1/2) is cut by barline (960 > 840) -> k=3 stays straight!
    Song song = makeSong("piano", 2);
    song.measureHeader(0).timeSignature = TimeSignature(7, 16);
    Document doc(std::move(song));

    applyEntry(
        doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(0)}, 60, kEighth));
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(1, 8)}, 62,
                                kEighth));
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(1, 4)}, 64,
                                kEighth));
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(3, 8)}, 65,
                                Duration(NoteValue::Sixteenth)));

    const RollNoteRef b0{.measure = 0, .beat = 0, .note = 0};
    const RollNoteRef b1{.measure = 0, .beat = 1, .note = 0};
    const RollNoteRef b2{.measure = 0, .beat = 2, .note = 0};
    const RollNoteRef b3{.measure = 0, .beat = 3, .note = 0};
    const std::array refs{b0, b1, b2, b3};

    // swing = 0.0 keeps 50/50 (already on grid -> no-op).
    CHECK(quantizePlayedStarts(doc.song(), refs,
                               QuantizeOptions{.grid = Fraction(1, 8), .swing = 0.0})
              .command == nullptr);

    // swing = 0.5 -> b1 (k=1) shifts by 0.5 * 80 = +40 ticks; b0 (k=0), b2 (k=2), b3 (k=3, cut)
    // stay 0.
    applyEntry(doc, quantizePlayedStarts(doc.song(), refs,
                                         QuantizeOptions{.grid = Fraction(1, 8), .swing = 0.5}));
    {
        const Voice& v = doc.song().track(0).staff(0).measure(0).voices[0];
        CHECK(v.beats[0].notes[0].effects.timing.startOffset == 0);
        CHECK(v.beats[1].notes[0].effects.timing.startOffset == 40);
        CHECK(v.beats[2].notes[0].effects.timing.startOffset == 0);
        CHECK(v.beats[3].notes[0].effects.timing.startOffset == 0);
    }

    // swing = 1.0 -> b1 lands on 2:1 triplet feel (+80 ticks -> 320 ticks = swung(Eighth, 1/8,
    // 7/16)
    // * 1920), while b3 stays straight (0).
    applyEntry(doc, quantizePlayedStarts(doc.song(), refs,
                                         QuantizeOptions{.grid = Fraction(1, 8), .swing = 1.0}));
    {
        const Voice& v = doc.song().track(0).staff(0).measure(0).voices[0];
        CHECK(v.beats[1].notes[0].effects.timing.startOffset == 80);
        CHECK(v.beats[3].notes[0].effects.timing.startOffset == 0);
    }

    // Clamping at +-NoteTiming::kMaxStartOffset (+-7680):
    // Note at offset 0 with startOffset +7600 quantized to 5-whole grid -> target 9600 -> +7680.
    // Overfull measure note at offset 5 wholes (9600) with startOffset -7000 quantized to 4-whole
    // grid -> target 0 -> offset -9600 -> clamped to -7680.
    Song clampSong = makeSong("piano", 1);
    {
        Voice& v = clampSong.track(0).staff(0).measure(0).voices[0];
        v.beats.push_back(Beat{.duration = kWhole, .notes = {Note{.pitch = Pitch::fromMidi(60)}}});
        v.beats.push_back(Beat{.duration = Duration(NoteValue::DoubleWhole),
                               .notes = {Note{.pitch = Pitch::fromMidi(62)}}});
        v.beats.push_back(Beat{.duration = Duration(NoteValue::DoubleWhole),
                               .notes = {Note{.pitch = Pitch::fromMidi(64)}}});
        v.beats.push_back(Beat{.duration = kWhole, .notes = {Note{.pitch = Pitch::fromMidi(65)}}});
        v.beats[0].notes[0].effects.timing.startOffset = 7600;
        v.beats[3].notes[0].effects.timing.startOffset = -7000;
    }
    Document clampDoc(std::move(clampSong));
    applyEntry(clampDoc,
               quantizePlayedStarts(clampDoc.song(),
                                    std::array{RollNoteRef{.measure = 0, .beat = 0, .note = 0}},
                                    QuantizeOptions{.grid = Fraction(5, 1), .strength = 1.0}));
    CHECK(clampDoc.song()
              .track(0)
              .staff(0)
              .measure(0)
              .voices[0]
              .beats[0]
              .notes[0]
              .effects.timing.startOffset == NoteTiming::kMaxStartOffset);

    applyEntry(clampDoc,
               quantizePlayedStarts(clampDoc.song(),
                                    std::array{RollNoteRef{.measure = 0, .beat = 3, .note = 0}},
                                    QuantizeOptions{.grid = Fraction(4, 1), .strength = 1.0}));
    CHECK(clampDoc.song()
              .track(0)
              .staff(0)
              .measure(0)
              .voices[0]
              .beats[3]
              .notes[0]
              .effects.timing.startOffset == -NoteTiming::kMaxStartOffset);
}

TEST_CASE("Piano roll: humanizeRollNotes is deterministic, bounded, chain-aware, and undoable",
          "[core][piano-roll][timing][velocity]") {
    Document doc(makeSong("piano", 4));
    // Measure 0: three 8th notes with different VelocityModes:
    // beat 0: Dynamic (default), playedLength = 210
    // beat 1: Offset (-10)
    // beat 2: Value (100)
    // Measure 0 beat 3 (3/4) tied across barline into Measure 1 beat 0 (1/4) with Value (90).
    applyEntry(
        doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(0)}, 60, kEighth));
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(1, 8)}, 62,
                                kEighth));
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(1, 4)}, 64,
                                kEighth));
    applyEntry(
        doc, addRollNote(doc.song(), RollPlace{.measure = 0, .offset = Fraction(3, 4)}, 67, kHalf));

    const RollNoteRef r0{.measure = 0, .beat = 0, .note = 0};
    const RollNoteRef r1{.measure = 0, .beat = 1, .note = 0};
    const RollNoteRef r2{.measure = 0, .beat = 2, .note = 0};
    const RollNoteRef rTiedAttack{.measure = 0, .beat = 4, .note = 0};
    const RollNoteRef rTiedCont{.measure = 1, .beat = 0, .note = 0};

    applyEntry(doc, setRollNoteTiming(doc.song(), r0, NoteTiming{.playedLength = 210}));
    applyEntry(doc, setRollNoteVelocity(doc.song(), r1,
                                        NoteVelocity{.mode = VelocityMode::Offset, .value = -10}));
    applyEntry(doc, setRollNoteVelocity(doc.song(), r2,
                                        NoteVelocity{.mode = VelocityMode::Value, .value = 100}));
    applyEntry(doc, setRollNoteVelocity(doc.song(), rTiedAttack,
                                        NoteVelocity{.mode = VelocityMode::Value, .value = 90}));

    // Invalid options throw std::invalid_argument.
    CHECK_THROWS_AS(humanizeRollNotes(doc.song(), std::array{r0}, HumanizeOptions{.amount = -0.01}),
                    std::invalid_argument);
    CHECK_THROWS_AS(humanizeRollNotes(doc.song(), std::array{r0}, HumanizeOptions{.amount = 1.01}),
                    std::invalid_argument);
    CHECK_THROWS_AS(
        humanizeRollNotes(doc.song(), std::array{r0},
                          HumanizeOptions{.amount = std::numeric_limits<double>::quiet_NaN()}),
        std::invalid_argument);
    CHECK_THROWS_AS(
        humanizeRollNotes(doc.song(), std::array{r0}, HumanizeOptions{.maxTimingTicks = -1}),
        std::invalid_argument);
    CHECK_THROWS_AS(
        humanizeRollNotes(doc.song(), std::array{r0},
                          HumanizeOptions{.maxTimingTicks = NoteTiming::kMaxStartOffset + 1}),
        std::invalid_argument);
    CHECK_THROWS_AS(
        humanizeRollNotes(doc.song(), std::array{r0}, HumanizeOptions{.maxVelocityDelta = -1}),
        std::invalid_argument);
    CHECK_THROWS_AS(
        humanizeRollNotes(doc.song(), std::array{r0}, HumanizeOptions{.maxVelocityDelta = 128}),
        std::invalid_argument);

    // No-op & NothingAtCaret checks.
    CHECK(humanizeRollNotes(doc.song(), {}).command == nullptr);
    const RollNoteRef restRef{.measure = 0, .beat = 3, .note = 0};
    CHECK(humanizeRollNotes(doc.song(), std::array{restRef}).refused == Refusal::NothingAtCaret);
    CHECK(humanizeRollNotes(doc.song(), std::array{restRef}, HumanizeOptions{.amount = 0.0})
              .refused == Refusal::NothingAtCaret);
    CHECK(humanizeRollNotes(doc.song(), std::array{r0}, HumanizeOptions{.amount = 0.0}).command ==
          nullptr);
    CHECK(humanizeRollNotes(
              doc.song(), std::array{r0},
              HumanizeOptions{.amount = 0.5, .maxTimingTicks = 0, .maxVelocityDelta = 0})
              .command == nullptr);

    // Input ref order and tied-continuation refs must not change the output for equal seed.
    const HumanizeOptions opts{
        .amount = 0.5, .maxTimingTicks = 24, .maxVelocityDelta = 16, .seed = 42};
    const std::array forwardRefs{r0, r1, r2, rTiedAttack};
    const std::array reversedRefs{rTiedCont, r2, r1, r0, rTiedAttack};

    Document docA(doc.song());
    Document docB(doc.song());
    const SharedValue<Measure> untouchedM2 = docA.song().track(0).staff(0).sharedMeasure(2);
    const std::vector<std::string> writtenSummaryM0 =
        beatSummary(docA.song().track(0).staff(0).measure(0).voices[0]);
    const std::vector<std::string> writtenSummaryM1 =
        beatSummary(docA.song().track(0).staff(0).measure(1).voices[0]);

    applyEntry(docA, humanizeRollNotes(docA.song(), forwardRefs, opts), "Humanize notes");
    applyEntry(docB, humanizeRollNotes(docB.song(), reversedRefs, opts), "Humanize notes");
    CHECK(docA.song() == docB.song());
    CHECK(docA.song().track(0).staff(0).sharedMeasure(2).shares(untouchedM2));
    CHECK(beatSummary(docA.song().track(0).staff(0).measure(0).voices[0]) == writtenSummaryM0);
    CHECK(beatSummary(docA.song().track(0).staff(0).measure(1).voices[0]) == writtenSummaryM1);

    // Bounds check and mode behavior across notes.
    {
        const Staff& staff = docA.song().track(0).staff(0);
        const Note& n0 = staff.measure(0).voices[0].beats[0].notes[0];
        const Note& n1 = staff.measure(0).voices[0].beats[1].notes[0];
        const Note& n2 = staff.measure(0).voices[0].beats[2].notes[0];
        const Note& nTiedHead = staff.measure(0).voices[0].beats[4].notes[0];
        const Note& nTiedTail = staff.measure(1).voices[0].beats[0].notes[0];

        const int maxT = static_cast<int>(std::llround(opts.amount * opts.maxTimingTicks));
        const int maxV = static_cast<int>(std::llround(opts.amount * opts.maxVelocityDelta));
        CHECK(std::abs(n0.effects.timing.startOffset) <= maxT);
        CHECK(n0.effects.timing.playedLength == 210); // preserved
        CHECK(std::abs(n1.effects.timing.startOffset) <= maxT);
        CHECK(std::abs(n2.effects.timing.startOffset) <= maxT);
        CHECK(std::abs(nTiedHead.effects.timing.startOffset) <= maxT);
        CHECK(nTiedTail.effects.timing == NoteTiming{}); // continuation keeps default timing

        // Dynamic -> Offset (or Dynamic if delta==0)
        CHECK(std::abs(static_cast<int>(n0.effects.velocity.value)) <= maxV);
        if (n0.effects.velocity.value != 0) {
            CHECK(n0.effects.velocity.mode == VelocityMode::Offset);
        } else {
            CHECK(n0.effects.velocity.mode == VelocityMode::Dynamic);
        }

        // Offset (-10) shifted within [-10 - maxV, -10 + maxV]
        if (n1.effects.velocity.mode == VelocityMode::Dynamic) {
            CHECK(n1.effects.velocity.value == 0);
            CHECK(10 <= maxV);
        } else {
            CHECK(n1.effects.velocity.mode == VelocityMode::Offset);
            CHECK(std::abs(static_cast<int>(n1.effects.velocity.value) - (-10)) <= maxV);
        }

        // Value (100) shifted within [100 - maxV, 100 + maxV]
        CHECK(n2.effects.velocity.mode == VelocityMode::Value);
        CHECK(std::abs(static_cast<int>(n2.effects.velocity.value) - 100) <= maxV);

        // Tied chain shares identical velocity across attack and continuation!
        CHECK(nTiedHead.effects.velocity == nTiedTail.effects.velocity);
        CHECK(nTiedHead.effects.velocity.mode == VelocityMode::Value);
        CHECK(std::abs(static_cast<int>(nTiedHead.effects.velocity.value) - 90) <= maxV);
    }

    // Different seed produces different variation.
    Document docOtherSeed(doc.song());
    applyEntry(docOtherSeed, humanizeRollNotes(docOtherSeed.song(), forwardRefs,
                                               HumanizeOptions{.amount = 1.0,
                                                               .maxTimingTicks = 24,
                                                               .maxVelocityDelta = 16,
                                                               .seed = 999}));
    CHECK(docOtherSeed.song() != docA.song());

    // Single undo step and redo.
    const Song beforeUndo = docA.song();
    docA.undo();
    CHECK(docA.song() == doc.song());
    docA.redo();
    CHECK(docA.song() == beforeUndo);

    // Resetting timing and velocity returns notes back to written defaults.
    applyEntry(docA, setRollNoteTiming(docA.song(), r0, NoteTiming{.playedLength = 210}));
    applyEntry(docA, setRollNoteVelocity(docA.song(), r0, NoteVelocity{}));
    CHECK(docA.song().track(0).staff(0).measure(0).voices[0].beats[0].notes[0].effects.timing ==
          NoteTiming{.playedLength = 210});
    CHECK(docA.song().track(0).staff(0).measure(0).voices[0].beats[0].notes[0].effects.velocity ==
          NoteVelocity{});

    // Edge case: Offset normalizing to Dynamic when delta brings offset to 0, and Value clamping at
    // 1..127 + timing clamping at +-kMaxStartOffset.
    Document edgeDoc(makeSong("piano", 1));
    applyEntry(edgeDoc, addRollNote(edgeDoc.song(), RollPlace{.offset = Fraction(0)}, 60, kHalf));
    const RollNoteRef eRef{.measure = 0, .beat = 0, .note = 0};
    // Find a seed where deltaVel != 0 and deltaTicks != 0 so we also test clamping.
    applyEntry(edgeDoc,
               setRollNoteVelocity(edgeDoc.song(), eRef,
                                   NoteVelocity{.mode = VelocityMode::Value, .value = 127}));
    applyEntry(edgeDoc, setRollNoteTiming(edgeDoc.song(), eRef,
                                          NoteTiming{.startOffset = NoteTiming::kMaxStartOffset}));
    applyEntry(edgeDoc,
               humanizeRollNotes(edgeDoc.song(), std::array{eRef},
                                 HumanizeOptions{.amount = 1.0,
                                                 .maxTimingTicks = NoteTiming::kMaxStartOffset,
                                                 .maxVelocityDelta = 127,
                                                 .seed = 7}));
    const Note& edgeNote = edgeDoc.song().track(0).staff(0).measure(0).voices[0].beats[0].notes[0];
    CHECK(edgeNote.effects.timing.isValid());
    CHECK(edgeNote.effects.velocity.isValid());
    CHECK(edgeNote.effects.velocity.mode == VelocityMode::Value);
    CHECK(edgeNote.effects.velocity.value >= 1);
    CHECK(edgeNote.effects.velocity.value <= 127);

    // Offset -> Dynamic normalization check: set Offset to exact negation of seed 7's deltaVel
    // when starting from Dynamic, then re-run seed 7 with maxTimingTicks=0.
    Document normDoc(makeSong("piano", 1));
    applyEntry(normDoc, addRollNote(normDoc.song(), RollPlace{.offset = Fraction(0)}, 60, kHalf));
    const HumanizeOptions velOnly{
        .amount = 1.0, .maxTimingTicks = 0, .maxVelocityDelta = 30, .seed = 123};
    applyEntry(normDoc, humanizeRollNotes(normDoc.song(), std::array{eRef}, velOnly));
    const int appliedDelta = normDoc.song()
                                 .track(0)
                                 .staff(0)
                                 .measure(0)
                                 .voices[0]
                                 .beats[0]
                                 .notes[0]
                                 .effects.velocity.value;
    REQUIRE(appliedDelta != 0);
    // Reset to opposite Offset, then apply same seed -> must land back on Dynamic (value 0)!
    applyEntry(normDoc,
               setRollNoteVelocity(normDoc.song(), eRef,
                                   NoteVelocity{.mode = VelocityMode::Offset,
                                                .value = static_cast<std::int8_t>(-appliedDelta)}));
    applyEntry(normDoc, humanizeRollNotes(normDoc.song(), std::array{eRef}, velOnly));
    CHECK(
        normDoc.song().track(0).staff(0).measure(0).voices[0].beats[0].notes[0].effects.velocity ==
        NoteVelocity{});

    // Multi-track batch quantize & humanize commits as one undo step and keeps other measures
    // shared.
    Song multiSong = makeSong("piano", 2);
    multiSong.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    Document multiDoc(std::move(multiSong));
    applyEntry(multiDoc, addRollNote(multiDoc.song(),
                                     RollPlace{.track = 0, .measure = 0, .offset = Fraction(0)}, 60,
                                     kQuarter));
    applyEntry(multiDoc, addRollNote(multiDoc.song(),
                                     RollPlace{.track = 1, .measure = 0, .offset = Fraction(1, 8)},
                                     52, kQuarter));
    const RollNoteRef t0Note{.track = 0, .measure = 0, .beat = 0, .note = 0};
    const RollNoteRef t1Note{.track = 1, .measure = 0, .beat = 1, .note = 0};
    const Song beforeMultiHumanize = multiDoc.song();
    const SharedValue<Measure> t0UntouchedM1 = multiDoc.song().track(0).staff(0).sharedMeasure(1);
    const SharedValue<Measure> t1UntouchedM1 = multiDoc.song().track(1).staff(0).sharedMeasure(1);
    applyEntry(multiDoc,
               humanizeRollNotes(
                   multiDoc.song(), std::array{t1Note, t0Note},
                   HumanizeOptions{
                       .amount = 1.0, .maxTimingTicks = 24, .maxVelocityDelta = 16, .seed = 5}),
               "Humanize notes");
    CHECK(multiDoc.song().track(0).staff(0).sharedMeasure(1).shares(t0UntouchedM1));
    CHECK(multiDoc.song().track(1).staff(0).sharedMeasure(1).shares(t1UntouchedM1));
    applyEntry(multiDoc,
               quantizePlayedStarts(multiDoc.song(), std::array{t0Note, t1Note},
                                    QuantizeOptions{.grid = Fraction(1, 8), .strength = 1.0}),
               "Quantize played starts");
    CHECK(multiDoc.song()
              .track(0)
              .staff(0)
              .measure(0)
              .voices[0]
              .beats[0]
              .notes[0]
              .effects.timing.startOffset == 0);
    CHECK(multiDoc.song()
              .track(1)
              .staff(0)
              .measure(0)
              .voices[0]
              .beats[1]
              .notes[0]
              .effects.timing.startOffset == 0);
    multiDoc.undo();
    multiDoc.undo();
    CHECK(multiDoc.song() == beforeMultiHumanize);
}

TEST_CASE(
    "Piano roll: moveRollNote guards natural harmonic frets and preserves ties, undo, and redo",
    "[core][piano-roll][harmonic]") {
    Document doc(makeSong("electric-guitar", 3));
    // String 4 open = D3 (50). Place D4 (62) at fret 12 and mark as natural harmonic.
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.offset = Fraction(0)}, 62, kQuarter, 4));
    applyEntry(doc, setHarmonic(doc.song(), Caret{.beat = 0, .string = 4}, HarmonicKind::Natural));
    REQUIRE(doc.song().track(0).staff(0).measure(0).voices[0].beats[0].notes[0].effects.harmonic ==
            Harmonic{.kind = HarmonicKind::Natural, .fretTenths = 120});

    const RollNoteRef ref0{.measure = 0, .beat = 0, .note = 0};
    const Song beforeRefusal = doc.song();
    const std::size_t undoBefore = doc.undoCount();

    // Moving to frets without a natural harmonic node (fret 6 = 56, fret 1 = 51, fret 0 = 50)
    // refuses NoNaturalHarmonic and leaves the song untouched.
    for (const int badMidi : {56, 51, 50}) {
        const Entry refused = moveRollNote(doc.song(), ref0, 0, Fraction(1, 4), badMidi);
        CHECK(refused.command == nullptr);
        CHECK(refused.refused == Refusal::NoNaturalHarmonic);
        CHECK(doc.song() == beforeRefusal);
        CHECK(doc.undoCount() == undoBefore);
    }

    // Moving to fret 7 (A3 = 57) succeeds and updates fretTenths to 70.
    applyEntry(doc, moveRollNote(doc.song(), ref0, 0, Fraction(1, 4), 57), "Move note");
    {
        const Voice& v0 = doc.song().track(0).staff(0).measure(0).voices[0];
        REQUIRE(v0.beats.size() == 2);
        const Note& moved = v0.beats[1].notes[0];
        CHECK(moved.position == FretPosition{.string = 4, .fret = 7});
        CHECK(moved.effects.harmonic == Harmonic{.kind = HarmonicKind::Natural, .fretTenths = 70});
    }
    const Song afterFret7 = doc.song();

    // Moving to fret 5 (G3 = 55) succeeds and updates fretTenths to 50.
    const RollNoteRef refAtQuarter{.measure = 0, .beat = 1, .note = 0};
    applyEntry(doc, moveRollNote(doc.song(), refAtQuarter, 0, Fraction(1, 2), 55), "Move note");
    {
        const Voice& v0 = doc.song().track(0).staff(0).measure(0).voices[0];
        REQUIRE(v0.beats.size() == 3);
        const Note& moved = v0.beats[2].notes[0];
        CHECK(moved.position == FretPosition{.string = 4, .fret = 5});
        CHECK(moved.effects.harmonic == Harmonic{.kind = HarmonicKind::Natural, .fretTenths = 50});
    }
    const Song afterFret5 = doc.song();

    // Undo and redo stay intact.
    doc.undo();
    CHECK(doc.song() == afterFret7);
    doc.undo();
    CHECK(doc.song() == beforeRefusal);
    doc.redo();
    CHECK(doc.song() == afterFret7);
    doc.redo();
    CHECK(doc.song() == afterFret5);

    // Artificial harmonic is not restricted to natural harmonic nodes.
    Document artDoc(makeSong("electric-guitar", 1));
    applyEntry(artDoc,
               addRollNote(artDoc.song(), RollPlace{.offset = Fraction(0)}, 62, kQuarter, 4));
    applyEntry(artDoc,
               setHarmonic(artDoc.song(), Caret{.beat = 0, .string = 4}, HarmonicKind::Artificial));
    applyEntry(
        artDoc,
        moveRollNote(artDoc.song(), RollNoteRef{.beat = 0, .note = 0}, 0, Fraction(1, 4), 51),
        "Move note");
    {
        const Note& artNote =
            artDoc.song().track(0).staff(0).measure(0).voices[0].beats[1].notes[0];
        CHECK(artNote.position == FretPosition{.string = 4, .fret = 1});
        CHECK(artNote.effects.harmonic ==
              Harmonic{.kind = HarmonicKind::Artificial, .fretTenths = 120});
    }

    // Fallback string choice prefers a harmonic fret when preferred string cannot reach.
    Document fallbackDoc(makeSong("electric-guitar", 1));
    applyEntry(fallbackDoc,
               addRollNote(fallbackDoc.song(), RollPlace{.offset = Fraction(0)}, 76, kQuarter, 1));
    applyEntry(fallbackDoc, setHarmonic(fallbackDoc.song(), Caret{.beat = 0, .string = 1},
                                        HarmonicKind::Natural));
    // C4 (60) is unreachable on string 1 (E4 = 64); string 2 fret 1 has no harmonic,
    // while string 3 (G3 = 55) fret 5 does.
    applyEntry(
        fallbackDoc,
        moveRollNote(fallbackDoc.song(), RollNoteRef{.beat = 0, .note = 0}, 0, Fraction(1, 4), 60),
        "Move note");
    {
        const Note& moved =
            fallbackDoc.song().track(0).staff(0).measure(0).voices[0].beats[1].notes[0];
        CHECK(moved.position == FretPosition{.string = 3, .fret = 5});
        CHECK(moved.effects.harmonic == Harmonic{.kind = HarmonicKind::Natural, .fretTenths = 50});
    }

    // Moving onto an existing matching note at a non-harmonic fret still refuses.
    Document dupDoc(makeSong("electric-guitar", 1));
    applyEntry(dupDoc,
               addRollNote(dupDoc.song(), RollPlace{.offset = Fraction(0)}, 51, kQuarter, 4));
    applyEntry(dupDoc,
               addRollNote(dupDoc.song(), RollPlace{.offset = Fraction(1, 4)}, 62, kQuarter, 4));
    applyEntry(dupDoc,
               setHarmonic(dupDoc.song(), Caret{.beat = 1, .string = 4}, HarmonicKind::Natural));
    const Song beforeDupRefusal = dupDoc.song();
    const Entry dupRefused =
        moveRollNote(dupDoc.song(), RollNoteRef{.beat = 1, .note = 0}, 0, Fraction(0), 51);
    CHECK(dupRefused.command == nullptr);
    CHECK(dupRefused.refused == Refusal::NoNaturalHarmonic);
    CHECK(dupDoc.song() == beforeDupRefusal);

    // Cross-barline tied natural harmonic: refused moves keep tie chain intact; valid moves
    // preserve tie and update fretTenths across both slices, with clean undo/redo.
    Document tieDoc(makeSong("electric-guitar", 3));
    applyEntry(tieDoc, addRollNote(tieDoc.song(), RollPlace{.measure = 0, .offset = Fraction(3, 4)},
                                   62, kHalf, 4));
    applyEntry(tieDoc, setHarmonic(tieDoc.song(), Caret{.measure = 0, .beat = 1, .string = 4},
                                   HarmonicKind::Natural));
    // Propagate natural harmonic onto the tied continuation as toggleEffect/tie does.
    tieDoc.execute(setHarmonic(tieDoc.song(), Caret{.measure = 1, .beat = 0, .string = 4},
                               HarmonicKind::Natural)
                       .command);
    const Song beforeTieMove = tieDoc.song();

    const RollNoteRef tieAttack{.measure = 0, .beat = 1, .note = 0};
    for (const int badMidi : {56, 51}) {
        const Entry refused = moveRollNote(tieDoc.song(), tieAttack, 1, Fraction(3, 4), badMidi);
        CHECK(refused.command == nullptr);
        CHECK(refused.refused == Refusal::NoNaturalHarmonic);
        CHECK(tieDoc.song() == beforeTieMove);
    }

    applyEntry(tieDoc, moveRollNote(tieDoc.song(), tieAttack, 1, Fraction(3, 4), 57), "Move note");
    {
        const Staff& staff = tieDoc.song().track(0).staff(0);
        REQUIRE(staff.measure(1).voices[0].beats.size() == 2);
        REQUIRE(staff.measure(2).voices[0].beats.size() == 1);
        const Note& movedAttack = staff.measure(1).voices[0].beats[1].notes[0];
        const Note& movedCont = staff.measure(2).voices[0].beats[0].notes[0];
        CHECK(movedAttack.position == FretPosition{.string = 4, .fret = 7});
        CHECK_FALSE(movedAttack.effects.tiedFromPrevious);
        CHECK(movedAttack.effects.harmonic ==
              Harmonic{.kind = HarmonicKind::Natural, .fretTenths = 70});
        CHECK(movedCont.position == FretPosition{.string = 4, .fret = 7});
        CHECK(movedCont.effects.tiedFromPrevious);
        CHECK(movedCont.effects.harmonic ==
              Harmonic{.kind = HarmonicKind::Natural, .fretTenths = 70});
    }
    const Song afterTieMove = tieDoc.song();
    tieDoc.undo();
    CHECK(tieDoc.song() == beforeTieMove);
    tieDoc.redo();
    CHECK(tieDoc.song() == afterTieMove);
}

TEST_CASE("Piano roll: moving a beat whole keeps strum, whammy bar, text, lyrics, and undo",
          "[core][piano-roll][nothing-lost]") {
    Document doc(makeSong("electric-guitar", 2));
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.offset = Fraction(0)}, 64, kQuarter, 1));
    {
        Song edited = doc.song();
        Beat& b0 = edited.track(0).staff(0).measure(0).voices[0].beats[0];
        b0.effects.strum = Strum::Down;
        b0.effects.whammyBar = whammyCurve(BendForm::BendRelease, -200);
        b0.effects.pickStroke = PickStroke::Up;
        b0.effects.tremoloPicking = NoteValue::Sixteenth;
        b0.text = SharedOptional(std::string("Dive"));
        b0.lyrics = SharedOptional(std::vector<Syllable>{Syllable{.text = "ah", .hyphen = true}});
        b0.chord = SharedOptional(ChordSymbol{.name = "Em"});
        b0.graces.push_back(
            Grace{.duration = kEighth, .notes = {Note{.pitch = Pitch::fromMidi(62)}}});
        b0.notes[0].effects.fingering = Finger::Index;
        b0.notes[0].effects.accent = Accent::Marcato;
        b0.notes[0].effects.vibrato = Vibrato::Slight;
        doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 0, edited.track(0).staff(0).measure(0),
                                                     "Set beat metadata"));
    }
    const Song original = doc.song();
    const RollNoteRef ref0{.measure = 0, .beat = 0, .note = 0};

    // Moving the single-note beat in time and pitch moves all beat metadata and clears the rest.
    applyEntry(doc, moveRollNote(doc.song(), ref0, 0, Fraction(1, 4), 67), "Move note");
    {
        const Voice& v0 = doc.song().track(0).staff(0).measure(0).voices[0];
        REQUIRE(v0.beats.size() >= 2);
        const Beat& vacated = v0.beats[0];
        CHECK(vacated.isRest());
        CHECK(vacated.effects.strum == Strum::None);
        CHECK(vacated.effects.whammyBar.isEmpty());
        CHECK_FALSE(vacated.effects.tremoloPicking.has_value());
        CHECK_FALSE(vacated.text);
        CHECK_FALSE(vacated.lyrics);
        CHECK_FALSE(vacated.chord);
        CHECK(vacated.graces.empty());

        const Beat& moved = v0.beats[1];
        CHECK(moved.effects.strum == Strum::Down);
        CHECK_FALSE(moved.effects.whammyBar.isEmpty());
        CHECK(moved.effects.pickStroke == PickStroke::Up);
        CHECK(moved.effects.tremoloPicking == NoteValue::Sixteenth);
        REQUIRE(moved.text);
        CHECK(*moved.text == "Dive");
        REQUIRE(moved.lyrics);
        REQUIRE(moved.lyrics->size() == 1);
        CHECK((*moved.lyrics)[0].text == "ah");
        CHECK((*moved.lyrics)[0].hyphen);
        REQUIRE(moved.chord);
        CHECK(moved.chord->name == "Em");
        CHECK(moved.graces.size() == 1);
        CHECK(moved.notes[0].pitch.midiNumber() == 67);
        CHECK(moved.notes[0].effects.fingering == Finger::Index);
        CHECK(moved.notes[0].effects.accent == Accent::Marcato);
        CHECK(moved.notes[0].effects.vibrato == Vibrato::Slight);
    }

    // Repitching in place preserves beat metadata too.
    const Song afterTimeMove = doc.song();
    applyEntry(doc,
               moveRollNote(doc.song(), RollNoteRef{.measure = 0, .beat = 1, .note = 0}, 0,
                            Fraction(1, 4), 69),
               "Move note");
    {
        const Beat& repitched = doc.song().track(0).staff(0).measure(0).voices[0].beats[1];
        CHECK(repitched.effects.strum == Strum::Down);
        CHECK_FALSE(repitched.effects.whammyBar.isEmpty());
        REQUIRE(repitched.text);
        CHECK(*repitched.text == "Dive");
        REQUIRE(repitched.lyrics);
        CHECK((*repitched.lyrics)[0].text == "ah");
        CHECK(repitched.notes[0].pitch.midiNumber() == 69);
    }

    doc.undo();
    CHECK(doc.song() == afterTimeMove);
    doc.undo();
    CHECK(doc.song() == original);

    // Moving one note out of a chord leaves the chord's beat metadata on the source beat.
    Document chordDoc(makeSong("electric-guitar", 1));
    applyEntry(chordDoc,
               addRollNote(chordDoc.song(), RollPlace{.offset = Fraction(0)}, 64, kQuarter, 1));
    applyEntry(chordDoc,
               addRollNote(chordDoc.song(), RollPlace{.offset = Fraction(0)}, 59, kQuarter, 2));
    {
        Song edited = chordDoc.song();
        Beat& b0 = edited.track(0).staff(0).measure(0).voices[0].beats[0];
        b0.effects.strum = Strum::Up;
        b0.text = SharedOptional(std::string("Ring"));
        chordDoc.execute(std::make_unique<ReplaceMeasure>(
            0, 0, 0, edited.track(0).staff(0).measure(0), "Set chord metadata"));
    }
    applyEntry(chordDoc,
               moveRollNote(chordDoc.song(), RollNoteRef{.measure = 0, .beat = 0, .note = 0}, 0,
                            Fraction(1, 4), 64),
               "Move note");
    {
        const Voice& v0 = chordDoc.song().track(0).staff(0).measure(0).voices[0];
        REQUIRE(v0.beats.size() >= 2);
        CHECK(v0.beats[0].effects.strum == Strum::Up);
        REQUIRE(v0.beats[0].text);
        CHECK(*v0.beats[0].text == "Ring");
        CHECK(v0.beats[1].effects.strum == Strum::None);
        CHECK_FALSE(v0.beats[1].text);
    }

    // Lengthening a natural harmonic across a tuning change onto a non-harmonic fret refuses
    // cleanly.
    Document tuningHarmDoc(makeSong("electric-guitar", 2));
    applyEntry(tuningHarmDoc,
               addRollNote(tuningHarmDoc.song(), RollPlace{.measure = 0, .offset = Fraction(3, 4)},
                           62, kQuarter, 4));
    applyEntry(tuningHarmDoc,
               setHarmonic(tuningHarmDoc.song(), Caret{.measure = 0, .beat = 1, .string = 4},
                           HarmonicKind::Natural));
    {
        Song edited = tuningHarmDoc.song();
        // Raise string 4 from D3 (50) to G#3 (56) so D4 (62) becomes fret 6 (no harmonic node).
        const Tuning raisedString4{Pitch(Step::E, 0, 4), Pitch(Step::B, 0, 3),
                                   Pitch(Step::G, 0, 3), Pitch(Step::G, 1, 3),
                                   Pitch(Step::A, 0, 2), Pitch(Step::E, 0, 2)};
        edited.track(0).staff(0).measure(1).tuning = SharedOptional(raisedString4);
        tuningHarmDoc.execute(std::make_unique<ReplaceMeasure>(
            0, 0, 1, edited.track(0).staff(0).measure(1), "Raise string 4"));
    }
    const Song beforeBadResize = tuningHarmDoc.song();
    const Entry badResize = resizeRollNote(
        tuningHarmDoc.song(), RollNoteRef{.measure = 0, .beat = 1, .note = 0}, Fraction(1, 2));
    CHECK(badResize.command == nullptr);
    CHECK(badResize.refused == Refusal::NoNaturalHarmonic);
    CHECK(tuningHarmDoc.song() == beforeBadResize);
}

TEST_CASE("Piano roll: a text where a moved beat lands stays before the one it brings",
          "[core][piano-roll][nothing-lost]") {
    Document doc(makeSong("electric-guitar", 1));
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.offset = Fraction(0)}, 64, kQuarter, 1));
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.offset = Fraction(1, 2)}, 59, kQuarter, 2));
    const RollNoteRef first{.measure = 0, .beat = 0, .note = 0};
    {
        Song edited = doc.song();
        std::vector<Beat>& beats = edited.track(0).staff(0).measure(0).voices[0].beats;
        REQUIRE(beats.size() >= 3);
        REQUIRE(beats[1].isRest());
        beats[0].text = SharedOptional(std::string("Solo"));
        beats[1].text = SharedOptional(std::string("Softly"));
        beats[2].text = SharedOptional(std::string("Ring"));
        doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 0, edited.track(0).staff(0).measure(0),
                                                     "Set texts"));
    }
    const Song written = doc.song();

    SECTION("on a rest") {
        applyEntry(doc, moveRollNote(doc.song(), first, 0, Fraction(1, 4), 64), "Move note");
        const Beat& landed = doc.song().track(0).staff(0).measure(0).voices[0].beats[1];
        REQUIRE(landed.text);
        CHECK(*landed.text == "Softly Solo");
    }
    SECTION("on a chord") {
        applyEntry(doc, moveRollNote(doc.song(), first, 0, Fraction(1, 2), 64), "Move note");
        const Beat& landed = doc.song().track(0).staff(0).measure(0).voices[0].beats[2];
        REQUIRE(landed.text);
        CHECK(*landed.text == "Ring Solo");
    }
    doc.undo();
    CHECK(doc.song() == written);
}

TEST_CASE("Piano roll: a drum on a key of the kit's own keeps how it is written",
          "[core][piano-roll][percussion]") {
    Document doc(makeSong("drum-kit", 1));
    const Caret hat = applyEntry(
        doc, addRollNote(doc.song(), RollPlace{.offset = Fraction(0)}, 99, kQuarter, {}, 92));
    const auto note = [&doc](std::size_t beat = 0) {
        return doc.song().track(0).staff(0).measure(0).voices[0].beats.at(beat).notes.at(0);
    };
    CHECK(note().pitch.midiNumber() == 99);
    CHECK(drumId(note()) == 92);
    CHECK(hat.string == drumLane(drumNote(42)));

    // Along the song it stays the stroke it is; to another key it is written as that one.
    DrumKeys strokes{};
    strokes[17] = 42;
    const RollNoteRef first{};
    const auto move = [&](const RollNoteRef& ref, const Fraction& by, int key) {
        NoteGroupEdit edit =
            moveNotesAcross(doc.song(), std::span(&ref, 1), by,
                            key - noteAt(doc.song(), ref)->pitch.midiNumber(), 0, strokes);
        REQUIRE(edit.command);
        const int lane = edit.notes.front().string;
        doc.execute(std::move(edit.command));
        return lane;
    };
    move(first, Fraction(1, 4), 99);
    CHECK(drumId(note(1)) == 92);
    const RollNoteRef second{.beat = 1};
    CHECK(move(second, Fraction(0), 17) == drumLane(drumNote(42)));
    CHECK(note(1).pitch.midiNumber() == 17);
    CHECK(drumId(note(1)) == 42);
    CHECK(move(second, Fraction(-1, 4), 38) == drumLane(drumNote(38)));
    CHECK(note() == [] {
        Note plain = drumNote(38);
        return plain;
    }());
}

TEST_CASE("Piano roll: hi-hats are opened together and the score's sign follows",
          "[core][piano-roll][percussion]") {
    Document doc(makeSong("drum-kit", 1));
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.offset = Fraction(0)}, 42, kQuarter, {},
                                kDrumByPedal));
    applyEntry(doc, addRollNote(doc.song(), RollPlace{.offset = Fraction(1, 4)}, 38, kQuarter));
    const auto note = [&doc](std::size_t beat) {
        return doc.song().track(0).staff(0).measure(0).voices[0].beats.at(beat).notes.at(0);
    };
    CHECK(hatPedalOf(note(0)) == 96);
    const RollNoteRef hat{};
    const RollNoteRef snare{.beat = 1};
    const std::array<std::pair<RollNoteRef, HatPedal>, 2> opened{
        {{hat, HatPedal{10}}, {snare, HatPedal{10}}}};
    CHECK(applyEntry(doc, setRollHatPedals(doc.song(), opened)).string == drumLane(drumNote(46)));
    CHECK(note(0).pitch.midiNumber() == 42);
    CHECK(drumId(note(0)) == 46);
    CHECK(note(1) == drumNote(38));
    CHECK(doc.lastChanges() == Changes{.notation = true, .sound = true});

    // At the caret too, which stays on the hat as it goes to another line.
    const Caret shut =
        applyEntry(doc, setHatPedal(doc.song(), {.string = drumLane(drumNote(46))}, HatPedal{120}));
    CHECK(shut.string == drumLane(drumNote(42)));
    CHECK(drumId(note(0)) == 42);
    CHECK(applyEntry(doc, setHatPedal(doc.song(), shut, HatPedal{0})).string ==
          drumLane(drumNote(46)));

    // A sign chosen in the score puts the pedal where that sign has it.
    applyEntry(doc, enterDrum(doc.song(), {.string = drumLane(note(0))}, kQuarter, 92, false));
    CHECK(note(0).pitch.midiNumber() == 42);
    CHECK(hatPedalOf(note(0)) == 48);
    const std::array<std::pair<RollNoteRef, HatPedal>, 1> plain{{{hat, HatPedal{}}}};
    applyEntry(doc, setRollHatPedals(doc.song(), plain));
    CHECK(note(0) == drumNote(92));
}
