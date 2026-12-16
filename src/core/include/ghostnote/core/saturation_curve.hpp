// SPDX-License-Identifier: AGPL-3.0-or-later
// What a saturation does to a steady sound (ADR-0344, ADR-0425, ADR-0413,
// ADR-0444): the curve each style bends the sound along, the drive, bias,
// makeup, mix and output that make its transfer curve, the harmonics a sine
// comes out with, and the knee a drive puts on the curve, worked out from the
// values when a value changes, never while the sound plays. The saturation in
// `ghostnote_audio` takes the numbers of its settings from here, so what a
// window draws is what is heard.
#pragma once

#include "mix_effects.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>

namespace ghostnote::core {

/// The curve the shaper bends the sound along.
enum class ShaperCurve : std::uint8_t {
    /// x / sqrt(1 + x^2): as smooth as tanh, its antiderivative sqrt(1 + x^2)
    /// (Vicanek).
    Soft,
    /// Clipped at -1 and 1.
    Hard,
    /// sin x: rises to 1 at pi/2, then folds back down, again and again the
    /// harder it is driven.
    Fold,
    /// x rounded to the nearest whole number: a staircase, the steps of a
    /// sound kept with few bits.
    Steps,
};

/// The curve at `x`, in double precision: what the processor's shaper runs
/// for a steady input (its antialiasing and its single precision aside).
[[nodiscard]] inline double shaperCurveAt(ShaperCurve curve, double x) noexcept {
    switch (curve) {
    case ShaperCurve::Soft:
        return x / std::sqrt(1.0 + (x * x));
    case ShaperCurve::Hard:
        return std::clamp(x, -1.0, 1.0);
    case ShaperCurve::Fold:
        return std::sin(x);
    case ShaperCurve::Steps: {
        const double up = std::fabs(x) + 0.5;
        const auto whole = static_cast<double>(static_cast<std::int64_t>(up));
        return x < 0.0 ? -whole : whole;
    }
    }
    return x;
}

/// The level match's reference: a sine of this amplitude (-12 dBFS) keeps its
/// RMS level through the curve.
inline constexpr double kMatchedLevel = 0.25;
/// The points of a sine's period the level match takes.
inline constexpr int kMatchPoints = 64;

/// The makeup that keeps the RMS level of a sine of kMatchedLevel through
/// `curve` driven by `drive` with `bias` (its mean taken off, as the DC
/// blocker does), from `points` points of the sine.
[[nodiscard]] double matchedMakeup(ShaperCurve curve, double drive, double bias,
                                   int points = kMatchPoints) noexcept;

/// How a makeup is asked for: the level match's estimate, or else 1 / drive
/// with `perDrive`, or else `fixed`; held to `mostMakeup` and to
/// `mostLift / drive` (0: unbounded).
struct MakeupRule {
    bool matched = false;
    bool perDrive = false;
    double fixed = 1.0;
    double mostMakeup = 0.0;
    double mostLift = 0.0;
};

/// The makeup `rule` asks for at `drive`.
[[nodiscard]] double makeupFor(ShaperCurve curve, double drive, double bias, const MakeupRule& rule,
                               int points = kMatchPoints) noexcept;

/// The static curve of a shaper, input to output, with no filter: the drive,
/// bias and makeup, mixed with the dry input, then the output.
[[nodiscard]] inline double saturationTransfer(ShaperCurve curve, double drive, double bias,
                                               double makeup, double mix, double output,
                                               double x) noexcept {
    const double rest = shaperCurveAt(curve, bias);
    const double wet = makeup * (shaperCurveAt(curve, (drive * x) + bias) - rest);
    return output * ((mix * wet) + ((1.0 - mix) * x));
}

/// How each style bends the sound: its curve, its bias and the filters around
/// the curve (ADR-0344). The emphasis (a shelf before the curve, undone
/// after) decides which band drives it hardest.
struct SaturationVoicing {
    ShaperCurve curve = ShaperCurve::Soft;
    double drive = 1.0; ///< on the drive set: how readily it saturates
    double bias = 0.0;
    double lowShelf = 1.0;
    double highShelf = 1.0;
    double highLoss = 0.0;
    double bumpGain = 1.0;
};

/// The voicing of `style`. A fuzz's is the drive pedal's (kFuzzPush and the
/// bias below), its filters left to the pedal.
[[nodiscard]] const SaturationVoicing& saturationVoicing(SaturationStyle style) noexcept;

/// The fuzz pedal's voicing (ADR-0411): pushed this much further than the
/// drive set, its bias a share of the drive that starving raises, its level
/// match held to kFuzzMostMakeup.
inline constexpr double kFuzzPush = 4.0;
inline constexpr double kFuzzBias = 0.05;
inline constexpr double kFuzzBiasStarve = 0.2;
inline constexpr double kFuzzMostMakeup = 16.0;

/// The crush's bits for a drive of `driveDb`: 16 at 0 dB down to 2 at 48 dB, a
/// bit fewer every 3.4 dB (ADR-0425).
inline constexpr double kCrushMostBits = 16.0;
inline constexpr double kCrushFewestBits = 2.0;
inline constexpr double kMostDriveDb = 48.0;
[[nodiscard]] double crushBits(double driveDb) noexcept;
/// The most a crush's level match raises it above what its steps alone give.
inline constexpr double kCrushMostLift = 4.0;

/// The bands of a saturation (ADR-0425).
enum class SaturationBand : std::uint8_t { Low = 0, Mid = 1, High = 2 };

/// Which parameters give a band's drive and style: the middle band's are the
/// saturation's own.
[[nodiscard]] std::size_t saturationDriveParameter(SaturationBand band) noexcept;
[[nodiscard]] std::size_t saturationStyleParameter(SaturationBand band) noexcept;

/// The shaper of one band of a saturation as its values set it.
struct SaturationShape {
    SaturationStyle style = SaturationStyle::Tube;
    ShaperCurve curve = ShaperCurve::Soft;
    double drive = 1.0; ///< the gain into the curve, linear
    double bias = 0.0;
    double makeup = 1.0;
    double mix = 1.0;
    double output = 1.0;
    MakeupRule rule; ///< how the makeup follows a drive (the dynamics move it)

    /// What a steady input of `x` comes out as (saturationTransfer()).
    [[nodiscard]] double at(double x) const noexcept {
        return saturationTransfer(curve, drive, bias, makeup, mix, output, x);
    }
};

/// The shaper of `band` for the saturation `values` (in the order of
/// SaturationParameter): the band's style's curve, bias and filters, its drive
/// (a crush's bits), the level match as `match` asks, the mix and the output.
/// The middle band, and one band alone, are the saturation's own.
[[nodiscard]] SaturationShape saturationShape(std::span<const double> values,
                                              SaturationBand band = SaturationBand::Mid) noexcept;

/// Whether `band` is heard with these values: within the bands they split the
/// sound into, not muted, and the solo's if there is one.
[[nodiscard]] bool saturationBandHeard(std::span<const double> values,
                                       SaturationBand band) noexcept;

/// Whether the sound that comes out is shaped by more than `shape`: the
/// emphasis, a tone, a cut, the dynamics or a style's roll-off, so that the
/// curve is the shaper's part alone.
[[nodiscard]] bool saturationFiltered(std::span<const double> values,
                                      SaturationBand band) noexcept;

/// Where the curve reaches its knee, in dB: the input at which the gain into
/// it is 1 (a crush's, one step), the level above which the style begins to
/// bend the sound.
[[nodiscard]] double saturationKnee(const SaturationShape& shape) noexcept;
/// The drive in dB (a parameter's value, not yet clamped) that puts `style`'s
/// knee at `kneeDb`: the inverse of saturationKnee() over the drive.
[[nodiscard]] double saturationDriveForKnee(SaturationStyle style, double kneeDb) noexcept;

/// The inputs a saturation's curve is drawn at: kPoints from -1 to 1.
struct SaturationInputs {
    static constexpr std::size_t kPoints = 513;
    static constexpr double kLowest = -1.0;
    static constexpr double kHighest = 1.0;
    static constexpr double kStep = (kHighest - kLowest) / static_cast<double>(kPoints - 1);
    /// Input `i`.
    [[nodiscard]] static constexpr double at(std::size_t i) noexcept {
        return kLowest + (static_cast<double>(i) * kStep);
    }
};

/// A band's transfer curve kept at the inputs of SaturationInputs, worked out
/// again only when a value it depends on changes (ADR-0413, section 4).
/// Allocates nothing: take() works over its own arrays.
class SaturationCurve {
public:
    /// Takes the values of a saturation in the order of its parameters, and
    /// the band whose curve to keep. Returns whether the curve changed.
    bool take(std::span<const double> values, SaturationBand band) noexcept;

    /// The level out at each of SaturationInputs.
    [[nodiscard]] std::span<const float> output() const noexcept { return output_; }
    /// The shaper as the processor sets it.
    [[nodiscard]] const SaturationShape& shape() const noexcept { return shape_; }
    /// The most the curve puts out, either way, at the inputs it is drawn at.
    [[nodiscard]] double highest() const noexcept { return highest_; }
    /// What the curve says of a steady input of `x`, in the shaper's own
    /// terms (not read between points).
    [[nodiscard]] double outputAt(double x) const noexcept { return shape_.at(x); }

private:
    std::array<float, SaturationInputs::kPoints> output_{};
    std::array<double, 5> held_{};
    SaturationBand band_ = SaturationBand::Mid;
    SaturationShape shape_{};
    double highest_ = 0.0;
    bool primed_ = false;
};

/// How many harmonics are kept, the first being the fundamental.
inline constexpr std::size_t kSaturationHarmonics = 8;
/// A harmonic with nothing in it, in dB.
inline constexpr float kNoHarmonic = -120.0f;

/// The harmonics a sine comes out with: the level of each of the first
/// kSaturationHarmonics, in dB full scale (kNoHarmonic for none), from the
/// shaper's curve for a sine of a given peak. Worked out again only when the
/// shaper or the level changes.
class SaturationHarmonics {
public:
    /// Points of the sine's period the harmonics are taken from.
    static constexpr std::size_t kPoints = 256;

    /// Takes the shape and the peak level of the sine in dB full scale.
    /// Returns whether the harmonics changed.
    bool take(const SaturationShape& shape, double levelDb) noexcept;

    [[nodiscard]] std::span<const float> levels() const noexcept { return levels_; }
    /// The level of harmonic `n` (1 the fundamental) in dB.
    [[nodiscard]] float level(std::size_t n) const noexcept {
        return n >= 1 && n <= levels_.size() ? levels_[n - 1] : kNoHarmonic;
    }

private:
    std::array<float, kSaturationHarmonics> levels_{};
    std::array<double, 8> held_{};
    bool primed_ = false;
};

/// The harmonics of `shape` for a sine of peak `levelDb`, as SaturationHarmonics
/// keeps them.
[[nodiscard]] std::array<float, kSaturationHarmonics> saturationHarmonics(
    const SaturationShape& shape, double levelDb) noexcept;

} // namespace ghostnote::core
