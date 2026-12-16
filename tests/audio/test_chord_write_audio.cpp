// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/chord_insert.hpp>
#include <ghostnote/core/chord_write.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <vector>

namespace {

using namespace ghostnote;

} // namespace

TEST_CASE("Chord write notes match audio sequence pitches across guitar, bass, and piano",
          "[audio][chord][write]") {
    const core::InstrumentPreset* guitar = core::findInstrumentPreset("acoustic-guitar");
    const core::InstrumentPreset* bass = core::findInstrumentPreset("electric-bass");
    const core::InstrumentPreset* piano = core::findInstrumentPreset("piano");
    REQUIRE(guitar != nullptr);
    REQUIRE(bass != nullptr);
    REQUIRE(piano != nullptr);

    core::Song song;
    song.addTrack(core::Track::fromPreset(*guitar));
    song.addTrack(core::Track::fromPreset(*bass));
    song.addTrack(core::Track::fromPreset(*piano));
    song.appendMeasures(1);

    core::ChordWriteResult guitarWrite = core::writeChordNotes(
        song, core::Caret{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0},
        core::ChordWriteRequest{
            .outputMode = core::ChordWriteOutputMode::NotesWithDiagram,
            .duration = core::Duration(core::NoteValue::Quarter),
            .chordSymbol = "C",
            .relativeFrets = core::parseFretShape("x32010", 6),
        });
    REQUIRE(guitarWrite.preview.valid);
    guitarWrite.entry.command->apply(song);

    core::ChordWriteResult bassWrite = core::writeChordNotes(
        song, core::Caret{.track = 1, .staff = 0, .measure = 0, .voice = 0, .beat = 0},
        core::ChordWriteRequest{
            .outputMode = core::ChordWriteOutputMode::NotesWithSymbol,
            .duration = core::Duration(core::NoteValue::Half),
            .chordSymbol = "C/G",
            .relativeFrets = core::parseFretShape("332x", 4),
        });
    REQUIRE(bassWrite.preview.valid);
    bassWrite.entry.command->apply(song);

    core::ChordWriteResult pianoWrite = core::writeChordNotes(
        song, core::Caret{.track = 2, .staff = 0, .measure = 0, .voice = 0, .beat = 0},
        core::ChordWriteRequest{
            .outputMode = core::ChordWriteOutputMode::NotesOnly,
            .duration = core::Duration(core::NoteValue::Quarter),
            .pitches = {core::Pitch(core::Step::C, 0, 4), core::Pitch(core::Step::E, 0, 4),
                        core::Pitch(core::Step::G, 0, 4)},
        });
    REQUIRE(pianoWrite.preview.valid);
    pianoWrite.entry.command->apply(song);

    const audio::Sequence seq(song);
    std::vector<int> guitarKeys;
    std::vector<int> bassKeys;
    std::vector<int> pianoKeys;
    for (const audio::PlayedNote& pn : seq.notes()) {
        if (pn.track == 0) {
            guitarKeys.push_back(pn.key);
        } else if (pn.track == 1) {
            bassKeys.push_back(pn.key);
        } else if (pn.track == 2) {
            pianoKeys.push_back(pn.key);
        }
    }
    std::ranges::sort(guitarKeys);
    std::ranges::sort(bassKeys);
    std::ranges::sort(pianoKeys);

    std::vector<int> expectedGuitar;
    for (const core::Note& n : song.track(0).staff(0).measure(0).voices[0].beats[0].notes) {
        expectedGuitar.push_back(n.pitch.midiNumber());
    }
    std::vector<int> expectedBass;
    for (const core::Note& n : song.track(1).staff(0).measure(0).voices[0].beats[0].notes) {
        expectedBass.push_back(n.pitch.midiNumber());
    }

    CHECK(guitarKeys == expectedGuitar);
    CHECK(bassKeys == expectedBass);
    CHECK(pianoKeys == std::vector<int>{60, 64, 67});
}

TEST_CASE(
    "Chord write strum and arpeggio timings match audio sequence, repeats, and silent symbols",
    "[audio][chord][write]") {
    const core::InstrumentPreset* guitar = core::findInstrumentPreset("acoustic-guitar");
    REQUIRE(guitar != nullptr);

    // 1. StrumDown, StrumUp, and Block chord timings in Sequence + repeat playback (2x).
    core::Song strumSong;
    strumSong.addTrack(core::Track::fromPreset(*guitar));
    strumSong.appendMeasures(2);
    strumSong.measureHeader(0).repeatStart = true;
    strumSong.measureHeader(1).repeatTimes = 2;

    // Beat 0: StrumDown (strings 5->1: C3=48, E3=52, G3=55, C4=60, E4=64) spaced by 0.01s.
    core::ChordWriteResult downWrite = core::writeChordNotes(
        strumSong, core::Caret{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0},
        core::ChordWriteRequest{
            .outputMode = core::ChordWriteOutputMode::NotesWithSymbol,
            .duration = core::Duration(core::NoteValue::Whole),
            .chordSymbol = "C",
            .relativeFrets = core::parseFretShape("x32010", 6),
            .performance = {.mode = core::ChordPerformanceMode::StrumDown},
        });
    REQUIRE(downWrite.preview.valid);
    downWrite.entry.command->apply(strumSong);

    // Measure 1 Beat 0: StrumUp (strings 1->5: E4=64 down to C3=48) spaced by 0.01s.
    core::ChordWriteResult upWrite = core::writeChordNotes(
        strumSong, core::Caret{.track = 0, .staff = 0, .measure = 1, .voice = 0, .beat = 0},
        core::ChordWriteRequest{
            .outputMode = core::ChordWriteOutputMode::NotesWithSymbol,
            .duration = core::Duration(core::NoteValue::Whole),
            .chordSymbol = "C",
            .relativeFrets = core::parseFretShape("x32010", 6),
            .performance = {.mode = core::ChordPerformanceMode::StrumUp},
        });
    REQUIRE(upWrite.preview.valid);
    upWrite.entry.command->apply(strumSong);

    const audio::Sequence seqStrum(strumSong);
    // Repeat x2: 2 measures * 2 passes * 5 notes = 20 notes across passes 0..3.
    REQUIRE(seqStrum.notes().size() == 20);

    std::vector<audio::PlayedNote> pass0Down;
    std::vector<audio::PlayedNote> pass1Up;
    std::vector<audio::PlayedNote> repeatDown;
    for (const audio::PlayedNote& pn : seqStrum.notes()) {
        if (pn.pass == 0) {
            pass0Down.push_back(pn);
        } else if (pn.pass == 1) {
            pass1Up.push_back(pn);
        } else if (pn.pass == 2) {
            repeatDown.push_back(pn);
        }
    }
    REQUIRE(pass0Down.size() == 5);
    REQUIRE(pass1Up.size() == 5);
    REQUIRE(repeatDown.size() == 5);

    std::ranges::sort(pass0Down, {}, &audio::PlayedNote::start);
    std::ranges::sort(pass1Up, {}, &audio::PlayedNote::start);
    std::ranges::sort(repeatDown, {}, &audio::PlayedNote::start);

    CHECK(pass0Down[0].string == 5);
    CHECK(pass0Down[4].string == 1);
    CHECK(pass0Down[1].start > pass0Down[0].start);
    CHECK(pass1Up[0].string == 1);
    CHECK(pass1Up[4].string == 5);
    CHECK(pass1Up[1].start > pass1Up[0].start);
    // Repeat pass preserves exact StrumDown order and relative stagger.
    for (std::size_t i = 0; i < 5; ++i) {
        CHECK(repeatDown[i].string == pass0Down[i].string);
        CHECK(repeatDown[i].key == pass0Down[i].key);
    }

    // 2. ArpeggioUp writes sequential rhythmic events matching tempo (120 BPM quarter = 0.5s).
    core::Song arpSong;
    arpSong.addTrack(core::Track::fromPreset(*guitar));
    arpSong.appendMeasures(1);
    core::ChordWriteResult arpWrite = core::writeChordNotes(
        arpSong, core::Caret{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0},
        core::ChordWriteRequest{
            .outputMode = core::ChordWriteOutputMode::NotesWithSymbol,
            .duration = core::Duration(core::NoteValue::Quarter),
            .chordSymbol = "C",
            .relativeFrets = core::parseFretShape("x32010", 6),
            .performance =
                {
                    .mode = core::ChordPerformanceMode::ArpeggioUp,
                    .arpeggioStepDuration = core::Duration(core::NoteValue::Eighth),
                },
        });
    REQUIRE(arpWrite.preview.valid);
    arpWrite.entry.command->apply(arpSong);

    const audio::Sequence seqArp(arpSong);
    REQUIRE(seqArp.notes().size() == 5);
    for (std::size_t i = 0; i < 5; ++i) {
        CHECK(seqArp.notes()[i].start == Catch::Approx(static_cast<double>(i) * 0.25));
    }

    // 3. Symbol-only insert leaves audio completely silent.
    core::Song silentSong;
    silentSong.addTrack(core::Track::fromPreset(*guitar));
    silentSong.appendMeasures(1);
    auto symInsert = core::insertChordSymbol(
        silentSong, core::Caret{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0},
        core::ChordSymbolInsertRequest{
            .name = "C",
            .mode = core::ChordSymbolInsertMode::SymbolWithDiagram,
            .relativeFrets = core::parseFretShape("x32010", 6),
        });
    REQUIRE(symInsert.preview.valid);
    symInsert.entry.command->apply(silentSong);
    const audio::Sequence silentSeq(silentSong);
    CHECK(silentSeq.notes().empty());
}
