// SPDX-License-Identifier: AGPL-3.0-or-later
// The saturation core (ADR-0344): an emphasis before the shaper and its exact
// inverse after, gain and bias, a smooth or hard curve antialiased by its
// antiderivative, a DC blocker and the shaped sound's own filters, dry and wet
// mixed inside 2x or 4x oversampling. The saturation effect, and the drive of
// an overdriven guitar (ADR-0203), are settings of it; the compressor's and
// the equaliser's characters and the amp are to be.
#pragma once

#include <ghostnote/core/mix_effects.hpp>

#include "oversampler.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>

namespace ghostnote::audio::detail {

/// The curve the shaper bends the sound along.
enum class Curve : std::uint8_t {
    /// x / sqrt(1 + x^2): as smooth as tanh, its antiderivative sqrt(1 + x^2)
    /// (Vicanek).
    Soft,
    /// Clipped at -1 and 1.
    Hard,
    /// sin x: rises to 1 at pi/2, then folds back down, again and again the
    /// harder it is driven; its antiderivative -cos x.
    Fold,
    /// x rounded to the nearest whole number: a staircase, the steps of a
    /// sound kept with few bits.
    Steps,
};

/// sin x for any finite x, within 1e-7: the turn taken off in double
/// precision, then the odd Taylor series to x^13 over a quarter turn. Several
/// times as fast as std::sin, and the same in every build.
[[nodiscard]] inline float fastSin(float x) noexcept {
    constexpr double kTurn = 0.5 / std::numbers::pi;
    const double turns = static_cast<double>(x) * kTurn;
    // The nearest whole turn, without the library's rounding: the cast
    // truncates towards 0.
    const double shifted = turns + 0.5;
    auto whole = static_cast<double>(static_cast<std::int64_t>(shifted));
    if (whole > shifted) {
        whole -= 1.0;
    }
    auto t = static_cast<float>(turns - whole); // -1/2 to 1/2 of a turn
    // sin(pi - a) = sin a: within a quarter turn either way.
    if (t > 0.25f) {
        t = 0.5f - t;
    } else if (t < -0.25f) {
        t = -0.5f - t;
    }
    const float s = 2.0f * std::numbers::pi_v<float> * t;
    const float s2 = s * s;
    float series = 1.0f - (s2 / 156.0f);
    series = 1.0f - (s2 / 110.0f * series);
    series = 1.0f - (s2 / 72.0f * series);
    series = 1.0f - (s2 / 42.0f * series);
    series = 1.0f - (s2 / 20.0f * series);
    series = 1.0f - (s2 / 6.0f * series);
    return s * series;
}

/// x rounded to the nearest whole number, halves away from 0, for |x| below
/// 2^62.
[[nodiscard]] inline double roundedStep(double x) noexcept {
    const double up = std::fabs(x) + 0.5;
    const auto whole = static_cast<double>(static_cast<std::int64_t>(up));
    return x < 0.0 ? -whole : whole;
}

/// The curve at `x`.
[[nodiscard]] inline float curveAt(Curve curve, float x) noexcept {
    switch (curve) {
    case Curve::Soft:
        return x / std::sqrt(1.0f + (x * x));
    case Curve::Hard:
        return std::fmax(-1.0f, std::fmin(1.0f, x));
    case Curve::Fold:
        return fastSin(x);
    case Curve::Steps:
        return static_cast<float>(roundedStep(static_cast<double>(x)));
    }
    return x;
}

/// A curve antialiased by its antiderivative (Parker, Zavalishin and Le
/// Bivic 2016, first order): each output is the mean of the curve between the
/// input before and this one, (F(x) - F(x')) / (x - x'), which folds back far
/// less of what the curve adds above half the rate, at the price of half a
/// sample's delay and a gentle roll-off near it.
class Shaper {
public:
    Shaper() noexcept = default;
    explicit Shaper(Curve curve) noexcept : curve_(curve) {}

    [[nodiscard]] Curve curve() const noexcept { return curve_; }
    /// Sets the curve; the input before stays.
    void setCurve(Curve curve) noexcept {
        curve_ = curve;
        rootBefore_ = std::sqrt(1.0f + (before_ * before_));
    }

    /// Moves the input before by `shift`, as when the bias moves: what it
    /// gives for a constant input stays exact.
    void shift(float shift) noexcept {
        before_ += shift;
        rootBefore_ = std::sqrt(1.0f + (before_ * before_));
    }

    /// Whether it antialiases (by default) or bends each sample alone, as a
    /// plain curve does: for measuring what the antialiasing saves.
    void setAntialiased(bool antialiased) noexcept { antialiased_ = antialiased; }

    /// Forgets the inputs before, as after a constant `rest` (the bias, for
    /// silence), so that it then gives exactly at(rest, rest).
    void reset(float rest) noexcept {
        before_ = rest;
        rootBefore_ = std::sqrt(1.0f + (rest * rest));
    }

    /// The next output for input `x`.
    [[nodiscard]] float run(float x) noexcept {
        if (!antialiased_) {
            return curveAt(curve_, x);
        }
        if (curve_ == Curve::Soft) {
            // (sqrt(1 + x^2) - sqrt(1 + x'^2)) / (x - x') with no cancellation:
            // the difference of squares over the sum of the roots.
            const float root = std::sqrt(1.0f + (x * x));
            const float y = (x + before_) / (root + rootBefore_);
            before_ = x;
            rootBefore_ = root;
            return y;
        }
        float y = 0.0f;
        switch (curve_) {
        case Curve::Soft:
        case Curve::Hard:
            y = hard(x, before_);
            break;
        case Curve::Fold:
            y = fold(x, before_);
            break;
        case Curve::Steps:
            y = steps(x, before_);
            break;
        }
        before_ = x;
        return y;
    }

    /// What run() gives for `x` after `before`, `before` having been the
    /// input before.
    [[nodiscard]] static float at(Curve curve, float x, float before) noexcept {
        Shaper shaper(curve);
        shaper.reset(before);
        return shaper.run(x);
    }

private:
    // The clipper's mean between `x0` and `x1`, from F = x^2 / 2 inside
    // [-1, 1] and |x| - 1/2 outside: in closed form when both are on the same
    // piece, in double precision across pieces.
    [[nodiscard]] static float hard(float x1, float x0) noexcept {
        if (x1 >= 1.0f && x0 >= 1.0f) {
            return 1.0f;
        }
        if (x1 <= -1.0f && x0 <= -1.0f) {
            return -1.0f;
        }
        if (std::fabs(x1) <= 1.0f && std::fabs(x0) <= 1.0f) {
            return 0.5f * (x1 + x0);
        }
        const auto a = static_cast<double>(x1);
        const auto b = static_cast<double>(x0);
        const double d = a - b;
        if (std::fabs(d) < 1e-9) {
            return curveAt(Curve::Hard, static_cast<float>(0.5 * (a + b)));
        }
        const auto big = [](double x) {
            return std::fabs(x) <= 1.0 ? 0.5 * x * x : std::fabs(x) - 0.5;
        };
        return static_cast<float>((big(a) - big(b)) / d);
    }

    // The fold's mean between `x0` and `x1`: (cos x0 - cos x1) / (x1 - x0),
    // written as sin m sin h / h about their middle m and half their
    // distance h, which has no cancellation.
    [[nodiscard]] static float fold(float x1, float x0) noexcept {
        const float middle = 0.5f * (x1 + x0);
        const float half = 0.5f * (x1 - x0);
        // sin h / h to within 1e-9 below 1e-3.
        const float sinc =
            std::fabs(half) < 1e-3f ? 1.0f - (half * half / 6.0f) : fastSin(half) / half;
        return fastSin(middle) * sinc;
    }

    // The staircase's mean between `x0` and `x1`, F = k x - k^2 / 2 for k the
    // step at x: the step itself when both are on it; across one edge, the
    // two steps weighed by how much of the way lies on each, which has no
    // cancellation however close the two are; across more, from F in double
    // precision, the two then at least a step apart.
    [[nodiscard]] static float steps(float x1, float x0) noexcept {
        const auto a = static_cast<double>(x1);
        const auto b = static_cast<double>(x0);
        const double k1 = roundedStep(a);
        const double k0 = roundedStep(b);
        if (k1 == k0) {
            return static_cast<float>(k1);
        }
        if (std::fabs(k1 - k0) == 1.0) {
            const double edge = 0.5 * (k1 + k0);
            return static_cast<float>(k0 + ((k1 - k0) * (a - edge) / (a - b)));
        }
        const auto big = [](double x, double k) {
            return (k * x) - (0.5 * k * k);
        };
        return static_cast<float>((big(a, k1) - big(b, k0)) / (a - b));
    }

    Curve curve_ = Curve::Soft;
    bool antialiased_ = true;
    float before_ = 0.0f;
    float rootBefore_ = 1.0f;
};

/// How the core sounds: what each of its parts does. Gains are linear,
/// frequencies in Hz, 0 for a filter that is not there.
struct SaturationSettings {
    Curve curve = Curve::Soft;
    double drive = 1.0;     ///< gain into the shaper
    double bias = 0.0;      ///< added after the gain: even harmonics
    double lowCut = 0.0;    ///< a one-pole high-pass on what comes in, before all
    double lowShelf = 1.0;  ///< the emphasis below kLowShelf before the shaper, undone after
    double highShelf = 1.0; ///< the emphasis above kHighShelf before, undone after
    double dcCut = 10.0;    ///< the DC blocker on the shaped sound
    double highLoss = 0.0;  ///< one-pole low-passes on the shaped sound
    int highLossPoles = 1;  ///< 1 or 2 of them
    double bumpGain = 1.0;  ///< a bell on the shaped sound (a tape head's bump)
    double bumpFrequency = 80.0;
    double tone = 0.0;       ///< -1 (dark) to 1 (bright): a tilt on the shaped sound
    double makeup = 1.0;     ///< on the shaped sound (the level matched)
    double mix = 1.0;        ///< the shaped sound's share, the rest dry
    double output = 1.0;     ///< on all of it
    std::size_t factor = 2;  ///< the oversampling: 2 or 4 (8 for a reference)
    bool antialiased = true; ///< off only to measure what antialiasing saves
};

/// The emphasis shelves' corners.
inline constexpr double kLowShelf = 250.0;
inline constexpr double kHighShelf = 3000.0;
/// The tone's tilt: up to 6 dB each way about kTonePivot.
inline constexpr double kToneDb = 6.0;
inline constexpr double kTonePivot = 1500.0;

/// The level match's reference: a sine of this amplitude (-12 dBFS) keeps
/// its RMS level through the curve. An estimate: louder or quieter sounds,
/// and the filters, move it.
inline constexpr double kMatchedLevel = 0.25;

/// What `settings` make the shaped sound's gain at kMatchedLevel: the makeup
/// that keeps its level.
[[nodiscard]] double matchedMakeup(Curve curve, double drive, double bias) noexcept;

/// The core's settings for a saturation effect's `values` (ADR-0344): its
/// style's curve, bias and filters, the band kept clean, its drive, tone,
/// mix, output and level match; 4x when its values ask or `exporting`.
[[nodiscard]] SaturationSettings saturationSettings(std::span<const double> values,
                                                    bool exporting) noexcept;

/// The core's settings for a drive pedal's `values` (ADR-0411): the voicing
/// of its kind, drive, tone, level, and for a fuzz its starve. Which kind is
/// told by `kind`; 4x when `exporting`, else 2x.
[[nodiscard]] SaturationSettings
drivePedalSettings(core::EffectKind kind, std::span<const double> values, bool exporting) noexcept;

/// A first-order section y = b0 x + b1 x' - a1 y' in double precision.
struct FirstOrder {
    double b0 = 1.0;
    double b1 = 0.0;
    double a1 = 0.0;
    double x1 = 0.0;
    double y1 = 0.0;

    [[nodiscard]] double run(double x) noexcept {
        const double y = (b0 * x) + (b1 * x1) - (a1 * y1);
        x1 = x;
        y1 = y;
        return y;
    }
    void clear() noexcept { x1 = y1 = 0.0; }
};

/// A biquad in transposed direct form II, in double precision.
struct Biquad {
    double b0 = 1.0;
    double b1 = 0.0;
    double b2 = 0.0;
    double a1 = 0.0;
    double a2 = 0.0;
    double s1 = 0.0;
    double s2 = 0.0;

    [[nodiscard]] double run(double x) noexcept {
        const double y = (b0 * x) + s1;
        s1 = (b1 * x) - (a1 * y) + s2;
        s2 = (b2 * x) - (a2 * y);
        return y;
    }
    void clear() noexcept { s1 = s2 = 0.0; }
};

/// The core: Real-time safe once made; set() works coefficients out only when
/// called (when a parameter moves), process() never allocates, locks or
/// throws. From a reset state, silence in gives exactly silence out; states
/// are flushed below 1e-20 on a grid counted from reset, so that the output
/// does not depend on how the frames are split.
class SaturationCore {
public:
    /// At `sampleRate`, oversampling up to `mostFactor` (2, 4 or 8). Not
    /// real-time safe.
    SaturationCore(double sampleRate, std::size_t mostFactor);

    /// Audio thread: sounds as `settings` say from now on: the gains and the
    /// tone glide there over `glide` frames (at once for 0), the rest at
    /// once; a new factor starts the oversampling from a reset state.
    void set(const SaturationSettings& settings, std::size_t glide) noexcept;

    [[nodiscard]] const SaturationSettings& settings() const noexcept { return settings_; }

    /// Whether every value stands where set() put it, none gliding.
    [[nodiscard]] bool settled() const noexcept {
        return !drive_.moving() && !wet_.moving() && !dry_.moving() && !output_.moving() &&
               !tone_[0].moving();
    }

    /// Audio thread: runs `left` and `right` (empty for mono) in place.
    void process(std::span<float> left, std::span<float> right) noexcept;

    /// Audio thread: forgets the sound before, as after silence.
    void reset() noexcept;

    /// How late it gives the sound at 0 Hz, in frames: the oversampling's
    /// filters and the shaper's half sample.
    [[nodiscard]] double latency() const noexcept;

    /// The frames it may still sound for once its input is silent.
    [[nodiscard]] std::int64_t tailFrames() const noexcept { return tail_; }

    /// The static curve the settings draw, input to output, with no filter:
    /// the drive, bias and makeup, mixed with the dry input, then the output.
    [[nodiscard]] static double curve(const SaturationSettings& settings, double x) noexcept;

private:
    // A value gliding linearly over a number of frames at the top rate.
    struct Glide {
        double now = 0.0;
        double to = 0.0;
        double step = 0.0;
        std::size_t left = 0;

        void go(double target, std::size_t frames) noexcept;
        // Its value `i` frames into the piece, from 0.
        [[nodiscard]] double at(std::size_t i) const noexcept {
            return i < left ? now + (step * static_cast<double>(i + 1)) : to;
        }
        void advance(std::size_t frames) noexcept;
        [[nodiscard]] bool moving() const noexcept { return left > 0; }
    };

    // One channel's memory.
    struct Channel {
        FirstOrder lowCut;
        std::array<FirstOrder, 2> emphasis;   // low and high shelf, before
        std::array<FirstOrder, 2> deemphasis; // their inverses, after
        Shaper shaper;
        float dryBefore = 0.0f;       // the input before, for the dry's half sample
        std::array<float, 2> mixed{}; // the two mixed samples before, for the lift
        float dcIn = 0.0f;
        float dcOut = 0.0f;
        std::array<float, 2> loss{};
        Biquad bump;
        double toneIn = 0.0;
        double toneOut = 0.0;
    };

    // The shaped and mixed piece at the top rate, one channel.
    void shape(Channel& channel, std::span<float> frames) noexcept;
    void design() noexcept;
    void flush() noexcept;

    double rate_;
    SaturationSettings settings_{};
    Oversampler oversampler_;
    std::array<Channel, 2> channels_{};
    // At the top rate.
    Glide drive_;
    Glide wet_;                 // mix times makeup
    Glide dry_;                 // 1 - mix
    std::array<Glide, 3> tone_; // the tilt's b0, b1, a1
    // At the base rate.
    Glide output_;
    float offset_ = 0.0f; // the shaper's output for silence
    float dcPass_ = 1.0f;
    float lossPass_ = 0.0f;
    bool emphasis_ = false;
    bool lowCut_ = false;
    bool bump_ = false;
    std::int64_t tail_ = 0;
    std::size_t sinceFlush_ = 0;
};

} // namespace ghostnote::audio::detail
