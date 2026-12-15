// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/chord_insert.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <vector>

namespace {

using namespace ghostnote;

} // namespace

TEST_CASE("Chord insert symbols and diagrams leave sequenced audio events completely unchanged",
          "[audio][chord][insert]") {
    const core::InstrumentPreset* guitar = core::findInstrumentPreset("acoustic-guitar");
    REQUIRE(guitar != nullptr);

    core::Song song;
    song.addTrack(core::Track::fromPreset(*guitar));
    song.appendMeasures(2);

    // Measure 0 beat 0: sounding C chord; beat 1: rest. Measure 1: empty measure.
    core::Beat soundingBeat;
    soundingBeat.notes = {
        core::Note{.pitch = core::Pitch(core::Step::C, 0, 3), .position = core::FretPosition{5, 3}},
        core::Note{.pitch = core::Pitch(core::Step::E, 0, 3), .position = core::FretPosition{4, 2}},
        core::Note{.pitch = core::Pitch(core::Step::G, 0, 3), .position = core::FretPosition{3, 0}},
    };
    core::Beat restBeat;
    song.track(0).staff(0).measure(0).voices[0].beats.push_back(soundingBeat);
    song.track(0).staff(0).measure(0).voices[0].beats.push_back(restBeat);

    const audio::Sequence beforeSeq(song);
    const std::vector<audio::PlayedNote> notesBefore = beforeSeq.notes();
    const auto spanBefore = beforeSeq.trackEvents(0);
    const std::vector<audio::NoteEvent> eventsBefore(spanBefore.begin(), spanBefore.end());

    // Attach SymbolWithDiagram to sounding beat, rest beat, and empty measure.
    const auto res0 = core::insertChordSymbol(
        song, core::Caret{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0},
        core::ChordSymbolInsertRequest{
            .name = "C",
            .mode = core::ChordSymbolInsertMode::SymbolWithDiagram,
            .relativeFrets = core::parseFretShape("x32010", 6),
        });
    REQUIRE(res0.preview.valid);
    res0.entry.command->apply(song);

    const auto res1 = core::insertChordSymbol(
        song, core::Caret{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 1},
        core::ChordSymbolInsertRequest{
            .name = "G6",
            .mode = core::ChordSymbolInsertMode::SymbolOnly,
        });
    REQUIRE(res1.preview.valid);
    res1.entry.command->apply(song);

    const auto res2 = core::insertChordSymbol(
        song, core::Caret{.track = 0, .staff = 0, .measure = 1, .voice = 0, .beat = 0},
        core::ChordSymbolInsertRequest{
            .name = "Am9",
            .mode = core::ChordSymbolInsertMode::SymbolWithDiagram,
            .relativeFrets = core::parseFretShape("5x5500", 6),
        });
    REQUIRE(res2.preview.valid);
    res2.entry.command->apply(song);

    const audio::Sequence afterSeq(song);
    CHECK(afterSeq.notes() == notesBefore);
    const auto spanAfter = afterSeq.trackEvents(0);
    const std::vector<audio::NoteEvent> eventsAfter(spanAfter.begin(), spanAfter.end());
    CHECK(eventsAfter == eventsBefore);
}
