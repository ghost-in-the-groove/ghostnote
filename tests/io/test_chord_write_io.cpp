// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/chord_write.hpp>
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>

#include <catch2/catch_approx.hpp>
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

TEST_CASE("Chord write strum and arpeggio survive native save and reopen cleanly",
          "[io][chord][write]") {
    const core::InstrumentPreset* guitar = core::findInstrumentPreset("acoustic-guitar");
    REQUIRE(guitar != nullptr);

    core::Song song;
    song.addTrack(core::Track::fromPreset(*guitar));
    song.appendMeasures(2);

    core::ChordWriteResult strumWrite = core::writeChordNotes(
        song, core::Caret{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0},
        core::ChordWriteRequest{
            .outputMode = core::ChordWriteOutputMode::NotesWithDiagram,
            .duration = core::Duration(core::NoteValue::Whole),
            .chordSymbol = "C",
            .relativeFrets = core::parseFretShape("x32010", 6),
            .performance = {.mode = core::ChordPerformanceMode::StrumDown},
        });
    REQUIRE(strumWrite.preview.valid);
    strumWrite.entry.command->apply(song);

    core::ChordWriteResult arpWrite = core::writeChordNotes(
        song, core::Caret{.track = 0, .staff = 0, .measure = 1, .voice = 0, .beat = 0},
        core::ChordWriteRequest{
            .outputMode = core::ChordWriteOutputMode::NotesWithSymbol,
            .duration = core::Duration(core::NoteValue::Quarter),
            .chordSymbol = "C",
            .relativeFrets = core::parseFretShape("x32010", 6),
            .performance =
                {
                    .mode = core::ChordPerformanceMode::ArpeggioUp,
                    .arpeggioStepDuration = core::Duration(core::NoteValue::Eighth),
                    .holdArpeggioNotes = true,
                },
        });
    REQUIRE(arpWrite.preview.valid);
    arpWrite.entry.command->apply(song);

    const audio::Sequence beforeSeq(song);
    const std::vector<std::uint8_t> encoded = io::encodeNative(song);
    const auto decoded = io::decodeNative(encoded);
    REQUIRE(decoded.has_value());

    const auto& m0Beats = decoded->track(0).staff(0).measure(0).voices[0].beats;
    REQUIRE(m0Beats.size() == 1);
    CHECK(m0Beats[0].effects.strum == core::Strum::Down);

    const auto& m1Beats = decoded->track(0).staff(0).measure(1).voices[0].beats;
    REQUIRE(m1Beats.size() == 5);
    CHECK(m1Beats[0].duration == core::Duration(core::NoteValue::Eighth));
    CHECK(m1Beats[0].notes.front().effects.letRing);
    CHECK(m1Beats[4].notes.front().effects.letRing);

    const audio::Sequence afterSeq(*decoded);
    REQUIRE(afterSeq.notes().size() == beforeSeq.notes().size());
    for (std::size_t i = 0; i < beforeSeq.notes().size(); ++i) {
        CHECK(afterSeq.notes()[i].key == beforeSeq.notes()[i].key);
        CHECK(afterSeq.notes()[i].string == beforeSeq.notes()[i].string);
        CHECK(afterSeq.notes()[i].start == Catch::Approx(beforeSeq.notes()[i].start));
        CHECK(afterSeq.notes()[i].end == Catch::Approx(beforeSeq.notes()[i].end));
    }
}
