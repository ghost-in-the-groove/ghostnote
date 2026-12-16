// SPDX-License-Identifier: AGPL-3.0-or-later
// A saturation's displays as scene-graph geometry (ADR-0413, section 5;
// ADR-0444): the transfer display's axes, the curve's strip, the guides and
// the grid, and the harmonics' bars on their scale of dB: the vertices of known
// curves and levels.
#include <ghostnote/core/saturation_curve.hpp>

#include "saturation_geometry.hpp"
#include "strip_geometry.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::appendHarmonicBars;
using ghostnote::app::appendHarmonicGrid;
using ghostnote::app::appendSaturationCurve;
using ghostnote::app::appendSaturationGrid;
using ghostnote::app::appendSaturationGuides;
using ghostnote::app::ArcVertex;
using ghostnote::app::HarmonicScale;
using ghostnote::app::kBarVertices;
using ghostnote::app::SaturationAxes;
using ghostnote::app::stripVertices;
using Inputs = ghostnote::core::SaturationInputs;

} // namespace

TEST_CASE("Saturation geometry: samples map across and up the transfer display",
          "[app][effects][saturation]") {
    const SaturationAxes axes{.width = 120.0, .height = 100.0, .top = 2.0};
    CHECK(axes.x(-1.0) == Approx(0.0));
    CHECK(axes.x(1.0) == Approx(120.0));
    CHECK(axes.x(0.0) == Approx(60.0));
    CHECK(axes.y(2.0) == Approx(0.0));
    CHECK(axes.y(-2.0) == Approx(100.0));
    CHECK(axes.y(0.0) == Approx(50.0));
    CHECK(axes.inputAt(axes.x(0.4)) == Approx(0.4));
    CHECK(axes.outputAt(axes.y(-1.3)) == Approx(-1.3));
    // Past the edges, held at them.
    CHECK(axes.inputAt(500.0) == Approx(1.0));
    CHECK(axes.outputAt(-50.0) == Approx(2.0));
    CHECK(SaturationAxes::topFor(0.5) == 1.0);
    CHECK(SaturationAxes::topFor(1.0) == 1.0);
    CHECK(SaturationAxes::topFor(1.01) == 2.0);
    CHECK(SaturationAxes::topFor(5.0) == 8.0);
    CHECK(SaturationAxes::topFor(100.0) == 16.0);
}

TEST_CASE("Saturation geometry: the curve is one strip of a fixed size on its inputs",
          "[app][effects][saturation]") {
    const SaturationAxes axes{.width = 200.0, .height = 100.0, .top = 1.0};
    std::vector<float> output(Inputs::kPoints);
    for (std::size_t i = 0; i < output.size(); ++i) {
        output[i] = static_cast<float>(std::tanh(3.0 * Inputs::at(i)));
    }
    std::vector<ArcVertex> vertices;
    const std::size_t added = appendSaturationCurve(vertices, output, axes, 2.0);
    CHECK(added == stripVertices(Inputs::kPoints));
    CHECK(vertices.size() == added);
    // The first core vertices are at the left edge and the lower-left of the
    // display, about where the curve starts; none stray past the display by
    // more than the stroke.
    for (const ArcVertex& v : vertices) {
        CHECK(v.x > -4.0f);
        CHECK(v.x < 204.0f);
        CHECK(v.y > -8.0f);
        CHECK(v.y < 108.0f);
    }
    // The size does not depend on the curve: a flat one has the same count.
    std::vector<float> flat(Inputs::kPoints, 0.0f);
    vertices.clear();
    CHECK(appendSaturationCurve(vertices, flat, axes, 2.0) == added);
    // Nothing for an empty curve.
    vertices.clear();
    CHECK(appendSaturationCurve(vertices, {}, axes, 2.0) == 0);
}

TEST_CASE("Saturation geometry: a curve out of the display is held near it",
          "[app][effects][saturation]") {
    const SaturationAxes axes{.width = 100.0, .height = 100.0, .top = 1.0};
    const std::vector<float> wild(Inputs::kPoints, 50.0f);
    std::vector<ArcVertex> vertices;
    appendSaturationCurve(vertices, wild, axes, 2.0);
    for (const ArcVertex& v : vertices) {
        CHECK(v.y > -8.0f);
    }
}

TEST_CASE("Saturation geometry: the grid marks five samples each way and the diagonal",
          "[app][effects][saturation]") {
    const SaturationAxes axes{.width = 100.0, .height = 100.0, .top = 4.0};
    std::vector<ArcVertex> vertices;
    const std::size_t added = appendSaturationGrid(vertices, axes, 1.0);
    CHECK(added == (5 + 5) * 2 + 2);
    // The axes through 0 are the strong ones.
    std::size_t strong = 0;
    for (std::size_t i = 0; i + 1 < added - 2; i += 2) {
        if (vertices[i].alpha == 1.0f) {
            ++strong;
            CHECK(vertices[i + 1].alpha == 1.0f);
        }
    }
    CHECK(strong == 2);
    // The diagonal runs between the corners the input reaches (1) at this top.
    CHECK(vertices[added - 2].x == Approx(axes.x(-1.0)));
    CHECK(vertices[added - 2].y == Approx(axes.y(-1.0)));
    CHECK(vertices[added - 1].x == Approx(axes.x(1.0)));
    CHECK(vertices[added - 1].y == Approx(axes.y(1.0)));
    // Lines sit on the middle of a device pixel.
    CHECK(vertices[0].x == Approx(0.5));
    // The grid's levels follow the top.
    const std::array<double, 5> levels = ghostnote::app::saturationGridLevels(4.0);
    CHECK(levels[0] == -4.0);
    CHECK(levels[2] == 0.0);
    CHECK(levels[3] == 2.0);
}

TEST_CASE("Saturation geometry: the guides run from the point to the axes",
          "[app][effects][saturation]") {
    const SaturationAxes axes{.width = 100.0, .height = 80.0, .top = 1.0};
    std::vector<ArcVertex> vertices;
    CHECK(appendSaturationGuides(vertices, axes, 70.0, 20.0) == 4);
    CHECK(vertices[0].x == Approx(70.0));
    CHECK(vertices[0].y == Approx(20.0));
    CHECK(vertices[1].x == Approx(70.0));
    CHECK(vertices[1].y == Approx(40.0)); // the middle of the output axis
    CHECK(vertices[3].x == Approx(50.0)); // the middle of the input axis
    CHECK(vertices[3].y == Approx(20.0));
}

TEST_CASE("Saturation geometry: the harmonics are bars on a scale of dB full scale",
          "[app][effects][saturation]") {
    CHECK(HarmonicScale::share(0.0) == Approx(1.0));
    CHECK(HarmonicScale::share(6.0) == Approx(1.0));
    CHECK(HarmonicScale::share(-36.0) == Approx(0.5));
    CHECK(HarmonicScale::share(-72.0) == Approx(0.0));
    CHECK(HarmonicScale::share(-120.0) == Approx(0.0));
    const std::array<float, 8> levels{-6.0f, -36.0f, -72.0f, -120.0f, 0.0f, -18.0f, -54.0f, -30.0f};
    std::vector<ArcVertex> vertices;
    const std::size_t added = appendHarmonicBars(vertices, levels, 0, levels.size(), 160.0, 100.0);
    CHECK(added == levels.size() * kBarVertices);
    // The first bar: in the first slot, 5/6 up the display; its top edge is
    // where its first two vertices stand.
    CHECK(vertices[0].y == Approx(100.0 * (1.0 - (66.0 / 72.0))));
    CHECK(vertices[1].y == Approx(100.0));
    CHECK(vertices[0].x < 20.0f);
    CHECK(vertices[2].x < 20.0f);
    // The second: half way.
    CHECK(vertices[kBarVertices].y == Approx(50.0));
    // A level under the scale has no height: its top is its bottom.
    CHECK(vertices[(2 * kBarVertices)].y == Approx(100.0));
    CHECK(vertices[(3 * kBarVertices)].y == Approx(100.0));
    // The full scale one reaches the top.
    CHECK(vertices[4 * kBarVertices].y == Approx(0.0));
    // A range draws only its bars, six vertices each.
    vertices.clear();
    CHECK(appendHarmonicBars(vertices, levels, 1, levels.size(), 160.0, 100.0) ==
          (levels.size() - 1) * kBarVertices);
    vertices.clear();
    CHECK(appendHarmonicBars(vertices, levels, 0, 1, 160.0, 100.0) == kBarVertices);
    CHECK(appendHarmonicBars(vertices, {}, 0, 1, 160.0, 100.0) == 0);
}

TEST_CASE("Saturation geometry: the harmonics' grid marks every 24 dB",
          "[app][effects][saturation]") {
    std::vector<ArcVertex> vertices;
    CHECK(appendHarmonicGrid(vertices, 100.0, 90.0, 1.0) == 2 * HarmonicScale::kTicks.size());
    CHECK(vertices[0].y == Approx(0.5)); // 0 dB at the top, on a pixel
    for (std::size_t i = 0; i < vertices.size(); i += 2) {
        CHECK(vertices[i].x == Approx(0.0));
        CHECK(vertices[i + 1].x == Approx(100.0));
    }
}
