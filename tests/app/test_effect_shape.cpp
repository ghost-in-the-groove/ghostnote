// SPDX-License-Identifier: AGPL-3.0-or-later
// The drawings of the effects without a graph of their own: every kind's
// points inside the display, what more drive and a faster rate look like, and
// what a drag on a handle does to the values.
#include <ghostnote/core/mix_effects.hpp>

#include "effect_shape.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string_view>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::dragShape;
using ghostnote::app::effectHasShape;
using ghostnote::app::EffectShape;
using ghostnote::app::effectShape;
using ghostnote::app::effectSketch;
using ghostnote::app::nudgeShape;
using ghostnote::app::ShapePoint;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::effectParameters;
using ghostnote::core::parameterIndex;
using ghostnote::core::ParameterValue;

constexpr double kWidth = 330.0;
constexpr double kHeight = 130.0;

constexpr std::array kDrawn{EffectKind::Overdrive, EffectKind::Distortion, EffectKind::Fuzz,
                            EffectKind::Amp,       EffectKind::Chorus,     EffectKind::Flanger,
                            EffectKind::Phaser,    EffectKind::Tremolo,    EffectKind::Rotary,
                            EffectKind::Wah,       EffectKind::Volume,     EffectKind::Octaver,
                            EffectKind::Whammy,    EffectKind::Gate};

std::size_t at(EffectKind kind, std::string_view name) {
    const auto place = parameterIndex(kind, name);
    REQUIRE(place.has_value());
    return *place;
}

std::vector<double> with(EffectKind kind, std::string_view name, double value) {
    std::vector<double> values = Effect::of(kind).values;
    values[at(kind, name)] = value;
    return values;
}

bool inside(float share) {
    return std::isfinite(share) && share >= 0.0f && share <= 1.0f;
}

void check(const EffectShape& shape) {
    CHECK_FALSE(shape.empty());
    for (const auto* line : {&shape.grid, &shape.faint, &shape.wave, &shape.curve}) {
        CHECK(std::ranges::all_of(
            *line, [](const ShapePoint& p) { return inside(p[0]) && inside(p[1]); }));
    }
    for (const auto& bar : shape.bars) {
        CHECK((inside(bar.left) && inside(bar.top) && inside(bar.right) && inside(bar.bottom)));
    }
    if (shape.handle) {
        CHECK((inside(shape.handle->x) && inside(shape.handle->y)));
    }
}

/// How much of the wave stays near its peaks: what clipping does.
double flatness(const EffectShape& shape) {
    double peak = 0.0;
    for (const ShapePoint& p : shape.wave) {
        peak = std::max(peak, std::abs(static_cast<double>(p[1]) - 0.5));
    }
    const auto near = std::ranges::count_if(shape.wave, [peak](const ShapePoint& p) {
        return std::abs(static_cast<double>(p[1]) - 0.5) > 0.9 * peak;
    });
    return static_cast<double>(near) / static_cast<double>(shape.wave.size());
}

/// The times the wave crosses its middle going up.
int risings(const EffectShape& shape) {
    int count = 0;
    for (std::size_t i = 1; i < shape.wave.size(); ++i) {
        if (shape.wave[i - 1][1] >= 0.5f && shape.wave[i][1] < 0.5f) {
            ++count;
        }
    }
    return count;
}

double changed(const std::vector<ParameterValue>& changes, std::size_t place) {
    const auto found = std::ranges::find(changes, place, &ParameterValue::parameter);
    REQUIRE(found != changes.end());
    return found->value;
}

} // namespace

TEST_CASE("Effect shape: every drawn kind stays inside its display", "[app][effects][shape]") {
    for (const EffectKind kind : kDrawn) {
        CAPTURE(static_cast<int>(kind));
        CHECK(effectHasShape(kind));
        const std::vector<double> initial = Effect::of(kind).values;
        check(effectShape(kind, initial, kWidth, kHeight));
        check(effectShape(kind, initial, 210.0, 84.0));
        const auto parameters = effectParameters(kind);
        for (std::size_t p = 0; p < parameters.size(); ++p) {
            for (const double value : {parameters[p].min, parameters[p].max}) {
                CAPTURE(p, value);
                std::vector<double> values = initial;
                values[p] = value;
                check(effectShape(kind, values, kWidth, kHeight));
            }
        }
    }
}

TEST_CASE("Effect shape: the picture of an offered effect stays inside its display",
          "[app][effects][shape]") {
    // Those with a view of their own and no shape: at each end of each value.
    for (const EffectKind kind :
         {EffectKind::Equalizer, EffectKind::Compressor, EffectKind::Limiter,
          EffectKind::Saturation, EffectKind::Delay, EffectKind::Reverb,
          EffectKind::TransientShaper, EffectKind::Multiband, EffectKind::Utility}) {
        CAPTURE(static_cast<int>(kind));
        const std::vector<double> initial = Effect::of(kind).values;
        CHECK_FALSE(effectSketch(kind, initial, 58.0, 40.0).empty());
        const auto parameters = effectParameters(kind);
        for (std::size_t p = 0; p < parameters.size(); ++p) {
            for (const double value : {parameters[p].min, parameters[p].max}) {
                CAPTURE(p, value);
                std::vector<double> values = initial;
                values[p] = value;
                check(effectSketch(kind, values, 58.0, 40.0));
            }
        }
    }
    // A pedal's is its drawing, with nothing to hold.
    const EffectShape drive =
        effectSketch(EffectKind::Overdrive, Effect::of(EffectKind::Overdrive).values, 58.0, 40.0);
    CHECK_FALSE(drive.empty());
    CHECK_FALSE(drive.handle.has_value());
    CHECK(effectSketch(EffectKind::Cabinet, Effect::of(EffectKind::Cabinet).values, 58.0, 40.0)
              .empty());
}

TEST_CASE("Effect shape: a kind without a drawing is empty", "[app][effects][shape]") {
    for (const EffectKind kind :
         {EffectKind::Cabinet, EffectKind::Capture, EffectKind::Utility, EffectKind::Equalizer}) {
        CHECK_FALSE(effectHasShape(kind));
        const EffectShape shape = effectShape(kind, Effect::of(kind).values, kWidth, kHeight);
        CHECK(shape.empty());
        CHECK_FALSE(shape.handle.has_value());
        CHECK(dragShape(kind, Effect::of(kind).values, 40.0, 40.0, kWidth, kHeight).empty());
    }
}

TEST_CASE("Effect shape: more drive clips more", "[app][effects][shape]") {
    const auto kind = EffectKind::Overdrive;
    // Its curve beside it where there is room, one wave alone where there is not.
    CHECK_FALSE(effectShape(kind, with(kind, "drive", 12.0), kWidth, kHeight).curve.empty());
    CHECK(effectShape(kind, with(kind, "drive", 12.0), 66.0, 110.0).curve.empty());
    const double little = flatness(effectShape(kind, with(kind, "drive", 0.0), kWidth, kHeight));
    const double much = flatness(effectShape(kind, with(kind, "drive", 48.0), kWidth, kHeight));
    CHECK(much > little);
}

TEST_CASE("Effect shape: a faster rate has more crests", "[app][effects][shape]") {
    const auto kind = EffectKind::Chorus;
    CHECK(risings(effectShape(kind, with(kind, "rate", 5.0), kWidth, kHeight)) >
          risings(effectShape(kind, with(kind, "rate", 1.0), kWidth, kHeight)));
}

TEST_CASE("Effect shape: a drag moves its values the right way, within range",
          "[app][effects][shape]") {
    {
        const auto kind = EffectKind::Overdrive;
        const std::vector<double> start = Effect::of(kind).values;
        const std::size_t drive = at(kind, "drive");
        const std::size_t tone = at(kind, "tone");
        const auto up = dragShape(kind, start, 10.0, -20.0, kWidth, kHeight);
        CHECK(up.size() == 1); // within the slack, the tone stays
        CHECK(changed(up, drive) > start[drive]);
        CHECK(changed(dragShape(kind, start, 100.0, 0.0, kWidth, kHeight), tone) > start[tone]);
        CHECK(changed(dragShape(kind, start, 0.0, -10000.0, kWidth, kHeight), drive) ==
              Approx(effectParameters(kind)[drive].max));
    }
    {
        const auto kind = EffectKind::Flanger;
        const std::vector<double> start = with(kind, "rate-note", 8.0);
        const std::size_t rate = at(kind, "rate");
        const std::size_t note = at(kind, "rate-note");
        const auto left = dragShape(kind, start, -100.0, 0.0, kWidth, kHeight);
        CHECK(changed(left, note) == 0.0);
        CHECK(changed(left, rate) > 4.0); // faster than the eighth it was at
        CHECK(dragShape(kind, start, 4.0, 0.0, kWidth, kHeight).empty());
        CHECK(changed(dragShape(kind, start, -100000.0, 0.0, kWidth, kHeight), rate) ==
              Approx(effectParameters(kind)[rate].max));
    }
    {
        // A tenth of a step is less than a slow rate is written in: it moves by
        // the least there is.
        const auto kind = EffectKind::Flanger;
        const std::vector<double> start = with(kind, "rate", 0.3);
        const std::size_t rate = at(kind, "rate");
        CHECK(changed(nudgeShape(kind, start, 1.0, 0.0, true), rate) == Approx(0.31));
        CHECK(changed(nudgeShape(kind, start, -1.0, 0.0, true), rate) == Approx(0.29));
    }
    {
        const auto kind = EffectKind::Rotary;
        const std::vector<double> start = with(kind, "speed", 1.0);
        const auto left = dragShape(kind, start, -60.0, 0.0, kWidth, kHeight);
        CHECK(changed(left, at(kind, "fast")) > start[at(kind, "fast")]);
    }
    {
        const auto kind = EffectKind::Wah;
        const std::vector<double> start = Effect::of(kind).values;
        const auto moved = dragShape(kind, start, 20.0, -20.0, kWidth, kHeight);
        CHECK(changed(moved, at(kind, "position")) > start[at(kind, "position")]);
        CHECK(changed(moved, at(kind, "resonance")) > start[at(kind, "resonance")]);
    }
    {
        const auto kind = EffectKind::Gate;
        const std::vector<double> start = Effect::of(kind).values;
        const std::size_t threshold = at(kind, "threshold");
        CHECK(changed(dragShape(kind, start, -30.0, 0.0, kWidth, kHeight), threshold) <
              start[threshold]);
        CHECK(changed(nudgeShape(kind, start, 1.0, 0.0, false), threshold) > start[threshold]);
    }
    {
        const auto kind = EffectKind::Volume;
        const std::vector<double> start = with(kind, "position", 50.0);
        const std::size_t position = at(kind, "position");
        CHECK(changed(dragShape(kind, start, 0.0, -13.0, kWidth, kHeight), position) ==
              Approx(60.0));
        CHECK(changed(dragShape(kind, start, -10000.0, 0.0, kWidth, kHeight), position) == 0.0);
    }
}
