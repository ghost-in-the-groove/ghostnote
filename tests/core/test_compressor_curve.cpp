// SPDX-License-Identifier: AGPL-3.0-or-later
// A compressor's transfer curve (ADR-0343, ADR-0413): the static curve with
// its soft knee, the characters' knees, the makeup, auto makeup and mix, kept
// at fixed levels and worked out again only when a value moves, and the ratio
// a dragged point asks for. That the processor runs the same curve is tested
// in tests/audio/test_compressor.cpp.
#include <ghostnote/core/compressor_curve.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <limits>
#include <utility>
#include <vector>

using Catch::Approx;
using ghostnote::core::CompressorCharacter;
using ghostnote::core::CompressorCurve;
using ghostnote::core::CompressorLevels;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using P = ghostnote::core::CompressorParameter;

namespace {

constexpr double kInfinity = std::numeric_limits<double>::infinity();

Effect compressor(std::initializer_list<std::pair<std::size_t, double>> values) {
    Effect effect = Effect::of(EffectKind::Compressor);
    for (const auto& [p, value] : values) {
        effect.values[p] = value;
    }
    return effect;
}

} // namespace

TEST_CASE("Compressor curve: a hard knee bends at the threshold by the ratio",
          "[core][effects][compressor]") {
    const Effect effect =
        compressor({{P::kThreshold, -20.0}, {P::kRatio, 4.0}, {P::kKnee, 0.0}, {P::kMakeup, 0.0}});
    using ghostnote::core::compressorOutput;
    CHECK(compressorOutput(effect.values, -40.0) == Approx(-40.0));
    CHECK(compressorOutput(effect.values, -20.0) == Approx(-20.0));
    CHECK(compressorOutput(effect.values, 0.0) == Approx(-15.0)); // 20 dB over, a quarter
}

TEST_CASE("Compressor curve: a limiter holds the threshold, the range caps what is taken off",
          "[core][effects][compressor]") {
    using ghostnote::core::compressorOutput;
    const Effect limiter = compressor(
        {{P::kThreshold, -12.0}, {P::kRatio, kInfinity}, {P::kKnee, 0.0}, {P::kRange, 60.0}});
    CHECK(compressorOutput(limiter.values, 0.0) == Approx(-12.0));
    const Effect ranged = compressor(
        {{P::kThreshold, -40.0}, {P::kRatio, kInfinity}, {P::kKnee, 0.0}, {P::kRange, 6.0}});
    CHECK(compressorOutput(ranged.values, 0.0) == Approx(-6.0));
}

TEST_CASE("Compressor curve: the soft knee is continuous and meets the line at its end",
          "[core][effects][compressor]") {
    const double knee = GENERATE(6.0, 12.0, 24.0);
    const Effect effect =
        compressor({{P::kThreshold, -24.0}, {P::kRatio, 8.0}, {P::kKnee, knee}, {P::kMakeup, 0.0}});
    const auto gain = effect.values;
    using ghostnote::core::compressorOutput;
    double last = compressorOutput(gain, -60.0);
    for (double x = -59.9; x <= 0.0; x += 0.1) {
        const double now = compressorOutput(gain, x);
        CHECK(std::abs(now - last) < 0.2); // no jump
        CHECK(now >= last - 1e-9);         // never falls as the input rises
        last = now;
    }
    // At the knee's top it is on the straight line.
    const double top = -24.0 + (knee / 2.0);
    CHECK(compressorOutput(gain, top) == Approx(-24.0 + ((top + 24.0) / 8.0)).margin(1e-6));
    // At the threshold it has begun to take off half its knee's share.
    CHECK(compressorOutput(gain, -24.0) < -24.0);
}

TEST_CASE("Compressor curve: each character gives the knee its own width",
          "[core][effects][compressor]") {
    using ghostnote::core::compressorKnee;
    CHECK(compressorKnee(CompressorCharacter::Clean, 10.0) == Approx(10.0));
    CHECK(compressorKnee(CompressorCharacter::Glue, 10.0) == Approx(16.0));
    CHECK(compressorKnee(CompressorCharacter::Punch, 10.0) == Approx(5.0));
    CHECK(compressorKnee(CompressorCharacter::Opto, 10.0) == Approx(22.0));
}

TEST_CASE("Compressor curve: the makeup and auto makeup lift the whole curve",
          "[core][effects][compressor]") {
    using ghostnote::core::compressorMakeup;
    using ghostnote::core::compressorOutput;
    const Effect plain = compressor({{P::kThreshold, -20.0},
                                     {P::kRatio, 4.0},
                                     {P::kKnee, 0.0},
                                     {P::kMakeup, 3.0},
                                     {P::kAutoMakeup, 0.0}});
    CHECK(compressorMakeup(plain.values) == Approx(3.0));
    CHECK(compressorOutput(plain.values, -40.0) == Approx(-37.0));
    Effect automatic = plain;
    automatic.values[P::kAutoMakeup] = 1.0;
    // Half of what the curve takes off a full-scale level: 15 dB of 20 over.
    CHECK(compressorMakeup(automatic.values) == Approx(3.0 + 7.5));
}

TEST_CASE("Compressor curve: the mix blends the dry level in on amplitudes",
          "[core][effects][compressor]") {
    using ghostnote::core::compressorOutput;
    Effect effect = compressor({{P::kThreshold, -30.0},
                                {P::kRatio, kInfinity},
                                {P::kKnee, 0.0},
                                {P::kMakeup, 0.0},
                                {P::kMix, 100.0}});
    CHECK(compressorOutput(effect.values, 0.0) == Approx(-30.0));
    effect.values[P::kMix] = 0.0;
    CHECK(compressorOutput(effect.values, 0.0) == Approx(0.0).margin(1e-9));
    effect.values[P::kMix] = 50.0;
    // Half dry (1.0) and half wet (10^(-30/20)).
    const double blended = 20.0 * std::log10(0.5 + (0.5 * std::pow(10.0, -30.0 / 20.0)));
    CHECK(compressorOutput(effect.values, 0.0) == Approx(blended));
}

TEST_CASE("Compressor curve: kept at fixed levels and worked out again only when a value moves",
          "[core][effects][compressor]") {
    Effect effect = compressor({{P::kThreshold, -18.0}, {P::kRatio, 3.0}});
    CompressorCurve curve;
    CHECK(curve.take(effect.values));
    CHECK_FALSE(curve.take(effect.values));
    // A value the curve does not depend on does not work it out again.
    effect.values[P::kAttack] += 5.0;
    effect.values[P::kRelease] += 50.0;
    CHECK_FALSE(curve.take(effect.values));
    effect.values[P::kThreshold] = -24.0;
    CHECK(curve.take(effect.values));
    CHECK(curve.output().size() == CompressorLevels::kPoints);
    using ghostnote::core::compressorOutput;
    for (std::size_t i = 0; i < CompressorLevels::kPoints; ++i) {
        CHECK(static_cast<double>(curve.output()[i]) ==
              Approx(compressorOutput(effect.values, CompressorLevels::at(i))).margin(1e-4));
    }
    CHECK(curve.outputAt(-10.0) == Approx(compressorOutput(effect.values, -10.0)).margin(1e-3));
    CHECK(curve.reductionAt(-60.0) == Approx(0.0));
    CHECK(curve.outputAt(-100.0) == curve.outputAt(-60.0)); // read within the levels
}

TEST_CASE("Compressor curve: the ratio a dragged point asks for gives that point back",
          "[core][effects][compressor]") {
    using ghostnote::core::compressorOutput;
    using ghostnote::core::compressorRatioFor;
    const double ratio = GENERATE(1.5, 2.0, 4.0, 10.0);
    const double mix = GENERATE(100.0, 60.0);
    Effect effect = compressor({{P::kThreshold, -24.0},
                                {P::kRatio, ratio},
                                {P::kKnee, 6.0},
                                {P::kMix, mix},
                                {P::kMakeup, 2.0}});
    const double out = compressorOutput(effect.values, 0.0);
    CHECK(compressorRatioFor(effect.values, 0.0, out) == Approx(ratio).epsilon(1e-6));
}

TEST_CASE("Compressor curve: a ratio cannot come from a point the curve cannot reach",
          "[core][effects][compressor]") {
    using ghostnote::core::compressorRatioFor;
    const Effect effect =
        compressor({{P::kThreshold, -24.0}, {P::kRatio, 4.0}, {P::kKnee, 12.0}, {P::kMix, 100.0}});
    // Within the knee and below the threshold: no ratio makes a difference.
    CHECK(std::isnan(compressorRatioFor(effect.values, -20.0, -20.0)));
    CHECK(std::isnan(compressorRatioFor(effect.values, -40.0, -40.0)));
    // A point no lower than a limiter reaches is a limiter, one above the
    // input no compression.
    CHECK(compressorRatioFor(effect.values, 0.0, -30.0) == kInfinity);
    CHECK(compressorRatioFor(effect.values, 0.0, 6.0) == Approx(1.0));
    Effect dry = effect;
    dry.values[P::kMix] = 0.0;
    CHECK(std::isnan(compressorRatioFor(dry.values, 0.0, -10.0)));
}
