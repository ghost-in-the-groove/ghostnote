// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/chord_write.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <filesystem>
#include <vector>

namespace {

using namespace ghostnote;

const notation::EngravingFont& bravura() {
    static const notation::EngravingFont font = [] {
        auto loaded = notation::EngravingFont::fromMetadataFile(
            std::filesystem::path(GHOSTNOTE_FONT_DIR) / "Bravura.json");
        REQUIRE(loaded.has_value());
        return *std::move(loaded);
    }();
    return font;
}

} // namespace

TEST_CASE("Chord write notes lay out on standard notation, tablature, and diagrams across tracks",
          "[notation][chord][write]") {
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

    auto wGuitar = core::writeChordNotes(
        song, core::Caret{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0},
        core::ChordWriteRequest{
            .outputMode = core::ChordWriteOutputMode::NotesWithDiagram,
            .chordSymbol = "C",
            .relativeFrets = core::parseFretShape("x32010", 6),
        });
    REQUIRE(wGuitar.preview.valid);
    wGuitar.entry.command->apply(song);

    auto wBass = core::writeChordNotes(
        song, core::Caret{.track = 1, .staff = 0, .measure = 0, .voice = 0, .beat = 0},
        core::ChordWriteRequest{
            .outputMode = core::ChordWriteOutputMode::NotesWithSymbol,
            .chordSymbol = "C",
            .relativeFrets = core::parseFretShape("x320", 4),
        });
    REQUIRE(wBass.preview.valid);
    wBass.entry.command->apply(song);

    auto wPiano = core::writeChordNotes(
        song, core::Caret{.track = 2, .staff = 0, .measure = 0, .voice = 0, .beat = 0},
        core::ChordWriteRequest{
            .outputMode = core::ChordWriteOutputMode::NotesWithSymbol,
            .chordSymbol = "C",
            .pitches = {core::Pitch(core::Step::C, 0, 4), core::Pitch(core::Step::E, 0, 4),
                        core::Pitch(core::Step::G, 0, 4)},
        });
    REQUIRE(wPiano.preview.valid);
    wPiano.entry.command->apply(song);

    const std::size_t tracks[] = {0, 1, 2};
    const std::vector<notation::StaffSelection> selection =
        notation::selectTracks(song, tracks, notation::TrackView::Both);
    const std::vector<notation::DisplayList> pages =
        notation::layoutPages(song, selection, bravura());
    REQUIRE(pages.size() == 1);

    const bool hasChordLabel =
        std::ranges::any_of(pages.front().texts, [](const notation::TextItem& t) {
            return t.role == notation::Role::Chord && t.text == "C";
        });
    const bool hasFretNumber =
        std::ranges::any_of(pages.front().texts, [](const notation::TextItem& t) {
            return t.role == notation::Role::FretNumber && t.text == "3";
        });
    CHECK(hasChordLabel);
    CHECK(hasFretNumber);
}
