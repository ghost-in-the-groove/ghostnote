// SPDX-License-Identifier: AGPL-3.0-or-later
// A transient shaper's displays as scene-graph geometry (ADR-0413, section 5;
// ADR-0449): the history of the level, the two followers and the gain, where
// the attack and the sustain act marked, and the response with core's gain on
// it.
#include <ghostnote/core/transient_curve.hpp>

#include "decibel_scale.hpp"
#include "strip_geometry.hpp"
#include "transient_geometry.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::appendActingArea;
using ghostnote::app::appendFollowerGrid;
using ghostnote::app::appendFollowerLine;
using ghostnote::app::appendGainArea;
using ghostnote::app::appendPeakArea;
using ghostnote::app::appendResponseCurve;
using ghostnote::app::appendResponseGrid;
using ghostnote::app::ArcVertex;
using ghostnote::app::DecibelScale;
using ghostnote::app::FollowerHistory;
using ghostnote::app::FollowerLayout;
using ghostnote::app::FollowerSample;
using ghostnote::app::FollowerSeries;
using ghostnote::app::kResponsePoints;
using ghostnote::app::ResponseAxes;
using ghostnote::app::responseDifference;
using ghostnote::app::stripVertices;

FollowerHistory filled(std::size_t count, const FollowerSample& sample) {
    FollowerHistory history;
    for (std::size_t i = 0; i < count; ++i) {
        history.push(sample);
    }
    return history;
}

} // namespace

TEST_CASE("Transient geometry: the history keeps the last eight seconds, newest last",
          "[app][effects][transient-shaper]") {
    FollowerHistory history;
    CHECK(history.size() == 0);
    for (std::size_t i = 0; i < FollowerHistory::kSamples + 10; ++i) {
        history.push({.peak = static_cast<float>(i)});
    }
    CHECK(history.size() == FollowerHistory::kSamples);
    CHECK(history.at(FollowerHistory::kSamples - 1).peak ==
          static_cast<float>(FollowerHistory::kSamples + 9));
    CHECK(history.at(0).peak == 10.0f);
    history.clear();
    CHECK(history.size() == 0);
}

TEST_CASE("Transient geometry: the levels use the decibel scale, the gain its strip below them",
          "[app][effects][transient-shaper]") {
    const FollowerHistory history = filled(10, {.peak = -12.0f, .fast = -12.0f, .slow = -24.0f});
    std::vector<ArcVertex> out;
    CHECK(appendPeakArea(out, history, 240.0, 100.0) == 20);
    const FollowerLayout layout{.height = 100.0};
    // The area stands from the bottom of the levels up to the peak's share.
    CHECK(static_cast<double>(out[0].y) ==
          Approx(layout.levelHeight() * (1.0 - DecibelScale::share(-12.0))));
    CHECK(static_cast<double>(out[1].y) == Approx(layout.levelHeight()));
    // The newest sample at the right edge.
    CHECK(static_cast<double>(out[18].x) == Approx(240.0));
    out.clear();
    CHECK(appendFollowerLine(out, history, FollowerSeries::Fast, 240.0, 100.0, 1.5) ==
          stripVertices(10));
    out.clear();
    // A gain of 0 stands on the strip's middle, +24 at its top, -24 at its bottom.
    CHECK(layout.gainY(0.0) == Approx(layout.gainTop() + (layout.gainHeight() / 2.0)));
    CHECK(layout.gainY(FollowerLayout::kGainRange) == Approx(layout.gainTop()));
    CHECK(layout.gainY(-FollowerLayout::kGainRange) ==
          Approx(layout.gainTop() + layout.gainHeight()));
    CHECK(layout.gainY(100.0) == Approx(layout.gainTop()));
    CHECK(appendGainArea(out, history, 240.0, 100.0) == 20);
    CHECK(layout.gainTop() > layout.levelHeight());
}

TEST_CASE("Transient geometry: the attack and the sustain are marked only where they act",
          "[app][effects][transient-shaper]") {
    std::vector<ArcVertex> out;
    // The fast follower well over the slow one: the attack acts.
    const FollowerHistory start = filled(5, {.peak = -6.0f, .fast = -10.0f, .slow = -20.0f});
    CHECK(appendActingArea(out, start, true, 100.0, 100.0) == 10);
    CHECK(out[0].y != out[1].y); // a stretch between the two
    out.clear();
    appendActingArea(out, start, false, 100.0, 100.0);
    CHECK(out[0].y == out[1].y); // nothing for the sustain
    out.clear();
    // The slow one over the fast: the sustain acts.
    const FollowerHistory tail = filled(5, {.peak = -6.0f, .fast = -30.0f, .slow = -20.0f});
    appendActingArea(out, tail, false, 100.0, 100.0);
    CHECK(out[0].y != out[1].y);
    out.clear();
    appendActingArea(out, tail, true, 100.0, 100.0);
    CHECK(out[0].y == out[1].y);
    out.clear();
    // Within the dead zone: neither.
    const FollowerHistory steady = filled(5, {.peak = -6.0f, .fast = -10.0f, .slow = -10.4f});
    appendActingArea(out, steady, true, 100.0, 100.0);
    appendActingArea(out, steady, false, 100.0, 100.0);
    for (std::size_t i = 0; i < out.size(); i += 2) {
        CHECK(out[i].y == out[i + 1].y);
    }
}

TEST_CASE("Transient geometry: the grid has the levels' lines and the gain strip's",
          "[app][effects][transient-shaper]") {
    std::vector<ArcVertex> out;
    // Five levels (0 to -48) and three gains, two vertices a line.
    CHECK(appendFollowerGrid(out, 240.0, 100.0, 1.0) == 16);
    for (const ArcVertex& v : out) {
        CHECK(v.y >= 0.0f);
        CHECK(v.y <= 100.0f);
    }
}

TEST_CASE("Transient geometry: the response curve is core's gain across the differences",
          "[app][effects][transient-shaper]") {
    const ResponseAxes axes{.width = 200.0, .height = 96.0};
    CHECK(axes.x(0.0) == Approx(100.0));
    CHECK(axes.x(-ResponseAxes::kRange) == Approx(0.0));
    CHECK(axes.y(0.0) == Approx(48.0));
    CHECK(axes.y(ResponseAxes::kGainRange) == Approx(0.0));
    CHECK(responseDifference(0) == Approx(-ResponseAxes::kRange));
    CHECK(responseDifference(kResponsePoints - 1) == Approx(ResponseAxes::kRange));
    std::vector<ArcVertex> out;
    CHECK(appendResponseCurve(out, 12.0, -9.0, axes, 1.75) == stripVertices(kResponsePoints));
    // The strip's core passes through core's gain at the middle of the
    // display, where no start or fall is asked for: the 0 dB line.
    const std::size_t middle = (kResponsePoints - 1) / 2;
    CHECK(responseDifference(middle) == Approx(0.0));
    double nearest = 1e9;
    for (const ArcVertex& v : out) {
        nearest = std::min(nearest, std::abs(static_cast<double>(v.y) - axes.y(0.0)) +
                                        std::abs(static_cast<double>(v.x) - axes.x(0.0)));
    }
    CHECK(nearest < 2.5);
    // The ends: the attack all the way in at the right, and the sustain at the left
    // (the difference of -10 dB is past its range).
    CHECK(ghostnote::core::transientGainDb(responseDifference(kResponsePoints - 1), 12.0, -9.0) ==
          Approx(12.0));
    CHECK(ghostnote::core::transientGainDb(responseDifference(0), 12.0, -9.0) == Approx(-9.0));
    out.clear();
    CHECK(appendResponseGrid(out, axes, 1.0) == 12);
}
