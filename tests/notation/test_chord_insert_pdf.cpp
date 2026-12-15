// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/chord_insert.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/font_outlines.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/pdf.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <filesystem>
#include <string>
#include <variant>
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

const notation::FontOutlines& outlines() {
    static const notation::FontOutlines font = [] {
        auto loaded = notation::FontOutlines::fromFile(std::filesystem::path(GHOSTNOTE_FONT_DIR) /
                                                       "Bravura.otf");
        REQUIRE(loaded.has_value());
        return *std::move(loaded);
    }();
    return font;
}

bool displayListContainsChordText(const notation::DisplayList& list, const std::string& exact) {
    for (const notation::TextItem& text : list.texts) {
        if (text.role == notation::Role::Chord && text.text == exact) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST_CASE("Chord insert symbols and diagrams lay out cleanly and export to PDF",
          "[notation][chord][insert][pdf]") {
    const core::InstrumentPreset* guitar = core::findInstrumentPreset("acoustic-guitar");
    REQUIRE(guitar != nullptr);

    core::Song song;
    song.addTrack(core::Track::fromPreset(*guitar));
    song.appendMeasures(1);

    core::Beat soundingBeat;
    soundingBeat.notes = {
        core::Note{.pitch = core::Pitch(core::Step::C, 0, 3), .position = core::FretPosition{5, 3}},
        core::Note{.pitch = core::Pitch(core::Step::E, 0, 3), .position = core::FretPosition{4, 2}},
    };
    core::Beat restBeat;
    song.track(0).staff(0).measure(0).voices[0].beats.push_back(soundingBeat);
    song.track(0).staff(0).measure(0).voices[0].beats.push_back(restBeat);

    const auto sym = core::insertChordSymbol(
        song, core::Caret{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 0},
        core::ChordSymbolInsertRequest{
            .name = "C",
            .mode = core::ChordSymbolInsertMode::SymbolWithDiagram,
            .relativeFrets = core::parseFretShape("x32010", 6),
        });
    REQUIRE(sym.preview.valid);
    sym.entry.command->apply(song);

    const auto high = core::insertChordSymbol(
        song, core::Caret{.track = 0, .staff = 0, .measure = 0, .voice = 0, .beat = 1},
        core::ChordSymbolInsertRequest{
            .name = "Am7",
            .mode = core::ChordSymbolInsertMode::SymbolWithDiagram,
            .relativeFrets = core::parseFretShape("5x555x", 6),
            .baseFret = 5,
        });
    REQUIRE(high.preview.valid);
    high.entry.command->apply(song);

    const std::size_t tracks[] = {0};
    const std::vector<notation::StaffSelection> selection =
        notation::selectTracks(song, tracks, notation::TrackView::Both);
    const std::vector<notation::DisplayList> pages =
        notation::layoutPages(song, selection, bravura());
    REQUIRE(pages.size() == 1);
    CHECK(displayListContainsChordText(pages.front(), "C"));
    CHECK(displayListContainsChordText(pages.front(), "Am7"));
    CHECK(displayListContainsChordText(pages.front(), "5"));

    const std::string pdf = notation::toPdf(pages, outlines());
    REQUIRE(pdf.starts_with("%PDF-"));
    CHECK(pdf.find("%%EOF") != std::string::npos);
}
