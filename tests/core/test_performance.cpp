// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/validation.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <stdexcept>
#include <utility>
#include <vector>

using ghostnote::core::Beat;
using ghostnote::core::beatOf;
using ghostnote::core::Duration;
using ghostnote::core::Dynamic;
using ghostnote::core::Fraction;
using ghostnote::core::FretPosition;
using ghostnote::core::Grace;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::MeasureRepeat;
using ghostnote::core::Note;
using ghostnote::core::noteOf;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::SoundingNote;
using ghostnote::core::soundingNotes;
using ghostnote::core::Staff;
using ghostnote::core::TimeSignature;
using ghostnote::core::Track;
using ghostnote::core::Tuning;
using ghostnote::core::Tuplet;

namespace {

Song pianoSong(std::size_t measures) {
    Song song;
    song.addTrack(
        Track("Piano", Instrument{.name = "Piano", .kind = InstrumentKind::Keyboard}, {Staff{}}));
    song.appendMeasures(measures);
    return song;
}

Note note(int midi, bool tied = false, Dynamic dynamic = Dynamic::MF) {
    Note result{.pitch = Pitch::fromMidi(midi)};
    result.effects.tiedFromPrevious = tied;
    result.effects.dynamic = dynamic;
    return result;
}

Beat beat(NoteValue value, std::vector<Note> notes = {}) {
    return Beat{.duration = Duration(value), .notes = std::move(notes)};
}

} // namespace

TEST_CASE("Sounding notes start where their beat starts and last their written length",
          "[core][performance]") {
    Song song = pianoSong(2);
    auto& first = song.track(0).staff(0).measure(0).voices[0].beats;
    first = {beat(NoteValue::Quarter, {note(60)}), beat(NoteValue::Quarter),
             beat(NoteValue::Half, {note(64), note(67, false, Dynamic::FF)})};
    song.track(0).staff(0).measure(1).voices[1].beats = {
        beat(NoteValue::Eighth, {note(48)}),
        Beat{.duration = Duration(NoteValue::Eighth, 0, Tuplet(3, 2)), .notes = {note(50)}}};

    // Each note also says where it was written: its measure, beat and note.
    const std::vector<SoundingNote> expected{
        {.start = Fraction(0), .length = Fraction(1, 4), .key = 60, .velocity = 80},
        {.start = Fraction(1, 2), .length = Fraction(1, 2), .key = 64, .velocity = 80, .beat = 2},
        {.start = Fraction(1, 2),
         .length = Fraction(1, 2),
         .key = 67,
         .velocity = 112,
         .beat = 2,
         .note = 1},
        {.voice = 1,
         .start = Fraction(1),
         .length = Fraction(1, 8),
         .key = 48,
         .velocity = 80,
         .measure = 1},
        {.voice = 1,
         .start = Fraction(9, 8),
         .length = Fraction(1, 12),
         .key = 50,
         .velocity = 80,
         .beat = 1,
         .measure = 1},
    };
    CHECK(soundingNotes(song) == expected);
}

TEST_CASE("A tie across unused time diagnoses the gap and plays separate notes",
          "[core][performance][integrity]") {
    Song song = pianoSong(2);
    Staff& staff = song.track(0).staff(0);
    staff.measure(0).voices[0].beats = {beat(NoteValue::Quarter, {note(60)})};
    staff.measure(1).voices[0].beats = {beat(NoteValue::Whole, {note(60, true)})};
    const auto issues = ghostnote::core::validate(song);
    REQUIRE(issues.size() == 2);
    CHECK(issues.back().kind == ghostnote::core::IssueKind::TieWithoutPrevious);
    const auto untied = soundingNotes(song);
    REQUIRE(untied.size() == 2);
    CHECK(untied[0].length == Fraction(1, 4));
    CHECK(untied[1].start == Fraction(1));

    staff.measure(0).voices[0].beats[0].duration = Duration(NoteValue::Whole);
    CHECK(ghostnote::core::validate(song).empty());
    const auto tied = soundingNotes(song);
    REQUIRE(tied.size() == 1);
    CHECK(tied.front().length == Fraction(2));
}

namespace {

// The note where the triplet feel of its measure, the first, plays it.
SoundingNote asPlayed(const Song& song, SoundingNote note) {
    using ghostnote::core::playedOffset;
    const Fraction end = playedOffset(song, note, 0, note.start + note.length);
    note.start = playedOffset(song, note, 0, note.start);
    note.length = end - note.start;
    return note;
}

} // namespace

TEST_CASE("Sounding notes move with the triplet feel of their measures",
          "[core][performance][feel]") {
    // ADR-0104: a swung pair of eighths, a quarter that stays, and a note tied
    // from the swung measure into a dotted one, ending in its first half.
    using ghostnote::core::TripletFeel;
    Song song = pianoSong(2);
    song.measureHeader(0).tripletFeel = TripletFeel::Eighth;
    song.measureHeader(1).tripletFeel = TripletFeel::DottedEighth;
    std::vector<ghostnote::core::SoundingNote> notes{
        {.start = Fraction(0), .length = Fraction(1, 8), .measure = 0},
        {.start = Fraction(1, 8), .length = Fraction(1, 8), .measure = 0},
        {.start = Fraction(1, 4), .length = Fraction(1, 4), .measure = 0},
    };
    for (SoundingNote& each : notes) {
        each = asPlayed(song, each);
    }
    CHECK(notes[0].start == Fraction(0));
    CHECK(notes[0].length == Fraction(1, 6));
    CHECK(notes[1].start == Fraction(1, 6));
    CHECK(notes[1].length == Fraction(1, 12));
    CHECK(notes[2].start == Fraction(1, 4));
    CHECK(notes[2].length == Fraction(1, 4));
    // A note tied from 7/8 swings to 3/4 + 1/6; its end, 1/8 into a dotted
    // measure, to 3/16.
    const SoundingNote tied{.start = Fraction(7, 8), .length = Fraction(1, 4), .measure = 0};
    CHECK(ghostnote::core::playedOffset(song, tied, 0, Fraction(7, 8)) == Fraction(11, 12));
    CHECK(ghostnote::core::playedOffset(song, tied, 1, Fraction(1, 8)) == Fraction(3, 16));

    // Any place written in a measure plays where its notes would.
    using ghostnote::core::playedOffset;
    CHECK(playedOffset(song, 0, Fraction(1, 8)) == Fraction(1, 6));
    CHECK(playedOffset(song, 0, Fraction(1, 4)) == Fraction(1, 4));
    CHECK(playedOffset(song, 1, Fraction(1, 8)) == Fraction(3, 16));
    CHECK_THROWS_AS((void)playedOffset(song, 2, Fraction(0)), std::out_of_range);
}

TEST_CASE("A triplet feel leaves the notes of a tuplet even", "[core][performance][feel]") {
    // ADR-0104: a feel swings the pairs written straight; a triplet of eighths
    // is written as it is played, and its last note falls with the second of
    // a swung pair in another voice.
    using ghostnote::core::playedOffset;
    using ghostnote::core::PlayedPlace;
    using ghostnote::core::playedPlaces;
    Song song = pianoSong(1);
    CHECK(playedPlaces(song, 0).empty()); // no feel: as written
    song.measureHeader(0).tripletFeel = ghostnote::core::TripletFeel::Eighth;
    auto& voices = song.track(0).staff(0).measure(0).voices;
    Beat third = beat(NoteValue::Eighth, {note(60)});
    third.duration = Duration(NoteValue::Eighth, 0, Tuplet(3, 2));
    const Beat eighth = beat(NoteValue::Eighth, {note(62)});
    voices[0].beats = {third, third, third, eighth, eighth};
    voices[1].beats = {eighth, eighth};

    std::vector<SoundingNote> notes = soundingNotes(song);
    std::erase_if(notes, [](const SoundingNote& sounding) { return sounding.voice != 0; });
    for (SoundingNote& each : notes) {
        each = asPlayed(song, each);
    }
    REQUIRE(notes.size() == 5);
    for (std::size_t i = 0; i < 3; ++i) {
        CAPTURE(i);
        CHECK(notes[i].start == Fraction(static_cast<int>(i), 12));
        CHECK(notes[i].length == Fraction(1, 12));
    }
    CHECK(notes[3].start == Fraction(1, 4));
    CHECK(notes[3].length == Fraction(1, 6));
    CHECK(notes[4].start == Fraction(5, 12));

    // The same place in the two voices.
    const SoundingNote inTriplet{.voice = 0};
    const SoundingNote inPair{.voice = 1};
    CHECK(playedOffset(song, inTriplet, 0, Fraction(1, 8)) == Fraction(1, 8));
    CHECK(playedOffset(song, inPair, 0, Fraction(1, 8)) == Fraction(1, 6));

    // One line through the measure for all of them, always forwards.
    const std::vector<PlayedPlace> places = playedPlaces(song, 0);
    REQUIRE(places.size() > 2);
    CHECK(places.front() == PlayedPlace{});
    CHECK(places.back() == PlayedPlace{.written = 1.0, .played = 1.0});
    CHECK(std::ranges::adjacent_find(places, std::ranges::greater_equal{}, &PlayedPlace::written) ==
          places.end());
    CHECK(std::ranges::is_sorted(places, {}, &PlayedPlace::played));
}

TEST_CASE("Each place of a swung voice is held by its own tuplet", "[core][performance][feel]") {
    using ghostnote::core::playedOffset;
    Song song = pianoSong(1);
    song.measureHeader(0).tripletFeel = ghostnote::core::TripletFeel::Eighth;
    auto& voices = song.track(0).staff(0).measure(0).voices;
    const Beat eighth = beat(NoteValue::Eighth, {note(62)});
    Beat third = eighth;
    third.duration = Duration(NoteValue::Eighth, 0, Tuplet(3, 2));
    Beat fifth = eighth;
    fifth.duration = Duration(NoteValue::Sixteenth, 0, Tuplet(5, 4));
    // A triplet across the second half of a pair and the first of the next, a
    // quintuplet on a beat, and a triplet left open.
    voices[0].beats = {eighth, third, third, third, eighth, fifth,
                       fifth,  fifth, fifth, fifth, third,  third};
    const SoundingNote sung{.voice = 0};
    const auto at = [&](const Fraction& offset) {
        return playedOffset(song, sung, 0, offset);
    };
    CHECK(at(Fraction(0)) == Fraction(0));
    CHECK(at(Fraction(1, 8)) == Fraction(1, 6)); // where the triplet starts
    CHECK(at(Fraction(1, 8) + Fraction(1, 12)) == Fraction(1, 4));
    CHECK(at(Fraction(1, 8) + Fraction(2, 12)) == Fraction(1, 3));
    CHECK(at(Fraction(3, 8)) == Fraction(5, 12)); // where it ends
    CHECK(at(Fraction(1, 2)) == Fraction(1, 2));
    CHECK(at(Fraction(1, 2) + Fraction(1, 20)) == Fraction(1, 2) + Fraction(1, 20));
    CHECK(at(Fraction(1, 2) + Fraction(4, 20)) == Fraction(1, 2) + Fraction(4, 20));
    CHECK(at(Fraction(3, 4)) == Fraction(3, 4));
    // Two thirds of a quarter, open: from 3/4 to 11/12, played to 3/4 + 7/36.
    CHECK(at(Fraction(3, 4) + Fraction(1, 12)) == Fraction(3, 4) + Fraction(7, 72));
    // Past what the voice writes, the feel alone.
    CHECK(at(Fraction(1)) == Fraction(1));
}

TEST_CASE("Sounding notes stay in time order when a measure holds too much",
          "[core][performance]") {
    // Five quarters in a 4/4 measure: the fifth sounds where it is written,
    // with the first of the next measure.
    Song song = pianoSong(2);
    auto& staff = song.track(0).staff(0);
    const Beat low = beat(NoteValue::Quarter, {note(60)});
    const Beat high = beat(NoteValue::Quarter, {note(72)});
    staff.measure(0).voices[0].beats = {low, low, low, low, low};
    staff.measure(1).voices[0].beats = {high, high, high, high};
    const auto notes = soundingNotes(song);
    REQUIRE(notes.size() == 9);
    CHECK(std::ranges::is_sorted(notes, {}, &SoundingNote::start));
    CHECK(std::ranges::count(notes, Fraction(1), &SoundingNote::start) == 2);
    CHECK(notes.back().start == Fraction(7, 4));
}

TEST_CASE("Grace notes borrow their time from the beat before or their own",
          "[core][performance]") {
    Song song = pianoSong(2);
    auto& first = song.track(0).staff(0).measure(0).voices[0].beats;
    // A sixteenth before the D, an eighth chord on the F (ADR-0079).
    first = {beat(NoteValue::Quarter, {note(60)}), beat(NoteValue::Quarter, {note(62)}),
             beat(NoteValue::Half, {note(65)})};
    first[1].graces = {Grace{.duration = Duration(NoteValue::Sixteenth), .notes = {note(64)}}};
    first[2].graces = {Grace{.duration = Duration(NoteValue::Eighth),
                             .notes = {note(67), note(69, false, Dynamic::F)},
                             .onBeat = true}};
    // Two eighths before a beat after an eighth take half of it: a 32nd each.
    auto& second = song.track(0).staff(0).measure(1).voices[0].beats;
    second = {beat(NoteValue::Eighth, {note(60)}), beat(NoteValue::Quarter, {note(62)})};
    second[1].graces = {Grace{.duration = Duration(NoteValue::Eighth), .notes = {note(64)}},
                        Grace{.duration = Duration(NoteValue::Eighth), .notes = {note(65)}}};

    const std::vector<SoundingNote> expected{
        {.start = Fraction(0), .length = Fraction(3, 16), .key = 60, .velocity = 80},
        {.start = Fraction(3, 16),
         .length = Fraction(1, 16),
         .key = 64,
         .velocity = 80,
         .beat = 1,
         .grace = 1},
        {.start = Fraction(1, 4), .length = Fraction(1, 4), .key = 62, .velocity = 80, .beat = 1},
        {.start = Fraction(1, 2),
         .length = Fraction(1, 8),
         .key = 67,
         .velocity = 80,
         .beat = 2,
         .grace = 1},
        {.start = Fraction(1, 2),
         .length = Fraction(1, 8),
         .key = 69,
         .velocity = 96,
         .beat = 2,
         .note = 1,
         .grace = 1},
        {.start = Fraction(5, 8), .length = Fraction(3, 8), .key = 65, .velocity = 80, .beat = 2},
        {.start = Fraction(1), .length = Fraction(1, 16), .key = 60, .velocity = 80, .measure = 1},
        {.start = Fraction(17, 16),
         .length = Fraction(1, 32),
         .key = 64,
         .velocity = 80,
         .beat = 1,
         .grace = 1,
         .measure = 1},
        {.start = Fraction(35, 32),
         .length = Fraction(1, 32),
         .key = 65,
         .velocity = 80,
         .beat = 1,
         .grace = 2,
         .measure = 1},
        {.start = Fraction(9, 8),
         .length = Fraction(1, 4),
         .key = 62,
         .velocity = 80,
         .beat = 1,
         .measure = 1}};
    CHECK(soundingNotes(song) == expected);
}

TEST_CASE("A grace note before the first beat of a measure plays on it", "[core][performance]") {
    Song song = pianoSong(2);
    for (std::size_t m = 0; m < 2; ++m) {
        auto& beats = song.track(0).staff(0).measure(m).voices[0].beats;
        beats = {beat(NoteValue::Whole, {note(60 + static_cast<int>(m))})};
        beats[0].graces = {Grace{.duration = Duration(NoteValue::Eighth), .notes = {note(64)}}};
    }
    // The measure before keeps its whole note: repeats and jumps may play
    // another measure before this one.
    const std::vector<SoundingNote> expected{
        {.start = Fraction(0), .length = Fraction(1, 8), .key = 64, .velocity = 80, .grace = 1},
        {.start = Fraction(1, 8), .length = Fraction(7, 8), .key = 60, .velocity = 80},
        {.start = Fraction(1),
         .length = Fraction(1, 8),
         .key = 64,
         .velocity = 80,
         .grace = 1,
         .measure = 1},
        {.start = Fraction(9, 8),
         .length = Fraction(7, 8),
         .key = 61,
         .velocity = 80,
         .measure = 1}};
    CHECK(soundingNotes(song) == expected);
}

TEST_CASE("Grace notes leave the beat before half of what its own grace notes left it",
          "[core][performance]") {
    const auto grace = [](bool onBeat, Note played) {
        return Grace{.duration = Duration(NoteValue::Eighth),
                     .notes = {std::move(played)},
                     .onBeat = onBeat};
    };
    Song song = pianoSong(3);
    const auto beatsOf = [&song](std::size_t m) -> std::vector<Beat>& {
        return song.track(0).staff(0).measure(m).voices[0].beats;
    };
    // At the start of a measure, where a grace before the first beat plays on
    // it, then in the middle, after one written on its beat.
    beatsOf(0) = {beat(NoteValue::Eighth, {note(60)}), beat(NoteValue::Eighth, {note(62)}),
                  beat(NoteValue::Eighth, {note(64)}), beat(NoteValue::Eighth, {note(65)}),
                  beat(NoteValue::Half)};
    beatsOf(0)[0].graces = {grace(false, note(58))};
    beatsOf(0)[1].graces = {grace(false, note(60))};
    beatsOf(0)[2].graces = {grace(true, note(62))};
    beatsOf(0)[3].graces = {grace(false, note(64))};
    // Every beat with grace notes on both sides, one of them tied on.
    beatsOf(1).assign(8, beat(NoteValue::Eighth, {note(60)}));
    for (Beat& each : beatsOf(1)) {
        each.graces = {grace(false, note(59)), grace(true, note(61))};
    }
    beatsOf(1)[4].notes = {note(60, true), note(67)};
    // A rest with a grace note on it.
    beatsOf(2) = {beat(NoteValue::Half), beat(NoteValue::Half, {note(62)})};
    beatsOf(2)[0].graces = {grace(false, note(60))};
    beatsOf(2)[1].graces = {grace(false, note(60))};

    const std::vector<SoundingNote> played = soundingNotes(song);
    for (const SoundingNote& sounding : played) {
        CAPTURE(sounding.measure, sounding.beat, sounding.key);
        CHECK(sounding.length > Fraction(0));
    }
    const auto ownNote = [&played](std::uint32_t b) {
        const auto found = std::ranges::find_if(played, [b](const SoundingNote& sounding) {
            return sounding.measure == 0 && sounding.beat == b && sounding.grace == 0;
        });
        REQUIRE(found != played.end());
        return *found;
    };
    // An eighth: its grace takes a sixteenth, the next beat's a thirty-second.
    CHECK(ownNote(0).start == Fraction(1, 16));
    CHECK(ownNote(0).length == Fraction(1, 32));
    CHECK(ownNote(2).start == Fraction(5, 16));
    CHECK(ownNote(2).length == Fraction(1, 32));
}

TEST_CASE("A sounding note stays small", "[core][performance]") {
    // The sequencer streams hundreds of thousands of these: the address of
    // the written note must not make them larger.
    STATIC_CHECK(sizeof(SoundingNote) == 80);
}

TEST_CASE("Tied notes sound as one note, across measures and only on the same pitch",
          "[core][performance]") {
    Song song = pianoSong(2);
    auto& voice0 = song.track(0).staff(0).measure(0).voices[0].beats;
    voice0 = {beat(NoteValue::Half), beat(NoteValue::Half, {note(60), note(64)})};
    song.track(0).staff(0).measure(1).voices[0].beats = {
        beat(NoteValue::Quarter, {note(60, true), note(65, true)}), // 65 has nothing to join
        beat(NoteValue::Quarter, {note(60, true)}), beat(NoteValue::Quarter),
        beat(NoteValue::Quarter, {note(60, true)})}; // after a rest: a new note

    // A tied note keeps the place of its attack.
    const std::vector<SoundingNote> expected{
        {.start = Fraction(1, 2), .length = Fraction(1), .key = 60, .velocity = 80, .beat = 1},
        {.start = Fraction(1, 2),
         .length = Fraction(1, 2),
         .key = 64,
         .velocity = 80,
         .beat = 1,
         .note = 1},
        {.start = Fraction(1),
         .length = Fraction(1, 4),
         .key = 65,
         .velocity = 80,
         .note = 1,
         .measure = 1},
        {.start = Fraction(7, 4),
         .length = Fraction(1, 4),
         .key = 60,
         .velocity = 80,
         .beat = 3,
         .measure = 1},
    };
    CHECK(soundingNotes(song) == expected);
}

TEST_CASE("Ties on a fretted staff join notes on the same string", "[core][performance]") {
    Song song;
    song.addTrack(Track("Guitar", Instrument{.kind = InstrumentKind::Fretted},
                        {Staff(ghostnote::core::Clef::Treble8vb, Tuning::preset("guitar"))}));
    song.appendMeasures(1);
    const Staff& staff = song.track(0).staff(0);
    Note open = staff.frettedNote(1, 0);    // E4 on string 1
    Note fretted = staff.frettedNote(2, 5); // E4 on string 2
    fretted.effects.tiedFromPrevious = true;
    song.track(0).staff(0).measure(0).voices[0].beats = {beat(NoteValue::Half, {open}),
                                                         beat(NoteValue::Half, {fretted})};
    const auto notes = soundingNotes(song);
    REQUIRE(notes.size() == 2); // a different string: struck again
    CHECK(notes[1].start == Fraction(1, 2));
}

TEST_CASE("Sounding notes are ordered by time, then track, staff, voice and key",
          "[core][performance]") {
    Song song = pianoSong(1);
    song.addTrack(Track("Bass", Instrument{.kind = InstrumentKind::Pitched}, {Staff{}}));
    song.track(1).staff(0).measure(0).voices[0].beats = {beat(NoteValue::Whole, {note(40)})};
    song.track(0).staff(0).measure(0).voices[1].beats = {beat(NoteValue::Whole, {note(55)})};
    song.track(0).staff(0).measure(0).voices[0].beats = {
        beat(NoteValue::Half, {note(72), note(60)}), beat(NoteValue::Half, {note(62)})};
    song.measureHeader(0).timeSignature = TimeSignature(4, 4);

    std::vector<std::pair<int, Fraction>> order;
    for (const SoundingNote& n : soundingNotes(song)) {
        order.emplace_back(n.key, n.start);
    }
    const std::vector<std::pair<int, Fraction>> expected{{60, Fraction(0)},
                                                         {72, Fraction(0)},
                                                         {55, Fraction(0)},
                                                         {40, Fraction(0)},
                                                         {62, Fraction(1, 2)}};
    CHECK(order == expected);
}

TEST_CASE("A song without tracks sounds nothing", "[core][performance]") {
    Song song;
    song.appendMeasures(3);
    CHECK(soundingNotes(song).empty());
}

TEST_CASE("A hairpin ramps the velocity of the notes under it", "[core][performance]") {
    using ghostnote::core::Hairpin;
    Song song = pianoSong(3);
    Staff& staff = song.track(0).staff(0);
    // p: C <D E F | G (f): the crescendo leads from p (48) to f (96) over three
    // quarters; voice 2 holds a note struck under it.
    auto& rising = staff.measure(0).voices[0].beats;
    rising = {beat(NoteValue::Quarter, {note(60, false, Dynamic::P)}),
              beat(NoteValue::Quarter, {note(62, false, Dynamic::P)}),
              beat(NoteValue::Quarter, {note(64, false, Dynamic::P)}),
              beat(NoteValue::Quarter, {note(65, false, Dynamic::P)})};
    for (std::size_t b = 1; b < 4; ++b) {
        rising[b].effects.hairpin = Hairpin::Crescendo;
    }
    staff.measure(0).voices[1].beats = {beat(NoteValue::Half),
                                        beat(NoteValue::Half, {note(55, false, Dynamic::P)})};
    staff.measure(1).voices[0].beats = {beat(NoteValue::Whole, {note(67, false, Dynamic::F)})};
    // mf: >A B> C: no softer dynamic follows, so the diminuendo falls one step
    // (16) and the note after it is played as written.
    auto& falling = staff.measure(2).voices[0].beats;
    falling = {beat(NoteValue::Quarter, {note(69)}), beat(NoteValue::Quarter, {note(71)}),
               beat(NoteValue::Half, {note(72)})};
    falling[0].effects.hairpin = Hairpin::Diminuendo;
    falling[1].effects.hairpin = Hairpin::Diminuendo;

    std::vector<std::pair<int, int>> velocities; // key, velocity
    for (const SoundingNote& sounding : soundingNotes(song)) {
        velocities.emplace_back(sounding.key, sounding.velocity);
    }
    const std::vector<std::pair<int, int>> expected{
        {60, 48}, {62, 48}, {64, 64}, {55, 64}, {65, 80}, {67, 96}, {69, 80}, {71, 72}, {72, 80}};
    CHECK(velocities == expected);
    // What each still grows by to its end, or to that of the wedge.
    std::vector<int> swells;
    for (const SoundingNote& sounding : soundingNotes(song)) {
        swells.push_back(sounding.swell);
    }
    CHECK(swells == std::vector<int>{0, 16, 16, 32, 16, 0, -8, -8, 0});
}

TEST_CASE("A measure repeat sounds the measure it repeats", "[core][performance]") {
    Song song = pianoSong(4);
    Staff& staff = song.track(0).staff(0);
    // C D | % | E | %: the repeats sound C D and E in their own measures, and
    // their notes are those written in the measures repeated.
    staff.measure(0).voices[0].beats = {beat(NoteValue::Half, {note(60)}),
                                        beat(NoteValue::Half, {note(62)})};
    staff.measure(1).repeat = MeasureRepeat::One;
    staff.measure(2).voices[0].beats = {beat(NoteValue::Whole, {note(64, false, Dynamic::F)})};
    staff.measure(3).repeat = MeasureRepeat::One;

    const std::vector<SoundingNote> notes = soundingNotes(song);
    std::vector<std::pair<int, Fraction>> heard; // key, start
    for (const SoundingNote& sounding : notes) {
        heard.emplace_back(sounding.key, sounding.start);
    }
    const std::vector<std::pair<int, Fraction>> expected{{60, Fraction(0)}, {62, Fraction(1, 2)},
                                                         {60, Fraction(1)}, {62, Fraction(3, 2)},
                                                         {64, Fraction(2)}, {64, Fraction(3)}};
    CHECK(heard == expected);
    REQUIRE(notes.size() == 6);
    CHECK(notes[2].measure == 1); // where it sounds
    CHECK(&beatOf(song, notes[2]) == &staff.measure(0).voices[0].beats[0]);
    CHECK(&noteOf(song, notes[3]) == &staff.measure(0).voices[0].beats[1].notes[0]);
    CHECK(notes[5].velocity == notes[4].velocity); // the dynamic written in measure 2
}
