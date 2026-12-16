// SPDX-License-Identifier: AGPL-3.0-or-later
// What a compressor does to a steady level (ADR-0343, ADR-0413): the gain
// computer's static curve with its soft knee, the knee a character gives it,
// the makeup and the mix, worked out from the values when a value changes,
// never while the sound plays. The processor in `ghostnote_audio` runs this
// very curve, so what a window draws is what is heard.
#pragma once

#include "mix_effects.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <span>

namespace ghostnote::core {

/// The static curve (Giannoulis, Massberg and Reiss, 2012, the soft knee):
/// what it takes off a level of x dB, at most its range.
struct GainCurve {
    double threshold = 0.0;
    double slope = 1.0; ///< 1 / ratio: 0 for a limiter
    double knee = 0.0;
    double range = 0.0;

    [[nodiscard]] double reduction(double x) const noexcept {
        const double over = x - threshold;
        double off = 0.0;
        if (2.0 * over > knee) {
            off = over * (1.0 - slope);
        } else if (2.0 * over >= -knee && knee > 0.0) {
            const double into = over + (knee / 2.0);
            off = (1.0 - slope) * into * into / (2.0 * knee);
        }
        return std::min(off, range);
    }
};

/// The knee of a compressor set to `knee` dB in `character`: scaled, then
/// widened (a glue's 6 dB wider, a punch's half as wide, an opto's 12 dB
/// wider).
[[nodiscard]] double compressorKnee(CompressorCharacter character, double knee) noexcept;

/// The curve of the compressor `values` (in the order of CompressorParameter):
/// threshold, ratio, the character's knee and the range.
[[nodiscard]] GainCurve compressorGainCurve(std::span<const double> values) noexcept;

/// The makeup in dB: the parameter, and with auto makeup half of what the curve
/// takes off a full-scale level.
[[nodiscard]] double compressorMakeup(std::span<const double> values) noexcept;

/// What a steady level of `inputDb` comes out as, in dB: the curve, the
/// makeup, and the dry sound blended in by the mix. A level the compressor
/// does not reach (its character's knee included) is the makeup and mix away
/// from itself.
[[nodiscard]] double compressorOutput(std::span<const double> values, double inputDb) noexcept;

/// The ratio that makes a steady level of `inputDb` (above the curve's knee)
/// come out as `outputDb` with the other values as they are; infinity for a
/// limiter, 1 for no compression. NaN when no ratio can: the level is within
/// the knee or below the threshold, or the mix is dry.
[[nodiscard]] double compressorRatioFor(std::span<const double> values, double inputDb,
                                        double outputDb) noexcept;

/// The levels a compressor's curve is drawn at: kPoints from kLowest to
/// kHighest dB, `kStep` apart.
struct CompressorLevels {
    static constexpr double kLowest = -60.0;
    static constexpr double kHighest = 0.0;
    static constexpr std::size_t kPoints = 121;
    static constexpr double kStep = (kHighest - kLowest) / static_cast<double>(kPoints - 1);
    /// Level `i`, in dB.
    [[nodiscard]] static constexpr double at(std::size_t i) noexcept {
        return kLowest + (static_cast<double>(i) * kStep);
    }
};

/// A compressor's transfer curve kept at the levels of CompressorLevels, worked
/// out again only when a value it depends on changes (ADR-0413, section 4).
/// Allocates once, when made; take() allocates nothing.
class CompressorCurve {
public:
    CompressorCurve();

    /// Takes the values of a compressor in the order of its parameters.
    /// Returns whether the curve changed.
    bool take(std::span<const double> values) noexcept;

    /// The level each point comes out as, in dB (compressorOutput()).
    [[nodiscard]] std::span<const float> output() const noexcept { return output_; }
    /// What the curve takes off each level, in dB (range included, makeup
    /// and mix not).
    [[nodiscard]] std::span<const float> reduction() const noexcept { return reduction_; }
    /// The makeup, with auto makeup, in dB.
    [[nodiscard]] double makeup() const noexcept { return makeup_; }
    /// The curve as the processor runs it.
    [[nodiscard]] const GainCurve& curve() const noexcept { return curve_; }
    /// What the curve says of a steady level of `inputDb`: the point's output,
    /// read between the two nearest.
    [[nodiscard]] double outputAt(double inputDb) const noexcept;
    /// What the curve takes off a level, read between the two nearest.
    [[nodiscard]] double reductionAt(double inputDb) const noexcept;

private:
    std::array<float, CompressorLevels::kPoints> output_{};
    std::array<float, CompressorLevels::kPoints> reduction_{};
    std::array<double, 8> held_{};
    GainCurve curve_{};
    double makeup_ = 0.0;
    double mix_ = 1.0;
    bool primed_ = false;
};

} // namespace ghostnote::core
