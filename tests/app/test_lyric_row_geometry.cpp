// SPDX-License-Identifier: AGPL-3.0-or-later
// Where a row of the lyric sheet puts its notes and syllables (ADR-0480).
#include "lyric_row_geometry.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <optional>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::layOutLyricRow;
using ghostnote::app::LyricRowContent;
using ghostnote::app::LyricRowGeometry;
using ghostnote::app::LyricRowStyle;
using ghostnote::app::lyricSpots;

// Four quarters and a half over two measures of 4/4, with a word of one
// syllable on the first notes, `widths` wide.
LyricRowContent content(const std::vector<double>& widths) {
    LyricRowContent row{
        .starts = {0.0, 0.25, 0.5, 0.75, 1.0}, .length = 1.5, .bars = {1.0}, .widths = widths};
    for (std::size_t k = 0; k < widths.size(); ++k) {
        row.notes.push_back(k);
        row.wordStart.push_back(1);
        row.wordEnd.push_back(1);
    }
    return row;
}

constexpr LyricRowStyle kStyle{.width = 614.0, .size = 20.0, .leastSize = 10.0};

} // namespace

TEST_CASE("Lyric rows: notes are as wide as they last", "[app][lyrics]") {
    const LyricRowGeometry row = layOutLyricRow(content({10, 10}), kStyle);
    REQUIRE(row.columns.size() == 5);
    CHECK(row.lines == 1);
    CHECK(row.scale == 1.0);
    CHECK(row.columns[1].x == Approx(100.0).margin(0.01));
    CHECK(row.columns[3].width == Approx(100.0).margin(0.01));
    // The barline has room before the note after it.
    CHECK(row.columns[4].x == Approx(414.0).margin(0.01));
    CHECK(row.columns[4].width == Approx(200.0).margin(0.01));
    CHECK(row.spots[1].x == row.columns[1].x);
    // Times between two notes stand between them.
    CHECK(row.at(content({}), 0.375).x == Approx(150.0).margin(0.01));
    CHECK(row.at(content({}), 9.0).x == Approx(614.0).margin(0.01));
}

TEST_CASE("Lyric rows: long words take room from the long notes", "[app][lyrics]") {
    const LyricRowGeometry row = layOutLyricRow(content({150, 10}), kStyle);
    CHECK(row.scale == 1.0);
    CHECK(row.columns[0].width == Approx(156.4).margin(0.01));
    CHECK(row.columns[1].width < 100.0);
    CHECK(row.columns[4].x + row.columns[4].width == Approx(614.0).margin(0.01));
}

TEST_CASE("Lyric rows: words shrink to fit, then the row wraps", "[app][lyrics]") {
    const LyricRowGeometry smaller = layOutLyricRow(content({150, 150, 150, 150}), kStyle);
    CHECK(smaller.lines == 1);
    CHECK(smaller.scale < 1.0);
    CHECK(smaller.scale > 0.5);
    const LyricRowGeometry wrapped = layOutLyricRow(content({300, 300, 300, 300, 300}), kStyle);
    CHECK(wrapped.scale == 0.5);
    REQUIRE(wrapped.lines == 2);
    // At the barline, where the last note starts.
    CHECK(wrapped.columns[3].line == 0);
    CHECK(wrapped.columns[4].line == 1);
    CHECK(wrapped.columns[4].x == 0.0);
}

TEST_CASE("Lyric rows: syllables share a note or are left past the last one", "[app][lyrics]") {
    LyricRowContent row = content({30, 20, 40});
    row.notes = {4, 4, 5};
    const LyricRowGeometry shared = layOutLyricRow(row, kStyle);
    CHECK(shared.spots[1].x == Approx(shared.spots[0].x + 30.0 + 4.8));
    CHECK(shared.spots[2].x == Approx(shared.columns[4].x + shared.columns[4].width).margin(0.01));
    CHECK(shared.spots[2].x + 40.0 < 614.0);
    // The same with the first one moved, the notes staying.
    const std::vector<std::size_t> moved{0, 4, 5};
    const auto spots = lyricSpots(shared, row, moved, kStyle);
    CHECK(spots[0].x == 0.0);
    CHECK(spots[1].x == shared.columns[4].x);
}

TEST_CASE("Lyric rows: a place is the nearest note and syllable", "[app][lyrics]") {
    const LyricRowGeometry row = layOutLyricRow(content({10, 10}), kStyle);
    CHECK(row.noteNear(140.0, 0, 0) == 1);
    CHECK(row.noteNear(-50.0, 0, 0) == 0);
    CHECK(row.noteNear(0.0, 0, 3) == 3);
    CHECK(row.syllableNear(60.0, 0) == std::optional<std::size_t>(1));
    CHECK(row.syllableNear(40.0, 0) == std::optional<std::size_t>(0));
    CHECK_FALSE(layOutLyricRow(content({}), kStyle).syllableNear(0.0, 0));
    CHECK(layOutLyricRow({}, kStyle).columns.empty());
}
