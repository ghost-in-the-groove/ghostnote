// SPDX-License-Identifier: AGPL-3.0-or-later
// The edits of a group of notes (piano_roll.hpp): one rule for the score, the
// piano roll and the command line, with why when it refuses.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/effects.hpp>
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

// Three measures: a half note tied over the bar line to one with a text, that
// one tied on to a quarter bent and stressed.
Song tiedWithMarks() {
    Song song = withPreset("piano", 3);
    beatsOf(song, 0) = {play(kHalf, {}), play(kHalf, {60})};
    beatsOf(song, 1) = {play(kHalf, {60}, true), play(kQuarter, {60}, true), play(kQuarter, {})};
    beatsOf(song, 1)[0].text = SharedOptional<std::string>("solo");
    beatsOf(song, 1)[1].effects.stress = Stress::Sforzando;
    beatsOf(song, 1)[1].notes[0].effects.vibrato = Vibrato::Wide;
    return song;
}

TEST_CASE("Note groups: another key changes neither the rhythm nor what a tied note's beats carry",
          "[core][note-groups]") {
    const Song song = tiedWithMarks();
    const std::array tied{at(0, 1)};
    Document doc(song);
    run(doc, moveNotes(doc.song(), tied, {}, 2));
    CHECK(written(doc.song(), 0) == "2:- 2:62");
    CHECK(written(doc.song(), 1) == "2:~62 4:~62 4:-");
    Song expected = song;
    beatsOf(expected, 0)[1].notes[0].pitch = Pitch::fromMidi(62);
    beatsOf(expected, 1)[0].notes[0].pitch = Pitch::fromMidi(62);
    beatsOf(expected, 1)[1].notes[0].pitch = Pitch::fromMidi(62);
    CHECK(doc.song().track(0).staff(0).measure(1) == expected.track(0).staff(0).measure(1));
}

TEST_CASE("Note groups: a tied note moved leaves the text of the beats it goes through and takes "
          "its own marks",
          "[core][note-groups]") {
    const std::array tied{at(0, 1)};
    Document doc(tiedWithMarks());
    run(doc, moveNotes(doc.song(), tied, Fraction(-1, 4), 0));
    // The text stays on the first beat of the second measure.
    CHECK(written(doc.song(), 0) == "4:- 2.:60");
    CHECK(written(doc.song(), 1) == "4:~60 4:~60 4:- 4:-");
    const std::vector<Beat>& beats = doc.song().track(0).staff(0).measure(1).voices[0].beats;
    REQUIRE(beats.size() == 4);
    CHECK(beats[0].text == SharedOptional<std::string>("solo"));
    CHECK(beats[1].effects.stress == Stress::Sforzando);
    CHECK(beats[1].notes[0].effects.vibrato == Vibrato::Wide);
    CHECK(beats[0].effects.stress == Stress::None);
}

TEST_CASE("Note groups: a note lengthened over a rest with a text is cut there for it",
          "[core][note-groups]") {
    Song song = withPreset("piano", 1);
    beatsOf(song, 0) = {play(kQuarter, {60}), play(kQuarter, {}), play(kHalf, {})};
    beatsOf(song, 0)[1].text = SharedOptional<std::string>("riff");
    const std::array first{at(0, 0)};
    Document doc(song);
    run(doc, resizeNotes(doc.song(), first, Fraction(1, 4)));
    CHECK(written(doc.song(), 0) == "4:60 4:~60 2:-");
    CHECK(beatsOf(song, 0)[1].text ==
          doc.song().track(0).staff(0).measure(0).voices[0].beats[1].text);

    // Made shorter, the text stays on the rest it leaves.
    const NoteGroupEdit back = run(doc, resizeNotes(doc.song(), first, Fraction(-1, 4)));
    CHECK(written(doc.song(), 0) == "4:60 4:- 2:-");
    CHECK(doc.song().track(0).staff(0).measure(0).voices[0].beats[1].text ==
          beatsOf(song, 0)[1].text);
    CHECK(back.notes.front().ref == at(0, 0));
}

TEST_CASE("Note groups: a golpe goes with its beat onto a chord", "[core][note-groups]") {
    Song song = withPreset("piano", 1);
    beatsOf(song, 0) = {play(kQuarter, {60}), play(kQuarter, {64}), play(kHalf, {})};
    beatsOf(song, 0)[0].effects.golpe = true;
    beatsOf(song, 0)[0].effects.strum = Strum::Down;
    beatsOf(song, 0)[0].effects.strumStyle = StrumStyle::Arpeggio;
    const std::array first{at(0, 0)};
    Document doc(song);
    run(doc, moveNotes(doc.song(), first, Fraction(1, 4), 0));
    const std::vector<Beat>& beats = doc.song().track(0).staff(0).measure(0).voices[0].beats;
    CHECK(beats[1].effects.golpe);
    CHECK(beats[1].effects.strumStyle == StrumStyle::Arpeggio);
}

// A half note at the end of the first of two measures, whose end is marked: a
// slide to the next note, a breath and a fermata.
Song endedNote() {
    Song song = withPreset("electric-guitar", 3);
    Note struck = song.track(0).staff(0).frettedNote(3, 5);
    struck.effects.slideOut = SlideOut::Shift;
    struck.effects.staccato = true;
    struck.effects.bend = BendCurve::bend(100);
    beatsOf(song, 0) = {play(kHalf, {}), Beat{.duration = kHalf, .notes = {struck}}};
    beatsOf(song, 0)[1].effects.breath = Breath::Comma;
    beatsOf(song, 0)[1].effects.fermata = Fermata::Normal;
    beatsOf(song, 0)[1].effects.strum = Strum::Down;
    Note next = song.track(0).staff(0).frettedNote(3, 7);
    next.effects.legatoFromPrevious = true;
    beatsOf(song, 1) = {play(kHalf, {}), Beat{.duration = kHalf, .notes = {next}}};
    return song;
}

TEST_CASE("Note groups: a note lengthened over a barline ends where its last part does",
          "[core][note-groups]") {
    const Song song = endedNote();
    const std::array note{at(0, 1)};
    Document doc(song);
    run(doc, resizeNotes(doc.song(), note, Fraction(1, 2)));
    const Staff& staff = doc.song().track(0).staff(0);
    const Beat& head = staff.measure(0).voices[0].beats.at(1);
    const Beat& tail = staff.measure(1).voices[0].beats.at(0);
    REQUIRE(tail.notes.size() == 1);
    CHECK(tail.notes[0].effects.tiedFromPrevious);
    CHECK(tail.notes[0].effects.slideOut == SlideOut::Shift);
    CHECK(tail.effects.breath == Breath::Comma);
    CHECK(tail.effects.fermata == Fermata::Normal);
    CHECK(head.notes[0].effects.slideOut == SlideOut::None);
    CHECK(head.effects.breath == Breath::None);
    CHECK(head.effects.fermata == Fermata::None);
    // What is of the attack stays there.
    CHECK(head.notes[0].effects.staccato);
    CHECK_FALSE(head.notes[0].effects.bend.isEmpty());
    CHECK(head.effects.strum == Strum::Down);
    CHECK_FALSE(tail.notes[0].effects.staccato);
    CHECK(tail.notes[0].effects.bend.isEmpty());
    CHECK(tail.effects.strum == Strum::None);
    // The hammer-on is right after the slide.
    CHECK(staff.measure(1).voices[0].beats.at(1) ==
          song.track(0).staff(0).measure(1).voices[0].beats.at(1));

    // Made as short as it was, the marks are back on it.
    run(doc, resizeNotes(doc.song(), note, Fraction(-1, 2)));
    CHECK(doc.song().track(0).staff(0).measure(0) == song.track(0).staff(0).measure(0));
    CHECK(written(doc.song(), 1) == written(song, 1));
}

TEST_CASE("Note groups: a note moved over a barline ends where its last part does",
          "[core][note-groups]") {
    const std::array note{at(0, 1)};
    Document doc(endedNote());
    run(doc, moveNotes(doc.song(), note, Fraction(1, 4), 0));
    CHECK(written(doc.song(), 0) == "2:- 4:- 4:60");
    CHECK(written(doc.song(), 1) == "4:~60 4:- 2:62");
    {
        const Staff& staff = doc.song().track(0).staff(0);
        const Beat& head = staff.measure(0).voices[0].beats.back();
        const Beat& tail = staff.measure(1).voices[0].beats.front();
        CHECK(head.notes[0].effects.slideOut == SlideOut::None);
        CHECK(head.effects.breath == Breath::None);
        CHECK(head.effects.strum == Strum::Down);
        CHECK(tail.notes[0].effects.slideOut == SlideOut::Shift);
        CHECK(tail.effects.breath == Breath::Comma);
        CHECK(tail.effects.strum == Strum::None);
    }
    // And back in one part, from its parts.
    const std::array tied{at(1, 0)};
    run(doc, moveNotes(doc.song(), tied, Fraction(-1, 4), 0));
    const Beat& whole = doc.song().track(0).staff(0).measure(0).voices[0].beats.back();
    CHECK(whole.duration == kHalf);
    CHECK(whole.notes[0].effects.slideOut == SlideOut::Shift);
    CHECK(whole.effects.breath == Breath::Comma);
    CHECK(doc.song().track(0).staff(0).measure(1).voices[0].beats.front().effects.breath ==
          Breath::None);
}

TEST_CASE("Note groups: a note of a chord takes its own end, and the chord keeps the breath",
          "[core][note-groups]") {
    Song song = withPreset("piano", 2);
    beatsOf(song, 0) = {play(kHalf, {}), play(kHalf, {64, 60})};
    beatsOf(song, 0)[1].notes[0].effects.slideOut = SlideOut::Downwards;
    beatsOf(song, 0)[1].notes[1].effects.slideOut = SlideOut::Upwards;
    beatsOf(song, 0)[1].effects.breath = Breath::Caesura;
    const std::array upper{at(0, 1, 0)};
    {
        Document doc(song);
        run(doc, resizeNotes(doc.song(), upper, Fraction(1, 4)));
        const Staff& staff = doc.song().track(0).staff(0);
        const Beat& chord = staff.measure(0).voices[0].beats.at(1);
        const Beat& tail = staff.measure(1).voices[0].beats.at(0);
        CHECK(chord.notes.at(0).effects.slideOut == SlideOut::None);
        CHECK(chord.notes.at(1).effects.slideOut == SlideOut::Upwards);
        CHECK(chord.effects.breath == Breath::Caesura);
        CHECK(tail.notes.at(0).effects.slideOut == SlideOut::Downwards);
        CHECK(tail.effects.breath == Breath::None);
    }
    // Shortened, it ends first; the other holds on to the breath.
    Document doc(song);
    run(doc, resizeNotes(doc.song(), upper, Fraction(-1, 4)));
    CHECK(written(doc.song(), 0) == "2:- 4:64+60 4:~60");
    const std::vector<Beat>& beats = doc.song().track(0).staff(0).measure(0).voices[0].beats;
    CHECK(beats[1].notes.at(0).effects.slideOut == SlideOut::Downwards);
    CHECK(beats[1].notes.at(1).effects.slideOut == SlideOut::None);
    CHECK(beats[1].effects.breath == Breath::None);
    CHECK(beats[2].notes.at(0).effects.slideOut == SlideOut::Upwards);
    CHECK(beats[2].effects.breath == Breath::Caesura);
}

TEST_CASE("Note groups: a chord moved over a barline takes its breath to its last part",
          "[core][note-groups]") {
    Song song = withPreset("piano", 2);
    beatsOf(song, 0) = {play(kHalf, {}), play(kHalf, {64, 60})};
    beatsOf(song, 0)[1].effects.breath = Breath::Comma;
    beatsOf(song, 0)[1].effects.stress = Stress::Sforzando;
    const std::array both{at(0, 1, 0), at(0, 1, 1)};
    Document doc(song);
    run(doc, moveNotes(doc.song(), both, Fraction(1, 4), 0));
    const auto beatAt = [&doc](std::size_t measure, std::size_t beat) {
        return doc.song().track(0).staff(0).measure(measure).voices[0].beats.at(beat);
    };
    CHECK(written(doc.song(), 1).starts_with("4:~64+~60"));
    CHECK(beatAt(0, 2).effects.breath == Breath::None);
    CHECK(beatAt(0, 2).effects.stress == Stress::Sforzando);
    CHECK(beatAt(1, 0).effects.breath == Breath::Comma);
    CHECK(beatAt(1, 0).effects.stress == Stress::None);

    // Tied chords bring it from their last part.
    const std::array tied{at(1, 0, 0), at(1, 0, 1)};
    run(doc, moveNotes(doc.song(), tied, Fraction(-1, 4), 0));
    CHECK(beatAt(0, 1).effects.breath == Breath::Comma);
    CHECK(beatAt(1, 0).effects.breath == Breath::None);
}

TEST_CASE("Note groups: a note written over rests keeps the marks they had, each at its place",
          "[core][note-groups]") {
    const BeatEffects marks{.hairpin = Hairpin::Crescendo,
                            .fermata = Fermata::Normal,
                            .pedal = Pedal::Down,
                            .pizzicato = Pizzicato::Pizzicato};
    Song song = withPreset("piano", 1);
    beatsOf(song, 0) = {play(kQuarter, {60}), play(kQuarter, {}), play(kQuarter, {62}),
                        play(kQuarter, {})};
    beatsOf(song, 0)[1].effects = marks;
    const std::array first{at(0, 0)};
    {
        // Lengthened over the rest, the note is cut there for them.
        Document doc(song);
        run(doc, resizeNotes(doc.song(), first, Fraction(1, 4)));
        CHECK(written(doc.song(), 0) == "4:60 4:~60 4:62 4:-");
        const std::vector<Beat>& beats = doc.song().track(0).staff(0).measure(0).voices[0].beats;
        CHECK(beats[0].effects == BeatEffects{});
        CHECK(beats[1].effects == marks);
        CHECK(beats[2].effects == BeatEffects{});
    }

    // Over two rests under one line, it stays one note under the line.
    beatsOf(song, 0) = {play(kQuarter, {}), play(kQuarter, {}), play(kQuarter, {}),
                        play(kQuarter, {62})};
    beatsOf(song, 0)[0].effects = {.hairpin = Hairpin::Crescendo, .wah = Wah::Open};
    beatsOf(song, 0)[1].effects = {.hairpin = Hairpin::Crescendo};
    Document doc(song);
    Entry added = addRollNote(doc.song(), RollPlace{}, 60, kHalf);
    REQUIRE(added.command != nullptr);
    doc.execute(std::move(added.command));
    CHECK(written(doc.song(), 0) == "2:60 4:- 4:62");
    CHECK(beatsOf(song, 0)[0].effects ==
          doc.song().track(0).staff(0).measure(0).voices[0].beats[0].effects);
    doc.undo();

    // Longer than the line, it is cut where the line ends.
    added = addRollNote(doc.song(), RollPlace{}, 60, Duration(NoteValue::Half, 1));
    REQUIRE(added.command != nullptr);
    doc.execute(std::move(added.command));
    CHECK(written(doc.song(), 0) == "2:60 4:~60 4:62");
    CHECK(doc.song().track(0).staff(0).measure(0).voices[0].beats[1].effects == BeatEffects{});
}

TEST_CASE("Note groups: a beat that moves whole takes the marks of its place and leaves none",
          "[core][note-groups]") {
    const BeatEffects marks{.fermata = Fermata::Normal, .wah = Wah::Open};
    Song song = withPreset("electric-guitar", 1);
    beatsOf(song,
            0) = {Beat{.duration = kQuarter, .notes = {song.track(0).staff(0).frettedNote(3, 5)}},
                  play(kQuarter, {}), play(kQuarter, {}), play(kQuarter, {})};
    beatsOf(song, 0)[0].effects = marks;
    Document doc(std::move(song));
    for (std::size_t beat = 0; beat < 3; ++beat) {
        const std::array note{at(0, beat)};
        run(doc, moveNotes(doc.song(), note, Fraction(1, 4), 0));
    }
    CHECK(written(doc.song(), 0) == "4:- 4:- 4:- 4:60");
    const std::vector<Beat>& beats = doc.song().track(0).staff(0).measure(0).voices[0].beats;
    for (std::size_t beat = 0; beat < 3; ++beat) {
        CHECK(beats[beat].effects == BeatEffects{});
    }
    CHECK(beats[3].effects == marks);
}

TEST_CASE("Note groups: a line over the beats on both sides stays with them",
          "[core][note-groups]") {
    const BeatEffects octave{.ottava = Ottava::Alta};
    Song song = withPreset("piano", 2);
    beatsOf(song, 0) = {play(kHalf, {72}), play(kHalf, {74})};
    beatsOf(song, 1) = {play(kQuarter, {76}), play(kQuarter, {}), play(kHalf, {})};
    beatsOf(song, 0)[0].effects = octave;
    beatsOf(song, 0)[1].effects = octave;
    beatsOf(song, 1)[0].effects = octave;
    const auto effectsAt = [](const Document& doc, std::size_t measure, std::size_t beat) {
        return doc.song().track(0).staff(0).measure(measure).voices[0].beats.at(beat).effects;
    };
    {
        // The one in the middle leaves its rest under the line, over the barline too.
        const std::array middle{at(0, 1)};
        Document doc(song);
        run(doc, moveNotes(doc.song(), middle, Fraction(1), 0));
        CHECK(written(doc.song(), 0) == "2:72 2:-");
        CHECK(written(doc.song(), 1) == "4:76 4:- 2:74");
        CHECK(effectsAt(doc, 0, 1) == octave);
        CHECK(effectsAt(doc, 1, 2) == BeatEffects{});
    }
    {
        // The last one takes its end of it.
        const std::array last{at(1, 0)};
        Document doc(song);
        run(doc, moveNotes(doc.song(), last, Fraction(1, 4), 0));
        CHECK(effectsAt(doc, 1, 0) == BeatEffects{});
        CHECK(effectsAt(doc, 1, 1) == octave);
    }
    // All of them take all of it.
    const std::array phrase{at(0, 0), at(0, 1), at(1, 0)};
    Document doc(song);
    run(doc, moveNotes(doc.song(), phrase, Fraction(1, 2), 0));
    CHECK(written(doc.song(), 0) == "2:- 2:72");
    CHECK(written(doc.song(), 1) == "2:74 4:76 4:-");
    CHECK(effectsAt(doc, 0, 0) == BeatEffects{});
    CHECK(effectsAt(doc, 0, 1) == octave);
    CHECK(effectsAt(doc, 1, 0) == octave);
    CHECK(effectsAt(doc, 1, 1) == octave);
    CHECK(effectsAt(doc, 1, 2) == BeatEffects{});
}

TEST_CASE("Note groups: a held note moved takes its lines and its end from the beats it was over",
          "[core][note-groups]") {
    Song song = withPreset("piano", 1);
    beatsOf(song, 0) = {play(kQuarter, {60}), play(kQuarter, {60}, true), play(kHalf, {})};
    beatsOf(song, 0)[0].effects = {.pedal = Pedal::Change};
    beatsOf(song, 0)[1].effects = {.fermata = Fermata::Long, .pedal = Pedal::Down};
    beatsOf(song, 0)[1].text = SharedOptional<std::string>("riff");
    const std::array held{at(0, 1)};
    Document doc(song);
    run(doc, moveNotes(doc.song(), held, Fraction(1, 2), 0));
    CHECK(written(doc.song(), 0) == "4:- 4:- 2:60");
    const std::vector<Beat>& beats = doc.song().track(0).staff(0).measure(0).voices[0].beats;
    CHECK(beats[0].effects == BeatEffects{});
    CHECK(beats[1].effects == BeatEffects{});
    // The text is of where it was.
    CHECK(beats[1].text == beatsOf(song, 0)[1].text);
    CHECK(beats[2].effects == BeatEffects{.fermata = Fermata::Long, .pedal = Pedal::Change});
}

TEST_CASE("Note groups: a held note made shorter takes its lines off the rests it leaves",
          "[core][note-groups]") {
    const BeatEffects octave{.ottava = Ottava::Alta};
    Song song = withPreset("piano", 2);
    beatsOf(song, 0) = {play(kHalf, {}), play(kHalf, {72})};
    beatsOf(song, 1) = {play(kHalf, {}), play(kHalf, {})};
    beatsOf(song, 0)[1].effects = octave;
    const std::array note{at(0, 1)};
    {
        // Over the barline and back.
        Document doc(song);
        run(doc, resizeNotes(doc.song(), note, Fraction(1, 2)));
        CHECK(written(doc.song(), 1) == "2:~72 2:-");
        CHECK(doc.song().track(0).staff(0).measure(1).voices[0].beats[0].effects == octave);
        run(doc, resizeNotes(doc.song(), note, Fraction(-1, 2)));
        CHECK(doc.song() == song);
    }
    // The line goes on after it: the rest is under it.
    beatsOf(song, 1) = {play(kHalf, {72}, true), play(kHalf, {74})};
    beatsOf(song, 1)[0].effects = octave;
    beatsOf(song, 1)[1].effects = octave;
    Document doc(song);
    run(doc, resizeNotes(doc.song(), note, Fraction(-1, 2)));
    CHECK(written(doc.song(), 1) == "2:- 2:74");
    CHECK(doc.song().track(0).staff(0).measure(1).voices[0].beats[0].effects == octave);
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

TEST_CASE("Note groups: the notes of a chord grow together", "[core][note-groups]") {
    Song song = withPreset("piano", 2);
    beatsOf(song, 0) = {play(kQuarter, {67, 64, 60}), play(kQuarter, {}), play(kHalf, {})};
    const std::array all{at(0, 0, 0), at(0, 0, 1), at(0, 0, 2)};
    {
        Document doc(song);
        const Song before = doc.song();
        const NoteGroupEdit longer = run(doc, resizeNotes(doc.song(), all, Fraction(1, 4)));
        CHECK(written(doc.song(), 0) == "2:67+64+60 2:-");
        REQUIRE(longer.notes.size() == 3);
        CHECK(keyOf(doc.song(), longer.notes[0].ref) == 67);
        CHECK(keyOf(doc.song(), longer.notes[2].ref) == 60);
        run(doc, resizeNotes(doc.song(), all, Fraction(-1, 4)));
        CHECK(written(doc.song(), 0) == "4:67+64+60 4:- 2:-");
        doc.undo();
        doc.undo();
        CHECK(doc.song() == before);
    }
    {
        // Two of them: the third stays as long as it was.
        const std::array two{at(0, 0, 0), at(0, 0, 2)};
        Document doc(song);
        run(doc, resizeNotes(doc.song(), two, Fraction(1, 4)));
        CHECK(written(doc.song(), 0) == "4:67+64+60 4:~67+~60 2:-");
    }
    {
        // What ends the chord is on its last part alone.
        beatsOf(song, 0)[0].effects.breath = Breath::Comma;
        Document doc(song);
        run(doc, resizeNotes(doc.song(), all, Fraction(3, 8)));
        const std::vector<Beat>& beats = doc.song().track(0).staff(0).measure(0).voices[0].beats;
        REQUIRE(beats.size() >= 2);
        CHECK(beats[0].duration.length() + beats[1].duration.length() == Fraction(5, 8));
        CHECK(beats[0].notes.size() == 3);
        CHECK(beats[1].notes.size() == 3);
        CHECK(beats[1].notes[2].effects.tiedFromPrevious);
        CHECK(beats[0].effects.breath == Breath::None);
        CHECK(beats[1].effects.breath == Breath::Comma);
    }

    // Over the barline, as far as the next note.
    beatsOf(song, 0) = {play(kHalf, {}), play(kHalf, {67, 60})};
    beatsOf(song, 1) = {play(kQuarter, {}), play(kQuarter, {66}), play(kHalf, {})};
    const std::array over{at(0, 1, 0), at(0, 1, 1)};
    Document doc(song);
    run(doc, resizeNotes(doc.song(), over, Fraction(1, 2)));
    CHECK(written(doc.song(), 0) == "2:- 2:67+60");
    CHECK(written(doc.song(), 1) == "4:~67+~60 4:66 2:-");
}

TEST_CASE("Note groups: the notes of a fretted chord grow on their strings",
          "[core][note-groups]") {
    Song song = withPreset("electric-guitar", 1);
    const Staff& staff = song.track(0).staff(0);
    const Beat chord{.duration = kQuarter,
                     .notes = {staff.frettedNote(3, 5), staff.frettedNote(2, 5)}};
    beatsOf(song, 0) = {chord, play(kQuarter, {}), chord, play(kQuarter, {})};
    const std::array both{at(0, 0, 0), at(0, 0, 1), at(0, 2, 0), at(0, 2, 1)};
    Document doc(song);
    run(doc, resizeNotes(doc.song(), both, Fraction(1, 4)));
    CHECK(written(doc.song(), 0) == "2:60+64 2:60+64");
    for (const Beat& beat : doc.song().track(0).staff(0).measure(0).voices[0].beats) {
        CHECK(beat.notes == chord.notes);
    }
}

TEST_CASE("Note groups: a note grows as far as a measure repeat, and not into it",
          "[core][note-groups]") {
    Song song = withPreset("piano", 3);
    beatsOf(song, 0) = {play(kHalf, {60}), play(kQuarter, {62}), play(kQuarter, {})};
    song.track(0).staff(0).measure(1).repeat = MeasureRepeat::One;
    Document doc(std::move(song));
    const std::array last{at(0, 1)};
    run(doc, resizeNotes(doc.song(), last, Fraction(1)));
    CHECK(written(doc.song(), 0) == "2:60 2:62");
    CHECK(doc.song().track(0).staff(0).measure(1).isEmpty());
    CHECK(doc.song().track(0).staff(0).measure(1).repeat == MeasureRepeat::One);
}

TEST_CASE("Note groups: each note can take a length of its own", "[core][note-groups]") {
    Song song = withPreset("piano", 1);
    beatsOf(song, 0) = {play(kHalf, {60}), play(Duration(NoteValue::Eighth), {62}),
                        play(Duration(NoteValue::Eighth), {}), play(kQuarter, {})};
    Document doc(std::move(song));
    const std::array notes{at(0, 0), at(0, 1)};
    run(doc, resizeNotesEach(doc.song(), notes,
                             [](const Fraction& length) { return length / Fraction(2); }));
    const std::vector<Beat>& beats = doc.song().track(0).staff(0).measure(0).voices[0].beats;
    CHECK(beats[0].duration.length() == Fraction(1, 4));
    CHECK(beats[1].isRest());
    CHECK(beats[2].duration.length() == Fraction(1, 16));
    CHECK(beats[2].notes.front().pitch.midiNumber() == 62);
}

TEST_CASE("Note groups: a step longer or shorter moves the note value, keeping dots and tuplet",
          "[core][note-groups]") {
    // A triplet eighth and quarter, a dotted 16th and a double-dotted quarter.
    CHECK(steppedLength(Fraction(1, 12), -1) == Fraction(1, 24));
    CHECK(steppedLength(Fraction(1, 12), 1) == Fraction(1, 6));
    CHECK(steppedLength(Fraction(1, 6), -1) == Fraction(1, 12));
    CHECK(steppedLength(Fraction(1, 6), 1) == Fraction(1, 3));
    CHECK(steppedLength(Fraction(3, 32), -1) == Fraction(3, 64));
    CHECK(steppedLength(Fraction(3, 32), 1) == Fraction(3, 16));
    CHECK(steppedLength(Fraction(7, 16), -1) == Fraction(7, 32));
    CHECK(steppedLength(Fraction(7, 16), 1) == Fraction(7, 8));
    // Past the ends of the values, an eighth.
    CHECK(steppedLength(Fraction(1), 1) == Fraction(9, 8));
    // What no one duration writes, as a half tied to an eighth, an eighth.
    CHECK(steppedLength(Fraction(5, 8), -1) == Fraction(1, 2));
    CHECK(steppedLength(Fraction(5, 8), 1) == Fraction(3, 4));
    // The shortest stays as it is, even one under a 64th.
    CHECK(steppedLength(Fraction(1, 64), -1) == Fraction(1, 64));
    CHECK(steppedLength(Fraction(1, 96), -1) == Fraction(1, 96));

    // The edit makes the same step: a triplet 32nd becomes a triplet 64th.
    const Duration triplet(NoteValue::ThirtySecond, 0, Tuplet{3, 2});
    Song song = withPreset("piano", 1);
    beatsOf(song, 0) = {play(triplet, {60}),
                        play(triplet, {}),
                        play(triplet, {}),
                        play(Duration(NoteValue::Sixteenth), {}),
                        play(Duration(NoteValue::Eighth), {}),
                        play(kQuarter, {}),
                        play(kHalf, {})};
    Document doc(std::move(song));
    const std::array notes{at(0, 0)};
    run(doc, resizeNotesEach(doc.song(), notes,
                             [](const Fraction& length) { return steppedLength(length, -1); }));
    CHECK(doc.song().track(0).staff(0).measure(0).voices[0].beats[0].duration ==
          Duration(NoteValue::SixtyFourth, 0, Tuplet{3, 2}));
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

TEST_CASE("Note groups: a natural harmonic moved to another string is still the note given",
          "[core][note-groups]") {
    // Fret 5 of the low E string rings the key of fret 7 of the A string.
    Song song = withPreset("electric-guitar", 1);
    Note harmonic = song.track(0).staff(0).frettedNote(6, 5);
    harmonic.effects.harmonic = Harmonic{.kind = HarmonicKind::Natural, .fretTenths = 50};
    beatsOf(song, 0) = {Beat{.duration = kQuarter, .notes = {harmonic}}};
    Document doc(std::move(song));

    const NoteGroupEdit up = run(doc, shiftNotesToString(doc.song(), std::array{at(0, 0, 0)}, -1));
    REQUIRE(up.notes.size() == 1);
    CHECK(up.notes[0].ref == at(0, 0, 0));
    CHECK(up.notes[0].string == 5);
    const Note& moved = doc.song().track(0).staff(0).measure(0).voices[0].beats[0].notes.at(0);
    CHECK(moved.position == FretPosition{.string = 5, .fret = 7});
    CHECK(moved.effects.harmonic == Harmonic{.kind = HarmonicKind::Natural, .fretTenths = 70});
}

TEST_CASE("Note groups: a natural harmonic taken across the strings keeps the key it sounds",
          "[core][note-groups]") {
    // The harmonic at `fret` of `string`, held over the barline: a half and a tied quarter.
    const auto held = [](int string, int fret) {
        Song song = withPreset("electric-guitar", 3);
        Note note = song.track(0).staff(0).frettedNote(string, fret);
        note.effects.harmonic = harmonicAt(HarmonicKind::Natural, fret).value();
        beatsOf(song, 0) = {Beat{.duration = kHalf}, Beat{.duration = kHalf, .notes = {note}}};
        note.effects.tiedFromPrevious = true;
        beatsOf(song, 1) = {Beat{.duration = kQuarter, .notes = {note}}, Beat{.duration = kQuarter},
                            Beat{.duration = kHalf}};
        return song;
    };
    const auto goes = [](Song from, const Fraction& by, int strings, FretPosition to,
                         Harmonic harmonic) {
        Document doc(std::move(from));
        const NoteGroupEdit edit =
            run(doc, moveNotesAcross(doc.song(), std::array{at(0, 1, 0)}, by, 0, strings));
        CAPTURE(by.toString(), strings);
        REQUIRE(edit.notes.size() == 1);
        CHECK(edit.notes[0].string == to.string);
        const Note* const struck = noteAt(doc.song(), edit.notes[0].ref);
        REQUIRE(struck != nullptr);
        CHECK(struck->pitch.midiNumber() == edit.notes[0].key);
        const Beat& after = doc.song().track(0).staff(0).measure(1).voices[0].beats.at(0);
        REQUIRE(after.notes.size() == 1);
        for (const Note* const note : {struck, &after.notes[0]}) {
            CHECK(note->position == to);
            CHECK(note->effects.harmonic == harmonic);
            CHECK(note->pitch.midiNumber() ==
                  doc.song().track(0).staff(0).frettedNote(to.string, to.fret).pitch.midiNumber());
        }
        CHECK(after.notes[0].effects.tiedFromPrevious);
    };
    // Where it is, and an eighth earlier, still held over the barline.
    for (const Fraction& by : {Fraction{}, Fraction(-1, 8)}) {
        // The 7th fret of a string rings as the 5th of the next lower one.
        goes(held(5, 7), by, 1, {.string = 6, .fret = 5},
             {.kind = HarmonicKind::Natural, .fretTenths = 50});
        goes(held(6, 5), by, -1, {.string = 5, .fret = 7},
             {.kind = HarmonicKind::Natural, .fretTenths = 70});
        // No node of the D string rings G4: the string is stopped at the open G.
        goes(held(3, 12), by, 1, {.string = 4, .fret = 5},
             {.kind = HarmonicKind::Artificial, .fretTenths = 120});
        const Song low = held(6, 12);
        CHECK(moveNotesAcross(low, std::array{at(0, 1, 0)}, by, 0, -1).refused ==
              Refusal::OffTheNeck);
    }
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

TEST_CASE("Note groups: notes dragged along the song and across the strings move in one step",
          "[core][piano-roll]") {
    Song song = withPreset("electric-guitar", 1);
    // E3 on string 5, fret 7.
    beatsOf(song,
            0) = {Beat{.duration = kQuarter, .notes = {song.track(0).staff(0).frettedNote(5, 7)}},
                  Beat{.duration = kQuarter}, Beat{.duration = kHalf}};
    Document doc(std::move(song));
    const std::vector<RollNoteRef> notes{at(0, 0)};

    const NoteGroupEdit moved = run(doc, moveNotesAcross(doc.song(), notes, Fraction(1, 4), 0, -1));
    REQUIRE(moved.notes.size() == 1);
    const RollNoteRef there = moved.notes.front().ref;
    const Note* const note = noteAt(doc.song(), there);
    REQUIRE(note != nullptr);
    CHECK(note->pitch.midiNumber() == 52);
    CHECK(note->position == FretPosition{.string = 4, .fret = 2});
    CHECK(doc.song().track(0).staff(0).measure(0).voices[0].startOf(there.beat) == Fraction(1, 4));
    doc.undo();
    CHECK(noteAt(doc.song(), notes.front())->position == FretPosition{.string = 5, .fret = 7});

    // No string over the fourth plays an E3, and there is none under the sixth.
    CHECK(moveNotesAcross(doc.song(), notes, Fraction(), 0, -2).refused == Refusal::OffTheNeck);
    CHECK(moveNotesAcross(doc.song(), notes, Fraction(), 0, 2).refused == Refusal::NoString);
    // With no string to go to, it is a move like any other.
    CHECK(moveNotesAcross(doc.song(), notes, Fraction(1, 4), 2, 0).notes.size() == 1);
}

TEST_CASE("Note groups: a note goes to the string it is taken to and to no other",
          "[core][note-groups]") {
    Song song = withPreset("electric-guitar", 1);
    const Staff& strings = song.track(0).staff(0);
    // E4 and B3 on the first two strings, then a D4 and an A3 on the third.
    beatsOf(song, 0) = {
        Beat{.duration = kQuarter, .notes = {strings.frettedNote(1, 0), strings.frettedNote(2, 0)}},
        Beat{.duration = kQuarter, .notes = {strings.frettedNote(3, 7)}},
        Beat{.duration = kHalf, .notes = {strings.frettedNote(3, 2)}}};
    Document doc(std::move(song));
    const auto beats = [&doc]() -> const std::vector<Beat>& {
        return doc.song().track(0).staff(0).measure(0).voices[0].beats;
    };
    const std::array high{at(0, 0, 0)};

    // Past the note on the second string, to the third.
    CHECK(moveNotesAcross(doc.song(), high, Fraction(), 0, 1).refused == Refusal::Occupied);
    const NoteGroupEdit moved = run(doc, moveNotesAcross(doc.song(), high, Fraction(), 0, 2));
    REQUIRE(moved.notes.size() == 1);
    CHECK(moved.notes.front().string == 3);
    REQUIRE(beats()[0].notes.size() == 2);
    CHECK(beats()[0].notes[0].position == FretPosition{.string = 2, .fret = 0});
    CHECK(beats()[0].notes[1].position == FretPosition{.string = 3, .fret = 9});
    doc.undo();
    // Both of a chord, each to the next.
    run(doc, moveNotesAcross(doc.song(), std::array{at(0, 0, 0), at(0, 0, 1)}, Fraction(), 0, 1));
    CHECK(beats()[0].notes[0].position == FretPosition{.string = 2, .fret = 5});
    CHECK(beats()[0].notes[1].position == FretPosition{.string = 3, .fret = 4});
    doc.undo();

    // Back onto the D4, whose string is taken, and a string down: on the fourth.
    const std::array later{at(0, 2)};
    run(doc, resizeNotes(doc.song(), later, Fraction(-1, 4)));
    const NoteGroupEdit joined =
        run(doc, moveNotesAcross(doc.song(), later, Fraction(-1, 4), 0, 1));
    REQUIRE(joined.notes.size() == 1);
    CHECK(joined.notes.front().string == 4);
    REQUIRE(beats()[1].notes.size() == 2);
    CHECK(beats()[1].notes[0].position == FretPosition{.string = 3, .fret = 7});
    CHECK(beats()[1].notes[1].position == FretPosition{.string = 4, .fret = 7});
}

TEST_CASE("Note groups: notes copied are pasted later over what is there, whatever the song became",
          "[core][note-groups]") {
    Song song = withPreset("piano", 3);
    beatsOf(song, 0) = {play(kQuarter, {60}), play(kQuarter, {64, 67}), play(kHalf, {})};
    beatsOf(song, 1) = {play(kQuarter, {72}), play(kQuarter, {71}), play(kHalf, {76})};
    Document doc(std::move(song));
    const std::array both{at(0, 1, 0), at(0, 0)};
    const std::optional<NoteClip> clip = clipNotes(doc.song(), both);
    REQUIRE(clip);
    CHECK(clip->length == Fraction(1, 2));
    CHECK(clip->start.offset == Fraction{});

    // Those copied are gone from the song; the copies are as they were. The
    // chord they meet keeps the note that is not in their way.
    const std::array first{at(0, 0)};
    run(doc, removeNotes(doc.song(), first));
    const NoteGroupEdit pasted =
        run(doc, pasteNotes(doc.song(), *clip, {.measure = 0, .offset = Fraction(1)}));
    CHECK(written(doc.song(), 0) == "4:- 4:64+67 2:-");
    CHECK(written(doc.song(), 1) == "4:72+60 4:71+64 2:76");
    CHECK(doc.undoName() == "Paste notes");
    CHECK(pasted.notes.size() == 2);
    doc.undo();
    CHECK(written(doc.song(), 1) == "4:72 4:71 2:76");

    // Into the middle of a longer note, which goes.
    run(doc, pasteNotes(doc.song(), *clip, {.measure = 1, .offset = Fraction(3, 4)}));
    CHECK(written(doc.song(), 1) == "4:72 4:71 4:- 4:60");
    CHECK(written(doc.song(), 2).starts_with("4:64"));
    // Past the end, or on an instrument of another kind.
    CHECK(pasteNotes(doc.song(), *clip, {.measure = 2, .offset = Fraction(3, 4)}).refused ==
          Refusal::NoRoom);
    Song other = doc.song();
    other.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    CHECK(pasteNotes(other, *clip, {.track = 1}).refused == Refusal::NothingAtCaret);
    other.addTrack(Track::fromPreset(*findInstrumentPreset("piano")));
    CHECK_FALSE(pasteNotes(other, *clip, {.track = 2}).refused);
    CHECK_FALSE(clipNotes(other, {}));
}
