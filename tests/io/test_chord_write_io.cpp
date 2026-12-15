// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/chord_write.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

namespace {

using namespace ghostnote;

} // namespace

TEST_CASE("Chord write sounding notes and diagrams round trip cleanly in native format",
          "[io][chord][write]") {
    const core::InstrumentPreset* guitar = core::findInstrumentPreset("acoustic-guitar");
    REQUIRE(guitar != nullptr);

    core::Song song;
    song.addTrack(core::Track::fromPreset(*guitar));
    song.appendMeasures(1);

    core::ChordWriteResult res = core::writeChordNotes(
        song, core::Caret{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0},
        core::ChordWriteRequest{
            .outputMode = core::ChordWriteOutputMode::NotesWithDiagram,
            .duration = core::Duration(core::NoteValue::Half),
            .chordSymbol = "Am7",
            .relativeFrets = core::parseFretShape("5x555x", 6),
            .baseFret = 5,
        });
    REQUIRE(res.preview.valid);
    res.entry.command->apply(song);

    const std::vector<std::uint8_t> encoded = io::encodeNative(song);
    const auto decoded = io::decodeNative(encoded);
    REQUIRE(decoded.has_value());

    const core::Beat& written = song.track(0).staff(0).measure(0).voices[0].beats[0];
    const core::Beat& reloaded = decoded->track(0).staff(0).measure(0).voices[0].beats[0];
    CHECK(reloaded.duration == written.duration);
    CHECK(reloaded.notes == written.notes);
    CHECK(reloaded.chord == written.chord);
}
