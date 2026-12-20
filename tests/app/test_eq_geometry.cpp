// SPDX-License-Identifier: AGPL-3.0-or-later
// An equaliser's display as geometry (ADR-0424): where frequencies and gains
// stand, the range that grows to show a band, the curve as one strip of a
// fixed size, the spectrum, the grid and the piano's black keys.
#include <ghostnote/audio/meters.hpp>
#include <ghostnote/core/eq_response.hpp>

#include "eq_geometry.hpp"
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
using ghostnote::app::ArcVertex;
using ghostnote::app::EqAxes;

} // namespace

TEST_CASE("EQ display: frequencies across on a log scale, gains up", "[app][eq]") {
    const EqAxes axes{.width = 300.0, .height = 120.0, .range = 12.0};
    CHECK(axes.x(20.0) == Approx(0.0).margin(1e-9));
    CHECK(axes.x(20000.0) == Approx(300.0));
    CHECK(axes.x(std::sqrt(20.0 * 20000.0)) == Approx(150.0));
    CHECK(axes.frequencyAt(150.0) == Approx(std::sqrt(20.0 * 20000.0)));
    CHECK(axes.frequencyAt(-10.0) == Approx(20.0));
    CHECK(axes.frequencyAt(900.0) == Approx(20000.0));
    CHECK(axes.y(0.0) == Approx(60.0));
    CHECK(axes.y(12.0) == Approx(0.0).margin(1e-9));
    CHECK(axes.y(-12.0) == Approx(120.0));
    CHECK(axes.decibelsAt(30.0) == Approx(6.0));
    CHECK(axes.decibelsAt(-50.0) == Approx(12.0));

    // The range grows to show a band with a decibel to spare.
    CHECK(EqAxes::rangeFor(0.0) == 12.0);
    CHECK(EqAxes::rangeFor(10.9) == 12.0);
    CHECK(EqAxes::rangeFor(-11.5) == 24.0);
    CHECK(EqAxes::rangeFor(23.0) == 24.0);
    CHECK(EqAxes::rangeFor(29.0) == 30.0);
    CHECK(EqAxes::rangeFor(60.0) == 30.0);

    const std::vector<double> twelve = ghostnote::app::eqGridGains(12.0);
    CHECK(twelve.front() == 12.0);
    CHECK(twelve.back() == -12.0);
    CHECK(twelve.size() == 9);
    CHECK(ghostnote::app::eqGridGains(24.0).size() == 9);
    CHECK(ghostnote::app::eqGridGains(30.0).size() == 7);
}

TEST_CASE("EQ display: the curve is one strip of a fixed size, feathered", "[app][eq]") {
    std::vector<double> frequencies(64);
    ghostnote::core::logFrequencies(20.0, 20000.0, frequencies);
    std::vector<float> decibels(frequencies.size(), 0.0f);
    decibels[10] = 50.0f; // far off the top: held near it
    decibels[11] = -std::numeric_limits<float>::infinity();
    const EqAxes axes{.width = 640.0, .height = 200.0, .range = 12.0};
    std::vector<ArcVertex> out;
    const std::size_t made = ghostnote::app::appendEqCurve(out, decibels, frequencies, axes, 2.0);
    CHECK(made == ghostnote::app::eqCurveVertices(frequencies.size()));
    CHECK(out.size() == made);
    CHECK(std::ranges::all_of(out, [](const ArcVertex& v) {
        return std::isfinite(v.x) && std::isfinite(v.y) && v.y > -10.0f && v.y < 210.0f;
    }));
    // The outer edges see through; the core does not.
    CHECK(out.front().alpha == 0.0f);
    CHECK(out.back().alpha == 0.0f);
    CHECK(std::ranges::count_if(out, [](const ArcVertex& v) { return v.alpha == 1.0f; }) > 0);
    // A flat curve stands on the 0 dB line, its core two pixels thick.
    const std::size_t core = (2 * frequencies.size()) + 2 + (2 * 40);
    CHECK(std::abs(out[core].y - out[core + 1].y) == Approx(2.0).margin(1e-4));
    CHECK((out[core].y + out[core + 1].y) / 2.0f == Approx(100.0f));

    CHECK(ghostnote::app::appendEqCurve(out, {}, frequencies, axes, 2.0) == 0);
    out.clear();
    CHECK(ghostnote::app::appendEqArea(out, decibels, frequencies, axes) == 2 * frequencies.size());
}

TEST_CASE("EQ display: a spectrum, the grid and the piano", "[app][eq]") {
    const EqAxes axes{.width = 620.0, .height = 100.0, .range = 12.0};
    std::array<float, ghostnote::audio::kSpectrumBands> levels{};
    levels.fill(-std::numeric_limits<float>::infinity());
    levels[17] = 0.0f; // 1 kHz at full scale
    std::vector<ArcVertex> out;
    CHECK(ghostnote::app::appendSpectrum(out, levels, axes) == ghostnote::app::kSpectrumVertices);
    // Nothing in a band: at the bottom; full scale: near the top.
    CHECK(out[2].y == Approx(100.0f));
    CHECK(out[2 + (2 * 17)].y < 20.0f);

    out.clear();
    const std::size_t lines = ghostnote::app::appendEqGrid(out, axes, 1.0);
    CHECK(lines % 2 == 0);
    CHECK(lines == 2 * (ghostnote::app::eqGridFrequencies().size() +
                        ghostnote::app::eqGridGains(12.0).size()));
    // On the middle of a pixel.
    CHECK(out.front().x - std::floor(out.front().x) == Approx(0.5f));

    // The frequencies' lines alone, for a display with no gain axis to mark
    // (the saturation's splits): the same lines, all vertical.
    out.clear();
    const std::size_t verticals = ghostnote::app::appendEqFrequencyGrid(out, axes, 1.0);
    CHECK(verticals == 2 * ghostnote::app::eqGridFrequencies().size());
    for (std::size_t i = 0; i + 1 < out.size(); i += 2) {
        CHECK(out[i].x == out[i + 1].x);
    }

    out.clear();
    const std::size_t keys = ghostnote::app::appendPianoKeys(out, axes, 0.0, 8.0);
    CHECK(keys % 6 == 0);
    // Five black keys an octave, about ten octaves across.
    CHECK(keys / 6 >= 48);
    CHECK(keys / 6 <= 52);
    CHECK(ghostnote::app::noteFrequency(69) == Approx(440.0));
    CHECK(ghostnote::app::noteFrequency(81) == Approx(880.0));
}
