// SPDX-License-Identifier: AGPL-3.0-or-later
// A drum stroke is drawn where core's row for it says (ADR-0470), and the
// target of a click on the score is the head that was drawn: both read the
// row by the stroke's id, never by the key it sounds.
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/score_notes.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/staff_layout.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <filesystem>
#include <span>
#include <utility>
#include <vector>

namespace core = ghostnote::core;
namespace notation = ghostnote::notation;

namespace {

const notation::EngravingFont& bravura() {
    static const notation::EngravingFont font = [] {
        auto loaded = notation::EngravingFont::fromMetadataFile(
            std::filesystem::path(GHOSTNOTE_FONT_DIR) / "Bravura.json");
        REQUIRE(loaded.has_value());
        return *std::move(loaded);
    }();
    return font;
}

// One measure of quarter notes, each the stroke `ids` say; a note carries the
// stroke when its key alone is not enough.
core::Song kitOf(const std::vector<int>& ids) {
    core::Song song;
    song.appendMeasures(1);
    song.addTrack(core::Track(
        "Drums", core::Instrument{.name = "Drums", .kind = core::InstrumentKind::Percussion},
        {core::Staff(core::Clef::Percussion)}));
    auto& beats = song.track(0).staff(0).measure(0).voices[0].beats;
    for (const int id : ids) {
        const core::DrumSound sound = core::drumSound(id);
        core::Note note{.pitch = core::Pitch::fromMidi(sound.output)};
        if (sound.output != id) {
            note.drumArticulation = static_cast<std::uint8_t>(id);
        }
        beats.push_back(
            core::Beat{.duration = core::Duration(core::NoteValue::Quarter), .notes = {note}});
    }
    return song;
}

std::vector<notation::GlyphItem> heads(const notation::DisplayList& list) {
    std::vector<notation::GlyphItem> found;
    for (const auto& item : list.glyphs) {
        if (item.role == notation::Role::Notehead) {
            found.push_back(item);
        }
    }
    std::ranges::sort(found, {}, [](const auto& head) { return head.origin.x; });
    return found;
}

} // namespace

TEST_CASE("Drum strokes: a stroke's head and place are its row's, a variant's with its piece",
          "[notation][percussion]") {
    // Rimshot, half-open hat, the three cowbell tips, side stick, splash.
    const std::vector<int> ids{91, 92, 100, 101, 103, 37, 55};
    const core::Song song = kitOf(ids);
    const notation::DisplayList list = notation::layoutStaff(song, 0, 0, bravura());
    const auto drawn = heads(list);
    REQUIRE(drawn.size() == ids.size());
    for (std::size_t i = 0; i < ids.size(); ++i) {
        const core::DrumSound row = core::drumSound(ids[i]);
        CAPTURE(ids[i]);
        CHECK(drawn[i].origin.y == row.step / 2.0);
        const bool diamond = drawn[i].glyph == notation::Glyph::NoteheadDiamondBlack;
        const bool cross = drawn[i].glyph == notation::Glyph::NoteheadXBlack;
        CHECK(diamond == (row.head == core::DrumHead::Diamond));
        CHECK(cross == (row.head == core::DrumHead::X || row.head == core::DrumHead::CircleX));
    }
    // The cowbell tips are not on the middle line (the fault the table had).
    CHECK(drawn[2].origin.y == 0.5);
    CHECK(drawn[3].origin.y == 0.5);
    CHECK(drawn[4].origin.y == 0.5);
}

TEST_CASE("Drum strokes: the target of a click on a stroke is the head that was drawn",
          "[notation][percussion]") {
    const std::vector<int> ids{36, 38, 91, 92, 100, 101, 103, 37, 55, 44};
    const core::Song song = kitOf(ids);
    const notation::StaffSelection standard{};
    const auto pages = notation::layoutPages(song, std::span(&standard, 1), bravura());
    REQUIRE_FALSE(pages.empty());
    const auto drawn = heads(pages.front());
    const auto targets = notation::scoreNotes(pages.front(), song);
    REQUIRE(drawn.size() == ids.size());
    REQUIRE(targets.size() == ids.size());
    for (std::size_t i = 0; i < ids.size(); ++i) {
        CAPTURE(ids[i]);
        CHECK(std::abs(targets[i].centre.y - drawn[i].origin.y) < 1e-6);
    }
}

TEST_CASE("notation.drum strokes: an open hi-hat has an o over it, a closed one nothing",
          "[notation][percussion]") {
    const notation::DisplayList list =
        notation::layoutStaff(kitOf({42, 46, 38, 80}), 0, 0, bravura());
    const auto drawn = heads(list);
    REQUIRE(drawn.size() == 4);
    std::vector<notation::TextItem> signs;
    for (const auto& text : list.texts) {
        if (text.role == notation::Role::Technique) {
            signs.push_back(text);
        }
    }
    std::ranges::sort(signs, {}, [](const auto& text) { return text.origin.x; });
    REQUIRE(signs.size() == 2);
    CHECK(signs[0].text == "o");
    CHECK(signs[1].text == "+");
    const double centre = bravura().metrics(notation::Glyph::NoteheadXBlack).box.width() / 2;
    CHECK(std::abs(signs[0].origin.x - drawn[1].origin.x - centre) < 0.2);
    CHECK(signs[0].origin.y < drawn[1].origin.y - 0.5);
    CHECK(signs[1].origin.x > drawn[3].origin.x);
}
