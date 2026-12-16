// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/compressor_curve.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>

namespace ghostnote::core {

namespace {

using P = CompressorParameter;

// What a character does to the knee: scaled, then widened.
struct KneeShape {
    double scale = 1.0;
    double add = 0.0;
};

constexpr std::array<KneeShape, 4> kKnees{{
    {},             // clean: as set
    {.add = 6.0},   // glue: 6 dB wider
    {.scale = 0.5}, // punch: half as wide
    {.add = 12.0},  // opto: 12 dB wider
}};
static_assert(kKnees.size() == kEnumCount<CompressorCharacter>);

double fromDb(double db) noexcept {
    return std::pow(10.0, db / 20.0);
}

double toDb(double gain) noexcept {
    return 20.0 * std::log10(gain);
}

// The values the curve depends on, copied: its order is the held_ array's.
constexpr std::array<std::size_t, 8> kDepends{P::kThreshold,  P::kRatio,    P::kKnee,
                                              P::kRange,      P::kMix,      P::kMakeup,
                                              P::kAutoMakeup, P::kCharacter};

} // namespace

double compressorKnee(CompressorCharacter character, double knee) noexcept {
    const auto which = std::min(static_cast<std::size_t>(character), kKnees.size() - 1);
    return (knee * kKnees[which].scale) + kKnees[which].add;
}

GainCurve compressorGainCurve(std::span<const double> values) noexcept {
    const double ratio = values[P::kRatio];
    return {.threshold = values[P::kThreshold],
            .slope = ratio >= 1.0 ? 1.0 / ratio : 1.0,
            .knee = compressorKnee(
                static_cast<CompressorCharacter>(static_cast<int>(values[P::kCharacter])),
                values[P::kKnee]),
            .range = values[P::kRange]};
}

double compressorMakeup(std::span<const double> values) noexcept {
    double makeup = values[P::kMakeup];
    if (values[P::kAutoMakeup] != 0.0) {
        makeup += compressorGainCurve(values).reduction(0.0) / 2.0;
    }
    return makeup;
}

namespace {

double outputOf(const GainCurve& curve, double makeup, double mix, double inputDb) noexcept {
    // The wet gain, blended with the dry sound as the processor does: on
    // amplitudes.
    const double gain = fromDb(makeup - curve.reduction(inputDb));
    return inputDb + toDb((1.0 - mix) + (mix * gain));
}

} // namespace

double compressorOutput(std::span<const double> values, double inputDb) noexcept {
    return outputOf(compressorGainCurve(values), compressorMakeup(values), values[P::kMix] / 100.0,
                    inputDb);
}

double compressorRatioFor(std::span<const double> values, double inputDb,
                          double outputDb) noexcept {
    constexpr double kNaN = std::numeric_limits<double>::quiet_NaN();
    const GainCurve curve = compressorGainCurve(values);
    const double mix = values[P::kMix] / 100.0;
    const double over = inputDb - curve.threshold;
    if (mix <= 0.0 || 2.0 * over <= curve.knee) {
        return kNaN;
    }
    // The wet gain that blends with the dry to the gain asked for.
    const double wanted = fromDb(outputDb - inputDb);
    const double wet = (wanted - (1.0 - mix)) / mix;
    // What the curve must take off: the makeup less the wet gain; none, or a
    // limiter's, at the ends.
    const double off = wet > 0.0 ? compressorMakeup(values) - toDb(wet) : curve.range;
    const double taken = std::clamp(off, 0.0, curve.range);
    const double slope = 1.0 - (taken / over);
    if (slope >= 1.0) {
        return 1.0;
    }
    return slope <= 0.0 ? std::numeric_limits<double>::infinity() : 1.0 / slope;
}

CompressorCurve::CompressorCurve() = default;

bool CompressorCurve::take(std::span<const double> values) noexcept {
    std::array<double, 8> now{};
    for (std::size_t i = 0; i < kDepends.size(); ++i) {
        now[i] = values[kDepends[i]];
    }
    if (primed_ && now == held_) {
        return false;
    }
    held_ = now;
    primed_ = true;
    curve_ = compressorGainCurve(values);
    makeup_ = compressorMakeup(values);
    mix_ = values[P::kMix] / 100.0;
    for (std::size_t i = 0; i < CompressorLevels::kPoints; ++i) {
        const double x = CompressorLevels::at(i);
        reduction_[i] = static_cast<float>(curve_.reduction(x));
        output_[i] = static_cast<float>(outputOf(curve_, makeup_, mix_, x));
    }
    return true;
}

namespace {

double between(std::span<const float> points, double inputDb) noexcept {
    const double at = std::clamp((inputDb - CompressorLevels::kLowest) / CompressorLevels::kStep,
                                 0.0, static_cast<double>(points.size() - 1));
    const auto low = static_cast<std::size_t>(at);
    const std::size_t high = std::min(low + 1, points.size() - 1);
    const double share = at - static_cast<double>(low);
    return (static_cast<double>(points[low]) * (1.0 - share)) +
           (static_cast<double>(points[high]) * share);
}

} // namespace

double CompressorCurve::outputAt(double inputDb) const noexcept {
    return between(output_, inputDb);
}

double CompressorCurve::reductionAt(double inputDb) const noexcept {
    return between(reduction_, inputDb);
}

} // namespace ghostnote::core
