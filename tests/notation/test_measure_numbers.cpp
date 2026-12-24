// SPDX-License-Identifier: AGPL-3.0-or-later
// Where a view writes every measure's number (ADR-0491).
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/measure_numbers.hpp>
#include <ghostnote/notation/page_layout.hpp>
#include <ghostnote/notation/smufl.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <filesystem>
#include <utility>
#include <vector>

using Catch::Approx;
using ghostnote::notation::BeamItem;
using ghostnote::notation::DisplayList;
using ghostnote::notation::EngravingFont;
using ghostnote::notation::LineItem;
using ghostnote::notation::MeasureNumber;
using ghostnote::notation::measureNumbers;
using ghostnote::notation::Role;
using ghostnote::notation::TextItem;

namespace {

const EngravingFont& bravura() {
    static const EngravingFont font = [] {
        auto loaded = EngravingFont::fromMetadataFile(std::filesystem::path(GHOSTNOTE_FONT_DIR) /
                                                      "Bravura.json");
        REQUIRE(loaded.has_value());
        return *std::move(loaded);
    }();
    return font;
}

// Two systems of two measures, the staves at y = 20 and y = 60.
DisplayList page() {
    DisplayList list;
    for (std::size_t s = 0; s < 2; ++s) {
        const double y = 20.0 + 40.0 * static_cast<double>(s);
        list.systems.push_back({.firstMeasure = 2 * s,
                                .measureCount = 2,
                                .x = 5.0,
                                .y = y,
                                .width = 60.0,
                                .height = 4.0,
                                .top = y - 9.0,
                                .bottom = y + 6.0});
        list.measures.push_back({.index = 2 * s, .x = 12.0, .width = 20.0, .y = y, .height = 4.0});
        list.measures.push_back(
            {.index = 2 * s + 1, .x = 32.2, .width = 20.0, .y = y, .height = 4.0});
        list.lines.push_back({.from = {32.1, y},
                              .to = {32.1, y + 4.0},
                              .thickness = 0.16,
                              .role = Role::Barline,
                              .measure = static_cast<std::uint32_t>(2 * s)});
    }
    return list;
}

} // namespace

TEST_CASE("notation.measure numbers stand over their barlines at one height", "[notation]") {
    const std::vector<MeasureNumber> numbers = measureNumbers(page(), bravura());
    REQUIRE(numbers.size() == 4);
    for (std::size_t m = 0; m < 4; ++m) {
        CHECK(numbers[m].measure == m);
        CHECK(numbers[m].foot.y == Approx(m < 2 ? 19.25 : 59.25));
    }
    // The first of a system goes over the room before its first note.
    CHECK(numbers[0].foot.x == Approx(12.7));
    CHECK(numbers[1].foot.x == Approx(32.1));
    CHECK(numbers[3].foot.x == Approx(32.1));
}

TEST_CASE("notation.measure numbers go up only where something is in their place", "[notation]") {
    DisplayList list = page();
    // A stem through the second measure's number, one beside it, and a mark
    // far over the third's.
    list.lines.push_back({.from = {32.4, 18.0},
                          .to = {32.4, 21.0},
                          .thickness = 0.12,
                          .role = Role::Stem,
                          .measure = 1});
    list.lines.push_back({.from = {14.5, 17.0},
                          .to = {14.5, 21.0},
                          .thickness = 0.12,
                          .role = Role::Stem,
                          .measure = 0});
    list.lines.push_back({.from = {10.0, 55.0},
                          .to = {20.0, 55.0},
                          .thickness = 0.12,
                          .role = Role::Hairpin,
                          .measure = 2});
    std::vector<MeasureNumber> numbers = measureNumbers(list, bravura());
    CHECK(numbers[0].foot.y == Approx(19.25));
    CHECK(numbers[1].foot.y < 17.7);
    CHECK(numbers[1].foot.y > 17.0);
    CHECK(numbers[2].foot.y == Approx(59.25));
    // What it would go into above it as well is passed too.
    list.beams.push_back(
        {.left = {30.0, 16.6}, .right = {35.0, 16.6}, .thickness = 0.5, .measure = 1});
    numbers = measureNumbers(list, bravura());
    CHECK(numbers[1].foot.y < 16.1);
    // The barline's middle is a repeat's, not its first line.
    list.lines.push_back({.from = {32.9, 20.0},
                          .to = {32.9, 24.0},
                          .thickness = 0.5,
                          .role = Role::Barline,
                          .measure = 0});
    list.measures[1].x = 33.2;
    CHECK(measureNumbers(list, bravura())[1].foot.x == Approx(32.5));
}
