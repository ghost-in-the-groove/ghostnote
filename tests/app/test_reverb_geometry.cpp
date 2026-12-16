// SPDX-License-Identifier: AGPL-3.0-or-later
// A reverb's displays as scene-graph geometry (ADR-0413, section 5;
// ADR-0446): the decay display's log axes, its grid, the strip of the curve and
// the crossovers' lines, and the tail's axes, its lines cut where the display
// ends and the gap of the pre-delay: the vertices of known values.
#include "reverb_geometry.hpp"
#include "strip_geometry.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::appendCrossovers;
using ghostnote::app::appendDecayCurve;
using ghostnote::app::appendDecayGrid;
using ghostnote::app::appendTailGap;
using ghostnote::app::appendTailGrid;
using ghostnote::app::appendTailLine;
using ghostnote::app::ArcVertex;
using ghostnote::app::DecayAxes;
using ghostnote::app::decayPointHz;
using ghostnote::app::kDecayPoints;
using ghostnote::app::stripVertices;
using ghostnote::app::TailAxes;

} // namespace

TEST_CASE("Reverb geometry: frequencies and seconds map along log axes", "[app][effects][reverb]") {
    CHECK(DecayAxes::xShare(20.0) == Approx(0.0));
    CHECK(DecayAxes::xShare(20000.0) == Approx(1.0));
    CHECK(DecayAxes::xShare(632.455532) == Approx(0.5).margin(1e-6)); // the middle decade
    CHECK(DecayAxes::xShare(5.0) == 0.0);                             // held at the edges
    CHECK(DecayAxes::xShare(90000.0) == 1.0);
    CHECK(DecayAxes::hzAt(DecayAxes::xShare(440.0)) == Approx(440.0));
    CHECK(DecayAxes::yShare(DecayAxes::kTop) == Approx(0.0));
    CHECK(DecayAxes::yShare(DecayAxes::kBottom) == Approx(1.0));
    CHECK(DecayAxes::yShare(0.001) == 1.0);
    CHECK(DecayAxes::yShare(1000.0) == 0.0);
    CHECK(DecayAxes::secondsAt(DecayAxes::yShare(2.5)) == Approx(2.5));
    const DecayAxes axes{.width = 300.0, .height = 120.0};
    CHECK(axes.x(1000.0) == Approx(300.0 * std::log10(50.0) / 3.0));
    CHECK(axes.y(1.0) == Approx(120.0 * (1.0 - (std::log10(20.0) / std::log10(800.0)))));
    // The points of the curve run from end to end.
    CHECK(decayPointHz(0) == Approx(20.0));
    CHECK(decayPointHz(kDecayPoints - 1) == Approx(20000.0));
}

TEST_CASE("Reverb geometry: the decay curve is one strip with a point a frequency",
          "[app][effects][reverb]") {
    const DecayAxes axes{.width = 300.0, .height = 120.0};
    std::vector<float> seconds(kDecayPoints, 1.0f);
    std::vector<ArcVertex> out;
    CHECK(appendDecayCurve(out, seconds, axes, 2.0) == stripVertices(kDecayPoints));
    CHECK(out.size() == stripVertices(kDecayPoints));
    // A flat curve of 1 s is a level line: every core vertex at one height.
    const double y = axes.y(1.0);
    for (std::size_t i = 0; i < out.size(); ++i) {
        CHECK(static_cast<double>(out[i].y) <= y + 3.0);
        CHECK(static_cast<double>(out[i].y) >= y - 3.0);
        CHECK(out[i].x >= -1.0f);
        CHECK(static_cast<double>(out[i].x) <= axes.width + 1.0);
    }
    // A decay far above the display is held to its top edge.
    seconds.assign(kDecayPoints, 1000.0f);
    out.clear();
    appendDecayCurve(out, seconds, axes, 2.0);
    for (const ArcVertex& v : out) {
        CHECK(v.y >= -6.0f);
    }
}

TEST_CASE("Reverb geometry: the grid and the crossovers stand on device pixels",
          "[app][effects][reverb]") {
    const DecayAxes axes{.width = 300.0, .height = 120.0};
    std::vector<ArcVertex> out;
    // Three frequencies and three times, a line each of two vertices.
    CHECK(appendDecayGrid(out, axes, 2.0) == 12);
    // The lines of the frequencies come first, each on the middle of a device
    // pixel at 2x, from the top to the bottom.
    for (std::size_t i = 0; i < 3; ++i) {
        const double hz = DecayAxes::kGridHz[i];
        CHECK(static_cast<double>(out[2 * i].x) ==
              Approx((std::floor(axes.x(hz) * 2.0) + 0.5) / 2.0));
        CHECK(out[2 * i].x == out[(2 * i) + 1].x);
        CHECK(out[2 * i].y == 0.0f);
        CHECK(static_cast<double>(out[(2 * i) + 1].y) == Approx(120.0));
    }
    // Then the times', across the display; the second is the brighter.
    CHECK(out[6].x == 0.0f);
    CHECK(static_cast<double>(out[7].x) == Approx(300.0));
    CHECK(out[8].alpha > out[6].alpha);
    const std::array<double, 2> crossovers{250.0, 4000.0};
    std::vector<ArcVertex> lines;
    CHECK(appendCrossovers(lines, axes, crossovers, 1.0) == 4);
    CHECK(static_cast<double>(lines[0].x) == Approx(std::floor(axes.x(250.0)) + 0.5));
    CHECK(lines[0].y == 0.0f);
    CHECK(static_cast<double>(lines[1].y) == Approx(120.0));
    CHECK(static_cast<double>(lines[2].x) == Approx(std::floor(axes.x(4000.0)) + 0.5));
}

TEST_CASE("Reverb geometry: the tail's span is the least that holds it, and its axes map",
          "[app][effects][reverb]") {
    CHECK(TailAxes::spanFor(0.3) == 0.5);
    CHECK(TailAxes::spanFor(0.5) == 0.5);
    CHECK(TailAxes::spanFor(0.51) == 1.0);
    CHECK(TailAxes::spanFor(3.0) == 5.0);
    CHECK(TailAxes::spanFor(42.0) == 50.0);
    CHECK(TailAxes::spanFor(500.0) == 100.0);
    const TailAxes axes{.width = 200.0, .height = 100.0, .span = 5.0};
    CHECK(axes.x(2.5) == Approx(100.0));
    CHECK(axes.y(0.0) == Approx(0.0));
    CHECK(axes.y(-60.0) == Approx(100.0));
    CHECK(axes.y(-30.0) == Approx(50.0));
    CHECK(TailAxes::yShare(-90.0) == 1.0);
    CHECK(TailAxes::yShare(6.0) == 0.0);
}

TEST_CASE("Reverb geometry: a tail line falls 60 dB over its decay after the pre-delay",
          "[app][effects][reverb]") {
    const TailAxes axes{.width = 200.0, .height = 120.0, .span = 5.0};
    std::vector<ArcVertex> out;
    CHECK(appendTailLine(out, axes, 0.5, 2.0, 2.0) == stripVertices(2));
    // The core of the strip runs from (0.5 s, 0 dB) to (2.5 s, -60 dB):
    // every vertex within a thickness of that line.
    const double x0 = axes.x(0.5);
    const double x1 = axes.x(2.5);
    double left = 1e9;
    double right = -1e9;
    double top = 1e9;
    double bottom = -1e9;
    for (const ArcVertex& v : out) {
        left = std::min(left, static_cast<double>(v.x));
        right = std::max(right, static_cast<double>(v.x));
        top = std::min(top, static_cast<double>(v.y));
        bottom = std::max(bottom, static_cast<double>(v.y));
    }
    CHECK(left == Approx(x0).margin(3.0));
    CHECK(right == Approx(x1).margin(3.0));
    CHECK(top == Approx(0.0).margin(3.0));
    CHECK(bottom == Approx(120.0).margin(3.0));
    // A tail longer than the display is cut where the display ends, at the
    // level it has reached by then.
    out.clear();
    appendTailLine(out, axes, 0.0, 10.0, 2.0);
    double lowest = -1e9;
    double furthest = -1e9;
    for (const ArcVertex& v : out) {
        lowest = std::max(lowest, static_cast<double>(v.y));
        furthest = std::max(furthest, static_cast<double>(v.x));
    }
    CHECK(lowest == Approx(axes.y(-30.0)).margin(3.0)); // 5 s of 10 s: half of 60 dB
    CHECK(furthest <= 200.0 + 3.0);
    // No decay, no line.
    out.clear();
    CHECK(appendTailLine(out, axes, 0.0, 0.0, 2.0) == 0);
}

TEST_CASE("Reverb geometry: the pre-delay is a gap from the left, and the grid marks levels",
          "[app][effects][reverb]") {
    const TailAxes axes{.width = 200.0, .height = 100.0, .span = 2.0};
    std::vector<ArcVertex> out;
    CHECK(appendTailGap(out, axes, 0.0) == 0);
    CHECK(appendTailGap(out, axes, 0.5) == 6);
    double right = 0.0;
    for (const ArcVertex& v : out) {
        right = std::max(right, static_cast<double>(v.x));
    }
    CHECK(right == Approx(50.0));
    // Longer than the display: held to it.
    out.clear();
    appendTailGap(out, axes, 9.0);
    right = 0.0;
    for (const ArcVertex& v : out) {
        right = std::max(right, static_cast<double>(v.x));
    }
    CHECK(right == Approx(200.0));
    // Four levels across and four fifths up.
    out.clear();
    CHECK(appendTailGrid(out, axes, 1.0) == 2 * (4 + 4));
}
