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

TEST_CASE("Chord write previews and applies strum and arpeggio performance modes with undo",
          "[core][chord][write]") {
    const InstrumentPreset* guitar = findInstrumentPreset("acoustic-guitar");
    const InstrumentPreset* piano = findInstrumentPreset("piano");
    REQUIRE(guitar != nullptr);
    REQUIRE(piano != nullptr);

    Song baseSong;
    baseSong.addTrack(Track::fromPreset(*guitar));
    baseSong.addTrack(Track::fromPreset(*piano));
    baseSong.appendMeasures(1);

    Document doc(baseSong);
    const Caret guitarStart{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0};
    const Caret pianoStart{.track = 1, .staff = 0, .measure = 0, .voice = 0, .beat = 0};

    // 1. StrumDown orders fretted strings low->high (5..1) with 0.01s stagger preview.
    const ChordWriteRequest strumDownReq{
        .outputMode = ChordWriteOutputMode::NotesWithDiagram,
        .placement = ChordWritePlacement::Replace,
        .duration = Duration(NoteValue::Quarter),
        .chordSymbol = "C",
        .relativeFrets = parseFretShape("x32010", 6),
        .performance = {.mode = ChordPerformanceMode::StrumDown},
    };
    ChordWriteResult downRes = writeChordNotes(doc.song(), guitarStart, strumDownReq);
    REQUIRE(downRes.preview.valid);
    CHECK(downRes.preview.performanceMode == ChordPerformanceMode::StrumDown);
    CHECK(downRes.preview.beatStrum == Strum::Down);
    CHECK(downRes.preview.writtenBeatCount == 1);
    REQUIRE(downRes.preview.performanceEvents.size() == 5);
    CHECK(downRes.preview.performanceEvents[0].note.position->string == 5);
    CHECK(downRes.preview.performanceEvents[0].strumOffsetSeconds == 0.0);
    CHECK(downRes.preview.performanceEvents[4].note.position->string == 1);
    CHECK(downRes.preview.performanceEvents[4].strumOffsetSeconds == 0.04);

    doc.execute(std::move(downRes.entry.command));
    CHECK(doc.song().track(0).staff(0).measure(0).voices[0].beats.size() == 1);
    CHECK(doc.song().track(0).staff(0).measure(0).voices[0].beats[0].effects.strum == Strum::Down);
    doc.undo();
    CHECK(doc.song() == baseSong);

    // 2. StrumUp reverses string order (1..5) and sets Strum::Up.
    ChordWriteRequest strumUpReq = strumDownReq;
    strumUpReq.performance.mode = ChordPerformanceMode::StrumUp;
    ChordWriteResult upRes = writeChordNotes(doc.song(), guitarStart, strumUpReq);
    REQUIRE(upRes.preview.valid);
    CHECK(upRes.preview.beatStrum == Strum::Up);
    REQUIRE(upRes.preview.performanceEvents.size() == 5);
    CHECK(upRes.preview.performanceEvents[0].note.position->string == 1);
    CHECK(upRes.preview.performanceEvents[4].note.position->string == 5);

    // 3. Separate written notes (ArpeggioUp on guitar with held letRing, and ArpeggioDown on
    // piano).
    const ChordWriteRequest arpUpReq{
        .outputMode = ChordWriteOutputMode::NotesWithSymbol,
        .placement = ChordWritePlacement::Replace,
        .duration = Duration(NoteValue::Quarter),
        .chordSymbol = "C",
        .relativeFrets = parseFretShape("x32010", 6),
        .performance =
            {
                .mode = ChordPerformanceMode::ArpeggioUp,
                .arpeggioStepDuration = Duration(NoteValue::Sixteenth),
                .holdArpeggioNotes = true,
            },
    };
    ChordWriteResult arpUp = writeChordNotes(doc.song(), guitarStart, arpUpReq);
    REQUIRE(arpUp.preview.valid);
    CHECK(arpUp.preview.writtenBeatCount == 5);
    CHECK(arpUp.preview.arpeggioStepDuration == Duration(NoteValue::Sixteenth));
    CHECK(arpUp.preview.totalWrittenSpan == Fraction(5, 16));
    REQUIRE(arpUp.preview.performanceEvents.size() == 5);
    CHECK(arpUp.preview.performanceEvents[0].writtenOffset == Fraction(0));
    CHECK(arpUp.preview.performanceEvents[2].writtenOffset == Fraction(2, 16));
    CHECK(arpUp.preview.performanceEvents[4].note.effects.letRing);

    doc.execute(std::move(arpUp.entry.command));
    const auto& arpBeats = doc.song().track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(arpBeats.size() == 5);
    CHECK(arpBeats[0].chord);
    CHECK(arpBeats[0].chord->name == "C");
    CHECK(arpBeats[0].duration == Duration(NoteValue::Sixteenth));
    CHECK(arpBeats[0].notes.front().position->string == 5);
    CHECK(arpBeats[0].notes.front().effects.letRing);
    CHECK_FALSE(arpBeats[1].chord);
    CHECK(arpBeats[4].notes.front().position->string == 1);
    doc.undo();
    CHECK(doc.song() == baseSong);

    const ChordWriteRequest pianoArpDown{
        .outputMode = ChordWriteOutputMode::NotesOnly,
        .placement = ChordWritePlacement::Insert,
        .duration = Duration(NoteValue::Quarter),
        .pitches = {Pitch(Step::C, 0, 4), Pitch(Step::E, 0, 4), Pitch(Step::G, 0, 4)},
        .performance =
            {
                .mode = ChordPerformanceMode::ArpeggioDown,
                .arpeggioStepDuration = Duration(NoteValue::Eighth),
            },
    };
    ChordWriteResult pArp = writeChordNotes(doc.song(), pianoStart, pianoArpDown);
    REQUIRE(pArp.preview.valid);
    CHECK(pArp.preview.writtenBeatCount == 3);
    CHECK(pArp.preview.totalWrittenSpan == Fraction(3, 8));
    REQUIRE(pArp.preview.performanceEvents.size() == 3);
    CHECK(pArp.preview.performanceEvents[0].note.pitch.midiNumber() == 67);
    CHECK(pArp.preview.performanceEvents[2].note.pitch.midiNumber() == 60);

    doc.execute(std::move(pArp.entry.command));
    REQUIRE(doc.song().track(1).staff(0).measure(0).voices[0].beats.size() == 3);
    doc.undo();
    CHECK(doc.song() == baseSong);
}

TEST_CASE(
    "Chord write refuses invalid performance durations, overflows, and mid-pattern collisions",
    "[core][chord][write]") {
    const InstrumentPreset* guitar = findInstrumentPreset("acoustic-guitar");
    REQUIRE(guitar != nullptr);

    Song song;
    song.addTrack(Track::fromPreset(*guitar));
    song.appendMeasures(1);

    // Pre-fill voice 0 with a dotted half note leaving 1/4 capacity, and occupy string 1 in
    // voice 1 only in the second eighth of the beat's half-note span ([1/8, 1)).
    Beat v0Hold;
    v0Hold.duration = Duration(NoteValue::Quarter);
    v0Hold.notes = {Note{.pitch = Pitch(Step::E, 0, 2), .position = FretPosition{6, 0}}};
    Measure& m0 = song.track(0).staff(0).measure(0);
    m0.voices[0].beats.push_back(v0Hold);

    Beat v1Wait;
    v1Wait.duration = Duration(NoteValue::Half);
    Beat v1OccupiesS1;
    v1OccupiesS1.duration = Duration(NoteValue::Half);
    v1OccupiesS1.notes = {Note{.pitch = Pitch(Step::G, 0, 4), .position = FretPosition{1, 3}}};
    m0.voices[1].beats = {v1Wait, v1OccupiesS1};

    const Song snapshot = song;
    const Caret insertAt1{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 1};

    // Unsupported durations rejected cleanly.
    const ChordWriteResult badDur =
        writeChordNotes(song, insertAt1,
                        ChordWriteRequest{
                            .placement = ChordWritePlacement::Insert,
                            .duration = Duration(NoteValue::DoubleWhole),
                            .relativeFrets = parseFretShape("x32010", 6),
                        });
    CHECK_FALSE(badDur.preview.valid);
    CHECK(badDur.preview.code == "unsupported-duration");
    CHECK(badDur.entry.command == nullptr);

    const ChordWriteResult badArpStep = writeChordNotes(
        song, insertAt1,
        ChordWriteRequest{
            .placement = ChordWritePlacement::Insert,
            .duration = Duration(NoteValue::Quarter),
            .relativeFrets = parseFretShape("x32010", 6),
            .performance =
                {
                    .mode = ChordPerformanceMode::ArpeggioUp,
                    .arpeggioStepDuration = Duration(NoteValue::HundredTwentyEighth),
                },
        });
    CHECK_FALSE(badArpStep.preview.valid);
    CHECK(badArpStep.preview.code == "unsupported-duration");

    // 5 quarter notes = 5/4 > 3/4 remaining capacity -> refused before mutating.
    const ChordWriteResult overflowArp =
        writeChordNotes(song, insertAt1,
                        ChordWriteRequest{
                            .placement = ChordWritePlacement::Insert,
                            .duration = Duration(NoteValue::Quarter),
                            .relativeFrets = parseFretShape("x32010", 6),
                            .performance =
                                {
                                    .mode = ChordPerformanceMode::ArpeggioUp,
                                    .arpeggioStepDuration = Duration(NoteValue::Quarter),
                                },
                        });
    CHECK_FALSE(overflowArp.preview.valid);
    CHECK(overflowArp.preview.code == "insufficient-time");
    CHECK(overflowArp.entry.command == nullptr);

    // 5 eighth notes from offset 1/4 span [1/4, 7/8): note index 4 (string 1) lands in [6/8, 7/8),
    // colliding with voice 1 holding string 1 during [1/2, 1).
    const ChordWriteResult midCollision =
        writeChordNotes(song, insertAt1,
                        ChordWriteRequest{
                            .placement = ChordWritePlacement::Insert,
                            .duration = Duration(NoteValue::Quarter),
                            .relativeFrets = parseFretShape("x32010", 6),
                            .performance =
                                {
                                    .mode = ChordPerformanceMode::ArpeggioUp,
                                    .arpeggioStepDuration = Duration(NoteValue::Eighth),
                                },
                        });
    CHECK_FALSE(midCollision.preview.valid);
    CHECK(midCollision.preview.code == "other-voice-string-collision");
    CHECK(midCollision.entry.command == nullptr);
    CHECK(song == snapshot);
}

TEST_CASE("Chord write spells a shape's notes as its chord does", "[core][chord][write]") {
    const InstrumentPreset* guitar = findInstrumentPreset("acoustic-guitar");
    REQUIRE(guitar != nullptr);
    Song song;
    song.addTrack(Track::fromPreset(*guitar));
    song.appendMeasures(1);

    // C minor at the third fret: its third is Eb, under no key signature at all.
    const ChordWriteResult written =
        writeChordNotes(song, Caret{},
                        ChordWriteRequest{
                            .outputMode = ChordWriteOutputMode::NotesWithSymbol,
                            .placement = ChordWritePlacement::Replace,
                            .duration = Duration(NoteValue::Quarter),
                            .chordSymbol = "Cm",
                            .relativeFrets = parseFretShape("x35543", 6),
                        });
    REQUIRE(written.preview.valid);
    std::vector<Pitch> thirds;
    for (const Note& note : written.preview.notes) {
        if (note.pitch.midiNumber() % kSemitonesPerOctave == 3) {
            thirds.push_back(note.pitch);
        }
    }
    CHECK(thirds == std::vector<Pitch>{Pitch(Step::E, -1, 4)});
}
