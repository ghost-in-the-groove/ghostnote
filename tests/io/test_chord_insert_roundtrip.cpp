// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/chord_insert.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/musicxml.hpp>
#include <ghostnote/io/native_format.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <vector>

namespace {

using namespace ghostnote;

} // namespace

TEST_CASE("Chord insert custom symbols, muted strings, and base frets survive native and MusicXML "
          "round trips",
          "[io][chord][insert]") {
    const core::InstrumentPreset* guitar = core::findInstrumentPreset("acoustic-guitar");
    REQUIRE(guitar != nullptr);

    core::Song song;
    song.addTrack(core::Track::fromPreset(*guitar));
    song.appendMeasures(2);

    core::Beat soundingBeat;
    soundingBeat.notes = {
        core::Note{.pitch = core::Pitch(core::Step::F, 1, 3), .position = core::FretPosition{4, 4}},
        core::Note{.pitch = core::Pitch(core::Step::A, 0, 3), .position = core::FretPosition{3, 2}},
    };
    song.track(0).staff(0).measure(0).voices[0].beats.push_back(soundingBeat);

    // Beat 0: custom/imported name + high base fret + muted strings.
    const auto insertHigh = core::insertChordSymbol(
        song, core::Caret{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0},
        core::ChordSymbolInsertRequest{
            .name = "F#m7b5/C",
            .mode = core::ChordSymbolInsertMode::SymbolWithDiagram,
            .relativeFrets = core::parseFretShape("x-9-10-9-10-x", 6),
            .baseFret = 7,
        });
    REQUIRE(insertHigh.preview.valid);
    insertHigh.entry.command->apply(song);

    // Measure 1 empty beat: symbol only with custom imported text.
    const auto insertCustom = core::insertChordSymbol(
        song, core::Caret{.track = 0, .staff = 0, .measure = 1, .voice = 0, .beat = 0},
        core::ChordSymbolInsertRequest{
            .name = "C6/9 (add#11)",
            .mode = core::ChordSymbolInsertMode::SymbolOnly,
        });
    REQUIRE(insertCustom.preview.valid);
    insertCustom.entry.command->apply(song);

    // Native .ghost round trip preserves both verbatim.
    const std::vector<std::uint8_t> nativeBytes = io::encodeNative(song);
    const auto nativeDecoded = io::decodeNative(nativeBytes);
    REQUIRE(nativeDecoded.has_value());
    const core::Beat& nativeB0 = nativeDecoded->track(0).staff(0).measure(0).voices[0].beats[0];
    REQUIRE(nativeB0.chord.hasValue());
    CHECK(nativeB0.chord->name == "F#m7b5/C");
    REQUIRE(nativeB0.chord->diagram.has_value());
    CHECK(nativeB0.chord->diagram->firstFret == 7);
    CHECK(nativeB0.chord->diagram->frets == std::vector<std::int8_t>{-1, 10, 9, 10, 9, -1});

    const core::Beat& nativeM1 = nativeDecoded->track(0).staff(0).measure(1).voices[0].beats[0];
    REQUIRE(nativeM1.chord.hasValue());
    CHECK(nativeM1.chord->name == "C6/9 (add#11)");
    CHECK_FALSE(nativeM1.chord->diagram.has_value());

    // MusicXML export -> import round trip preserves standard chord name, muted strings, and base
    // fret.
    const io::ExportResult xml = io::exportMusicXml(song);
    REQUIRE_FALSE(xml.data.empty());
    const auto imported = io::importMusicXml(xml.data);
    REQUIRE(imported.has_value());

    const core::Beat& xmlB0 = imported->song.track(0).staff(0).measure(0).voices[0].beats[0];
    REQUIRE(xmlB0.chord.hasValue());
    CHECK(xmlB0.chord->name == "F#m7b5/C");
    REQUIRE(xmlB0.chord->diagram.has_value());
    CHECK(xmlB0.chord->diagram->firstFret == 7);
    CHECK(xmlB0.chord->diagram->frets == std::vector<std::int8_t>{-1, 10, 9, 10, 9, -1});
}
