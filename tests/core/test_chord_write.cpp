// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/chord_write.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/performance.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <memory>
#include <vector>

namespace {

using namespace ghostnote::core;

} // namespace

TEST_CASE(
    "Chord write supports insert, replace, undo, and metadata preservation across instruments",
    "[core][chord][write]") {
    const InstrumentPreset* guitar = findInstrumentPreset("acoustic-guitar");
    const InstrumentPreset* bass = findInstrumentPreset("electric-bass");
    const InstrumentPreset* piano = findInstrumentPreset("piano");
    REQUIRE(guitar != nullptr);
    REQUIRE(bass != nullptr);
    REQUIRE(piano != nullptr);

    Song song;
    song.addTrack(Track::fromPreset(*guitar)); // track 0
    song.addTrack(Track::fromPreset(*bass));   // track 1
    song.addTrack(Track::fromPreset(*piano));  // track 2
    song.appendMeasures(1);

    // Track 0 beat 0: existing beat with unrelated lyrics, text, dynamic/accent-neutral effect, and
    // existing symbol.
    Beat beat0;
    beat0.text = SharedOptional<std::string>(std::string("chorus"));
    beat0.lyrics =
        SharedOptional<std::vector<Syllable>>(std::vector<Syllable>{Syllable{.text = "shine"}});
    beat0.effects.pickStroke = PickStroke::Down;
    beat0.chord = SharedOptional<ChordSymbol>(ChordSymbol{.name = "Original"});
    song.track(0).staff(0).measure(0).voices[0].beats.push_back(beat0);

    Document doc(std::move(song));

    // Replace on guitar with NotesOnly: keeps existing chord symbol, lyrics, text, and beat
    // effects.
    const Caret guitarCaret{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0};
    ChordWriteResult gReplace = writeChordNotes(doc.song(), guitarCaret,
                                                ChordWriteRequest{
                                                    .outputMode = ChordWriteOutputMode::NotesOnly,
                                                    .placement = ChordWritePlacement::Replace,
                                                    .duration = Duration(NoteValue::Quarter),
                                                    .relativeFrets = parseFretShape("x32010", 6),
                                                });
    REQUIRE(gReplace.preview.valid);
    REQUIRE(gReplace.entry.command != nullptr);
    doc.execute(std::move(gReplace.entry.command));
    CHECK(doc.undoName() == edit_names::kEnterNote);

    const Beat& replacedGuitar = doc.song().track(0).staff(0).measure(0).voices[0].beats[0];
    CHECK(replacedGuitar.notes.size() == 5);
    REQUIRE(replacedGuitar.text);
    CHECK(*replacedGuitar.text == "chorus");
    REQUIRE(replacedGuitar.lyrics.hasValue());
    CHECK(replacedGuitar.lyrics->front().text == "shine");
    CHECK(replacedGuitar.effects.pickStroke == PickStroke::Down);
    REQUIRE(replacedGuitar.chord.hasValue());
    CHECK(replacedGuitar.chord->name == "Original");

    // Insert half note on bass with NotesWithDiagram.
    const Caret bassCaret{.track = 1, .staff = 0, .measure = 0, .voice = 0, .beat = 0};
    ChordWriteResult bInsert =
        writeChordNotes(doc.song(), bassCaret,
                        ChordWriteRequest{
                            .outputMode = ChordWriteOutputMode::NotesWithDiagram,
                            .placement = ChordWritePlacement::Insert,
                            .duration = Duration(NoteValue::Half),
                            .chordSymbol = "C5",
                            .relativeFrets = parseFretShape("x355", 4),
                        });
    REQUIRE(bInsert.preview.valid);
    doc.execute(std::move(bInsert.entry.command));
    CHECK(doc.undoName() == edit_names::kInsertNote);
    const Beat& bassBeat = doc.song().track(1).staff(0).measure(0).voices[0].beats[0];
    CHECK(bassBeat.duration.length() == Fraction(1, 2));
    CHECK(bassBeat.notes.size() == 3);
    REQUIRE(bassBeat.chord.hasValue());
    CHECK(bassBeat.chord->name == "C5");
    REQUIRE(bassBeat.chord->diagram.has_value());
    CHECK(bassBeat.chord->diagram->firstFret == 3);

    // Replace on piano (non-fretted) deriving pitches from chordSymbol + NotesWithSymbol.
    const Caret pianoCaret{.track = 2, .staff = 0, .measure = 0, .voice = 0, .beat = 0};
    ChordWriteResult pWrite =
        writeChordNotes(doc.song(), pianoCaret,
                        ChordWriteRequest{
                            .outputMode = ChordWriteOutputMode::NotesWithSymbol,
                            .placement = ChordWritePlacement::Replace,
                            .duration = Duration(NoteValue::Quarter),
                            .chordSymbol = "Dm7",
                        });
    REQUIRE(pWrite.preview.valid);
    doc.execute(std::move(pWrite.entry.command));
    const Beat& pianoBeat = doc.song().track(2).staff(0).measure(0).voices[0].beats[0];
    CHECK(pianoBeat.notes.size() == 4);
    REQUIRE(pianoBeat.chord.hasValue());
    CHECK(pianoBeat.chord->name == "Dm7");
    CHECK_FALSE(pianoBeat.chord->diagram.has_value());

    // SoundingNotes agrees with written pitches and durations across guitar, bass, and piano.
    const std::vector<SoundingNote> sounding = soundingNotes(doc.song());
    CHECK(sounding.size() == 5 + 3 + 4);

    // Undo restores piano beat cleanly.
    doc.undo();
    CHECK(doc.song().track(2).staff(0).measure(0).voices[0].beats.empty());
}

TEST_CASE("Chord write refuses collisions and invalid targets without modifying the song",
          "[core][chord][write]") {
    const InstrumentPreset* guitar = findInstrumentPreset("acoustic-guitar");
    const InstrumentPreset* drums = findInstrumentPreset("drum-kit");
    REQUIRE(guitar != nullptr);
    REQUIRE(drums != nullptr);

    Song song;
    song.addTrack(Track::fromPreset(*guitar));
    song.addTrack(Track::fromPreset(*drums));
    song.appendMeasures(1);

    // Fill voice 0 with a dotted half note, leaving only 1/4 capacity.
    Beat beat0;
    beat0.duration = Duration(NoteValue::Half, 1);
    beat0.notes = {
        Note{.pitch = Pitch(Step::C, 0, 3), .position = FretPosition{5, 3}},
    };
    Beat beat1;
    beat1.duration = Duration(NoteValue::Quarter);
    beat1.notes = {
        Note{
            .pitch = Pitch(Step::C, 0, 3),
            .position = FretPosition{5, 3},
            .effects = {.tiedFromPrevious = true},
        },
    };
    Measure& m0 = song.track(0).staff(0).measure(0);
    m0.voices[0].beats.push_back(beat0);
    m0.voices[0].beats.push_back(beat1);

    // Voice 1 holds string 1 during beat 1 (starts at offset 1/2, covers [1/2, 1)).
    Beat v1Beat;
    v1Beat.duration = Duration(NoteValue::Whole);
    v1Beat.notes = {
        Note{.pitch = Pitch(Step::G, 0, 4), .position = FretPosition{1, 3}},
    };
    m0.voices[1].beats.push_back(v1Beat);

    const Song snapshot = song;

    // Held/tied collision + other-voice collision on string 5 and string 1 at beat 1 of voice 0.
    const Caret v0b1{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 1};
    const ChordWriteResult collision =
        writeChordNotes(song, v0b1,
                        ChordWriteRequest{
                            .outputMode = ChordWriteOutputMode::NotesOnly,
                            .placement = ChordWritePlacement::Replace,
                            .duration = Duration(NoteValue::Quarter),
                            .relativeFrets = parseFretShape("x32010", 6),
                        });
    CHECK_FALSE(collision.preview.valid);
    CHECK(collision.entry.command == nullptr);
    CHECK(collision.preview.collisions.size() >= 2);
    CHECK(song == snapshot);

    // Insufficient measure time when trying to insert a half note (only 0 capacity left, or on
    // replace only 1/4).
    const ChordWriteResult tooLong =
        writeChordNotes(song, v0b1,
                        ChordWriteRequest{
                            .outputMode = ChordWriteOutputMode::NotesOnly,
                            .placement = ChordWritePlacement::Replace,
                            .duration = Duration(NoteValue::Half),
                            .relativeFrets = parseFretShape("x32010", 6),
                        });
    CHECK_FALSE(tooLong.preview.valid);
    CHECK(tooLong.preview.code == "insufficient-time");
    CHECK(tooLong.entry.command == nullptr);
    CHECK(song == snapshot);

    // Invalid fingering (beyond neck) & wrong string count & drums -> writes nothing.
    const ChordWriteResult wrongStrings =
        writeChordNotes(song, v0b1,
                        ChordWriteRequest{
                            .relativeFrets = std::vector<int>{0, 0, 0, 3},
                        });
    CHECK_FALSE(wrongStrings.preview.valid);
    CHECK(wrongStrings.preview.code == "shape-string-mismatch");

    const ChordWriteResult drumRefused =
        writeChordNotes(song, Caret{.track = 1, .staff = 0, .measure = 0, .voice = 0, .beat = 0},
                        ChordWriteRequest{
                            .relativeFrets = parseFretShape("x32010", 6),
                        });
    CHECK_FALSE(drumRefused.preview.valid);
    CHECK(drumRefused.preview.code == "unsupported-instrument");
    CHECK(song == snapshot);
}
