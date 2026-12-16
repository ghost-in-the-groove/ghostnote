// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/saturation_curve.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>

namespace ghostnote::core {

namespace {

using P = SaturationParameter;

constexpr double kTwoPi = 2.0 * std::numbers::pi;
// The cut and the loss a fuzz brings are the pedal's own (ADR-0411).
constexpr double kNoHighCut = P::kNoHighCut;

constexpr std::array<SaturationVoicing, 7> kVoicings{{
    // Tube: soft and biased, so that the second harmonic comes first.
    {.curve = ShaperCurve::Soft, .bias = 0.6},
    // Tape: gentler, the highs emphasised into the curve, then a tape's high
    // loss and the head's bump in the lows.
    {.curve = ShaperCurve::Soft,
     .drive = 0.5,
     .highShelf = 2.0,
     .highLoss = 16000.0,
     .bumpGain = 1.41},
    // Warm: the lows driven most, a little bias, the top softened.
    {.curve = ShaperCurve::Soft, .bias = 0.2, .lowShelf = 2.0, .highLoss = 12000.0},
    // Clip: hard and symmetric, odd harmonics.
    {.curve = ShaperCurve::Hard},
    // Fuzz: the fuzz pedal's own settings (ADR-0411), taken from it.
    {.curve = ShaperCurve::Hard},
    // Fold: a sine, so that full scale at 0 dB reaches its top and anything
    // driven past it folds back; symmetric, odd harmonics reaching far up.
    {.curve = ShaperCurve::Fold, .drive = std::numbers::pi / 2.0},
    // Crush: a staircase whose steps the drive sets (crushBits()).
    {.curve = ShaperCurve::Steps},
}};
static_assert(kVoicings.size() == kEnumCount<SaturationStyle>);

double gainOf(double db) noexcept {
    return std::pow(10.0, db / 20.0);
}

SaturationStyle styleOf(std::span<const double> values, SaturationBand band) noexcept {
    const auto style = static_cast<std::size_t>(values[saturationStyleParameter(band)]);
    return static_cast<SaturationStyle>(std::min(style, kVoicings.size() - 1));
}

} // namespace

const SaturationVoicing& saturationVoicing(SaturationStyle style) noexcept {
    return kVoicings[std::min(static_cast<std::size_t>(style), kVoicings.size() - 1)];
}

double crushBits(double driveDb) noexcept {
    const double share = std::clamp(driveDb / kMostDriveDb, 0.0, 1.0);
    return kCrushMostBits - ((kCrushMostBits - kCrushFewestBits) * share);
}

double matchedMakeup(ShaperCurve curve, double drive, double bias, int points) noexcept {
    // The RMS of the curve's output, its mean taken off (as the DC blocker
    // does), against the input's, for one period of a sine.
    const double rest = shaperCurveAt(curve, bias);
    const double count = static_cast<double>(points);
    double sum = 0.0;
    double squares = 0.0;
    for (int i = 0; i < points; ++i) {
        const double x = kMatchedLevel * std::sin(kTwoPi * static_cast<double>(i) / count);
        const double y = shaperCurveAt(curve, (drive * x) + bias) - rest;
        sum += y;
        squares += y * y;
    }
    const double mean = sum / count;
    const double out = std::sqrt(std::max(0.0, (squares / count) - (mean * mean)));
    const double in = kMatchedLevel / std::numbers::sqrt2;
    return out > 1e-9 ? in / out : 1.0;
}

double makeupFor(ShaperCurve curve, double drive, double bias, const MakeupRule& rule,
                 int points) noexcept {
    double makeup = rule.fixed;
    if (rule.matched) {
        makeup = matchedMakeup(curve, drive, bias, points);
    } else if (rule.perDrive) {
        makeup = 1.0 / drive;
    } else {
        return makeup;
    }
    if (rule.mostMakeup > 0.0) {
        makeup = std::min(makeup, rule.mostMakeup);
    }
    if (rule.mostLift > 0.0) {
        makeup = std::min(makeup, rule.mostLift / drive);
    }
    return makeup;
}

std::size_t saturationDriveParameter(SaturationBand band) noexcept {
    switch (band) {
    case SaturationBand::Low:
        return P::kLowDrive;
    case SaturationBand::High:
        return P::kHighDrive;
    case SaturationBand::Mid:
        break;
    }
    return P::kDrive;
}

std::size_t saturationStyleParameter(SaturationBand band) noexcept {
    switch (band) {
    case SaturationBand::Low:
        return P::kLowStyle;
    case SaturationBand::High:
        return P::kHighStyle;
    case SaturationBand::Mid:
        break;
    }
    return P::kStyle;
}

SaturationShape saturationShape(std::span<const double> values, SaturationBand band) noexcept {
    const SaturationStyle style = styleOf(values, band);
    const SaturationVoicing& voicing = saturationVoicing(style);
    const double driveDb = values[saturationDriveParameter(band)];
    SaturationShape shape;
    shape.style = style;
    shape.curve = voicing.curve;
    if (style == SaturationStyle::Fuzz) {
        // The pedal's voicing: hard, pushed furthest, its bias a share of the
        // drive at the default starve.
        shape.drive = gainOf(driveDb) * kFuzzPush;
        shape.bias = shape.drive * kFuzzBias;
    } else {
        shape.drive = gainOf(driveDb) * voicing.drive;
        shape.bias = voicing.bias;
    }
    const bool crush = style == SaturationStyle::Crush;
    if (crush) {
        // The drive sets how many steps full scale holds, 2^(bits - 1) each
        // way; the makeup brings a step back to its size, then matches, at
        // most kCrushMostLift times that.
        shape.drive = std::exp2(crushBits(driveDb) - 1.0);
    }
    shape.rule = {.matched = values[P::kMatch] != 0.0,
                  .perDrive = crush,
                  .fixed = 1.0,
                  .mostMakeup = style == SaturationStyle::Fuzz ? kFuzzMostMakeup : 0.0,
                  .mostLift = crush ? kCrushMostLift : 0.0};
    shape.makeup = makeupFor(shape.curve, shape.drive, shape.bias, shape.rule);
    shape.mix = values[P::kMix] / 100.0;
    shape.output = gainOf(values[P::kOutput]);
    return shape;
}

bool saturationBandHeard(std::span<const double> values, SaturationBand band) noexcept {
    const std::size_t bands = saturationBands(values);
    const auto index = static_cast<std::size_t>(band);
    if (bands == 1) {
        return band == SaturationBand::Mid;
    }
    if (index >= bands) {
        return false;
    }
    const auto solo = static_cast<std::size_t>(values[P::kSolo]);
    if (solo != 0 && solo <= bands) {
        return solo == index + 1;
    }
    const std::array<double, 3> mutes{values[P::kLowMute], values[P::kMidMute],
                                      values[P::kHighMute]};
    return mutes[index] == 0.0;
}

bool saturationFiltered(std::span<const double> values, SaturationBand band) noexcept {
    const SaturationStyle style = styleOf(values, band);
    const SaturationVoicing& voicing = saturationVoicing(style);
    const auto clean = static_cast<SaturationClean>(static_cast<int>(values[P::kClean]));
    return style == SaturationStyle::Fuzz || voicing.lowShelf != 1.0 || voicing.highShelf != 1.0 ||
           voicing.highLoss != 0.0 || voicing.bumpGain != 1.0 || clean != SaturationClean::None ||
           values[P::kTone] != 0.0 || values[P::kLowCut] > 0.0 ||
           values[P::kHighCut] < kNoHighCut || values[P::kDynamics] != 0.0;
}

double saturationKnee(const SaturationShape& shape) noexcept {
    return -20.0 * std::log10(shape.drive);
}

double saturationDriveForKnee(SaturationStyle style, double kneeDb) noexcept {
    if (style == SaturationStyle::Crush) {
        // The gain into the steps is 2^(bits - 1): 6.02 dB a bit.
        const double bits = 1.0 - (kneeDb / (20.0 * std::log10(2.0)));
        return (kCrushMostBits - bits) / (kCrushMostBits - kCrushFewestBits) * kMostDriveDb;
    }
    const double push = style == SaturationStyle::Fuzz ? kFuzzPush : saturationVoicing(style).drive;
    return -kneeDb - (20.0 * std::log10(push));
}

bool SaturationCurve::take(std::span<const double> values, SaturationBand band) noexcept {
    const std::array<double, 5> now{values[saturationDriveParameter(band)],
                                    values[saturationStyleParameter(band)], values[P::kMatch],
                                    values[P::kMix], values[P::kOutput]};
    if (primed_ && band == band_ && now == held_) {
        return false;
    }
    held_ = now;
    band_ = band;
    primed_ = true;
    shape_ = saturationShape(values, band);
    highest_ = 0.0;
    for (std::size_t i = 0; i < SaturationInputs::kPoints; ++i) {
        const double y = shape_.at(SaturationInputs::at(i));
        output_[i] = static_cast<float>(y);
        highest_ = std::max(highest_, std::fabs(y));
    }
    return true;
}

std::array<float, kSaturationHarmonics> saturationHarmonics(const SaturationShape& shape,
                                                            double levelDb) noexcept {
    constexpr std::size_t n = SaturationHarmonics::kPoints;
    const double amplitude = gainOf(levelDb);
    std::array<double, kSaturationHarmonics> re{};
    std::array<double, kSaturationHarmonics> im{};
    for (std::size_t i = 0; i < n; ++i) {
        const double angle = kTwoPi * static_cast<double>(i) / static_cast<double>(n);
        const double c1 = std::cos(angle);
        const double s1 = std::sin(angle);
        const double y = shape.at(amplitude * s1);
        // cos(k a) and sin(k a) by their recurrences.
        double cPrevious = 1.0;
        double sPrevious = 0.0;
        double c = c1;
        double s = s1;
        for (std::size_t k = 0; k < kSaturationHarmonics; ++k) {
            re[k] += y * c;
            im[k] += y * s;
            const double cNext = (2.0 * c1 * c) - cPrevious;
            const double sNext = (2.0 * c1 * s) - sPrevious;
            cPrevious = c;
            sPrevious = s;
            c = cNext;
            s = sNext;
        }
    }
    std::array<float, kSaturationHarmonics> out{};
    for (std::size_t k = 0; k < kSaturationHarmonics; ++k) {
        const double size = 2.0 * std::hypot(re[k], im[k]) / static_cast<double>(n);
        out[k] = size > 1e-6 ? static_cast<float>(20.0 * std::log10(size)) : kNoHarmonic;
    }
    return out;
}

bool SaturationHarmonics::take(const SaturationShape& shape, double levelDb) noexcept {
    const std::array<double, 8> now{static_cast<double>(shape.curve),
                                    shape.drive,
                                    shape.bias,
                                    shape.makeup,
                                    shape.mix,
                                    shape.output,
                                    levelDb,
                                    0.0};
    if (primed_ && now == held_) {
        return false;
    }
    held_ = now;
    primed_ = true;
    levels_ = saturationHarmonics(shape, levelDb);
    return true;
}

} // namespace ghostnote::core
