// SPDX-License-Identifier: AGPL-3.0-or-later
// The wah pedal's marks on a beat (ADR-0429): put at the caret, kept on a rest,
// listed by measure.
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/validation.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace ghostnote::core;

namespace {

const Duration kQuarter(NoteValue::Quarter);

// An electric guitar in 4/4 over two measures: a note, a note, a rest, a note;
// then a whole note.
Song guitarSong() {
    Song song;
    song.appendMeasures(2);
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    Staff& staff = song.track(0).staff(0);
    staff.measure(0).voices[0].beats = {
        Beat{.duration = kQuarter, .notes = {staff.frettedNote(3, 7)}},
        Beat{.duration = kQuarter, .notes = {staff.frettedNote(3, 9)}}, Beat{.duration = kQuarter},
        Beat{.duration = kQuarter, .notes = {staff.frettedNote(3, 7)}}};
    staff.measure(1).voices[0].beats = {
        Beat{.duration = Duration(NoteValue::Whole), .notes = {staff.frettedNote(3, 5)}}};
    return song;
}

Caret at(std::size_t measure, std::size_t beat) {
    return Caret{.measure = measure, .beat = beat, .string = 3};
}

void run(Document& doc, Entry entry) {
    REQUIRE(entry.command != nullptr);
    doc.execute(std::move(entry.command));
}

BeatEffects withWah(Wah wah) {
    BeatEffects effects;
    effects.wah = wah;
    return effects;
}

} // namespace

TEST_CASE("Wah: a mark is put on a note or a rest at the caret, one undo step each",
          "[core][entry][effects]") {
    Document doc(guitarSong());
    // On a note.
    run(doc, setBeatEffects(doc.song(), at(0, 0), withWah(Wah::Open)));
    CHECK(beatEffectsAt(doc.song(), at(0, 0)).wah == Wah::Open);
    CHECK(doc.undoName() == "Change beat effects");
    // Again with the same mark changes nothing.
    CHECK(setBeatEffects(doc.song(), at(0, 0), withWah(Wah::Open)).command == nullptr);
    // On a rest, which holds the pedal's position though it plays nothing.
    run(doc, setBeatEffects(doc.song(), at(0, 2), withWah(Wah::Closed)));
    CHECK(beatEffectsAt(doc.song(), at(0, 2)).wah == Wah::Closed);
    CHECK(doc.song().track(0).staff(0).measure(0).voices[0].beats[2].effects.wah == Wah::Closed);
    // Taken off, and every step undone.
    run(doc, setBeatEffects(doc.song(), at(0, 0), BeatEffects{}));
    CHECK(beatEffectsAt(doc.song(), at(0, 0)).wah == Wah::None);
    doc.undo();
    CHECK(beatEffectsAt(doc.song(), at(0, 0)).wah == Wah::Open);
    doc.undo();
    CHECK(beatEffectsAt(doc.song(), at(0, 2)).wah == Wah::None);
    doc.undo();
    CHECK(beatEffectsAt(doc.song(), at(0, 0)).wah == Wah::None);
}

TEST_CASE("Wah: a beat split into tied parts keeps its mark on the first", "[core][validation]") {
    Song song = guitarSong();
    Voice& voice = song.track(0).staff(0).measure(0).voices[0];
    voice.beats[0].effects.wah = Wah::Open;
    voice.beats[0].duration = Duration(NoteValue::Half);
    voice.beats.pop_back();
    voice.beats.pop_back();
    REQUIRE(splitBeatAt(voice, Fraction(1, 4)));
    REQUIRE(voice.beats.size() >= 2);
    CHECK(voice.beats[0].effects.wah == Wah::Open);
    CHECK(voice.beats[1].effects.wah == Wah::None);
}

TEST_CASE("Wah: a measure's marks are listed by where they start, all staves and voices",
          "[core][song]") {
    Song song = guitarSong();
    Voice& voice = song.track(0).staff(0).measure(0).voices[0];
    voice.beats[3].effects.wah = Wah::Closed;
    voice.beats[1].effects.wah = Wah::Open;
    voice.beats[2].effects.wah = Wah::Open; // a rest's
    const std::vector<WahMark> marks = song.wahMarks(0, 0);
    REQUIRE(marks.size() == 3);
    CHECK(marks[0] == WahMark{.start = Fraction(1, 4), .wah = Wah::Open});
    CHECK(marks[1] == WahMark{.start = Fraction(1, 2), .wah = Wah::Open});
    CHECK(marks[2] == WahMark{.start = Fraction(3, 4), .wah = Wah::Closed});
    CHECK(song.wahMarks(0, 1).empty());
    CHECK_THROWS_AS(song.wahMarks(1, 0), std::out_of_range);
    CHECK_THROWS_AS(song.wahMarks(0, 2), std::out_of_range);
}

TEST_CASE("Wah: a measure repeat holds the marks of the measure it repeats", "[core][song]") {
    Song song = guitarSong();
    song.track(0).staff(0).measure(0).voices[0].beats[0].effects.wah = Wah::Open;
    song.track(0).staff(0).measure(1).voices[0].beats.clear();
    song.track(0).staff(0).measure(1).repeat = MeasureRepeat::One;
    CHECK(song.wahMarks(0, 1) == song.wahMarks(0, 0));
}
