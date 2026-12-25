// SPDX-License-Identifier: AGPL-3.0-or-later
// The saturation core (ADR-0344): an emphasis before the shaper and its exact
// inverse after, gain and bias, a smooth or hard curve antialiased by its
// antiderivative, a DC blocker and the shaped sound's own filters, dry and wet
// mixed inside 2x or 4x oversampling. The saturation effect, and the drive of
// an overdriven guitar (ADR-0203), are settings of it; the compressor's and
// the equaliser's characters and the amp are to be.
#pragma once

#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/saturation_curve.hpp>

#include "effect_parts.hpp"
#include "oversampler.hpp"

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>

namespace ghostnote::audio::detail {

/// The curve the shaper bends the sound along: core's, so that the window
/// draws the very curves the processor runs (ADR-0444).
using Curve = core::ShaperCurve;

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

    /// Moves the input before from about `bias` to about `to`, `gain` times as
    /// far from it, as when the bias and the drive move: what it gives for a
    /// constant input stays exact.
    void rescale(float bias, float gain, float to) noexcept {
        before_ = ((before_ - bias) * gain) + to;
        rootBefore_ = std::sqrt(1.0f + (before_ * before_));
    }

    /// The curve at the input before.
    [[nodiscard]] float rest() const noexcept { return curveAt(curve_, before_); }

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
    /// A 12 dB/octave high-pass on what goes into the shaper, the dry left
    /// alone (ADR-0425); 0 for none.
    double wetLowCut = 0.0;
    /// A 12 dB/octave low-pass on the shaped sound, the dry left alone; 0 for
    /// none.
    double wetHighCut = 0.0;
    /// dB the gain into the shaper moves for each dB the level going in is
    /// above kDynamicsLevel, at most kMostDynamicsDb either way: the drive
    /// following the level (ADR-0425); 0 for a drive that does not.
    double dynamics = 0.0;
    /// What the makeup is for another drive, when the dynamics move it
    /// (makeupAt()): the level match's estimate, or else 1 / drive with
    /// perDrive, or else the makeup as it is; held to mostMakeup and to
    /// mostLift / drive (0: unbounded).
    bool matched = false;
    bool perDrive = false;
    double mostMakeup = 0.0;
    double mostLift = 0.0;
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
inline constexpr double kMatchedLevel = core::kMatchedLevel;

/// The points of a sine's period the level match takes.
inline constexpr int kMatchPoints = core::kMatchPoints;

/// The makeup that keeps the shaped sound's level at kMatchedLevel, from `points`
/// points of a sine: core's, which the window's curve is made from too.
using core::matchedMakeup;

/// The makeup `settings` ask for at `drive`, as their matched, perDrive,
/// mostMakeup and mostLift say, the level match from `points` points.
[[nodiscard]] double makeupAt(const SaturationSettings& settings, double drive,
                              int points = kMatchPoints) noexcept;

/// The dynamics' reference: at this peak level (-12 dBFS, the level match's
/// sine) the drive is the one set.
inline constexpr double kDynamicsLevel = kMatchedLevel;
/// The most the dynamics move the gain into the shaper, either way, in dB.
inline constexpr double kMostDynamicsDb = 24.0;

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
    /// tone glide there over `glide` frames (at once for 0), and the sound as
    /// it was bent crosses into the sound as it is to be; the rest at once; a
    /// new factor starts the oversampling from a reset state. Set again while
    /// it crosses, it goes on to the last curve and drive once across.
    void set(const SaturationSettings& settings, std::size_t glide) noexcept;

    [[nodiscard]] const SaturationSettings& settings() const noexcept { return settings_; }

    /// Whether every value stands where set() put it, none gliding.
    [[nodiscard]] bool settled() const noexcept {
        return !cross_.moving() && !wet_.moving() && !dry_.moving() && !output_.moving() &&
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
    // What bends the sound: the curve, the gain and the bias into it, and the
    // makeup, which undoes that gain and so goes with it: each gliding on its
    // own, their product would pass far above both ends. Its dynamics are its
    // own too: the factors on the gain and on the makeup, moving straight from
    // one grid point's to the next's.
    struct Bend {
        SaturationSettings as;   // as it was made
        double baseMakeup = 1.0; // makeupAt() of its drive, from kDynamicsPoints
        double gainFrom = 1.0;
        double gainTo = 1.0;
        double makeupFrom = 1.0;
        double makeupTo = 1.0;

        // `t` of the way, 0 to 1, from the grid point before to the next.
        [[nodiscard]] double gain(double t) const noexcept {
            return gainFrom + ((gainTo - gainFrom) * t);
        }
        [[nodiscard]] double makeup(double t) const noexcept {
            return makeupFrom + ((makeupTo - makeupFrom) * t);
        }
        // Whether its dynamics are on, or still on their way off.
        [[nodiscard]] bool follows() const noexcept {
            return as.dynamics != 0.0 || gainFrom != 1.0 || gainTo != 1.0 || makeupFrom != 1.0 ||
                   makeupTo != 1.0;
        }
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
        Shaper leaving; // the shaper and DC blocker before, while they cross out
        float leavingDcIn = 0.0f;
        float leavingDcOut = 0.0f;
        std::array<float, 2> loss{};
        Biquad bump;
        double toneIn = 0.0;
        double toneOut = 0.0;
        CutState wetLow;        // the high-pass into the shaper
        CutState wetHigh;       // the low-pass out of it
        bool primeHigh = false; // its state to start on the next sample
    };

    // The shaped and mixed piece at the top rate, one channel; with the
    // extras (a cut, the dynamics) or without, as plain as before them, and
    // with the bend before it while it crosses or without.
    template <bool kExtras, bool kCrossing>
    void shape(Channel& channel, std::span<float> frames) noexcept;
    // Whether the cuts or the dynamics are on, or still on their way off.
    [[nodiscard]] bool extras() const noexcept { return lowCutOn_ || highCutOn_ || followsLevel(); }
    [[nodiscard]] bool followsLevel() const noexcept {
        return settings_.dynamics != 0.0 || bend_.follows() ||
               (cross_.moving() && leaving_.follows());
    }
    // The level of the piece `left` and `right` at the top rate.
    void follow(std::span<const float> left, std::span<const float> right) noexcept;
    // At a grid point: where the dynamics take `bend`'s gain and makeup by
    // the next.
    void aim(Bend& bend) const noexcept;
    // Turns off a cut asked off once it has glided out.
    void settleCuts() noexcept;
    void design() noexcept;
    // Bends as settings_ say, crossing there over `high` samples at the top
    // rate (at once for 0); while it crosses already, once across.
    void bend(std::size_t high) noexcept;
    void flush() noexcept;

    double rate_;
    SaturationSettings settings_{};
    Oversampler oversampler_;
    std::array<Channel, 2> channels_{};
    // At the top rate.
    Bend bend_;
    Bend leaving_;                  // the one before, while it crosses out ...
    BlockRamp cross_;               // ... and the share of the new one, 0 to 1
    BlockRamp wet_;                 // mix times makeup
    BlockRamp dry_;                 // 1 - mix
    std::array<BlockRamp, 3> tone_; // the tilt's b0, b1, a1
    // At the base rate.
    BlockRamp output_;
    float offset_ = 0.0f; // the shaper's output for silence
    float leavingOffset_ = 0.0f;
    float dcPass_ = 1.0f;
    float lossPass_ = 0.0f;
    bool emphasis_ = false;
    bool lowCut_ = false;
    bool bump_ = false;
    std::int64_t tail_ = 0;
    std::size_t sinceFlush_ = 0;
    // The wet cuts (ADR-0425): their tan(pi f / top rate), gliding.
    BlockRamp lowTan_;
    BlockRamp highTan_;
    bool lowCutOn_ = false;
    bool highCutOn_ = false;
    double lowCutHz_ = 0.0; // the last each was set to, for their tail
    double highCutHz_ = 0.0;
    // The dynamics: the peak level followed at the top rate, how fast it
    // rises and falls.
    double level_ = kDynamicsLevel;
    double levelRise_ = 0.0;
    double levelFall_ = 0.0;
};

} // namespace ghostnote::audio::detail
