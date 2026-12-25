// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/chord_insert.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

namespace {

using namespace ghostnote::core;

Song makeGuitarSongWithBeats() {
    const InstrumentPreset* guitar = findInstrumentPreset("acoustic-guitar");
    REQUIRE(guitar != nullptr);
    Song song;
    song.addTrack(Track::fromPreset(*guitar));
    song.appendMeasures(2);

    // Measure 0 beat 0: existing rest beat; beat 1: sounding C chord notes.
    Measure& m0 = song.track(0).staff(0).measure(0);
    Beat restBeat;
    m0.voices[0].beats.push_back(restBeat);

    Beat chordBeat;
    chordBeat.notes = {
        Note{.pitch = Pitch(Step::C, 0, 3), .position = FretPosition{5, 3}},
        Note{.pitch = Pitch(Step::E, 0, 3), .position = FretPosition{4, 2}},
        Note{.pitch = Pitch(Step::G, 0, 3), .position = FretPosition{3, 0}},
        Note{.pitch = Pitch(Step::C, 0, 4), .position = FretPosition{2, 1}},
        Note{.pitch = Pitch(Step::E, 0, 4), .position = FretPosition{1, 0}},
    };
    chordBeat.text = SharedOptional<std::string>(std::string("intro"));
    m0.voices[0].beats.push_back(chordBeat);

    // Measure 1 remains empty (0 beats).
    return song;
}

} // namespace

TEST_CASE("Chord insert supports symbol-only and symbol-with-diagram on empty and sounding beats",
          "[core][chord][insert]") {
    Document doc(makeGuitarSongWithBeats());

    // Attach symbol with explicit diagram, muted string, and base fret to existing rest beat.
    const Caret restCaret{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0};
    const ChordSymbolInsertRequest highAm7{
        .name = "  Am7 (custom)  ",
        .mode = ChordSymbolInsertMode::SymbolWithDiagram,
        .relativeFrets = parseFretShape("5x555x", 6),
        .baseFret = 5,
    };
    ChordSymbolInsertResult r1 = insertChordSymbol(doc.song(), restCaret, highAm7);
    REQUIRE(r1.preview.valid);
    REQUIRE(r1.preview.isEmptyBeat);
    REQUIRE_FALSE(r1.preview.hasExistingSymbol);
    REQUIRE(r1.entry.command != nullptr);
    doc.execute(std::move(r1.entry.command));

    CHECK(doc.undoName() == edit_names::kSetChordSymbol);
    CHECK_FALSE(doc.lastChanges().sound);
    const Beat& b0 = doc.song().track(0).staff(0).measure(0).voices[0].beats[0];
    CHECK(b0.notes.empty());
    REQUIRE(b0.chord.hasValue());
    CHECK(b0.chord->name == "Am7 (custom)");
    REQUIRE(b0.chord->diagram.has_value());
    CHECK(b0.chord->diagram->firstFret == 5);
    CHECK(b0.chord->diagram->frets == std::vector<std::int8_t>{-1, 5, 5, 5, -1, 5});

    // Attach SymbolOnly to sounding beat (leaves notes and text untouched, omits diagram).
    const Caret soundingCaret{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 1};
    const std::vector<Note> notesBefore =
        doc.song().track(0).staff(0).measure(0).voices[0].beats[1].notes;
    ChordSymbolInsertResult r2 = insertChordSymbol(
        doc.song(), soundingCaret,
        ChordSymbolInsertRequest{.name = "C/E", .mode = ChordSymbolInsertMode::SymbolOnly});
    REQUIRE(r2.preview.valid);
    REQUIRE_FALSE(r2.preview.isEmptyBeat);
    doc.execute(std::move(r2.entry.command));
    CHECK_FALSE(doc.lastChanges().sound);

    const Beat& b1 = doc.song().track(0).staff(0).measure(0).voices[0].beats[1];
    CHECK(b1.notes == notesBefore);
    REQUIRE(b1.text);
    CHECK(*b1.text == "intro");
    REQUIRE(b1.chord.hasValue());
    CHECK(b1.chord->name == "C/E");
    CHECK_FALSE(b1.chord->diagram.has_value());

    // Inserting onto a completely empty measure creates a silent rest beat holding the symbol.
    const Caret emptyMeasureCaret{.track = 0, .staff = 0, .measure = 1, .voice = 0, .beat = 0};
    ChordSymbolInsertResult r3 =
        insertChordSymbol(doc.song(), emptyMeasureCaret,
                          ChordSymbolInsertRequest{
                              .name = "Fmaj9#11",
                              .mode = ChordSymbolInsertMode::SymbolWithDiagram,
                              .relativeFrets = parseFretShape("x8755x", 6),
                          });
    REQUIRE(r3.preview.valid);
    REQUIRE(r3.preview.createsRestBeat);
    doc.execute(std::move(r3.entry.command));
    const Beat& m1b0 = doc.song().track(0).staff(0).measure(1).voices[0].beats[0];
    CHECK(m1b0.notes.empty());
    REQUIRE(m1b0.chord.hasValue());
    CHECK(m1b0.chord->name == "Fmaj9#11");
    REQUIRE(m1b0.chord->diagram.has_value());
    CHECK(m1b0.chord->diagram->firstFret == 5);

    // Undo removes the measure-1 rest symbol cleanly.
    REQUIRE(doc.canUndo());
    doc.undo();
    CHECK(doc.song().track(0).staff(0).measure(1).voices[0].beats.empty());
}

TEST_CASE("Chord insert leaves a measure repeat alone", "[core][chord][insert]") {
    Song song = makeGuitarSongWithBeats();
    Measure& repeated = song.track(0).staff(0).measure(1);
    repeated.repeat = MeasureRepeat::One;
    const Caret caret{.measure = 1};
    const ChordSymbolInsertResult refused = insertChordSymbol(song, caret, {.name = "Am"});
    CHECK_FALSE(refused.preview.valid);
    CHECK(refused.preview.code == "measure-repeat");
    CHECK_FALSE(refused.preview.message.empty());
    CHECK(refused.entry.command == nullptr);

    // With music of its own the sign repeats nothing, and either voice takes a symbol.
    repeated.voices[0].beats.push_back(Beat{});
    for (const std::size_t voice : {std::size_t{0}, std::size_t{1}}) {
        CAPTURE(voice);
        const ChordSymbolInsertResult taken =
            insertChordSymbol(song, Caret{.measure = 1, .voice = voice}, {.name = "Am"});
        CHECK(taken.preview.valid);
        CHECK(taken.entry.command != nullptr);
    }
}

TEST_CASE("Chord insert makes replacement deliberate and follows ADR-0080 staff rules",
          "[core][chord][insert]") {
    Song song = makeGuitarSongWithBeats();
    const Caret caret{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 1};

    // Automatic diagram derivation from beat's fretted notes.
    const ChordSymbolInsertResult initial =
        insertChordSymbol(song, caret,
                          ChordSymbolInsertRequest{
                              .name = "C",
                              .mode = ChordSymbolInsertMode::SymbolWithDiagram,
                          });
    REQUIRE(initial.preview.valid);
    REQUIRE(initial.preview.resultingSymbol.has_value());
    REQUIRE(initial.preview.resultingSymbol->diagram.has_value());
    CHECK(initial.preview.resultingSymbol->diagram->frets ==
          std::vector<std::int8_t>{0, 1, 0, 2, 3, -1});
    initial.entry.command->apply(song);

    // Trying to overwrite existing symbol without allowReplaceExisting fails with confirmation
    // flag.
    const ChordSymbolInsertResult unconfirmed =
        insertChordSymbol(song, caret,
                          ChordSymbolInsertRequest{
                              .name = "Cmaj7",
                              .mode = ChordSymbolInsertMode::SymbolOnly,
                              .allowReplaceExisting = false,
                          });
    CHECK_FALSE(unconfirmed.preview.valid);
    CHECK(unconfirmed.preview.hasExistingSymbol);
    CHECK(unconfirmed.preview.existingLabel == "C");
    CHECK(unconfirmed.preview.requiresReplaceConfirmation);
    CHECK(unconfirmed.entry.command == nullptr);

    // Deliberate replacement succeeds.
    const ChordSymbolInsertResult confirmed =
        insertChordSymbol(song, caret,
                          ChordSymbolInsertRequest{
                              .name = "Cmaj7",
                              .mode = ChordSymbolInsertMode::SymbolOnly,
                              .allowReplaceExisting = true,
                          });
    REQUIRE(confirmed.preview.valid);
    REQUIRE(confirmed.entry.command != nullptr);
    confirmed.entry.command->apply(song);
    CHECK(song.track(0).staff(0).measure(0).voices[0].beats[1].chord->name == "Cmaj7");
    CHECK_FALSE(song.track(0).staff(0).measure(0).voices[0].beats[1].chord->diagram.has_value());

    // Fretted staff rejects wrong string count; baseFret below a stopped fret is rejected.
    CHECK(previewChordSymbolInsert(song, caret,
                                   ChordSymbolInsertRequest{
                                       .name = "C",
                                       .mode = ChordSymbolInsertMode::SymbolWithDiagram,
                                       .relativeFrets = std::vector<int>{0, 0, 0, 3},
                                       .allowReplaceExisting = true,
                                   })
              .code == "shape-string-mismatch");
    CHECK(previewChordSymbolInsert(song, caret,
                                   ChordSymbolInsertRequest{
                                       .name = "C",
                                       .mode = ChordSymbolInsertMode::SymbolWithDiagram,
                                       .relativeFrets = parseFretShape("x32010", 6),
                                       .baseFret = 2,
                                       .allowReplaceExisting = true,
                                   })
              .code == "invalid-base-fret");

    // Piano (non-fretted) allows SymbolOnly and explicit guitar diagrams; drums allow SymbolOnly
    // only (ADR-0080).
    const InstrumentPreset* piano = findInstrumentPreset("piano");
    const InstrumentPreset* drums = findInstrumentPreset("drum-kit");
    REQUIRE(piano != nullptr);
    REQUIRE(drums != nullptr);
    Song mixed;
    mixed.addTrack(Track::fromPreset(*piano));
    mixed.addTrack(Track::fromPreset(*drums));
    mixed.appendMeasures(1);

    const ChordSymbolInsertPreview pianoWithDiagram = previewChordSymbolInsert(
        mixed, Caret{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0},
        ChordSymbolInsertRequest{
            .name = "G",
            .mode = ChordSymbolInsertMode::SymbolWithDiagram,
            .relativeFrets = parseFretShape("320003", 6),
        });
    CHECK(pianoWithDiagram.valid);

    const ChordSymbolInsertPreview drumSymbolOnly = previewChordSymbolInsert(
        mixed, Caret{.track = 1, .staff = 0, .measure = 0, .voice = 0, .beat = 0},
        ChordSymbolInsertRequest{.name = "N.C.", .mode = ChordSymbolInsertMode::SymbolOnly});
    CHECK(drumSymbolOnly.valid);

    const ChordSymbolInsertPreview drumDiagram = previewChordSymbolInsert(
        mixed, Caret{.track = 1, .staff = 0, .measure = 0, .voice = 0, .beat = 0},
        ChordSymbolInsertRequest{
            .name = "C",
            .mode = ChordSymbolInsertMode::SymbolWithDiagram,
            .relativeFrets = parseFretShape("x32010", 6),
        });
    CHECK_FALSE(drumDiagram.valid);
    CHECK(drumDiagram.code == "drum-staff-no-diagram");
}
