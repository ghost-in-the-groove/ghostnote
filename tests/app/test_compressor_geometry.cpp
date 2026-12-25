// SPDX-License-Identifier: AGPL-3.0-or-later
// A compressor's displays as scene-graph geometry (ADR-0413, section 5;
// ADR-0442): the transfer display's axes, the curve's strip, the dot and the
// guides, the grid, and the history of the levels and the gain reduction: the
// vertices of known readings, on the one decibel scale.
#include <ghostnote/core/compressor_curve.hpp>

#include "compressor_geometry.hpp"
#include "decibel_scale.hpp"
#include "strip_geometry.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::appendCompressorGrid;
using ghostnote::app::appendDisc;
using ghostnote::app::appendHistoryArea;
using ghostnote::app::appendHistoryLine;
using ghostnote::app::appendLevelGuides;
using ghostnote::app::appendLevelLine;
using ghostnote::app::appendTransferCurve;
using ghostnote::app::ArcVertex;
using ghostnote::app::CompressorAxes;
using ghostnote::app::DecibelScale;
using ghostnote::app::LevelHistory;
using ghostnote::app::LevelSample;
using ghostnote::app::LevelSeries;
using Levels = ghostnote::core::CompressorLevels;

} // namespace

TEST_CASE("Compressor geometry: levels map across and up the transfer display",
          "[app][effects][compressor]") {
    const CompressorAxes axes{.width = 120.0, .height = 100.0, .top = 12.0};
    CHECK(axes.x(-60.0) == Approx(0.0));
    CHECK(axes.x(0.0) == Approx(120.0));
    CHECK(axes.x(-30.0) == Approx(60.0));
    CHECK(axes.y(12.0) == Approx(0.0));
    CHECK(axes.y(-60.0) == Approx(100.0));
    CHECK(axes.inputAt(axes.x(-18.0)) == Approx(-18.0));
    CHECK(axes.outputAt(axes.y(-7.0)) == Approx(-7.0));
    // Past the edges, held at them.
    CHECK(axes.inputAt(500.0) == Approx(0.0));
    CHECK(axes.outputAt(-50.0) == Approx(12.0));
    CHECK(CompressorAxes::topFor(-3.0) == 0.0);
    CHECK(CompressorAxes::topFor(0.1) == 6.0);
    CHECK(CompressorAxes::topFor(7.0) == 12.0);
    CHECK(CompressorAxes::topFor(100.0) == 36.0);
}

TEST_CASE("Compressor geometry: the curve is one strip of a fixed size on its levels",
          "[app][effects][compressor]") {
    const CompressorAxes axes{.width = 121.0, .height = 100.0, .top = 0.0};
    std::vector<float> output(Levels::kPoints);
    for (std::size_t i = 0; i < output.size(); ++i) {
        output[i] = static_cast<float>(Levels::at(i)); // no compression: the diagonal
    }
    std::vector<ArcVertex> out;
    const std::size_t made = appendTransferCurve(out, output, axes, 2.0);
    CHECK(made == ghostnote::app::stripVertices(Levels::kPoints));
    CHECK(out.size() == made);
    // Written again for another curve: the same count.
    output.assign(Levels::kPoints, -10.0f);
    out.clear();
    CHECK(appendTransferCurve(out, output, axes, 2.0) == made);
    // A curve with no points draws nothing.
    out.clear();
    CHECK(appendTransferCurve(out, {}, axes, 2.0) == 0);
}

TEST_CASE("Compressor geometry: the grid is on device pixels, the dot a fixed disc",
          "[app][effects][compressor]") {
    const CompressorAxes axes{.width = 200.0, .height = 160.0, .top = 6.0};
    std::vector<ArcVertex> out;
    const std::size_t lines = appendCompressorGrid(out, axes, 2.0);
    CHECK(lines % 2 == 0);
    CHECK(lines > 8);
    // Every line but the diagonal's (its last two vertices) is on the middle of
    // a device pixel of 2: a half of a pixel, a quarter of a point.
    for (std::size_t i = 0; i + 2 < out.size(); i += 2) {
        const bool vertical = out[i].x == out[i + 1].x;
        const double at = static_cast<double>(vertical ? out[i].x : out[i].y);
        const double pixels = at * 2.0;
        CHECK(pixels - std::floor(pixels) == Approx(0.5).margin(1e-4));
    }
    out.clear();
    CHECK(appendDisc(out, 50.0, 40.0, 3.5) == ghostnote::app::kDiscVertices);
    out.clear();
    CHECK(appendLevelGuides(out, axes, 50.0, 40.0) == 4);
}

TEST_CASE("Compressor geometry: the history keeps its last readings, oldest first",
          "[app][effects][compressor]") {
    LevelHistory history;
    CHECK(history.size() == 0);
    for (std::size_t i = 0; i < LevelHistory::kSamples + 10; ++i) {
        history.push({.input = static_cast<float>(i), .output = -3.0f, .reduction = 1.0f});
    }
    CHECK(history.size() == LevelHistory::kSamples);
    CHECK(history.at(0).input == 10.0f);
    CHECK(history.at(LevelHistory::kSamples - 1).input ==
          Approx(static_cast<float>(LevelHistory::kSamples + 9)));
    history.clear();
    CHECK(history.size() == 0);
}

TEST_CASE(
    "Compressor geometry: a level is on the one decibel scale, a reduction hangs from the top",
    "[app][effects][compressor]") {
    LevelHistory history;
    history.push({.input = -12.0f, .output = -24.0f, .reduction = 12.0f});
    history.push({.input = -12.0f, .output = -24.0f, .reduction = 12.0f});
    const double w = 240.0;
    const double h = 100.0;
    std::vector<ArcVertex> out;
    CHECK(appendHistoryArea(out, history, LevelSeries::Input, w, h) == 4);
    // The newest sample is at the right edge, the earlier one a sample before.
    CHECK(static_cast<double>(out[2].x) == Approx(w));
    CHECK(static_cast<double>(out[0].x) ==
          Approx(w * (LevelHistory::kSamples - 2.0) / (LevelHistory::kSamples - 1.0)));
    CHECK(static_cast<double>(out[2].y) == Approx(h * (1.0 - DecibelScale::share(-12.0))));
    CHECK(static_cast<double>(out[3].y) == Approx(h)); // from the bottom
    out.clear();
    CHECK(appendHistoryArea(out, history, LevelSeries::Reduction, w, h) == 4);
    CHECK(static_cast<double>(out[3].y) == Approx(0.0)); // hanging from the top
    CHECK(static_cast<double>(out[2].y) == Approx(h * 0.5 * 12.0 / LevelHistory::kReductionRange));
    out.clear();
    CHECK(appendHistoryLine(out, history, LevelSeries::Output, w, h, 1.5) ==
          ghostnote::app::stripVertices(2));
}

TEST_CASE("Compressor geometry: the example takes off what the curve says, no more than it asks",
          "[app][effects][compressor]") {
    const ghostnote::core::GainCurve four{
        .threshold = -24.0, .slope = 0.25, .knee = 0.0, .range = 60.0};
    const LevelHistory at = ghostnote::app::exampleHistory(four, 0.0, 50.0, 3.0, 1.0);
    REQUIRE(at.size() == LevelHistory::kSamples);
    float most = 0.0f;
    float loudest = -120.0f;
    for (std::size_t i = 0; i < at.size(); ++i) {
        const auto& now = at.at(i);
        most = std::max(most, now.reduction);
        loudest = std::max(loudest, now.input);
        CHECK(now.output == Approx(now.input - now.reduction + 3.0f).margin(1e-3));
    }
    CHECK(loudest > -6.0f);
    CHECK(static_cast<double>(most) <= four.reduction(static_cast<double>(loudest)) + 1e-3);
    CHECK(most > 12.0f);
    // Dry, the notes come out as they went in.
    const LevelHistory dry = ghostnote::app::exampleHistory(four, 10.0, 50.0, 3.0, 0.0);
    CHECK(dry.at(60).output == Approx(dry.at(60).input).margin(1e-3));
    CHECK(dry.at(60).input > -60.0f);
}

TEST_CASE(
    "Compressor geometry: a reading off the scale is held at its edge, a silent one at the bottom",
    "[app][effects][compressor]") {
    LevelHistory history;
    history.push({.input = 20.0f, .output = -120.0f, .reduction = 90.0f});
    std::vector<ArcVertex> out;
    appendHistoryArea(out, history, LevelSeries::Input, 100.0, 80.0);
    CHECK(static_cast<double>(out[0].y) == Approx(0.0));
    out.clear();
    appendHistoryArea(out, history, LevelSeries::Output, 100.0, 80.0);
    CHECK(static_cast<double>(out[0].y) == Approx(80.0));
    out.clear();
    appendHistoryArea(out, history, LevelSeries::Reduction, 100.0, 80.0);
    CHECK(static_cast<double>(out[0].y) == Approx(40.0)); // the top half at most
    // A level line off the scale is none; on it, one line on a device pixel.
    out.clear();
    CHECK(appendLevelLine(out, -80.0, 100.0, 80.0, 1.0) == 0);
    CHECK(appendLevelLine(out, -18.0, 100.0, 80.0, 1.0) == 2);
    CHECK(static_cast<double>(out[0].y) ==
          Approx(std::floor(80.0 * (1.0 - DecibelScale::share(-18.0))) + 0.5));
}
