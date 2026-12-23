// SPDX-License-Identifier: AGPL-3.0-or-later
// A delay's repeats as scene-graph geometry (ADR-0413, section 5; ADR-0446):
// the display's axes on the one decibel scale and the seconds of the tempo,
// the grid of beats and sixteenths, the bars at their times and heights on
// their sides, and the cuts' ticks: the vertices of known repeats.
#include <ghostnote/core/delay_repeats.hpp>

#include "decibel_scale.hpp"
#include "delay_geometry.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::appendRepeatBars;
using ghostnote::app::appendRepeatGrid;
using ghostnote::app::appendRepeatTicks;
using ghostnote::app::ArcVertex;
using ghostnote::app::DecibelScale;
using ghostnote::app::RepeatAxes;
using ghostnote::core::DelayRepeat;

RepeatAxes axesOf(double width = 400.0, double beats = 8.0) {
    return {.width = width, .height = 132.0, .span = 0.5 * beats, .beat = 0.5};
}

} // namespace

TEST_CASE("Delay geometry: times map across and levels up the decibel scale",
          "[app][effects][delay]") {
    const RepeatAxes axes = axesOf();
    CHECK(axes.x(0.0) == Approx(0.0));
    CHECK(axes.x(4.0) == Approx(400.0));
    CHECK(axes.x(1.0) == Approx(100.0));
    CHECK(axes.secondsAt(100.0) == Approx(1.0));
    // 132 pixels hold the 66 dB of the scale: 2 pixels a dB, from +6 at the top.
    CHECK(axes.y(DecibelScale::kTop) == Approx(0.0));
    CHECK(axes.y(DecibelScale::kBottom) == Approx(132.0));
    CHECK(axes.y(0.0) == Approx(12.0));
    CHECK(axes.y(-std::numeric_limits<double>::infinity()) == Approx(132.0));
    CHECK(RepeatAxes::yShare(-100.0) == 1.0);
    // A bar is a third of a beat's width, at most ten pixels, at least two.
    CHECK(axes.bar() == Approx(10.0));
    CHECK(axesOf(40.0).bar() == Approx(2.0));
    CHECK(axesOf(120.0).bar() == Approx(120.0 / 8.0 / 3.0));
}

TEST_CASE("Delay geometry: the span holds the repeats and the second one's handle, in whole beats",
          "[app][effects][delay]") {
    // At least four beats; the last repeat and twice the time, with a margin.
    CHECK(RepeatAxes::beatsFor(0.5, 0.5, 0.5) == 4.0);
    CHECK(RepeatAxes::beatsFor(3.0, 0.5, 0.5) == 7.0); // 3 s * 1.08 = 3.24 s: 6.48 beats
    CHECK(RepeatAxes::beatsFor(0.5, 2.0, 0.5) == 9.0); // two times 2 s: 4 s * 1.08 = 8.64 beats
    // At most 64.
    CHECK(RepeatAxes::beatsFor(1000.0, 1.0, 0.5) == 64.0);
    // No tempo: the least.
    CHECK(RepeatAxes::beatsFor(1.0, 1.0, 0.0) == 4.0);
}

TEST_CASE("Delay geometry: the grid has the levels, every beat, and the sixteenths with room",
          "[app][effects][delay]") {
    // Eight beats, 400 pixels: 50 a beat, 12.5 a sixteenth: both drawn.
    std::vector<ArcVertex> out;
    const RepeatAxes wide = axesOf(400.0, 8.0);
    CHECK(wide.sixteenths());
    const std::size_t lines = appendRepeatGrid(out, wide, 1.0);
    // Six levels, and 8 beats * 4 + 1 sixteenths: two vertices each.
    CHECK(lines == 2 * (6 + 33));
    // The beats are brighter than the sixteenths.
    std::size_t bright = 0;
    for (std::size_t i = 12; i < out.size(); i += 2) {
        bright += out[i].alpha > 0.5f ? 1U : 0U;
    }
    CHECK(bright == 9);
    // Narrower: only the beats.
    out.clear();
    const RepeatAxes narrow = axesOf(120.0, 8.0); // 15 pixels a beat, 3.75 a sixteenth
    CHECK_FALSE(narrow.sixteenths());
    CHECK(appendRepeatGrid(out, narrow, 1.0) == 2 * (6 + 9));
    // No tempo, no beats.
    out.clear();
    RepeatAxes none = wide;
    none.beat = 0.0;
    CHECK(appendRepeatGrid(out, none, 1.0) == 2 * 6);
}

TEST_CASE("Delay geometry: each repeat is a bar at its time as tall as its level",
          "[app][effects][delay]") {
    const RepeatAxes axes = axesOf();
    const std::array<DelayRepeat, 4> repeats{{
        {.seconds = 0.5, .levelDb = 0.0, .highsDb = 0.0, .lowsDb = 0.0, .right = false},
        {.seconds = 1.0, .levelDb = -12.0, .highsDb = -12.0, .lowsDb = -12.0, .right = true},
        {.seconds = 1.5, .levelDb = -24.0, .highsDb = -24.0, .lowsDb = -24.0, .right = false},
        {.seconds = 2.0,
         .levelDb = -std::numeric_limits<double>::infinity(),
         .highsDb = 0.0,
         .lowsDb = 0.0,
         .right = true},
    }};
    std::vector<ArcVertex> left;
    CHECK(appendRepeatBars(left, repeats, axes, false) == 12);
    // The first: 10 pixels wide, centred on 0.5 s = 50 px, standing on the bottom
    // and reaching up to 0 dB.
    REQUIRE(left.size() == 12);
    CHECK(left[0].x == Approx(45.0f));
    CHECK(left[2].x == Approx(55.0f));
    CHECK(left[0].y == Approx(static_cast<float>(axes.y(0.0))));
    CHECK(left[1].y == Approx(132.0f));
    // The third: lower, at 150 px.
    CHECK(left[6].x == Approx(145.0f));
    CHECK(left[6].y == Approx(static_cast<float>(axes.y(-24.0))));
    // The right side's: one, the silent one left out.
    std::vector<ArcVertex> right;
    CHECK(appendRepeatBars(right, repeats, axes, true) == 6);
    CHECK(right[0].x == Approx(95.0f));
    CHECK(right[0].y == Approx(static_cast<float>(axes.y(-12.0))));
    // A repeat past the display's end is left out.
    const std::array<DelayRepeat, 1> late{
        {{.seconds = 9.0, .levelDb = -6.0, .highsDb = -6.0, .lowsDb = -6.0, .right = false}}};
    std::vector<ArcVertex> none;
    CHECK(appendRepeatBars(none, late, axes, false) == 0);
}

TEST_CASE("Delay geometry: a tick shows what the cuts leave of the highs or the lows",
          "[app][effects][delay]") {
    const RepeatAxes axes = axesOf();
    const std::array<DelayRepeat, 3> repeats{{
        {.seconds = 0.5, .levelDb = -3.0, .highsDb = -9.0, .lowsDb = -3.1, .right = false},
        {.seconds = 1.0, .levelDb = -6.0, .highsDb = -6.1, .lowsDb = -20.0, .right = false},
        {.seconds = 1.5,
         .levelDb = -std::numeric_limits<double>::infinity(),
         .highsDb = -std::numeric_limits<double>::infinity(),
         .lowsDb = -std::numeric_limits<double>::infinity(),
         .right = false},
    }};
    std::vector<ArcVertex> out;
    // The highs: the first repeat's, 6 dB under its bar's top; the second's
    // is where its bar's top is, and is left out.
    // A band of two units across the bar, as triangles.
    CHECK(appendRepeatTicks(out, repeats, axes, true) == 6);
    CHECK(out[0].y == Approx(static_cast<float>(axes.y(-9.0) - 1.0)));
    CHECK(out[1].y == Approx(static_cast<float>(axes.y(-9.0) + 1.0)));
    CHECK(out[2].y == out[0].y);
    CHECK(out[2].x > out[0].x);
    // The lows: the second's only.
    out.clear();
    CHECK(appendRepeatTicks(out, repeats, axes, false) == 6);
    CHECK(out[0].y == Approx(static_cast<float>(axes.y(-20.0) - 1.0)));
}
