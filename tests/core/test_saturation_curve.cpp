// SPDX-License-Identifier: AGPL-3.0-or-later
// A saturation's transfer curve (ADR-0344, ADR-0425, ADR-0444): what each
// style's curve, drive, bias, makeup, mix and output make of a steady input,
// the band a view shows, the knee a drive puts on the curve and the drive a
// dragged knee asks for, the curve kept and worked out again only when a value
// moves, and the harmonics of a sine. That the processor runs these numbers is
// tested in tests/audio/test_saturation.cpp.
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/saturation_curve.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <initializer_list>
#include <numbers>
#include <utility>

using Catch::Approx;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::SaturationBand;
using ghostnote::core::SaturationCurve;
using ghostnote::core::SaturationHarmonics;
using ghostnote::core::SaturationInputs;
using ghostnote::core::SaturationStyle;
using P = ghostnote::core::SaturationParameter;

namespace {

Effect saturation(std::initializer_list<std::pair<std::size_t, double>> values) {
    Effect effect = Effect::of(EffectKind::Saturation);
    for (const auto& [p, value] : values) {
        effect.values[p] = value;
    }
    return effect;
}

constexpr std::initializer_list<SaturationStyle> kStyles{
    SaturationStyle::Tube, SaturationStyle::Tape, SaturationStyle::Warm, SaturationStyle::Clip,
    SaturationStyle::Fuzz, SaturationStyle::Fold, SaturationStyle::Crush};

double db(double gain) {
    return 20.0 * std::log10(gain);
}

} // namespace

TEST_CASE("Saturation curve: the styles' curves, drive and bias", "[core][effects][saturation]") {
    using ghostnote::core::saturationShape;
    using ghostnote::core::ShaperCurve;
    const auto shapeOf = [](SaturationStyle style, double drive) {
        return saturationShape(
            saturation({{P::kStyle, static_cast<double>(style)}, {P::kDrive, drive}}).values);
    };
    const auto tube = shapeOf(SaturationStyle::Tube, 12.0);
    CHECK(tube.curve == ShaperCurve::Soft);
    CHECK(tube.drive == Approx(std::pow(10.0, 12.0 / 20.0)));
    CHECK(tube.bias == Approx(0.6));
    const auto tape = shapeOf(SaturationStyle::Tape, 12.0);
    CHECK(tape.drive == Approx(0.5 * tube.drive)); // gentler
    CHECK(shapeOf(SaturationStyle::Clip, 0.0).curve == ShaperCurve::Hard);
    CHECK(shapeOf(SaturationStyle::Clip, 0.0).bias == 0.0);
    const auto fuzz = shapeOf(SaturationStyle::Fuzz, 12.0);
    CHECK(fuzz.curve == ShaperCurve::Hard);
    CHECK(fuzz.drive == Approx(4.0 * tube.drive)); // pushed 12 dB further
    CHECK(fuzz.bias == Approx(0.05 * fuzz.drive));
    const auto fold = shapeOf(SaturationStyle::Fold, 0.0);
    CHECK(fold.curve == ShaperCurve::Fold);
    CHECK(fold.drive == Approx(std::numbers::pi / 2.0)); // full scale reaches the top
    // The crush: the drive sets the bits, 16 at 0 dB down to 2 at 48 dB.
    const auto crush = shapeOf(SaturationStyle::Crush, 48.0);
    CHECK(crush.curve == ShaperCurve::Steps);
    CHECK(crush.drive == Approx(2.0)); // 2^(2 - 1)
    CHECK(shapeOf(SaturationStyle::Crush, 0.0).drive == Approx(32768.0));
}

TEST_CASE("Saturation curve: silence in is silence out, the mix and output scale it",
          "[core][effects][saturation]") {
    using ghostnote::core::saturationShape;
    for (const SaturationStyle style : kStyles) {
        const Effect effect = saturation({{P::kStyle, static_cast<double>(style)},
                                          {P::kDrive, 18.0},
                                          {P::kMix, 70.0},
                                          {P::kOutput, -6.0}});
        const auto shape = saturationShape(effect.values);
        CHECK(shape.at(0.0) == Approx(0.0).margin(1e-12));
    }
    // All dry, the output gain alone: a line.
    const Effect dry = saturation({{P::kMix, 0.0}, {P::kOutput, 6.0}});
    const auto shape = saturationShape(dry.values);
    for (const double x : {-0.8, -0.1, 0.3, 1.0}) {
        CHECK(shape.at(x) == Approx(x * std::pow(10.0, 6.0 / 20.0)));
    }
    // Level matched: a sine at -12 dBFS keeps its RMS through the curve.
    const Effect matched = saturation({{P::kStyle, 3.0}, {P::kDrive, 24.0}, {P::kMatch, 1.0}});
    const auto clip = saturationShape(matched.values);
    double squares = 0.0;
    constexpr int n = 256;
    for (int i = 0; i < n; ++i) {
        const double y = clip.at(0.25 * std::sin(2.0 * std::numbers::pi * i / n));
        squares += y * y;
    }
    CHECK(std::sqrt(squares / n) == Approx(0.25 / std::sqrt(2.0)).epsilon(0.02));
}

TEST_CASE("Saturation curve: the bands each have their drive and style, and which are heard",
          "[core][effects][saturation]") {
    using ghostnote::core::saturationBandHeard;
    using ghostnote::core::saturationShape;
    const Effect effect = saturation({{P::kBands, 1.0}, // two bands
                                      {P::kDrive, 6.0},
                                      {P::kStyle, 0.0},
                                      {P::kLowDrive, 30.0},
                                      {P::kLowStyle, 3.0},
                                      {P::kHighDrive, 18.0},
                                      {P::kHighStyle, 5.0}});
    const auto mid = saturationShape(effect.values, SaturationBand::Mid);
    const auto low = saturationShape(effect.values, SaturationBand::Low);
    const auto high = saturationShape(effect.values, SaturationBand::High);
    CHECK(mid.style == SaturationStyle::Tube);
    CHECK(low.style == SaturationStyle::Clip);
    CHECK(low.drive == Approx(std::pow(10.0, 30.0 / 20.0)));
    CHECK(high.style == SaturationStyle::Fold);
    // Two bands: the highs have no band; one: the middle alone.
    CHECK(saturationBandHeard(effect.values, SaturationBand::Low));
    CHECK(saturationBandHeard(effect.values, SaturationBand::Mid));
    CHECK_FALSE(saturationBandHeard(effect.values, SaturationBand::High));
    CHECK(saturationBandHeard(Effect::of(EffectKind::Saturation).values, SaturationBand::Mid));
    CHECK_FALSE(
        saturationBandHeard(Effect::of(EffectKind::Saturation).values, SaturationBand::Low));
    const Effect muted = saturation({{P::kBands, 1.0}, {P::kLowMute, 1.0}});
    CHECK_FALSE(saturationBandHeard(muted.values, SaturationBand::Low));
    CHECK(saturationBandHeard(muted.values, SaturationBand::Mid));
    const Effect soloed = saturation({{P::kBands, 1.0}, {P::kSolo, 2.0}, {P::kLowMute, 0.0}});
    CHECK_FALSE(saturationBandHeard(soloed.values, SaturationBand::Low));
    CHECK(saturationBandHeard(soloed.values, SaturationBand::Mid));
    // A solo of a band it has not is no solo.
    const Effect nothing = saturation({{P::kBands, 1.0}, {P::kSolo, 3.0}});
    CHECK(saturationBandHeard(nothing.values, SaturationBand::Low));
    CHECK(saturationBandHeard(nothing.values, SaturationBand::Mid));
}

TEST_CASE("Saturation curve: what else shapes the sound beside the curve",
          "[core][effects][saturation]") {
    using ghostnote::core::saturationFiltered;
    const auto filtered = [](std::initializer_list<std::pair<std::size_t, double>> values) {
        return saturationFiltered(saturation(values).values, SaturationBand::Mid);
    };
    CHECK_FALSE(filtered({}));
    CHECK_FALSE(filtered({{P::kStyle, 3.0}, {P::kDrive, 30.0}}));
    CHECK(filtered({{P::kStyle, 1.0}})); // tape: emphasis, loss, bump
    CHECK(filtered({{P::kStyle, 4.0}})); // fuzz
    CHECK(filtered({{P::kClean, 1.0}}));
    CHECK(filtered({{P::kTone, 10.0}}));
    CHECK(filtered({{P::kLowCut, 80.0}}));
    CHECK(filtered({{P::kHighCut, 8000.0}}));
    CHECK(filtered({{P::kDynamics, -20.0}}));
}

TEST_CASE("Saturation curve: the knee a drive gives and the drive a knee asks for",
          "[core][effects][saturation]") {
    using ghostnote::core::saturationDriveForKnee;
    using ghostnote::core::saturationKnee;
    using ghostnote::core::saturationShape;
    for (const SaturationStyle style : kStyles) {
        for (const double drive : {0.0, 7.5, 12.0, 30.0, 48.0}) {
            const auto shape = saturationShape(
                saturation({{P::kStyle, static_cast<double>(style)}, {P::kDrive, drive}}).values);
            CHECK(saturationDriveForKnee(style, saturationKnee(shape)) ==
                  Approx(drive).margin(1e-9));
        }
    }
    // A clean 12 dB drive reaches the curve's bend 12 dB under full scale.
    CHECK(saturationKnee(saturationShape(
              saturation({{P::kStyle, 3.0}, {P::kDrive, 12.0}}).values)) == Approx(-12.0));
}

TEST_CASE("Saturation curve: it is worked out again only when a value it depends on moves",
          "[core][effects][saturation]") {
    SaturationCurve curve;
    Effect effect = Effect::of(EffectKind::Saturation);
    CHECK(curve.take(effect.values, SaturationBand::Mid));
    CHECK_FALSE(curve.take(effect.values, SaturationBand::Mid));
    // The tone, the cuts and the oversampling are not on the curve.
    effect.values[P::kTone] = 40.0;
    effect.values[P::kLowCut] = 120.0;
    effect.values[P::kOversampling] = 1.0;
    CHECK_FALSE(curve.take(effect.values, SaturationBand::Mid));
    effect.values[P::kDrive] = 30.0;
    CHECK(curve.take(effect.values, SaturationBand::Mid));
    CHECK(curve.shape().drive == Approx(std::pow(10.0, 30.0 / 20.0)));
    // The low band's drive is not the middle's: the curve of the middle does
    // not move, the other band's is another curve.
    effect.values[P::kLowDrive] = 3.0;
    CHECK_FALSE(curve.take(effect.values, SaturationBand::Mid));
    CHECK(curve.take(effect.values, SaturationBand::Low));
    CHECK(curve.shape().drive == Approx(std::pow(10.0, 3.0 / 20.0)));
    // Kept at 513 inputs from -1 to 1, each the shaper's own.
    CHECK(curve.output().size() == SaturationInputs::kPoints);
    for (std::size_t i = 0; i < curve.output().size(); i += 37) {
        CHECK(static_cast<double>(curve.output()[i]) ==
              Approx(curve.shape().at(SaturationInputs::at(i))).margin(1e-6));
    }
    CHECK(SaturationInputs::at(0) == -1.0);
    CHECK(SaturationInputs::at(SaturationInputs::kPoints - 1) == 1.0);
    double highest = 0.0;
    for (const float out : curve.output()) {
        highest = std::max(highest, std::fabs(static_cast<double>(out)));
    }
    CHECK(curve.highest() == Approx(highest));
}

TEST_CASE("Saturation harmonics: a clean line has only the fundamental",
          "[core][effects][saturation]") {
    using ghostnote::core::kNoHarmonic;
    using ghostnote::core::saturationHarmonics;
    using ghostnote::core::saturationShape;
    const Effect dry = saturation({{P::kMix, 0.0}});
    const auto levels = saturationHarmonics(saturationShape(dry.values), -6.0);
    CHECK(static_cast<double>(levels[0]) == Approx(-6.0).margin(0.01));
    for (std::size_t k = 1; k < levels.size(); ++k) {
        CHECK(levels[k] == kNoHarmonic);
    }
}

TEST_CASE("Saturation harmonics: each style's character", "[core][effects][saturation]") {
    using ghostnote::core::saturationHarmonics;
    using ghostnote::core::saturationShape;
    const auto of = [](SaturationStyle style, double drive, double level) {
        return saturationHarmonics(
            saturationShape(
                saturation({{P::kStyle, static_cast<double>(style)}, {P::kDrive, drive}}).values),
            level);
    };
    // A tube's bias: the second harmonic comes first, above the third.
    const auto tube = of(SaturationStyle::Tube, 12.0, -12.0);
    CHECK(tube[1] > tube[2]);
    CHECK(tube[1] > -40.0f);
    // A clip is symmetric: no even harmonics, a third that rises with the drive.
    // (Index 1 is the second harmonic, 2 the third.)
    const auto clip = of(SaturationStyle::Clip, 24.0, -12.0);
    CHECK(clip[1] < -100.0f);
    CHECK(clip[3] < -100.0f);
    CHECK(clip[2] > -30.0f);
    CHECK(clip[2] > of(SaturationStyle::Clip, 6.0, -12.0)[2]);
    // A hard-clipped sine's third harmonic over its fundamental: (1/3) of (4/pi)
    // of the square wave, within the 256 points' aliasing.
    const auto hard = of(SaturationStyle::Clip, 48.0, 0.0);
    CHECK(static_cast<double>(hard[2] - hard[0]) == Approx(db(1.0 / 3.0)).margin(0.3));
    // A fold: odd harmonics too, reaching further up than the clip's at the
    // same drive.
    const auto fold = of(SaturationStyle::Fold, 18.0, -6.0);
    CHECK(fold[1] < -100.0f);
    CHECK(fold[6] > clip[6]);
}

TEST_CASE("Saturation harmonics: worked out again only when the shape or the level moves",
          "[core][effects][saturation]") {
    using ghostnote::core::saturationShape;
    SaturationHarmonics harmonics;
    const Effect effect = saturation({{P::kDrive, 18.0}});
    const auto shape = saturationShape(effect.values);
    CHECK(harmonics.take(shape, -12.0));
    CHECK_FALSE(harmonics.take(shape, -12.0));
    CHECK(harmonics.take(shape, -11.0));
    const Effect louder = saturation({{P::kDrive, 20.0}});
    CHECK(harmonics.take(saturationShape(louder.values), -11.0));
    CHECK(harmonics.level(1) == harmonics.levels()[0]);
    CHECK(harmonics.level(0) == ghostnote::core::kNoHarmonic);
    CHECK(harmonics.level(99) == ghostnote::core::kNoHarmonic);
}
