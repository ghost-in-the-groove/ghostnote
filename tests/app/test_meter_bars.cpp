// SPDX-License-Identifier: AGPL-3.0-or-later
// The meters' bars as scene-graph rectangles (ADR-0413, section 5): their
// edges for known levels, on the one decibel scale, on device pixels.
#include "decibel_scale.hpp"
#include "meter_bars.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <optional>

namespace {

using Catch::Approx;
using ghostnote::app::DecibelScale;
using ghostnote::app::LevelValues;
using ghostnote::app::MeterBars;
using ghostnote::app::MeterInk;
using ghostnote::app::MeterRect;
using ghostnote::app::MeterShapes;

std::size_t count(const MeterShapes& shapes, MeterInk ink) {
    return static_cast<std::size_t>(std::ranges::count_if(
        shapes.shown(), [ink](const MeterRect& rect) { return rect.ink == ink; }));
}

std::optional<MeterRect> first(const MeterShapes& shapes, MeterInk ink) {
    for (const MeterRect& rect : shapes.shown()) {
        if (rect.ink == ink) {
            return rect;
        }
    }
    return std::nullopt;
}

bool onPixels(const MeterShapes& shapes, double ratio) {
    const auto on = [ratio](float v) {
        const double scaled = static_cast<double>(v) * ratio;
        return std::abs(scaled - std::round(scaled)) < 1e-4;
    };
    return std::ranges::all_of(shapes.shown(), [&on](const MeterRect& r) {
        return on(r.left) && on(r.top) && on(r.right) && on(r.bottom);
    });
}

} // namespace

TEST_CASE("Meter bars: a level and a loudness on the decibel scale", "[app][meters]") {
    // 22 by 140 at 1x: two columns of 10 and a gap of 2, the bars 132 tall
    // over a correlation of 4 and its gap of 4.
    const LevelValues values{
        .peak = -6.0, .truePeakHeld = -3.0, .momentary = -18.0, .correlation = 0.5};
    const MeterShapes shapes = MeterBars::level(values, 22.0, 140.0, 1.0, true);
    REQUIRE(count(shapes, MeterInk::Track) == 3); // two bars and the correlation
    const auto at = [](double decibels) {
        return static_cast<float>(std::round((1.0 - DecibelScale::share(decibels)) * 132.0));
    };
    const auto level = first(shapes, MeterInk::Level);
    REQUIRE(level.has_value());
    CHECK(level->left == 0.0f);
    CHECK(level->right == 10.0f);
    CHECK(level->top == at(-6.0));
    CHECK(level->bottom == 132.0f);
    CHECK(count(shapes, MeterInk::Hot) == 0);
    const auto loudness = first(shapes, MeterInk::Loudness);
    REQUIRE(loudness.has_value());
    CHECK(loudness->left == 12.0f);
    CHECK(loudness->right == 22.0f);
    CHECK(loudness->top == at(-18.0));
    // The true peak held: a line two pixels thick at its level.
    const auto hold = first(shapes, MeterInk::Hold);
    REQUIRE(hold.has_value());
    CHECK(hold->top == at(-3.0));
    CHECK(hold->bottom - hold->top == 2.0f);
    // The correlation of +0.5 fills from the middle to three quarters.
    bool correlation = false;
    for (const MeterRect& rect : shapes.shown()) {
        if (rect.ink == MeterInk::Level && rect.top == 136.0f) {
            correlation = rect.left == 11.0f && rect.right == Approx(16.5f).margin(0.5f) &&
                          rect.bottom == 140.0f;
        }
    }
    CHECK(correlation);
    CHECK(onPixels(shapes, 1.0));
}

TEST_CASE("Meter bars: over 0 dBFS is hot, and the correlation below 0 too", "[app][meters]") {
    const LevelValues values{
        .peak = 3.0, .truePeakHeld = 4.0, .momentary = -10.0, .correlation = -0.5};
    const MeterShapes shapes = MeterBars::level(values, 22.0, 140.0, 1.0, true);
    // The peak's bar up to 0 dBFS, then hot to +3; the hold hot; the
    // correlation from a quarter to the middle hot.
    CHECK(count(shapes, MeterInk::Hot) == 3);
    const float zero = static_cast<float>(std::round((1.0 - DecibelScale::share(0.0)) * 132.0));
    const auto level = first(shapes, MeterInk::Level);
    REQUIRE(level.has_value());
    CHECK(level->top == zero);
    const auto hot = first(shapes, MeterInk::Hot);
    REQUIRE(hot.has_value());
    CHECK(hot->bottom == zero);
    CHECK(count(shapes, MeterInk::Hold) == 1); // only the correlation's middle
}

TEST_CASE("Meter bars: nothing, silence and a meter too small", "[app][meters]") {
    // Silence: the empty bars only, the correlation's track and middle.
    const MeterShapes silent = MeterBars::level(LevelValues{}, 22.0, 140.0, 1.0, true);
    CHECK(count(silent, MeterInk::Track) == 3);
    CHECK(count(silent, MeterInk::Level) == 0);
    CHECK(count(silent, MeterInk::Loudness) == 0);
    CHECK(silent.count == 4);
    // Without the correlation the bars take the whole height.
    const MeterShapes bare = MeterBars::level(LevelValues{}, 22.0, 140.0, 1.0, false);
    CHECK(bare.count == 2);
    CHECK(bare.rects[0].bottom == 140.0f);
    CHECK(MeterBars::level(LevelValues{}, 3.0, 140.0, 1.0, true).count == 0);
    CHECK(MeterBars::level(LevelValues{}, 22.0, 3.0, 1.0, true).count == 0);
    // Far over the scale, or not a number: clamped, never outside.
    const LevelValues wild{.peak = 40.0,
                           .truePeakHeld = std::numeric_limits<double>::quiet_NaN(),
                           .momentary = 40.0,
                           .correlation = std::numeric_limits<double>::quiet_NaN()};
    const MeterShapes clamped = MeterBars::level(wild, 22.0, 140.0, 1.0, true);
    for (const MeterRect& rect : clamped.shown()) {
        CHECK(rect.top >= 0.0f);
        CHECK(rect.bottom <= 140.0f);
        CHECK(rect.left >= 0.0f);
        CHECK(rect.right <= 22.0f);
    }
}

TEST_CASE("Meter bars: edges on device pixels at any ratio", "[app][meters]") {
    const LevelValues values{
        .peak = -7.3, .truePeakHeld = -2.2, .momentary = -19.1, .correlation = 0.31};
    for (const double ratio : {1.0, 1.25, 1.5, 2.0}) {
        const MeterShapes shapes = MeterBars::level(values, 23.0, 117.0, ratio, true);
        CHECK(shapes.count == 8);
        CHECK(onPixels(shapes, ratio));
        const auto hold = first(shapes, MeterInk::Hold);
        REQUIRE(hold.has_value());
        CHECK(static_cast<double>(hold->bottom - hold->top) * ratio == Approx(2.0));
    }
}

TEST_CASE("Meter bars: a level falls at 20 dB a second and rises at once", "[app][meters]") {
    CHECK(MeterBars::fall(-6.0, -30.0, 0.1) == Approx(-8.0));
    CHECK(MeterBars::fall(-6.0, -3.0, 0.1) == -3.0);
    CHECK(MeterBars::fall(LevelValues::kNothing, -12.0, 0.033) == -12.0);
    // Below the scale it is nothing.
    CHECK(MeterBars::fall(-59.0, LevelValues::kNothing, 0.1) == LevelValues::kNothing);
    CHECK(MeterBars::fall(-20.0, std::numeric_limits<double>::quiet_NaN(), 0.5) == Approx(-30.0));
}

TEST_CASE("Meter bars: a gain reduction band by band, from 0 dB down", "[app][meters]") {
    // One band of 6 dB on 132 pixels: from 0 dB's place to -6 dB's.
    const std::array<float, 1> one{6.0f};
    const MeterShapes single = MeterBars::reduction(one, 132.0, 3.0, 1.0);
    REQUIRE(single.count == 2);
    const auto taken = first(single, MeterInk::Reduction);
    REQUIRE(taken.has_value());
    CHECK(taken->right == static_cast<float>(std::round(DecibelScale::share(0.0) * 132.0)));
    CHECK(taken->left == static_cast<float>(std::round(DecibelScale::share(-6.0) * 132.0)));
    CHECK(taken->top == 0.0f);
    CHECK(taken->bottom == 3.0f);

    // Three bands of a multiband, one over the other with a pixel between;
    // a band taking nothing shows only its track.
    const std::array<float, 3> three{2.0f, 0.0f, 12.0f};
    const MeterShapes bands = MeterBars::reduction(three, 132.0, 8.0, 1.0);
    CHECK(count(bands, MeterInk::Track) == 3);
    CHECK(count(bands, MeterInk::Reduction) == 2);
    float last = -1.0f;
    for (const MeterRect& rect : bands.shown()) {
        if (rect.ink == MeterInk::Track) {
            CHECK(rect.top > last);
            last = rect.bottom;
        }
        CHECK(rect.bottom <= 8.0f);
    }
    CHECK(onPixels(bands, 1.0));
    CHECK(MeterBars::reduction({}, 132.0, 8.0, 1.0).count == 0);
    CHECK(MeterBars::reduction(three, 1.0, 8.0, 1.0).count == 0);
}

TEST_CASE("Track level: a channel holds its peak across silence until reset", "[app][meters]") {
    ghostnote::app::ChannelPeak left;
    ghostnote::app::ChannelPeak right;
    left.take(1.0, 0.033);
    right.take(-12.0, 0.033);
    left.take(-24.0, 0.033);
    CHECK(left.held == 1.0);
    CHECK(left.level < 1.0);
    CHECK(right.held == -12.0);
    MeterShapes bars;
    left.append(bars, 132, 0, 6, 1);
    right.append(bars, 132, 8, 14, 1);
    CHECK(count(bars, MeterInk::Hot) == 1);
    CHECK(count(bars, MeterInk::Hold) == 2);
    CHECK(count(bars, MeterInk::Track) == 2);
    MeterShapes track;
    left.append(track, 132, 0, 10, 1, 2);
    for (const auto& rect : track.shown()) {
        CHECK(rect.top == (rect.ink == MeterInk::Hold ? 0.0f : 2.0f));
        CHECK(rect.bottom == (rect.ink == MeterInk::Hold ? 10.0f : 8.0f));
    }
    left.reset();
    left.take(-18.0, 0.033);
    CHECK(left.held == -18.0);
    CHECK(left.level == -18.0);
}

TEST_CASE("Meter bars: a reduction as a line grows from the right edge", "[app][meters]") {
    // The deepest band counts, and 16 dB fill it.
    const std::array<float, 3> three{2.0f, 8.0f, std::nanf("")};
    const MeterShapes line = MeterBars::reductionLine(three, 100.0, 2.0, 1.0);
    REQUIRE(line.count == 1);
    CHECK(line.rects[0].left == 50.0f);
    CHECK(line.rects[0].right == 100.0f);
    const std::array<float, 1> deep{40.0f};
    CHECK(MeterBars::reductionLine(deep, 100.0, 2.0, 1.0).rects[0].left == 0.0f);
    const std::array<float, 1> none{0.0f};
    CHECK(MeterBars::reductionLine(none, 100.0, 2.0, 1.0).count == 0);
    CHECK(MeterBars::reductionLine({}, 100.0, 2.0, 1.0).count == 0);
}
