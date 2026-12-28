// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/fretting.hpp>
#include <ghostnote/core/validation.hpp>

#include "hand_model.hpp"
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

using ghostnote::core::Beat;
using ghostnote::core::BendCurve;
using ghostnote::core::chooseFrets;
using ghostnote::core::Document;
using ghostnote::core::Duration;
using ghostnote::core::findInstrumentPreset;
using ghostnote::core::Finger;
using ghostnote::core::FretPosition;
using ghostnote::core::Fretting;
using ghostnote::core::FrettingResult;
using ghostnote::core::Grace;
using ghostnote::core::HandMoves;
using ghostnote::core::HarmonicKind;
using ghostnote::core::MeasureRepeat;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::SharedOptional;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::core::Tuplet;
using ghostnote::core::validate;

namespace {

FretPosition at(int string, int fret) {
    return {.string = static_cast<std::int8_t>(string), .fret = static_cast<std::int8_t>(fret)};
}

// A guitar in standard tuning (string 1 E4 to string 6 E2) and a flute, with
// `measures` measures of 4/4.
Song guitar(std::size_t measures) {
    Song song;
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    song.addTrack(Track::fromPreset(*findInstrumentPreset("flute")));
    song.appendMeasures(measures);
    return song;
}

Staff& staffOf(Song& song) {
    return song.track(0).staff(0);
}

// Adds to voice `voice` of measure `measure` a beat of `value` with a note at
// each (string, fret); returns the beat.
Beat& play(Song& song, std::size_t measure, const std::vector<FretPosition>& notes,
           NoteValue value = NoteValue::Quarter, std::size_t voice = 0) {
    Beat beat{.duration = Duration(value)};
    for (const FretPosition& note : notes) {
        beat.notes.push_back(staffOf(song).frettedNote(note.string, note.fret));
    }
    auto& beats = staffOf(song).measure(measure).voices[voice].beats;
    beats.push_back(std::move(beat));
    return beats.back();
}

// Each note's position in a measure's voice, beat by beat.
std::vector<FretPosition> positions(const Song& song, std::size_t measure, std::size_t voice = 0) {
    std::vector<FretPosition> result;
    for (const Beat& beat : song.track(0).staff(0).measure(measure).voices[voice].beats) {
        for (const Note& note : beat.notes) {
            result.push_back(note.position.value());
        }
    }
    return result;
}

// Whether every fretted note of a measure sounds its pitch where it is.
bool soundsTrue(const Song& song, std::size_t measure) {
    const Staff& staff = song.track(0).staff(0);
    for (const auto& voice : staff.measure(measure).voices) {
        for (const Beat& beat : voice.beats) {
            for (const Note& note : beat.notes) {
                if (staff.tuning()->midiAt(note.position->string, note.position->fret) !=
                    note.pitch.midiNumber()) {
                    return false;
                }
            }
        }
    }
    return true;
}

Document fretted(const Song& song, const Fretting& what = {}) {
    Document doc{Song(song)};
    FrettingResult result = chooseFrets(doc.song(), what);
    REQUIRE(result.command);
    doc.execute(std::move(result.command));
    return doc;
}

} // namespace

TEST_CASE("Fretting brings a note the hand would jump to back to where the hand is",
          "[core][fretting]") {
    // G3 written at the 15th fret, then A3, B3 and C4 in the open position.
    Song song = guitar(1);
    play(song, 0, {at(6, 15)});
    play(song, 0, {at(3, 2)});
    play(song, 0, {at(2, 0)});
    play(song, 0, {at(2, 1)});

    const FrettingResult result = chooseFrets(song, {});
    CHECK(result.before == HandMoves{.shifts = 1, .frets = 10, .stretches = 0});
    CHECK(result.after == HandMoves{});
    REQUIRE(result.moves.size() == 1);
    CHECK(result.moves[0].measure == 0);
    CHECK(result.moves[0].beat == 0);
    CHECK(result.moves[0].from == at(6, 15));
    CHECK(result.moves[0].to == at(3, 0)); // the open G string

    Document doc = fretted(song);
    CHECK(positions(doc.song(), 0) ==
          std::vector<FretPosition>{at(3, 0), at(3, 2), at(2, 0), at(2, 1)});
    CHECK(soundsTrue(doc.song(), 0));
    CHECK(doc.undoName() == "Choose strings and frets");
    CHECK(doc.undoCount() == 1);
    doc.undo();
    CHECK(doc.song() == song);
}

TEST_CASE("Fretting leaves a passage the hand plays without shifting as it is",
          "[core][fretting]") {
    Song song = guitar(1);
    play(song, 0, {at(3, 2)});
    play(song, 0, {at(2, 0)});
    play(song, 0, {at(2, 1)});
    play(song, 0, {at(2, 3)});

    const FrettingResult result = chooseFrets(song, {});
    CHECK_FALSE(result.command);
    CHECK(result.moves.empty());
    CHECK(result.before == result.after);
    CHECK(result.after == HandMoves{});
}

TEST_CASE("Fretting puts a chord's notes on strings of their own within the hand's reach",
          "[core][fretting]") {
    // C4 at the 15th fret of the A string, E4 open, G4 at the 8th fret of the B
    // string: seven frets apart.
    Song song = guitar(1);
    play(song, 0, {at(5, 15), at(1, 0), at(2, 8)}, NoteValue::Whole);

    const FrettingResult result = chooseFrets(song, {});
    CHECK(result.before.stretches == 1);
    CHECK(result.after.stretches == 0);
    Document doc = fretted(song);
    const std::vector<FretPosition> chord = positions(doc.song(), 0);
    REQUIRE(chord.size() == 3);
    CHECK(chord[0].string != chord[1].string);
    CHECK(chord[0].string != chord[2].string);
    CHECK(chord[1].string != chord[2].string);
    int low = 99;
    int high = 0;
    for (const FretPosition& note : chord) {
        if (note.fret > 0) {
            low = std::min(low, static_cast<int>(note.fret));
            high = std::max(high, static_cast<int>(note.fret));
        }
    }
    CHECK(high - low <= 3);
    CHECK(soundsTrue(doc.song(), 0));
}

TEST_CASE("Fretting joins a passage to the measures on either side", "[core][fretting]") {
    // Measures 1 and 3 round the 10th fret; measure 2's F4s at the 1st fret.
    Song song = guitar(3);
    for (const int fret : {9, 10, 12, 10}) {
        play(song, 0, {at(1, fret)});
    }
    for (int i = 0; i < 4; ++i) {
        play(song, 1, {at(1, 1)});
    }
    for (const int fret : {12, 10, 9, 12}) {
        play(song, 2, {at(1, fret)});
    }

    Document doc = fretted(song, {.first = 1, .count = 1});
    CHECK(positions(doc.song(), 1) ==
          std::vector<FretPosition>{at(3, 10), at(3, 10), at(3, 10), at(3, 10)});
    // The measures round it stay as they are.
    CHECK(positions(doc.song(), 0) == positions(song, 0));
    CHECK(positions(doc.song(), 2) == positions(song, 2));
}

TEST_CASE("Fretting keeps tied notes on one string", "[core][fretting]") {
    // A3 and B3 open, then E4 at the 14th fret of the D string, tied over the
    // bar line.
    Song song = guitar(2);
    play(song, 0, {at(3, 2)});
    play(song, 0, {at(2, 0)});
    play(song, 0, {at(4, 14)}, NoteValue::Half);
    play(song, 1, {at(4, 14)}, NoteValue::Whole).notes[0].effects.tiedFromPrevious = true;

    SECTION("both in the measures move together") {
        Document doc = fretted(song);
        const FretPosition tied = positions(doc.song(), 0)[2];
        CHECK(tied != at(4, 14));
        CHECK(positions(doc.song(), 1) == std::vector<FretPosition>{tied});
    }

    SECTION("one tied from a note outside the measures keeps its place") {
        const FrettingResult result = chooseFrets(song, {.first = 1, .count = 1});
        CHECK_FALSE(result.command);
    }
}

TEST_CASE("Fretting keeps a tie held over measure repeats or a change of tuning",
          "[core][fretting]") {
    // G3 on the A string beside notes low on the neck, held into the last measure.
    const std::vector<std::vector<FretPosition>> low{{at(2, 1)}, {at(1, 0)}, {at(1, 3)}};
    Song song;
    std::vector<Fretting> ranges;
    SECTION("over one, from a note struck") {
        song = guitar(3);
        for (const auto& notes : low) {
            play(song, 0, notes);
        }
        play(song, 0, {at(5, 10)});
        staffOf(song).measure(1).repeat = MeasureRepeat::One;
        ranges = {Fretting{.first = 0, .count = 1}, Fretting{.first = 2, .count = 1}, Fretting{}};
    }
    SECTION("over two, the note struck far from the measures") {
        song = guitar(4);
        play(song, 0, {at(5, 10)}, NoteValue::Whole);
        staffOf(song).measure(1).repeat = MeasureRepeat::One;
        staffOf(song).measure(2).repeat = MeasureRepeat::One;
        ranges = {Fretting{.first = 3, .count = 1}, Fretting{}};
    }
    SECTION("into another tuning") {
        song = guitar(2);
        for (const auto& notes : low) {
            play(song, 0, notes);
        }
        play(song, 0, {at(5, 10)});
        staffOf(song).measure(1).tuning = SharedOptional<Tuning>(*Tuning::preset("guitar-drop-d"));
        ranges = {Fretting{.first = 0, .count = 1}, Fretting{.first = 1, .count = 1}, Fretting{}};
    }
    const std::size_t last = song.measureCount() - 1;
    play(song, last, {at(5, 10)}).notes[0].effects.tiedFromPrevious = true;
    for (const auto& notes : low) {
        play(song, last, notes);
    }
    REQUIRE(validate(song).empty());
    for (const Fretting& range : ranges) {
        INFO("measures " << range.first << " on, " << range.count);
        Document doc{Song(song)};
        if (FrettingResult result = chooseFrets(doc.song(), range); result.command) {
            doc.execute(std::move(result.command));
        }
        CHECK(validate(doc.song()).empty());
        CHECK(positions(doc.song(), 0).back() == at(5, 10));
        CHECK(positions(doc.song(), last).front() == at(5, 10));
    }
}

TEST_CASE("Fretting keeps a hammer-on on its note's string", "[core][fretting]") {
    // A3, then B3 hammered on from it, written at the 19th fret.
    Song song = guitar(1);
    play(song, 0, {at(3, 2)});
    play(song, 0, {at(6, 19)}).notes[0].effects.legatoFromPrevious = true;
    play(song, 0, {at(3, 2)});
    play(song, 0, {at(3, 2)});

    SECTION("hammered on, it stays on the G string") {
        // B3 on the G string, not the open B string, on which it would sound
        // with no hammer.
        Document doc = fretted(song);
        CHECK(positions(doc.song(), 0)[1] == at(3, 4));
    }

    SECTION("picked, it takes the open string") {
        staffOf(song).measure(0).voices[0].beats[1].notes[0].effects.legatoFromPrevious = false;
        Document doc = fretted(song);
        CHECK(positions(doc.song(), 0)[1] == at(2, 0));
    }
}

TEST_CASE("Fretting keeps a bent note off the open strings", "[core][fretting]") {
    Song song = guitar(1);
    play(song, 0, {at(3, 2)});
    play(song, 0, {at(6, 19)}).notes[0].effects.bend = BendCurve::bend(200);
    play(song, 0, {at(3, 2)});
    play(song, 0, {at(3, 2)});

    Document doc = fretted(song);
    const FretPosition bent = positions(doc.song(), 0)[1];
    CHECK(bent.fret > 0);
    CHECK(bent.fret <= 5);
}

TEST_CASE("Fretting leaves natural harmonics and notes with their fingers written alone",
          "[core][fretting]") {
    Song song = guitar(1);
    play(song, 0, {at(3, 2)});
    play(song, 0, {at(6, 15)}).notes[0].effects.fingering = Finger::Index;
    play(song, 0, {at(3, 2)});
    Note& harmonic = play(song, 0, {at(5, 12)}).notes[0];
    harmonic.effects.harmonic = {.kind = HarmonicKind::Natural, .fretTenths = 120};

    const FrettingResult result = chooseFrets(song, {});
    for (const auto& move : result.moves) {
        CHECK(move.beat != 1);
        CHECK(move.beat != 3);
    }
}

TEST_CASE("Fretting keeps a voice off the strings another voice holds", "[core][fretting]") {
    // An open A held for the whole measure in voice 1, and C3s in voice 2
    // written on the same string.
    Song song = guitar(1);
    play(song, 0, {at(5, 0)}, NoteValue::Whole, 0);
    for (int i = 0; i < 4; ++i) {
        play(song, 0, {at(5, 3)}, NoteValue::Quarter, 1);
    }

    Document doc = fretted(song);
    const FretPosition held = positions(doc.song(), 0, 0).at(0);
    for (const FretPosition& note : positions(doc.song(), 0, 1)) {
        CHECK(note.string != held.string);
    }
    CHECK(soundsTrue(doc.song(), 0));
}

TEST_CASE("Fretting a voice that starts while another holds a note keeps it off that string",
          "[core][fretting]") {
    // C3 on the A string, then an open A in voice 2 while the C3 still rings.
    Song song = guitar(1);
    play(song, 0, {at(5, 3)}, NoteValue::Whole, 0);
    play(song, 0, {at(3, 2)}, NoteValue::Half, 1);
    play(song, 0, {at(5, 0)}, NoteValue::Half, 1);

    Document doc = fretted(song);
    const FretPosition held = positions(doc.song(), 0, 0).at(0);
    for (const FretPosition& note : positions(doc.song(), 0, 1)) {
        CHECK(note.string != held.string);
    }
    CHECK(soundsTrue(doc.song(), 0));
}

TEST_CASE("Fretting never puts two notes of a chord on one string", "[core][fretting]") {
    // Two voices whose chords overlap, five of the six notes high: with the
    // first chord where it is, no string is left for each note of the other.
    Song song = guitar(1);
    const auto rest = [&song](std::size_t voice, Duration duration) {
        staffOf(song).measure(0).voices[voice].beats.push_back(Beat{.duration = duration});
    };
    const Duration triplet(NoteValue::Eighth, 0, Tuplet(3, 2));
    rest(0, Duration(NoteValue::Half));
    rest(0, Duration(NoteValue::Quarter));
    rest(0, triplet);
    play(song, 0, {at(2, 12), at(4, 7), at(6, 0)}).duration = triplet;
    rest(0, triplet);
    rest(1, Duration(NoteValue::Half));
    rest(1, Duration(NoteValue::Quarter));
    rest(1, Duration(NoteValue::Sixteenth));
    play(song, 0, {at(1, 3), at(2, 12), at(3, 12)}, NoteValue::Eighth, 1);
    rest(1, Duration(NoteValue::Sixteenth));

    Document doc = fretted(song);
    for (std::size_t voice = 0; voice < 2; ++voice) {
        const std::vector<FretPosition> chord = positions(doc.song(), 0, voice);
        REQUIRE(chord.size() == 3);
        CHECK(chord[0].string != chord[1].string);
        CHECK(chord[1].string != chord[2].string);
        CHECK(chord[0].string != chord[2].string);
    }
    CHECK(soundsTrue(doc.song(), 0));
}

TEST_CASE("Fretting places grace notes too", "[core][fretting]") {
    Song song = guitar(1);
    play(song, 0, {at(3, 2)});
    Beat& beat = play(song, 0, {at(1, 0)});
    beat.graces.push_back(Grace{.duration = Duration(NoteValue::Sixteenth),
                                .notes = {staffOf(song).frettedNote(6, 22)}}); // D4
    play(song, 0, {at(2, 1)});
    play(song, 0, {at(3, 2)});

    Document doc = fretted(song);
    const Note& grace =
        doc.song().track(0).staff(0).measure(0).voices[0].beats[1].graces[0].notes[0];
    CHECK(grace.position == at(2, 3));
}

TEST_CASE("Fretting a song keeps every note sounding what it did", "[core][fretting]") {
    // A long line over the whole neck, written where each note is lowest.
    Song song = guitar(8);
    const Tuning& tuning = *staffOf(song).tuning();
    int midi = 52;
    int step = 3;
    for (std::size_t m = 0; m < 8; ++m) {
        for (int i = 0; i < 4; ++i) {
            const auto ways = tuning.positionsFor(ghostnote::core::Pitch::fromMidi(midi));
            play(song, m, {ways.back()}, NoteValue::Quarter);
            midi += step;
            if (midi > 84 || midi < 45) {
                step = -step;
                midi += 2 * step;
            }
        }
    }
    const FrettingResult result = chooseFrets(song, {});
    CHECK(result.after.shifts <= result.before.shifts);
    CHECK(result.after.frets <= result.before.frets);
    Document doc = fretted(song);
    for (std::size_t m = 0; m < 8; ++m) {
        CHECK(soundsTrue(doc.song(), m));
    }
}

TEST_CASE("Fretting leaves a held note off the string a note under it needs", "[core][fretting]") {
    // A B held on string 5 while the low E, on string 6 alone, comes in.
    Song song = guitar(1);
    play(song, 0, {at(1, 12)});
    play(song, 0, {at(5, 2)});
    play(song, 0, {at(5, 2), at(6, 0)}).notes[0].effects.tiedFromPrevious = true;
    staffOf(song).measure(0).voices[0].beats.push_back(Beat{.duration = Duration()});
    REQUIRE(validate(song).empty());

    Document doc{Song(song)};
    if (FrettingResult result = chooseFrets(doc.song(), {}); result.command) {
        doc.execute(std::move(result.command));
    }
    CHECK(positions(doc.song(), 0)[3] == at(6, 0));
    CHECK(positions(doc.song(), 0)[1].string != 6);
    CHECK(validate(doc.song()).empty());
}

TEST_CASE("Notes without a string are given one and the others stay", "[core][fretting]") {
    using ghostnote::core::giveStrings;
    using ghostnote::core::Pitch;
    Song song = guitar(4);
    Staff& staff = staffOf(song);
    const auto whole = [&](std::size_t measure, std::size_t voice, std::vector<Note> notes) {
        staff.measure(measure).voices[voice].beats = {
            Beat{.duration = Duration(NoteValue::Whole), .notes = std::move(notes)}};
    };
    const auto placeIn = [&](std::size_t measure, std::size_t voice = 0) {
        return std::as_const(staff).measure(measure).voices[voice].beats[0].notes[0].position;
    };
    // B3 on the G string, held into a measure that tells no string of it.
    whole(0, 0, {staff.frettedNote(3, 4)});
    Note held{.pitch = *Pitch::parse("B3")};
    held.effects.tiedFromPrevious = true;
    whole(1, 0, {held});
    // Two voices at once share no string; a B1 is under all of them.
    whole(2, 0, {staff.frettedNote(1, 0)});
    whole(2, 1, {Note{.pitch = *Pitch::parse("E4")}});
    whole(3, 0, {Note{.pitch = *Pitch::parse("B1")}});

    const auto left = giveStrings(song);
    CHECK(placeIn(0) == at(3, 4));
    CHECK(placeIn(1) == at(3, 4));
    CHECK(placeIn(2) == at(1, 0));
    CHECK(placeIn(2, 1) == at(2, 5));
    CHECK_FALSE(placeIn(3).has_value());
    REQUIRE(left.size() == 1);
    CHECK(left[0].track == 0);
    CHECK(left[0].measure == 3);
    CHECK(left[0].count == 1);
    CHECK(validate(song).empty());
}

TEST_CASE("Fretting refuses a missing track or measure", "[core][fretting]") {
    const Song song = guitar(2);
    CHECK_THROWS_AS(chooseFrets(song, {.tracks = {2}}), std::out_of_range);
    CHECK_THROWS_AS(chooseFrets(song, {.first = 2}), std::out_of_range);
    CHECK_FALSE(chooseFrets(song, {.first = 0, .count = 0}).command);
    CHECK_FALSE(chooseFrets(song, {.tracks = {1}}).command); // the flute has no strings
}

TEST_CASE("Hand model handles boundary ranges, span overflow, and released shifts",
          "[core][fretting][hand-model]") {
    using namespace ghostnote::core::detail;

    // Constexpr evaluation confirms header-only constexpr/noexcept contract.
    static_assert(kHandCoverSpan == 3);
    static_assert(kShiftBase == 160);
    static_assert(kShiftQuad == 40);
    static_assert(!handWindowForRange(0, 0).known);
    static_assert(!handWindowForRange(3, 0).known);
    static_assert(!handWindowForRange(5, 3).known);
    static_assert(handWindowForRange(1, 4) == HandWindow{.low = 1, .high = 1, .known = true});
    static_assert(handWindowForRange(5, 9) == HandWindow{.low = 5, .high = 5, .known = true});
    static_assert(handShiftCost(0) == 0);
    static_assert(handShiftCost(3, false) == 160 + 40 * 9);
    static_assert(handShiftCost(3, true) == 160 + 40 * 3);
    static_assert(handStretchCost(3) == 0);
    static_assert(handStretchCost(4) == 160);
    static_assert(handStretchCost(5) == 480);
    static_assert(handStretchCost(6) == 1920);
    static_assert(handStretchCost(7) == 2880);

    // Shape with only open/muted strings leaves the hand window unknown.
    const std::array openOnly{-1, 0, 0, -1};
    const HandWindow openWin = handWindowForShape(openOnly);
    CHECK_FALSE(openWin.known);

    // Following an open-only moment carries the previous window with free=true.
    const HandWindow atFive = handWindowForRange(5, 7);
    const auto [carried, openDist] = followHand(atFive, openWin);
    CHECK(openDist == 0);
    CHECK(carried.known);
    CHECK(carried.low == atFive.low);
    CHECK(carried.high == atFive.high);
    CHECK(carried.free);

    // Next fretted moment clears free=false and reports exact shift distance.
    const HandWindow atNine = handWindowForRange(9, 10);
    const auto [shifted, shiftDist] = followHand(carried, atNine);
    CHECK(shiftDist == 2);
    CHECK(shifted == atNine);
    CHECK_FALSE(shifted.free);
    CHECK(handShiftDistance(atFive, atNine) == 2);
}
