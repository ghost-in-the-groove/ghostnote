// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

using namespace ghostnote::core;

namespace {

const Duration kQuarter(NoteValue::Quarter);
const Duration kHalf(NoteValue::Half);
const Duration kWhole(NoteValue::Whole);

/// A guitar in 4/4 over three measures: two quarter notes in the first (one
/// short of the measure), a whole note in the second and nothing in the third.
Song guitarSong() {
    Song song;
    song.appendMeasures(3);
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    Staff& staff = song.track(0).staff(0);
    staff.measure(0).voices[0].beats = {
        Beat{.duration = kQuarter, .notes = {staff.frettedNote(6, 3)}},
        Beat{.duration = kQuarter, .notes = {staff.frettedNote(5, 2)}}};
    staff.measure(1).voices[0].beats = {
        Beat{.duration = kWhole, .notes = {staff.frettedNote(1, 0)}}};
    return song;
}

Caret at(std::size_t measure, std::size_t beat, int string = 1) {
    return Caret{.measure = measure, .beat = beat, .string = string};
}

const Voice& firstVoice(const Song& song, std::size_t measure) {
    return song.track(0).staff(0).measure(measure).voices[0];
}

bool hasNote(const Beat& beat, const Note& note) {
    return std::ranges::find(beat.notes, note) != beat.notes.end();
}

/// Executes an entry that must change the song and returns its caret.
Caret run(Document& doc, Entry entry) {
    REQUIRE(entry.command != nullptr);
    doc.execute(std::move(entry.command));
    return entry.caret;
}

} // namespace

// ---- Moves --------------------------------------------------------------------------

TEST_CASE("Entry: grace notes lead into the caret's beat", "[core][entry]") {
    Document doc(guitarSong());
    const Duration eighth(NoteValue::Eighth);
    const Duration sixteenth(NoteValue::Sixteenth);
    // The A string's second fret: a whole tone below before it, a semitone
    // above on it (ADR-0079).
    run(doc, addGraceNote(doc.song(), at(0, 1, 5), -2, eighth, false));
    CHECK(doc.undoName() == "Add grace note");
    run(doc, addGraceNote(doc.song(), at(0, 1, 5), 1, sixteenth, true));
    const Staff& staff = doc.song().track(0).staff(0);
    const Beat& beat = firstVoice(doc.song(), 0).beats[1];
    REQUIRE(beat.graces.size() == 2);
    CHECK(beat.graces[0] == Grace{.duration = eighth, .notes = {staff.frettedNote(5, 0)}});
    CHECK(beat.graces[1] ==
          Grace{.duration = sixteenth, .notes = {staff.frettedNote(5, 3)}, .onBeat = true});
    CHECK(graceNotesAt(doc.song(), at(0, 1, 5)) == 2);
    CHECK(graceNotesAt(doc.song(), at(0, 0, 6)) == 0);
    CHECK(graceNotesAt(doc.song(), at(0, 2)) == 0); // the free slot

    // Nothing on a string without a note or the free slot; off the neck refused.
    CHECK(addGraceNote(doc.song(), at(0, 1, 1), -2, eighth, false).refused ==
          Refusal::NothingAtCaret);
    CHECK(addGraceNote(doc.song(), at(0, 2, 5), -2, eighth, false).refused ==
          Refusal::NothingAtCaret);
    const Entry offTheNeck = addGraceNote(doc.song(), at(0, 1, 5), -3, eighth, false);
    CHECK(offTheNeck.command == nullptr);
    CHECK(offTheNeck.refused == Refusal::OffTheNeck);

    run(doc, removeGraceNotes(doc.song(), at(0, 1, 5)));
    CHECK(doc.undoName() == "Remove grace notes");
    CHECK(firstVoice(doc.song(), 0).beats[1].graces.empty());
    CHECK(removeGraceNotes(doc.song(), at(0, 1, 5)).command == nullptr);
    doc.undo();
    CHECK(graceNotesAt(doc.song(), at(0, 1, 5)) == 2);
}

TEST_CASE("Entry: chord symbols name the caret's beat, with the diagram its frets make",
          "[core][entry]") {
    constexpr std::int8_t x = ChordDiagram::kMuted;
    // An imported chord, its diagram kept when it is renamed.
    const SharedOptional<ChordSymbol> imported(ChordSymbol{
        .name = "D", .diagram = ChordDiagram{.firstFret = 1, .frets = {2, 3, 2, 0, x, x}}});
    Song song = guitarSong();
    song.track(0).staff(0).measure(1).voices[0].beats[0].chord = imported;
    Document doc(std::move(song));
    // One note: a name without a diagram, spaces around it dropped.
    run(doc, setChordSymbol(doc.song(), at(0, 0), "  G "));
    CHECK(doc.undoName() == "Set chord symbol");
    CHECK(*firstVoice(doc.song(), 0).beats[0].chord == ChordSymbol{.name = "G", .diagram = {}});
    CHECK(chordNameAt(doc.song(), at(0, 0)) == "G");
    CHECK(setChordSymbol(doc.song(), at(0, 0), "G").command == nullptr);

    // Two or more fretted notes make the diagram, from the nut while they
    // stay within four frets, otherwise from the lowest fret.
    Song chords = doc.song();
    Staff& written = chords.track(0).staff(0);
    written.measure(2).voices[0].beats = {
        Beat{.duration = kHalf,
             .notes = {written.frettedNote(5, 0), written.frettedNote(4, 2),
                       written.frettedNote(3, 2), written.frettedNote(2, 1),
                       written.frettedNote(1, 0)}},
        Beat{.duration = kHalf,
             .notes = {written.frettedNote(5, 7), written.frettedNote(4, 9),
                       written.frettedNote(3, 9), written.frettedNote(2, 8)}}};
    Document both(std::move(chords));
    run(both, setChordSymbol(both.song(), at(2, 0), "Am"));
    CHECK(*firstVoice(both.song(), 2).beats[0].chord ==
          ChordSymbol{.name = "Am",
                      .diagram = ChordDiagram{.firstFret = 1, .frets = {0, 1, 2, 2, 0, x}}});
    run(both, setChordSymbol(both.song(), at(2, 1), "Em/B"));
    CHECK(*firstVoice(both.song(), 2).beats[1].chord ==
          ChordSymbol{.name = "Em/B",
                      .diagram = ChordDiagram{.firstFret = 7, .frets = {x, 8, 9, 9, 7, x}}});

    // Renaming a beat whose notes make no diagram keeps the one it had; a rest
    // takes a name; an empty name takes the symbol away; the free slot never.
    run(doc, setChordSymbol(doc.song(), at(1, 0), "D/F#"));
    CHECK(firstVoice(doc.song(), 1).beats[0].chord->diagram == imported->diagram);
    CHECK(firstVoice(doc.song(), 1).beats[0].chord->name == "D/F#");
    run(both, setChordSymbol(both.song(), at(0, 1), "N.C."));
    run(doc, setChordSymbol(doc.song(), at(0, 0), " "));
    CHECK(doc.undoName() == "Remove chord symbol");
    CHECK_FALSE(firstVoice(doc.song(), 0).beats[0].chord);
    CHECK(chordNameAt(doc.song(), at(0, 0)).empty());
    CHECK(setChordSymbol(doc.song(), at(0, 0), "").command == nullptr);
    CHECK(setChordSymbol(doc.song(), at(0, 2), "C").command == nullptr);
    CHECK(chordNameAt(doc.song(), at(0, 2)).empty());
    doc.undo();
    CHECK(chordNameAt(doc.song(), at(0, 0)) == "G");
}

TEST_CASE("Entry: chord symbols on staves without frets have no diagram", "[core][entry]") {
    Song song;
    song.appendMeasures(1);
    song.addTrack(Track::fromPreset(*findInstrumentPreset("piano")));
    song.addTrack(Track::fromPreset(*findInstrumentPreset("drum-kit")));
    Document doc(std::move(song));
    run(doc, enterPitch(doc.song(), at(0, 0), Step::C, kQuarter));
    run(doc, enterPitch(doc.song(), at(0, 0), Step::E, kQuarter, PitchMode::AddToChord));
    run(doc, setChordSymbol(doc.song(), at(0, 0), "C"));
    CHECK(*firstVoice(doc.song(), 0).beats[0].chord == ChordSymbol{.name = "C", .diagram = {}});
    const Caret drums{.track = 1, .string = 2};
    run(doc, toggleDrum(doc.song(), drums, kQuarter));
    run(doc, setChordSymbol(doc.song(), drums, "C"));
    CHECK_FALSE(doc.song().track(1).staff(0).measure(0).voices[0].beats[0].chord->diagram);
}

TEST_CASE("Entry: the clef changes from the caret's measure", "[core][entry][clef]") {
    // ADR-0087: one undo step, the staff's octave kept, the notes unchanged.
    Document doc(guitarSong());
    REQUIRE(doc.song().track(0).staff(0).clef() == Clef::Treble8vb);
    const std::vector<Beat> beats = firstVoice(doc.song(), 1).beats;
    run(doc, setClef(doc.song(), at(1, 0), Clef::Bass));
    CHECK(doc.undoName() == "Change clef");
    const Staff& staff = doc.song().track(0).staff(0);
    CHECK(staff.measure(1).clef == Clef::Bass8vb);
    CHECK(staff.clefAt(0) == Clef::Treble8vb);
    CHECK(staff.clefAt(2) == Clef::Bass8vb);
    CHECK(firstVoice(doc.song(), 1).beats == beats);

    // The clef in force changes nothing; the clef of the measure before
    // removes the change.
    CHECK(setClef(doc.song(), at(1, 0), Clef::Bass8vb).command == nullptr);
    CHECK(setClef(doc.song(), at(2, 0), Clef::Bass).command == nullptr);
    run(doc, setClef(doc.song(), at(1, 0), Clef::Treble));
    CHECK(doc.song().track(0).staff(0).measure(1).clef == std::nullopt);
    doc.undo();
    CHECK(doc.song().track(0).staff(0).measure(1).clef == Clef::Bass8vb);

    // C clefs have no octave form; drums keep their clef.
    run(doc, setClef(doc.song(), at(2, 0), Clef::Tenor));
    CHECK(doc.song().track(0).staff(0).measure(2).clef == Clef::Tenor);
    CHECK_THROWS_AS(setClef(doc.song(), at(0, 0), Clef::Percussion), std::invalid_argument);
    Song drums = guitarSong();
    drums.addTrack(Track::fromPreset(*findInstrumentPreset("drum-kit")));
    CHECK(setClef(drums, Caret{.track = 1, .measure = 1}, Clef::Bass).command == nullptr);
}

TEST_CASE("Entry: a measure repeat set at the caret plays the measure or two before it",
          "[core][entry][simile]") {
    // ADR-0102: one undo step; the measures with the sign lose their music;
    // taking the sign away writes out the music it played.
    Song song;
    song.appendMeasures(5);
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    Staff& guitar = song.track(0).staff(0);
    for (std::size_t m = 0; m < 5; ++m) {
        guitar.measure(m).voices[0].beats = {
            Beat{.duration = kWhole, .notes = {guitar.frettedNote(1, static_cast<int>(m))}}};
    }
    const std::vector<Beat> first = guitar.measure(0).voices[0].beats;
    const std::vector<Beat> third = guitar.measure(2).voices[0].beats;
    Document doc(std::move(song));
    const auto staff = [&doc]() -> const Staff& {
        return doc.song().track(0).staff(0);
    };

    CHECK(run(doc, setMeasureRepeat(doc.song(), at(1, 0), 1)) == at(1, 0));
    CHECK(doc.undoName() == "Repeat measure");
    CHECK(staff().measure(1).repeat == MeasureRepeat::One);
    CHECK(staff().measure(1).isEmpty());
    CHECK(repeatSource(doc.song(), staff(), 1) == 0);
    CHECK(measureRepeatAt(doc.song(), at(1, 0)) == 1);
    CHECK(measureRepeatAt(doc.song(), at(2, 0)) == 0);

    // The sign there already, nothing before, nothing after: no change.
    CHECK(setMeasureRepeat(doc.song(), at(1, 0), 1).command == nullptr);
    CHECK(setMeasureRepeat(doc.song(), at(0, 0), 1).command == nullptr);
    CHECK(setMeasureRepeat(doc.song(), at(1, 0), 2).command == nullptr);
    CHECK(setMeasureRepeat(doc.song(), at(4, 0), 2).command == nullptr);
    CHECK(setMeasureRepeat(doc.song(), at(2, 0), 0).command == nullptr);
    CHECK_THROWS_AS(setMeasureRepeat(doc.song(), at(2, 0), 3), std::invalid_argument);

    // Two measures: 3 and 4 play 1 (itself the measure before it) and 2.
    run(doc, setMeasureRepeat(doc.song(), at(3, 0), 2));
    CHECK(doc.undoName() == "Repeat two measures");
    CHECK(staff().measure(3).repeat == MeasureRepeat::TwoFirst);
    CHECK(staff().measure(4).repeat == MeasureRepeat::TwoSecond);
    CHECK(staff().measure(4).isEmpty());
    CHECK(repeatSource(doc.song(), staff(), 3) == 0);
    CHECK(repeatSource(doc.song(), staff(), 4) == 2);
    CHECK(measureRepeatAt(doc.song(), at(4, 0)) == 2);

    // Taken away from either measure, both are written out as they sounded.
    run(doc, setMeasureRepeat(doc.song(), at(4, 0), 0));
    CHECK(doc.undoName() == "Write out measure repeat");
    CHECK(staff().measure(3).repeat == MeasureRepeat::None);
    CHECK(staff().measure(4).repeat == MeasureRepeat::None);
    CHECK(staff().measure(3).voices[0].beats == first);
    CHECK(staff().measure(4).voices[0].beats == third);
    CHECK(staff().measure(1).repeat == MeasureRepeat::One);
    doc.undo();
    CHECK(staff().measure(3).repeat == MeasureRepeat::TwoFirst);

    // A one-measure sign on half of a two-measure repeat writes out the other.
    run(doc, setMeasureRepeat(doc.song(), at(4, 0), 1));
    CHECK(staff().measure(3).repeat == MeasureRepeat::None);
    CHECK(staff().measure(3).voices[0].beats == first);
    CHECK(staff().measure(4).repeat == MeasureRepeat::One);
    CHECK(repeatSource(doc.song(), staff(), 4) == 3);
}

TEST_CASE("Entry: a measure repeat needs measures of its length before it",
          "[core][entry][simile]") {
    Song song = guitarSong();
    song.appendMeasures(1);
    song.measureHeader(2).timeSignature = TimeSignature(3, 4);
    song.measureHeader(3).timeSignature = TimeSignature(3, 4);
    CHECK(setMeasureRepeat(song, at(2, 0), 1).command == nullptr);
    CHECK(setMeasureRepeat(song, at(3, 0), 2).command == nullptr);
    CHECK(setMeasureRepeat(song, at(3, 0), 1).command != nullptr);
    // Drum parts take signs too.
    song.addTrack(Track::fromPreset(*findInstrumentPreset("drum-kit")));
    CHECK(setMeasureRepeat(song, Caret{.track = 1, .measure = 1}, 1).command != nullptr);
}

TEST_CASE("Entry: beat text is written above the caret's beat", "[core][entry]") {
    // ADR-0081: on a note and on a rest, trimmed, one undo step each.
    Song song = guitarSong();
    song.track(0).staff(0).measure(2).voices[0].beats = {Beat{.duration = kWhole}};
    Document doc(std::move(song));
    run(doc, setBeatText(doc.song(), at(0, 0), "  let ring\n"));
    REQUIRE(firstVoice(doc.song(), 0).beats[0].text);
    CHECK(*firstVoice(doc.song(), 0).beats[0].text == "let ring");
    CHECK(beatTextAt(doc.song(), at(0, 0)) == "let ring");
    CHECK(doc.undoName() == "Set beat text");
    run(doc, setBeatText(doc.song(), at(2, 0), "tacet"));
    CHECK(beatTextAt(doc.song(), at(2, 0)) == "tacet");

    // The same text again, or any on the free slot, changes nothing.
    CHECK(setBeatText(doc.song(), at(0, 0), "let ring").command == nullptr);
    CHECK(setBeatText(doc.song(), at(0, 2), "solo").command == nullptr);
    CHECK(beatTextAt(doc.song(), at(0, 2)).empty());
    CHECK(beatTextAt(doc.song(), at(0, 1)).empty());

    // A text does not sound: the beat keeps its note.
    CHECK(firstVoice(doc.song(), 0).beats[0].notes.size() == 1);

    run(doc, setBeatText(doc.song(), at(0, 0), " "));
    CHECK_FALSE(firstVoice(doc.song(), 0).beats[0].text);
    CHECK(doc.undoName() == "Remove beat text");
    CHECK(setBeatText(doc.song(), at(0, 0), "").command == nullptr);
    doc.undo();
    CHECK(beatTextAt(doc.song(), at(0, 0)) == "let ring");
}

TEST_CASE("Entry: a verse typed as text replaces the verse of the caret's staff", "[core][entry]") {
    // ADR-0084: one undo step, read back as typed; syllables after the last
    // note are counted and dropped.
    Document doc(guitarSong());
    VerseEntry typed = setVerse(doc.song(), at(0, 1), 0, 0, "Hel-lo world_ a-gain");
    CHECK(typed.leftover == 2);
    run(doc, std::move(typed.entry));
    CHECK(doc.undoName() == "Set lyrics");
    CHECK(verseAt(doc.song(), at(1, 0), 0) == VerseText{.first = 0, .text = "Hel-lo world_"});
    REQUIRE(firstVoice(doc.song(), 1).beats[0].lyrics);
    CHECK((*firstVoice(doc.song(), 1).beats[0].lyrics)[0] ==
          Syllable{.text = "world", .hyphen = false, .extend = true});

    // Typed from measure 2: what the verse held before it stays (a chorus
    // typed after the first verse leaves it alone, ADR-0480), and so do the
    // other verses.
    run(doc, setVerse(doc.song(), at(0, 0), 1, 0, "oh").entry);
    run(doc, setVerse(doc.song(), at(0, 0), 0, 1, "Bye").entry);
    CHECK(verseAt(doc.song(), at(0, 0), 0) == VerseText{.first = 0, .text = "Hel-lo Bye"});
    CHECK(verseAt(doc.song(), at(0, 0), 1) == VerseText{.first = 0, .text = "oh"});
    run(doc, setVerse(doc.song(), at(0, 0), 0, 0, "").entry);
    run(doc, setVerse(doc.song(), at(0, 0), 0, 1, "Bye").entry);
    REQUIRE(firstVoice(doc.song(), 0).beats[0].lyrics);
    CHECK(firstVoice(doc.song(), 0).beats[0].lyrics->size() == 2);
    CHECK(verseAt(doc.song(), at(0, 0), 0) == VerseText{.first = 1, .text = "Bye"});
    CHECK(verseAt(doc.song(), at(0, 0), 1) == VerseText{.first = 0, .text = "oh"});

    // The same verse again changes nothing; an empty one takes it away.
    CHECK(setVerse(doc.song(), at(0, 0), 0, 1, "Bye").entry.command == nullptr);
    run(doc, setVerse(doc.song(), at(0, 0), 0, 0, " ").entry);
    CHECK(doc.undoName() == "Remove lyrics");
    CHECK(verseAt(doc.song(), at(0, 0), 0) == VerseText{});
    doc.undo();
    CHECK(verseAt(doc.song(), at(0, 0), 0) == VerseText{.first = 1, .text = "Bye"});
    CHECK_THROWS_AS(setVerse(doc.song(), at(0, 0), 0, 3, "x"), std::out_of_range);
}

TEST_CASE("Entry: a grace note leads from a piano's top note and doubles a drum hit",
          "[core][entry]") {
    Song song;
    song.appendMeasures(1);
    song.addTrack(Track::fromPreset(*findInstrumentPreset("piano")));
    song.addTrack(Track::fromPreset(*findInstrumentPreset("drum-kit")));
    Document doc(std::move(song));
    run(doc, enterPitch(doc.song(), at(0, 0), Step::C, kQuarter));
    run(doc, enterPitch(doc.song(), at(0, 0), Step::E, kQuarter, PitchMode::AddToChord));
    run(doc, addGraceNote(doc.song(), at(0, 0), 2, Duration(NoteValue::Eighth), false));
    const Beat& chord = firstVoice(doc.song(), 0).beats[0];
    REQUIRE(chord.graces.size() == 1);
    const int top = std::ranges::max(chord.notes, {}, [](const Note& note) {
                        return note.pitch.midiNumber();
                    }).pitch.midiNumber();
    CHECK(chord.graces[0].notes.front().pitch.midiNumber() == top + 2);

    // On a drum staff the grace note is the lane's hit again: a flam.
    const Caret drums{.track = 1, .string = 2};
    run(doc, toggleDrum(doc.song(), drums, kQuarter));
    run(doc, addGraceNote(doc.song(), drums, 5, Duration(NoteValue::Sixteenth), false));
    const Beat& hit = doc.song().track(1).staff(0).measure(0).voices[0].beats[0];
    REQUIRE(hit.graces.size() == 1);
    CHECK(hit.graces[0].notes == hit.notes);
}

TEST_CASE("Entry caret: right walks the beats, the free slot of a short measure, then on",
          "[core][entry]") {
    const Song song = guitarSong();
    Caret caret = at(0, 0, 3);
    const auto right = [&] {
        caret = moveCaret(song, caret, CaretMove::NextBeat);
        return caret;
    };
    CHECK(right() == at(0, 1, 3));
    CHECK(right() == at(0, 2, 3)); // the free slot after two quarters
    CHECK(onFreeSlot(song, caret));
    CHECK(right() == at(1, 0, 3));
    // A full measure has no free slot; an empty one has it at 0.
    CHECK(right() == at(2, 0, 3));
    CHECK(onFreeSlot(song, caret));
    CHECK(right() == at(2, 0, 3)); // the end of the song
}

TEST_CASE("Entry caret: left is the reverse of right", "[core][entry]") {
    const Song song = guitarSong();
    Caret caret = at(2, 0);
    const auto left = [&] {
        caret = moveCaret(song, caret, CaretMove::PreviousBeat);
        return caret;
    };
    CHECK(left() == at(1, 0));
    CHECK(left() == at(0, 2));
    CHECK(left() == at(0, 1));
    CHECK(left() == at(0, 0));
    CHECK(left() == at(0, 0)); // the start of the song
}

TEST_CASE("Entry caret: measure and string moves stop at the ends", "[core][entry]") {
    const Song song = guitarSong();
    CHECK(moveCaret(song, at(0, 1, 2), CaretMove::NextMeasure) == at(1, 0, 2));
    CHECK(moveCaret(song, at(2, 0), CaretMove::NextMeasure) == at(2, 0));
    CHECK(moveCaret(song, at(0, 1), CaretMove::PreviousMeasure) == at(0, 0));
    CHECK(moveCaret(song, at(1, 0), CaretMove::PreviousMeasure) == at(0, 0));
    CHECK(moveCaret(song, at(0, 0, 1), CaretMove::StringUp) == at(0, 0, 1));
    CHECK(moveCaret(song, at(0, 0, 1), CaretMove::StringDown) == at(0, 0, 2));
    CHECK(moveCaret(song, at(0, 0, 6), CaretMove::StringDown) == at(0, 0, 6));
    CHECK(moveCaret(song, at(0, 0, 4), CaretMove::StringUp) == at(0, 0, 3));
}

TEST_CASE("Entry caret: a caret is clamped back into the song", "[core][entry]") {
    Song song = guitarSong();
    CHECK(clampCaret(
              song,
              Caret{.track = 5, .staff = 3, .measure = 9, .voice = 7, .beat = 9, .string = 9}) ==
          Caret{.track = 0, .staff = 0, .measure = 2, .voice = 3, .beat = 0, .string = 6});
    CHECK(clampCaret(song, at(0, 7, 0)) == at(0, 2, 1));
    CHECK(clampCaret(song, at(1, 4)) == at(1, 0)); // a full measure: its last beat
    // A staff without a tuning has one line of entry.
    song.addTrack(Track::fromPreset(*findInstrumentPreset("piano")));
    CHECK(clampCaret(song, Caret{.track = 1, .staff = 1, .string = 4}) ==
          Caret{.track = 1, .staff = 1, .string = 1});
    CHECK_THROWS_AS(clampCaret(Song{}, Caret{}), std::invalid_argument);
}

// ---- Edits --------------------------------------------------------------------------

TEST_CASE("Entry: a fret on the free slot adds a beat, on a beat it sets the string's note",
          "[core][entry]") {
    Document doc(guitarSong());
    const Staff& staff = doc.song().track(0).staff(0);

    Entry entry = enterFret(doc.song(), at(0, 2, 3), 2, kHalf);
    REQUIRE(entry.command != nullptr);
    CHECK(entry.command->name() == "Enter note");
    CHECK(run(doc, std::move(entry)) == at(0, 2, 3));
    const Voice& voice = firstVoice(doc.song(), 0);
    REQUIRE(voice.beats.size() == 3);
    CHECK(voice.beats[2] == Beat{.duration = kHalf, .notes = {staff.frettedNote(3, 2)}});

    // Another string joins the chord; the same string is replaced, keeping its
    // effects; the beat keeps its duration whatever the input duration is.
    (void)run(doc, enterFret(doc.song(), at(0, 2, 1), 0, kQuarter));
    // Chords keep their notes from the highest string down.
    CHECK(firstVoice(doc.song(), 0).beats[2].notes ==
          std::vector<Note>{staff.frettedNote(1, 0), staff.frettedNote(3, 2)});
    {
        Measure accented = staff.measure(0);
        accented.voices[0].beats[2].notes[1].effects.accent = Accent::Accent;
        doc.execute(std::make_unique<ReplaceMeasure>(0, 0, 0, std::move(accented)));
    }
    (void)run(doc, enterFret(doc.song(), at(0, 2, 3), 4, kQuarter));
    const Beat& chord = firstVoice(doc.song(), 0).beats[2];
    CHECK(chord.duration == kHalf);
    REQUIRE(chord.notes.size() == 2);
    Note accented = staff.frettedNote(3, 4);
    accented.effects.accent = Accent::Accent;
    CHECK(hasNote(chord, accented));
    CHECK(hasNote(chord, staff.frettedNote(1, 0)));

    // Undo goes back one keystroke at a time.
    doc.undo();
    CHECK(firstVoice(doc.song(), 0).beats[2].notes.size() == 2);
    CHECK(hasNote(firstVoice(doc.song(), 0).beats[2], staff.frettedNote(1, 0)));
    doc.undo();
    doc.undo();
    doc.undo();
    CHECK(firstVoice(doc.song(), 0).beats.size() == 2);
}

TEST_CASE("Entry: a fret on a rest makes a note of the rest's duration, spelled in the key",
          "[core][entry]") {
    Song song = guitarSong();
    song.measureHeader(2).keySignature = KeySignature(-1, KeyMode::Major); // F major
    song.track(0).staff(0).measure(2).voices[0].beats = {Beat{.duration = kHalf}};
    Document doc(std::move(song));
    (void)run(doc, enterFret(doc.song(), at(2, 0, 3), 3, kQuarter));
    const Beat& beat = firstVoice(doc.song(), 2).beats[0];
    CHECK(beat.duration == kHalf);
    REQUIRE(beat.notes.size() == 1);
    // G string, third fret: B-flat in F major, not A-sharp.
    CHECK(beat.notes[0].pitch == Pitch(Step::B, -1, 3));
    CHECK(beat.notes[0].position == FretPosition{.string = 3, .fret = 3});
}

TEST_CASE("Entry: frets need a tuning and a neck", "[core][entry]") {
    Song song = guitarSong();
    song.addTrack(Track::fromPreset(*findInstrumentPreset("piano")));
    CHECK(enterFret(song, Caret{.track = 1}, 3, kQuarter).refused == Refusal::NeedsStrings);
    for (const int fret : {99, -1, Tuning::kMaxFret + 1}) {
        const Entry off = enterFret(song, at(0, 0, 1), fret, kQuarter);
        CHECK(off.command == nullptr);
        CHECK(off.refused == Refusal::OffTheNeck);
    }
    CHECK_FALSE(enterFret(song, at(0, 0, 1), Tuning::kMaxFret, kQuarter).refused);
}

TEST_CASE("Entry: a beat's duration changes, the free slot has none", "[core][entry]") {
    Document doc(guitarSong());
    Entry entry = setBeatDuration(doc.song(), at(0, 1), kHalf);
    REQUIRE(entry.command != nullptr);
    CHECK(entry.command->name() == "Change duration");
    CHECK(run(doc, std::move(entry)) == at(0, 1));
    CHECK(firstVoice(doc.song(), 0).beats[1].duration == kHalf);
    // The same duration changes nothing, and the free slot has none.
    CHECK(setBeatDuration(doc.song(), at(0, 1), kHalf).command == nullptr);
    CHECK(setBeatDuration(doc.song(), at(2, 0), kHalf).command == nullptr);
}

TEST_CASE("Entry: delete removes the string's note, then the rest", "[core][entry]") {
    Document doc(guitarSong());
    // No note on string 1 of the second beat: nothing to delete.
    CHECK(deleteAtCaret(doc.song(), at(0, 1, 1)).command == nullptr);
    Entry entry = deleteAtCaret(doc.song(), at(0, 1, 5));
    REQUIRE(entry.command != nullptr);
    CHECK(entry.command->name() == "Delete");
    CHECK(run(doc, std::move(entry)) == at(0, 1, 5));
    CHECK(firstVoice(doc.song(), 0).beats[1] == Beat{.duration = kQuarter});
    // On the rest, the beat goes and the caret is on the free slot.
    CHECK(run(doc, deleteAtCaret(doc.song(), at(0, 1, 5))) == at(0, 1, 5));
    CHECK(firstVoice(doc.song(), 0).beats.size() == 1);
    CHECK(onFreeSlot(doc.song(), at(0, 1, 5)));
    CHECK(deleteAtCaret(doc.song(), at(0, 1, 5)).command == nullptr);
}

TEST_CASE("Entry: the last note deleted takes its marks, and those of the place stay",
          "[core][entry]") {
    Song song = guitarSong();
    const Staff& staff = song.track(0).staff(0);
    Beat marked{.duration = kQuarter, .notes = {staff.frettedNote(3, 5), staff.frettedNote(5, 2)}};
    marked.graces = {
        Grace{.duration = Duration(NoteValue::Eighth), .notes = {staff.frettedNote(3, 3)}}};
    marked.effects.strum = Strum::Down;
    marked.effects.tremoloPicking = NoteValue::Sixteenth;
    marked.effects.breath = Breath::Comma;
    marked.effects.fermata = Fermata::Normal;
    marked.text = SharedOptional<std::string>(std::string("solo"));
    song.track(0).staff(0).measure(0).voices[0].beats[0] = marked;
    Document doc(std::move(song));

    // One note of the chord goes, and the beat keeps what it has.
    run(doc, deleteAtCaret(doc.song(), at(0, 0, 5)));
    CHECK(firstVoice(doc.song(), 0).beats[0].effects == marked.effects);
    CHECK(firstVoice(doc.song(), 0).beats[0].graces == marked.graces);
    run(doc, deleteAtCaret(doc.song(), at(0, 0, 3)));
    CHECK(firstVoice(doc.song(), 0).beats[0] ==
          Beat{.duration = kQuarter, .effects = {.fermata = Fermata::Normal}, .text = marked.text});
}

TEST_CASE("Entry: a whole beat goes, and a rest is inserted before the caret", "[core][entry]") {
    Document doc(guitarSong());
    Entry removed = deleteBeat(doc.song(), at(0, 0, 2));
    REQUIRE(removed.command != nullptr);
    CHECK(removed.command->name() == "Delete beat");
    CHECK(run(doc, std::move(removed)) == at(0, 0, 2));
    REQUIRE(firstVoice(doc.song(), 0).beats.size() == 1);
    CHECK(deleteBeat(doc.song(), at(0, 1)).command == nullptr); // the free slot

    Entry inserted = insertRest(doc.song(), at(0, 0, 2), kHalf);
    REQUIRE(inserted.command != nullptr);
    CHECK(inserted.command->name() == "Insert rest");
    CHECK(run(doc, std::move(inserted)) == at(0, 0, 2));
    const Voice& voice = firstVoice(doc.song(), 0);
    REQUIRE(voice.beats.size() == 2);
    CHECK(voice.beats[0] == Beat{.duration = kHalf});
    CHECK(voice.beats[1].notes.size() == 1);
    // On the free slot the rest is added at the end.
    CHECK(run(doc, insertRest(doc.song(), at(0, 2), kQuarter)) == at(0, 2));
    CHECK(firstVoice(doc.song(), 0).beats.size() == 3);
}

// ---- Note names ---------------------------------------------------------------------

namespace {

/// A flute in 4/4 over two empty measures.
Song fluteSong() {
    Song song;
    song.appendMeasures(2);
    song.addTrack(Track::fromPreset(*findInstrumentPreset("flute")));
    return song;
}

} // namespace

TEST_CASE("Entry: a note name on the free slot adds the nearest such note", "[core][entry]") {
    Document doc(fluteSong());
    Entry entry = enterPitch(doc.song(), at(0, 0), Step::C, kQuarter);
    REQUIRE(entry.command != nullptr);
    CHECK(entry.command->name() == "Enter note");
    CHECK(run(doc, std::move(entry)) == at(0, 0));
    // Nothing before it: the C nearest the middle line of the treble staff (B4).
    const Voice& voice = firstVoice(doc.song(), 0);
    REQUIRE(voice.beats.size() == 1);
    CHECK(voice.beats[0] ==
          Beat{.duration = kQuarter, .notes = {Note{.pitch = Pitch(Step::C, 0, 5)}}});
}

TEST_CASE("Entry: each note name follows the previous note, across measures", "[core][entry]") {
    Document doc(fluteSong());
    Caret caret = at(0, 0);
    const auto type = [&](Step step) {
        caret = run(doc, enterPitch(doc.song(), caret, step, kQuarter));
        const Beat& beat = firstVoice(doc.song(), caret.measure).beats[caret.beat];
        caret = moveCaret(doc.song(), caret, CaretMove::NextBeat);
        return beat.notes.at(0).pitch;
    };
    CHECK(type(Step::C) == Pitch(Step::C, 0, 5));
    CHECK(type(Step::E) == Pitch(Step::E, 0, 5)); // a third up, not a sixth down
    CHECK(type(Step::A) == Pitch(Step::A, 0, 5)); // a fourth up, not a fifth down
    CHECK(type(Step::G) == Pitch(Step::G, 0, 5)); // a step down, not a sixth up
    // The next measure looks back at the last note of this one.
    REQUIRE(caret == at(1, 0));
    CHECK(type(Step::B) == Pitch(Step::B, 0, 5));
    // A rest in between is skipped.
    REQUIRE(run(doc, insertRest(doc.song(), caret, kQuarter)) == at(1, 1));
    caret = at(1, 2);
    CHECK(type(Step::G) == Pitch(Step::G, 0, 5));
}

TEST_CASE("Entry: a note name takes the key's accidental and keeps a rest's duration",
          "[core][entry]") {
    Song song = fluteSong();
    song.measureHeader(0).keySignature = KeySignature(2, KeyMode::Major); // D major
    song.track(0).staff(0).measure(0).voices[0].beats = {Beat{.duration = kHalf}};
    Document doc(std::move(song));
    REQUIRE(run(doc, enterPitch(doc.song(), at(0, 0), Step::F, kQuarter)) == at(0, 0));
    const Beat& beat = firstVoice(doc.song(), 0).beats[0];
    CHECK(beat.duration == kHalf);
    // Three steps below the middle line (B4), not four above.
    CHECK(beat.notes == std::vector<Note>{Note{.pitch = Pitch(Step::F, 1, 4)}});
    // The same name again changes nothing; another replaces the note.
    CHECK(enterPitch(doc.song(), at(0, 0), Step::F, kQuarter).command == nullptr);
    run(doc, enterPitch(doc.song(), at(0, 0), Step::C, kQuarter));
    CHECK(firstVoice(doc.song(), 0).beats[0].notes ==
          std::vector<Note>{Note{.pitch = Pitch(Step::C, 1, 5)}});
}

TEST_CASE("Entry: a transposing instrument takes note names as it is written", "[core][entry]") {
    Song song;
    song.appendMeasures(1);
    song.addTrack(Track::fromPreset(*findInstrumentPreset("trumpet")));
    song.measureHeader(0).keySignature = KeySignature(-1, KeyMode::Major); // F, written in G
    Document doc(std::move(song));
    // A written B (on the middle line) sounds A; a written F sharp sounds E.
    run(doc, enterPitch(doc.song(), at(0, 0), Step::B, kQuarter));
    run(doc, enterPitch(doc.song(), at(0, 1), Step::F, kQuarter));
    const Voice& voice = firstVoice(doc.song(), 0);
    REQUIRE(voice.beats.size() == 2);
    CHECK(voice.beats[0].notes.at(0).pitch == Pitch(Step::A, 0, 4));
    CHECK(voice.beats[1].notes.at(0).pitch == Pitch(Step::E, 0, 4));
}

TEST_CASE("Entry: on tablature a note name goes on the caret's string or the nearest one",
          "[core][entry]") {
    Document doc(guitarSong());
    const StringRules byCaret{.proposal = StringProposal::Caret};
    // The last note before measure 2 is E4 (written E5): A is a fourth up, A4.
    Entry onCaret = enterPitch(doc.song(), at(2, 0, 3), Step::A, kQuarter, PitchMode::Replace,
                               TypingMode::Overwrite, byCaret);
    CHECK(onCaret.caret == at(2, 0, 3));
    run(doc, std::move(onCaret));
    CHECK(firstVoice(doc.song(), 2).beats[0].notes ==
          std::vector<Note>{doc.song().track(0).staff(0).frettedNote(3, 14)});
    // After B2 the A is A2, which the first string cannot reach: the fifth can.
    CHECK(run(doc, enterPitch(doc.song(), at(0, 2, 1), Step::A, kQuarter, PitchMode::Replace,
                              TypingMode::Overwrite, byCaret)) == at(0, 2, 5));
    CHECK(firstVoice(doc.song(), 0).beats[2].notes ==
          std::vector<Note>{doc.song().track(0).staff(0).frettedNote(5, 0)});
}

TEST_CASE("Entry: a note name added to a chord goes above its highest note", "[core][entry]") {
    Document doc(fluteSong());
    run(doc, enterPitch(doc.song(), at(0, 0), Step::C, kQuarter));
    run(doc, enterPitch(doc.song(), at(0, 0), Step::E, kQuarter, PitchMode::AddToChord));
    run(doc, enterPitch(doc.song(), at(0, 0), Step::C, kQuarter, PitchMode::AddToChord));
    CHECK(firstVoice(doc.song(), 0).beats[0].notes ==
          std::vector<Note>{Note{.pitch = Pitch(Step::C, 0, 6)},
                            Note{.pitch = Pitch(Step::E, 0, 5)},
                            Note{.pitch = Pitch(Step::C, 0, 5)}});
    // On the free slot a chord note starts a beat.
    run(doc, enterPitch(doc.song(), at(0, 1), Step::G, kQuarter, PitchMode::AddToChord));
    CHECK(firstVoice(doc.song(), 0).beats[1].notes.size() == 1);

    // On tablature it takes the nearest string without a note: G4 over E4.
    Document guitar(guitarSong());
    CHECK(run(guitar, enterPitch(guitar.song(), at(1, 0, 1), Step::G, kQuarter,
                                 PitchMode::AddToChord, TypingMode::Overwrite,
                                 {.proposal = StringProposal::Caret})) == at(1, 0, 2));
    const Staff& staff = guitar.song().track(0).staff(0);
    CHECK(firstVoice(guitar.song(), 1).beats[0].notes ==
          std::vector<Note>{staff.frettedNote(1, 0), staff.frettedNote(2, 8)});
}

TEST_CASE("Entry: a first note name starts near the middle line of the clef in force",
          "[core][entry][clef]") {
    Document doc(fluteSong());
    run(doc, setClef(doc.song(), at(0, 0), Clef::Bass));
    CHECK(doc.song().track(0).staff(0).measure(0).clef == Clef::Bass);
    // The C nearest D3, the middle line of the bass staff, not of the treble staff.
    run(doc, enterPitch(doc.song(), at(0, 0), Step::C, kQuarter));
    CHECK(firstVoice(doc.song(), 0).beats.at(0).notes.at(0).pitch == Pitch(Step::C, 0, 3));
}

TEST_CASE("Entry: note names need a pitched staff and the MIDI range", "[core][entry]") {
    Song song = fluteSong();
    song.addTrack(Track::fromPreset(*findInstrumentPreset("drum-kit")));
    CHECK(enterPitch(song, Caret{.track = 1}, Step::C, kQuarter).refused == Refusal::NoNoteNames);
    // Up and up in a chord until the notes leave MIDI 127.
    Document doc(std::move(song));
    run(doc, enterPitch(doc.song(), at(0, 0), Step::C, kQuarter));
    const auto addC = [&] {
        doc.execute(
            enterPitch(doc.song(), at(0, 0), Step::C, kQuarter, PitchMode::AddToChord).command);
    };
    addC(); // C6
    addC(); // C7
    addC(); // C8
    addC(); // C9 (MIDI 120)
    const Entry above = enterPitch(doc.song(), at(0, 0), Step::C, kQuarter, PitchMode::AddToChord);
    CHECK(above.command == nullptr);
    CHECK(above.refused == Refusal::OutOfRange);
}

// ---- Notes put where they are written (ADR-0200) ---------------------------

TEST_CASE("Entry: a note put where it is written keeps that octave and the key's accidental",
          "[core][entry][written]") {
    Song song = fluteSong();
    song.measureHeader(0).keySignature = KeySignature(2, KeyMode::Major); // D major
    Document doc(std::move(song));
    // E6 (6 * 7 + 2), far from the middle line: no nearest octave is picked.
    Entry high = enterWritten(doc.song(), at(0, 0), 44, kQuarter);
    REQUIRE(high.command != nullptr);
    CHECK(high.command->name() == "Enter note");
    CHECK(run(doc, std::move(high)) == at(0, 0));
    // F4 in D major is F sharp.
    run(doc, enterWritten(doc.song(), at(0, 1), 31, kQuarter));
    const Voice& voice = firstVoice(doc.song(), 0);
    REQUIRE(voice.beats.size() == 2);
    CHECK(voice.beats[0] ==
          Beat{.duration = kQuarter, .notes = {Note{.pitch = Pitch(Step::E, 0, 6)}}});
    CHECK(voice.beats[1].notes == std::vector<Note>{Note{.pitch = Pitch(Step::F, 1, 4)}});
    // The same place again changes nothing; another replaces the note.
    CHECK(enterWritten(doc.song(), at(0, 1), 31, kQuarter).command == nullptr);
    run(doc, enterWritten(doc.song(), at(0, 1), 28, kQuarter));
    CHECK(firstVoice(doc.song(), 0).beats[1].notes ==
          std::vector<Note>{Note{.pitch = Pitch(Step::C, 1, 4)}});
}

TEST_CASE("Entry: a note put where it is written joins the chord in its place",
          "[core][entry][written]") {
    Document doc(fluteSong());
    run(doc, enterWritten(doc.song(), at(0, 0), 35, kQuarter));                        // C5
    run(doc, enterWritten(doc.song(), at(0, 0), 37, kQuarter, PitchMode::AddToChord)); // E5
    run(doc, enterWritten(doc.song(), at(0, 0), 32, kQuarter, PitchMode::AddToChord)); // G4
    CHECK(firstVoice(doc.song(), 0).beats[0].notes ==
          std::vector<Note>{Note{.pitch = Pitch(Step::E, 0, 5)},
                            Note{.pitch = Pitch(Step::C, 0, 5)},
                            Note{.pitch = Pitch(Step::G, 0, 4)}});
    // A note the chord has already changes nothing.
    CHECK(enterWritten(doc.song(), at(0, 0), 35, kQuarter, PitchMode::AddToChord).command ==
          nullptr);
    // Typing a note name still puts it above the highest.
    run(doc, enterPitch(doc.song(), at(0, 0), Step::C, kQuarter, PitchMode::AddToChord));
    CHECK(firstVoice(doc.song(), 0).beats[0].notes.front().pitch == Pitch(Step::C, 0, 6));
}

TEST_CASE("Entry: a note put where it is written sounds as the staff writes it",
          "[core][entry][written]") {
    // A trumpet's written B4 sounds A4.
    Song brass;
    brass.appendMeasures(1);
    brass.addTrack(Track::fromPreset(*findInstrumentPreset("trumpet")));
    Document trumpet(std::move(brass));
    run(trumpet, enterWritten(trumpet.song(), at(0, 0), 34, kQuarter));
    CHECK(firstVoice(trumpet.song(), 0).beats.at(0).notes.at(0).pitch == Pitch(Step::A, 0, 4));

    // Under an 8va line the beat's C5 sounds C6; on a new beat there is no line.
    Song song = fluteSong();
    song.track(0).staff(0).measure(0).voices[0].beats = {
        Beat{.duration = kQuarter, .effects = {.ottava = Ottava::Alta}}};
    Document doc(std::move(song));
    run(doc, enterWritten(doc.song(), at(0, 0), 35, kQuarter));
    run(doc, enterWritten(doc.song(), at(0, 1), 35, kQuarter));
    const Voice& voice = firstVoice(doc.song(), 0);
    CHECK(voice.beats.at(0).notes.at(0).pitch == Pitch(Step::C, 0, 6));
    CHECK(voice.beats.at(1).notes.at(0).pitch == Pitch(Step::C, 0, 5));

    // On a guitar, written an octave above its sound, a written E5 is the open
    // first string; an E3 the open sixth, whatever string the caret is on.
    Document guitar(guitarSong());
    const Staff& staff = guitar.song().track(0).staff(0);
    CHECK(run(guitar, enterWritten(guitar.song(), at(2, 0, 1), 37, kQuarter)) == at(2, 0, 1));
    CHECK(firstVoice(guitar.song(), 2).beats.at(0).notes ==
          std::vector<Note>{staff.frettedNote(1, 0)});
    CHECK(run(guitar, enterWritten(guitar.song(), at(2, 1, 1), 23, kQuarter)) == at(2, 1, 6));
    CHECK(firstVoice(guitar.song(), 2).beats.at(1).notes ==
          std::vector<Note>{staff.frettedNote(6, 0)});
}

TEST_CASE("Entry: notes put where they are written need a pitched staff and the MIDI range",
          "[core][entry][written]") {
    Song song = fluteSong();
    song.addTrack(Track::fromPreset(*findInstrumentPreset("drum-kit")));
    CHECK(enterWritten(song, Caret{.track = 1}, 35, kQuarter).refused == Refusal::NoNoteNames);
    CHECK(enterWritten(song, at(0, 0), 7 * 11, kQuarter).refused == Refusal::OutOfRange); // C11
    CHECK(enterWritten(song, at(0, 0), -8, kQuarter).refused == Refusal::OutOfRange);
}

TEST_CASE("Entry: a pitch moves by semitones, a fretted note along its string", "[core][entry]") {
    Document doc(fluteSong());
    run(doc, enterPitch(doc.song(), at(0, 0), Step::C, kQuarter));
    run(doc, enterPitch(doc.song(), at(0, 0), Step::E, kQuarter, PitchMode::AddToChord));
    Entry up = shiftPitch(doc.song(), at(0, 0), 2);
    REQUIRE(up.command != nullptr);
    CHECK(up.command->name() == "Change pitch");
    run(doc, std::move(up));
    CHECK(firstVoice(doc.song(), 0).beats[0].notes ==
          std::vector<Note>{Note{.pitch = Pitch(Step::F, 1, 5)},
                            Note{.pitch = Pitch(Step::D, 0, 5)}});
    run(doc, shiftPitch(doc.song(), at(0, 0), -12));
    CHECK(firstVoice(doc.song(), 0).beats[0].notes.at(1).pitch == Pitch(Step::D, 0, 4));
    CHECK(shiftPitch(doc.song(), at(0, 0), 100).refused == Refusal::OutOfRange);
    CHECK(shiftPitch(doc.song(), at(0, 1), 1).command == nullptr); // the free slot

    Song song = guitarSong();
    song.track(0).staff(0).measure(1).voices[0].beats[0].notes[0].effects.letRing = true;
    Document guitar(std::move(song));
    run(guitar, shiftPitch(guitar.song(), at(1, 0, 1), 3));
    Note expected = guitar.song().track(0).staff(0).frettedNote(1, 3);
    expected.effects.letRing = true;
    CHECK(firstVoice(guitar.song(), 1).beats[0].notes == std::vector<Note>{expected});
    CHECK(shiftPitch(guitar.song(), at(1, 0, 2), 1).command == nullptr); // no note on string 2
    CHECK(shiftPitch(guitar.song(), at(1, 0, 1), -4).refused == Refusal::OffTheNeck);
}

TEST_CASE("Entry: a drum has no pitch to move", "[core][entry]") {
    Song song = guitarSong();
    song.addTrack(Track::fromPreset(*findInstrumentPreset("drum-kit")));
    Document doc(std::move(song));
    const Caret drums{.track = 1, .string = 2};
    run(doc, toggleDrum(doc.song(), drums, kQuarter));
    for (const int semitones : {1, -1, 12}) {
        const Entry moved = shiftPitch(doc.song(), drums, semitones);
        CHECK(moved.command == nullptr);
        CHECK_FALSE(moved.refused);
        CHECK(moved.caret == drums);
    }
}

TEST_CASE("Entry: delete on a staff without strings leaves a rest", "[core][entry]") {
    Document doc(fluteSong());
    run(doc, enterPitch(doc.song(), at(0, 0), Step::C, kHalf));
    run(doc, enterPitch(doc.song(), at(0, 0), Step::E, kQuarter, PitchMode::AddToChord));
    run(doc, deleteAtCaret(doc.song(), at(0, 0)));
    CHECK(firstVoice(doc.song(), 0).beats == std::vector<Beat>{Beat{.duration = kHalf}});
}

TEST_CASE("Entry: swapVoices, moveVoice and clearVoice edit one measure and undo cleanly",
          "[core][entry][voices]") {
    Document doc(fluteSong());
    run(doc, enterPitch(doc.song(), at(0, 0), Step::C, kQuarter));
    Caret v2 = at(0, 0);
    v2.voice = 1;
    run(doc, enterPitch(doc.song(), v2, Step::E, kHalf));
    const Voice origV1 = doc.song().track(0).staff(0).measure(0).voices[0];
    const Voice origV2 = doc.song().track(0).staff(0).measure(0).voices[1];

    // No-op cases produce no command, invalid voice indices throw.
    CHECK(swapVoices(doc.song(), at(0, 0), 0, 0).command == nullptr);
    CHECK(swapVoices(doc.song(), at(0, 0), 2, 3).command == nullptr);
    CHECK_THROWS_AS(swapVoices(doc.song(), at(0, 0), 0, 4), std::out_of_range);
    CHECK_THROWS_AS(moveVoice(doc.song(), at(0, 0), 4, 0), std::out_of_range);

    // Swap voices 1 and 2, then undo back.
    run(doc, swapVoices(doc.song(), at(0, 0), 0, 1));
    CHECK(doc.song().track(0).staff(0).measure(0).voices[0] == origV2);
    CHECK(doc.song().track(0).staff(0).measure(0).voices[1] == origV1);
    doc.undo();
    CHECK(doc.song().track(0).staff(0).measure(0).voices[0] == origV1);
    CHECK(doc.song().track(0).staff(0).measure(0).voices[1] == origV2);

    // A voice with notes of its own is not written over.
    CHECK(moveVoice(doc.song(), at(0, 0), 0, 1).refused == Refusal::VoiceTaken);
    // Nor is one whose rests hold a chord name, as a chord sheet's do.
    Song named = doc.song();
    named.track(0).staff(0).measure(0).voices[3].beats = {
        Beat{.duration = kHalf, .text = SharedOptional<std::string>(std::string("N.C."))}};
    CHECK(moveVoice(named, at(0, 0), 0, 3).refused == Refusal::VoiceTaken);
    named.track(0).staff(0).measure(0).voices[3].beats = {Beat{.duration = kHalf}};
    CHECK(moveVoice(named, at(0, 0), 0, 3).command != nullptr);

    // Move voice 2 -> voice 3 follows caret when caret is on voice 2.
    CHECK(moveVoice(doc.song(), at(0, 0), 2, 0).command == nullptr);
    const Caret movedCaret = run(doc, moveVoice(doc.song(), v2, 1, 2));
    CHECK(movedCaret.voice == 2);
    CHECK(doc.song().track(0).staff(0).measure(0).voices[1].isEmpty());
    CHECK(doc.song().track(0).staff(0).measure(0).voices[2] == origV2);

    // Clear voice 3 empties it and resets caret beat to 0; undo restores it.
    const Caret clearedCaret = run(doc, clearVoice(doc.song(), movedCaret));
    CHECK(clearedCaret.beat == 0);
    CHECK(doc.song().track(0).staff(0).measure(0).voices[2].isEmpty());
    CHECK(clearVoice(doc.song(), clearedCaret).command == nullptr);
    doc.undo();
    CHECK(doc.song().track(0).staff(0).measure(0).voices[2] == origV2);
}

TEST_CASE("Entry: setNoteVelocity sets offset, value and dynamic across tied chains",
          "[core][entry][velocity]") {
    Document doc(guitarSong());
    const Caret c0 = at(0, 0, 6);
    const Caret c1 = at(0, 1, 5);

    // Invalid NoteVelocity arguments throw std::invalid_argument.
    CHECK_THROWS_AS(
        setNoteVelocity(doc.song(), c0, NoteVelocity{.mode = VelocityMode::Dynamic, .value = 1}),
        std::invalid_argument);
    CHECK_THROWS_AS(
        setNoteVelocity(doc.song(), c0, NoteVelocity{.mode = VelocityMode::Dynamic, .value = -1}),
        std::invalid_argument);
    CHECK_THROWS_AS(
        setNoteVelocity(doc.song(), c0, NoteVelocity{.mode = VelocityMode::Offset, .value = -128}),
        std::invalid_argument);
    CHECK_THROWS_AS(
        setNoteVelocity(doc.song(), c0, NoteVelocity{.mode = VelocityMode::Value, .value = 0}),
        std::invalid_argument);
    CHECK_THROWS_AS(
        setNoteVelocity(doc.song(), c0, NoteVelocity{.mode = VelocityMode::Value, .value = -5}),
        std::invalid_argument);
    CHECK_THROWS_AS(
        setNoteVelocity(doc.song(), c0, NoteVelocity{.mode = static_cast<VelocityMode>(99)}),
        std::invalid_argument);

    // Nothing at caret: rest/string without note or free slot.
    CHECK(setNoteVelocity(doc.song(), at(0, 0, 1),
                          NoteVelocity{.mode = VelocityMode::Value, .value = 90})
              .refused == Refusal::NothingAtCaret);
    CHECK(setNoteVelocity(doc.song(), at(0, 2, 6),
                          NoteVelocity{.mode = VelocityMode::Value, .value = 90})
              .refused == Refusal::NothingAtCaret);

    // Unchanged default (Dynamic, 0) is a zero-undo no-op.
    const Entry noopDefault = setNoteVelocity(doc.song(), c0, NoteVelocity{});
    CHECK(noopDefault.command == nullptr);
    CHECK_FALSE(noopDefault.refused.has_value());

    // Set Offset (+15) and Value (110); untouched measures stay shared.
    const SharedValue<Measure> sharedM1 = doc.song().track(0).staff(0).sharedMeasure(1);
    const NoteVelocity plus15{.mode = VelocityMode::Offset, .value = 15};
    run(doc, setNoteVelocity(doc.song(), c0, plus15));
    CHECK(doc.undoName() == "Change note velocity");
    CHECK(firstVoice(doc.song(), 0).beats[0].notes[0].effects.velocity == plus15);
    CHECK(doc.song().track(0).staff(0).sharedMeasure(1).shares(sharedM1));
    CHECK(setNoteVelocity(doc.song(), c0, plus15).command == nullptr);

    const NoteVelocity explicit110{.mode = VelocityMode::Value, .value = 110};
    run(doc, setNoteVelocity(doc.song(), c1, explicit110));
    CHECK(firstVoice(doc.song(), 0).beats[1].notes[0].effects.velocity == explicit110);

    // Reset back to Dynamic.
    run(doc, setNoteVelocity(doc.song(), c0, NoteVelocity{}));
    CHECK(firstVoice(doc.song(), 0).beats[0].notes[0].effects.velocity == NoteVelocity{});
    doc.undo();
    CHECK(firstVoice(doc.song(), 0).beats[0].notes[0].effects.velocity == plus15);

    // Tied chain across barlines: editing either attack or continuation updates the chain.
    Song tiedSong;
    tiedSong.appendMeasures(2);
    tiedSong.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    Staff& staff = tiedSong.track(0).staff(0);
    Note attack = staff.frettedNote(6, 3);
    Note cont = staff.frettedNote(6, 3);
    cont.effects.tiedFromPrevious = true;
    staff.measure(0).voices[0].beats = {Beat{.duration = kWhole, .notes = {attack}}};
    staff.measure(1).voices[0].beats = {Beat{.duration = kWhole, .notes = {cont}}};
    Document tiedDoc(std::move(tiedSong));

    const NoteVelocity minus10{.mode = VelocityMode::Offset, .value = -10};
    run(tiedDoc, setNoteVelocity(tiedDoc.song(), at(1, 0, 6), minus10));
    CHECK(tiedDoc.undoName() == "Change note velocity");
    CHECK(firstVoice(tiedDoc.song(), 0).beats[0].notes[0].effects.velocity == minus10);
    CHECK(firstVoice(tiedDoc.song(), 1).beats[0].notes[0].effects.velocity == minus10);
    CHECK(setNoteVelocity(tiedDoc.song(), at(0, 0, 6), minus10).command == nullptr);
}

TEST_CASE("Entry: setNoteTiming edits attack of tied chains and checks invariants",
          "[core][entry][timing]") {
    STATIC_CHECK(sizeof(NoteTiming) == 4);
    STATIC_CHECK(NoteTiming{}.isValid());
    STATIC_CHECK_FALSE(NoteTiming{}.isCustom());

    Document doc(guitarSong());
    const Caret c0 = at(0, 0, 6);
    const Caret c1 = at(0, 1, 5);

    CHECK_THROWS_AS(setNoteTiming(doc.song(), c0, NoteTiming{.startOffset = -7681}),
                    std::invalid_argument);
    CHECK_THROWS_AS(setNoteTiming(doc.song(), c0, NoteTiming{.startOffset = 7681}),
                    std::invalid_argument);
    CHECK_THROWS_AS(setNoteTiming(doc.song(), c0, NoteTiming{.playedLength = 61441}),
                    std::invalid_argument);

    // Nothing at caret: string without note or free slot.
    CHECK(setNoteTiming(doc.song(), at(0, 0, 1), NoteTiming{.startOffset = 120}).refused ==
          Refusal::NothingAtCaret);
    CHECK(setNoteTiming(doc.song(), at(0, 2, 6), NoteTiming{.playedLength = 480}).refused ==
          Refusal::NothingAtCaret);

    // Unchanged default is a zero-undo no-op.
    const Entry noop = setNoteTiming(doc.song(), c0, NoteTiming{});
    CHECK(noop.command == nullptr);
    CHECK_FALSE(noop.refused.has_value());
    CHECK(noteTimingAt(doc.song(), c0) == NoteTiming{});

    // Set startOffset and playedLength; untouched measures stay shared.
    const SharedValue<Measure> sharedM1 = doc.song().track(0).staff(0).sharedMeasure(1);
    const NoteTiming shifted{.startOffset = -120, .playedLength = 480};
    run(doc, setNoteTiming(doc.song(), c0, shifted));
    CHECK(doc.undoName() == "Change note timing");
    CHECK(firstVoice(doc.song(), 0).beats[0].notes[0].effects.timing == shifted);
    CHECK(noteTimingAt(doc.song(), c0) == shifted);
    CHECK(doc.song().track(0).staff(0).sharedMeasure(1).shares(sharedM1));
    CHECK(setNoteTiming(doc.song(), c0, shifted).command == nullptr);

    const NoteTiming lengthOnly{.playedLength = 960};
    run(doc, setNoteTiming(doc.song(), c1, lengthOnly));
    CHECK(firstVoice(doc.song(), 0).beats[1].notes[0].effects.timing == lengthOnly);

    // Reset back to default and undo.
    run(doc, setNoteTiming(doc.song(), c0, NoteTiming{}));
    CHECK(firstVoice(doc.song(), 0).beats[0].notes[0].effects.timing == NoteTiming{});
    doc.undo();
    CHECK(firstVoice(doc.song(), 0).beats[0].notes[0].effects.timing == shifted);

    // Tied chain across barlines: editing from continuation writes ONLY to attack and keeps
    // continuation default {}.
    Song tiedSong;
    tiedSong.appendMeasures(2);
    tiedSong.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    Staff& staff = tiedSong.track(0).staff(0);
    Note attack = staff.frettedNote(6, 3);
    Note cont = staff.frettedNote(6, 3);
    cont.effects.tiedFromPrevious = true;
    cont.effects.timing = NoteTiming{.startOffset = 50}; // stale value gets cleared
    staff.measure(0).voices[0].beats = {Beat{.duration = kWhole, .notes = {attack}}};
    staff.measure(1).voices[0].beats = {Beat{.duration = kWhole, .notes = {cont}}};
    Document tiedDoc(std::move(tiedSong));

    const NoteTiming custom{.startOffset = 240, .playedLength = 1920};
    run(tiedDoc, setNoteTiming(tiedDoc.song(), at(1, 0, 6), custom));
    CHECK(tiedDoc.undoName() == "Change note timing");
    CHECK(firstVoice(tiedDoc.song(), 0).beats[0].notes[0].effects.timing == custom);
    CHECK(firstVoice(tiedDoc.song(), 1).beats[0].notes[0].effects.timing == NoteTiming{});
    CHECK(noteTimingAt(tiedDoc.song(), at(1, 0, 6)) == custom);
    CHECK(setNoteTiming(tiedDoc.song(), at(0, 0, 6), custom).command == nullptr);
    CHECK(setNoteTiming(tiedDoc.song(), at(1, 0, 6), custom).command == nullptr);
}
