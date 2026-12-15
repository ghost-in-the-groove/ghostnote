// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/chord_write.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>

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
