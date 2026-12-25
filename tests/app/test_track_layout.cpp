// SPDX-License-Identifier: AGPL-3.0-or-later
// The Effects tab with one track (ADR-0484): what goes where at each size.
#include "track_layout.hpp"
#include <catch2/catch_test_macros.hpp>

using ghostnote::app::layOutTrack;
using ghostnote::app::TrackLayout;
using ghostnote::app::TrackRoom;

namespace {

TrackRoom room(double width, double height, int effects = 5, int tracks = 6) {
    return {.width = width, .height = height, .tracks = tracks, .buses = 3, .effects = effects};
}

/// What the chain takes, its joints and the button to add included.
int chainWidth(const TrackLayout& laid, int effects) {
    return laid.wide + ((effects - 1) * laid.rest) + (laid.joint * (effects + 1)) + laid.add;
}

} // namespace

TEST_CASE("track layout: the panel's height decides how much of each effect shows",
          "[app][effects]") {
    CHECK(layOutTrack(room(1200, 48)).kind == TrackLayout::Kind::Line);
    CHECK(layOutTrack(room(1200, 98)).kind == TrackLayout::Kind::Low);
    CHECK(layOutTrack(room(1200, 260)).kind == TrackLayout::Kind::Medium);
    CHECK(layOutTrack(room(1200, 430)).kind == TrackLayout::Kind::High);
    CHECK(layOutTrack(room(400, 430)).kind == TrackLayout::Kind::Side);
    CHECK(layOutTrack(room(1200, 260)).bars == 1);
    CHECK(layOutTrack(room(1200, 430)).bars > 3);
    CHECK(layOutTrack(room(1200, 430)).lines > layOutTrack(room(1200, 260)).lines);
}

TEST_CASE("track layout: a chain that fits fills its room and no more", "[app][effects]") {
    for (const double height : {98.0, 260.0, 430.0}) {
        for (const double width : {760.0, 900.0, 1100.0, 1232.0, 1600.0, 2400.0}) {
            for (int effects = 1; effects <= 16; ++effects) {
                CAPTURE(height, width, effects);
                const TrackLayout laid = layOutTrack(room(width, height, effects));
                const double taken =
                    laid.mixer + laid.output + laid.inputs + chainWidth(laid, effects);
                // Past the margins, and what rounding each part down leaves.
                if (laid.overflows) {
                    CHECK(taken > width - 24.0 - (2.0 * effects) - 6.0);
                } else {
                    CHECK(taken <= width - 23.0);
                }
                CHECK(laid.wide >= laid.rest);
                CHECK(laid.columns >= 1);
            }
        }
    }
}

TEST_CASE("track layout: with no room the others become spines", "[app][effects]") {
    CHECK_FALSE(layOutTrack(room(1232, 260, 5)).slim);
    CHECK(layOutTrack(room(1232, 260, 9)).slim);
    CHECK(layOutTrack(room(820, 260, 5)).slim);
    CHECK(layOutTrack(room(1232, 260, 9)).wide >= 286);
}

TEST_CASE("track layout: every channel is in the mixer or it scrolls", "[app][effects]") {
    for (const double height : {98.0, 180.0, 260.0, 330.0, 430.0, 700.0}) {
        for (int tracks = 1; tracks <= 32; ++tracks) {
            CAPTURE(height, tracks);
            const TrackLayout laid = layOutTrack(room(1232, height, 5, tracks));
            REQUIRE(laid.mixer > 0);
            if (laid.one) {
                const int rows = laid.scrolls ? 3 : tracks + 3;
                CHECK((rows * laid.row) + 24 <= height);
            } else {
                CHECK(laid.rows * laid.row <= height);
                CHECK((laid.scrolls || laid.rows * laid.trackColumns >= tracks));
                CHECK(laid.rows * laid.busColumns >= 3);
                CHECK(laid.busCell < laid.cell);
            }
        }
    }
    CHECK(layOutTrack(room(700, 260)).mixer == 0);
    CHECK(layOutTrack(room(1232, 430)).chained);
}

TEST_CASE("track layout: the lowest panel holds three channels in a column", "[app][effects]") {
    // 130 px with its header: with two, six tracks would scroll.
    TrackRoom low = room(1232, 91);
    low.tracks = 6;
    CHECK(layOutTrack(low).rows == 3);
    CHECK_FALSE(layOutTrack(low).scrolls);
}

TEST_CASE("track layout: a narrow list keeps each name on a line of its own height",
          "[app][effects]") {
    // Two lines need 34 pixels: with less there is one, without its number.
    CHECK(layOutTrack(room(880, 260)).lean);
    CHECK_FALSE(layOutTrack(room(880, 260)).stacked);
    CHECK(layOutTrack(room(880, 430)).stacked);
    CHECK_FALSE(layOutTrack(room(1232, 260)).lean);
}

TEST_CASE("track layout: a return shows what comes into it at any size", "[app][effects]") {
    for (const double height : {98.0, 180.0, 260.0, 430.0}) {
        for (const double width : {620.0, 700.0, 760.0, 860.0, 900.0, 1232.0, 1800.0}) {
            CAPTURE(height, width);
            TrackRoom at = room(width, height, 1);
            CHECK(layOutTrack(at).inputs == 0);
            at.bus = true;
            const TrackLayout laid = layOutTrack(at);
            CHECK(laid.inputs > 0);
            CHECK(laid.mixer + laid.output + laid.inputs + chainWidth(laid, 1) <= width);
        }
    }
}

TEST_CASE("track layout: a larger interface lays out as a smaller room", "[app][effects]") {
    TrackRoom at = room(2464, 860);
    at.scale = 2.0;
    const TrackLayout large = layOutTrack(at);
    const TrackLayout small = layOutTrack(room(1232, 430));
    CHECK(large.kind == small.kind);
    CHECK(large.columns == small.columns);
    CHECK(large.row == 2 * small.row);
    CHECK(large.wide >= 2 * small.wide);
}
