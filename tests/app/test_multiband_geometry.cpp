// SPDX-License-Identifier: AGPL-3.0-or-later
// A multiband's display as scene-graph geometry (ADR-0413, section 5;
// ADR-0450): the bands between the crossovers on the equaliser's frequency
// axis, each band's gain as a line and the gain reduction it takes off hanging
// from that line on a gain axis of its own.
#include "eq_geometry.hpp"
#include "multiband_geometry.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::appendBandColumns;
using ghostnote::app::appendBandGains;
using ghostnote::app::appendBandReductions;
using ghostnote::app::appendCrossoverLines;
using ghostnote::app::ArcVertex;
using ghostnote::app::bandAxes;
using ghostnote::app::bandSpans;
using ghostnote::app::BandSpans;
using ghostnote::app::EqAxes;
using ghostnote::app::kBandGainRange;
using ghostnote::app::kBandReductionSpan;
using ghostnote::app::kRectVertices;

constexpr double kWidth = 800.0;
constexpr double kHeight = 240.0;

// The least and greatest of what a rectangle's six vertices span.
struct Box {
    double left = 1e9;
    double top = 1e9;
    double right = -1e9;
    double bottom = -1e9;
};

Box boxOf(const std::vector<ArcVertex>& v, std::size_t rect) {
    Box box;
    for (std::size_t i = rect * kRectVertices; i < (rect + 1) * kRectVertices; ++i) {
        box.left = std::min(box.left, static_cast<double>(v[i].x));
        box.right = std::max(box.right, static_cast<double>(v[i].x));
        box.top = std::min(box.top, static_cast<double>(v[i].y));
        box.bottom = std::max(box.bottom, static_cast<double>(v[i].y));
    }
    return box;
}

} // namespace

TEST_CASE("Multiband geometry: three bands span the display between the crossovers",
          "[app][effects][multiband]") {
    const BandSpans spans = bandSpans(150.0, 2500.0, 3);
    REQUIRE(spans.count == 3);
    const EqAxes unit{.width = 1.0, .height = 1.0};
    CHECK(spans.span[0].left == Approx(0.0));
    CHECK(spans.span[0].right == Approx(unit.x(150.0)));
    CHECK(spans.span[1].left == Approx(spans.span[0].right));
    CHECK(spans.span[1].right == Approx(unit.x(2500.0)));
    CHECK(spans.span[2].left == Approx(spans.span[1].right));
    CHECK(spans.span[2].right == Approx(1.0));
    CHECK(spans.bandAt(0.0) == 0);
    CHECK(spans.bandAt(unit.x(1000.0)) == 1);
    CHECK(spans.bandAt(unit.x(2500.0)) == 2); // on a crossover, the later band
    CHECK(spans.bandAt(1.0) == 2);
}

TEST_CASE("Multiband geometry: two bands run the second to the edge, the high crossover unheard",
          "[app][effects][multiband]") {
    const BandSpans spans = bandSpans(150.0, 2500.0, 2);
    REQUIRE(spans.count == 2);
    CHECK(spans.span[1].left == Approx(spans.span[0].right));
    CHECK(spans.span[1].right == Approx(1.0));
    std::vector<ArcVertex> v;
    CHECK(appendCrossoverLines(v, spans, bandAxes(kWidth, kHeight), 1.5) == kRectVertices);
}

TEST_CASE("Multiband geometry: crossovers that meet leave the middle band no width",
          "[app][effects][multiband]") {
    const BandSpans spans = bandSpans(1000.0, 1000.0, 3);
    REQUIRE(spans.count == 3);
    CHECK(spans.span[1].left == Approx(spans.span[1].right));
    std::vector<ArcVertex> v;
    appendBandColumns(v, spans, bandAxes(kWidth, kHeight), 0b111);
    REQUIRE(v.size() == 3 * kRectVertices);
    const Box middle = boxOf(v, 1);
    CHECK(middle.right - middle.left == Approx(0.0).margin(1e-3));
    // A high crossover that was dragged under the low one is held at it.
    const BandSpans held = bandSpans(1000.0, 400.0, 3);
    CHECK(held.span[1].right >= held.span[1].left);
}

TEST_CASE("Multiband geometry: the columns drawn are the ones the mask names",
          "[app][effects][multiband]") {
    const BandSpans spans = bandSpans(150.0, 2500.0, 3);
    const EqAxes axes = bandAxes(kWidth, kHeight);
    std::vector<ArcVertex> v;
    CHECK(appendBandColumns(v, spans, axes, 0b000) == 0);
    CHECK(appendBandColumns(v, spans, axes, 0b010) == kRectVertices);
    const Box box = boxOf(v, 0);
    CHECK(box.left == Approx(spans.span[1].left * kWidth).margin(0.01));
    CHECK(box.right == Approx(spans.span[1].right * kWidth).margin(0.01));
    CHECK(box.top == Approx(0.0));
    CHECK(box.bottom == Approx(kHeight));
    v.clear();
    CHECK(appendBandColumns(v, spans, axes, 0b101) == 2 * kRectVertices);
    // A band that is not heard (two bands) is never drawn, whatever the mask.
    v.clear();
    CHECK(appendBandColumns(v, bandSpans(150.0, 2500.0, 2), axes, 0b111) == 2 * kRectVertices);
}

TEST_CASE("Multiband geometry: a band's gain is a line across it at the gain axis' height",
          "[app][effects][multiband]") {
    const BandSpans spans = bandSpans(150.0, 2500.0, 3);
    const EqAxes axes = bandAxes(kWidth, kHeight);
    const std::array<double, 3> gains{6.0, 0.0, -12.0};
    std::vector<ArcVertex> v;
    REQUIRE(appendBandGains(v, spans, gains, axes, 2.0, 0b111) == 3 * kRectVertices);
    for (std::size_t b = 0; b < 3; ++b) {
        const Box box = boxOf(v, b);
        CHECK((box.top + box.bottom) / 2.0 == Approx(axes.y(gains[b])).margin(0.01));
        CHECK(box.bottom - box.top == Approx(2.0).margin(0.01));
        CHECK(box.left == Approx(spans.span[b].left * kWidth).margin(0.01));
    }
    // 0 dB is the middle, a boost above it and a cut under it.
    CHECK(axes.y(0.0) == Approx(kHeight / 2.0));
    CHECK(axes.y(6.0) < axes.y(0.0));
    CHECK(axes.y(24.0) > 0.0); // room above the highest gain to grab it
    CHECK(axes.y(-24.0) < kHeight);
    CHECK(axes.range == Approx(kBandGainRange));
}

TEST_CASE("Multiband geometry: the reduction hangs from the gain line by its dB",
          "[app][effects][multiband]") {
    const BandSpans spans = bandSpans(150.0, 2500.0, 3);
    const EqAxes axes = bandAxes(kWidth, kHeight);
    const std::array<double, 3> gains{0.0, 6.0, 0.0};
    const std::array<float, 3> taken{6.0f, 0.0f, 12.0f};
    std::vector<ArcVertex> v;
    // The middle band takes nothing: no rectangle for it.
    REQUIRE(appendBandReductions(v, spans, gains, taken, axes) == 2 * kRectVertices);
    const Box low = boxOf(v, 0);
    CHECK(low.top == Approx(axes.y(0.0)).margin(0.01));
    CHECK(low.bottom - low.top == Approx(6.0 * kHeight / kBandReductionSpan).margin(0.01));
    const Box high = boxOf(v, 1);
    CHECK(high.left == Approx(spans.span[2].left * kWidth).margin(0.01));
    CHECK(high.bottom - high.top == Approx(12.0 * kHeight / kBandReductionSpan).margin(0.01));
}

TEST_CASE("Multiband geometry: a reduction deeper than the display is held to it",
          "[app][effects][multiband]") {
    const BandSpans spans = bandSpans(150.0, 2500.0, 3);
    const EqAxes axes = bandAxes(kWidth, kHeight);
    const std::array<double, 3> gains{-24.0, 24.0, 0.0};
    const std::array<float, 3> taken{60.0f, 60.0f, 0.0f};
    std::vector<ArcVertex> v;
    REQUIRE(appendBandReductions(v, spans, gains, taken, axes) == 2 * kRectVertices);
    for (std::size_t r = 0; r < 2; ++r) {
        const Box box = boxOf(v, r);
        CHECK(box.top >= 0.0);
        CHECK(box.bottom <= kHeight + 1e-3);
    }
    // Fewer numbers than bands: only those given are drawn, none out of range.
    v.clear();
    const std::array<float, 1> one{3.0f};
    CHECK(appendBandReductions(v, spans, gains, one, axes) == kRectVertices);
}

TEST_CASE("Multiband geometry: the crossovers are lines the whole height",
          "[app][effects][multiband]") {
    const BandSpans spans = bandSpans(150.0, 2500.0, 3);
    const EqAxes axes = bandAxes(kWidth, kHeight);
    std::vector<ArcVertex> v;
    REQUIRE(appendCrossoverLines(v, spans, axes, 1.5) == 2 * kRectVertices);
    for (std::size_t c = 0; c < 2; ++c) {
        const Box box = boxOf(v, c);
        CHECK((box.left + box.right) / 2.0 == Approx(spans.span[c].right * kWidth).margin(0.01));
        CHECK(box.top == Approx(0.0));
        CHECK(box.bottom == Approx(kHeight));
    }
}
