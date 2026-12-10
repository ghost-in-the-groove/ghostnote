// SPDX-License-Identifier: AGPL-3.0-or-later
// Small parts the time-based effects share as the audio thread runs them
// (the reverb, ADR-0345; the delay, ADR-0346; the transient shaper, ADR-0349):
// a value gliding over the grid, states flushed before they turn denormal,
// the low and high cuts and the Linkwitz-Riley crossover made of them (the
// utility's lows, ADR-0386; the multiband dynamics, ADR-0389), times in note
// values, and a logarithm and a power of two several times as fast as the
// library's (ADR-0343).
#pragma once

#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include "effect_processor.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>

namespace ghostnote::audio::detail {

/// A state below this is silence (ADR-0340): flushed as it is written.
inline constexpr float kTiny = 1e-20f;

/// `x`, or 0 below kTiny, so that nothing turns denormal (ADR-0340).
[[nodiscard]] inline float flush(float x) noexcept {
    return std::abs(x) < kTiny ? 0.0f : x;
}

// log2 of a positive, finite, normal `x`, within 1e-9: its exponent, and
// the series of atanh on its mantissa brought near 1 (a level in dB within
// 1e-8 dB), several times as fast as std::log2.
[[nodiscard]] inline double fastLog2(double x) noexcept {
    auto bits = std::bit_cast<std::uint64_t>(x);
    auto exponent = static_cast<int>((bits >> 52U) & 0x7ffU) - 1023;
    bits = (bits & 0x000fffffffffffffULL) | 0x3ff0000000000000ULL;
    double m = std::bit_cast<double>(bits); // from 1 to 2
    if (m > std::numbers::sqrt2) {
        m *= 0.5;
        ++exponent;
    }
    // log m = 2 atanh(s) = 2 (s + s^3/3 + s^5/5 ...), s = (m - 1) / (m + 1),
    // |s| < 0.172.
    const double s = (m - 1.0) / (m + 1.0);
    const double s2 = s * s;
    constexpr std::array<double, 5> kOdd{2.0, 2.0 / 3.0, 2.0 / 5.0, 2.0 / 7.0, 2.0 / 9.0};
    double series = kOdd[4];
    for (std::size_t k = 4; k-- > 0;) {
        series = (series * s2) + kOdd[k];
    }
    series *= s;
    return static_cast<double>(exponent) + (series * std::numbers::log2e);
}

// 2 to the power `y`, for y from -1000 to 1000, within 1e-8 of it: a power of
// two times the Taylor series of 2^f for |f| <= 1/2 (a gain in dB within 1e-7
// dB), several times as fast as std::exp2.
[[nodiscard]] inline double fastExp2(double y) noexcept {
    const int whole = static_cast<int>(y + 1024.5) - 1024; // y rounded
    const double f = (y - static_cast<double>(whole)) * std::numbers::ln2;
    constexpr std::array<double, 8> kTaylor{1.0,        1.0,         1.0 / 2.0,   1.0 / 6.0,
                                            1.0 / 24.0, 1.0 / 120.0, 1.0 / 720.0, 1.0 / 5040.0};
    double series = kTaylor[7];
    for (std::size_t k = 7; k-- > 0;) {
        series = (series * f) + kTaylor[k];
    }
    const auto scale = std::bit_cast<double>(static_cast<std::uint64_t>(whole + 1023) << 52U);
    return series * scale;
}

/// The whole notes of the TempoSync whose place is `choice`; 0 for off.
[[nodiscard]] inline double syncWholes(double choice) noexcept {
    const auto sync = static_cast<core::TempoSync>(choice);
    const std::optional<core::Fraction> length = core::tempoSyncLength(sync);
    return length ? length->toDouble() : 0.0;
}

/// A value moving to where it goes over kGlideFrames frames, a step a frame.
struct Glide {
    float now = 0.0f;
    float to = 0.0f;
    float step = 0.0f;
    int left = 0;

    void retune(double target, bool snap) noexcept {
        const auto value = static_cast<float>(target);
        if (snap) {
            now = value;
            to = value;
            left = 0;
            return;
        }
        if (value == to) {
            return;
        }
        to = value;
        step = (to - now) / static_cast<float>(kGlideFrames);
        left = kGlideFrames;
    }

    [[nodiscard]] bool gliding() const noexcept { return left > 0; }

    float next() noexcept {
        if (left > 0) {
            if (--left == 0) {
                now = to;
            } else {
                now += step;
            }
        }
        return now;
    }
};

/// A second-order Butterworth high-pass or low-pass (a trapezoidal state
/// variable filter, Simper), for a low or a high cut.
struct Cut {
    float a1 = 0.0f;
    float a2 = 0.0f;
    float a3 = 0.0f;

    void tune(double frequency, double rate) noexcept {
        *this = at(std::tan(std::numbers::pi * std::min(frequency, 0.45 * rate) / rate));
    }

    /// At `g`, its frequency's tan(pi f / rate): what a frequency that
    /// glides is retuned from, a frame at a time.
    [[nodiscard]] static Cut at(double g) noexcept {
        const double b1 = 1.0 / (1.0 + (g * (g + std::numbers::sqrt2)));
        return {.a1 = static_cast<float>(b1),
                .a2 = static_cast<float>(g * b1),
                .a3 = static_cast<float>(g * g * b1)};
    }
};

/// What a Cut remembers of one signal.
struct CutState {
    float ic1 = 0.0f;
    float ic2 = 0.0f;

    /// A step from `x`: its band (v1) and its low (v2) outputs.
    void step(const Cut& c, float x, float& v1, float& v2) noexcept {
        const float v3 = x - ic2;
        v1 = (c.a1 * ic1) + (c.a2 * v3);
        v2 = ic2 + (c.a2 * ic1) + (c.a3 * v3);
        ic1 = flush((2.0f * v1) - ic1);
        ic2 = flush((2.0f * v2) - ic2);
    }

    /// The band below and the band above, from `x`.
    [[nodiscard]] float low(const Cut& c, float x) noexcept {
        float v1 = 0.0f;
        float v2 = 0.0f;
        step(c, x, v1, v2);
        return v2;
    }
    [[nodiscard]] float high(const Cut& c, float x) noexcept {
        float v1 = 0.0f;
        float v2 = 0.0f;
        step(c, x, v1, v2);
        return x - (std::numbers::sqrt2_v<float> * v1) - v2;
    }
    /// `x` through the second-order allpass the Butterworth pair adds up to:
    /// the phase of a Linkwitz-Riley crossover's two parts, at the same
    /// frequency.
    [[nodiscard]] float allpass(const Cut& c, float x) noexcept {
        float v1 = 0.0f;
        float v2 = 0.0f;
        step(c, x, v1, v2);
        return x - (2.0f * std::numbers::sqrt2_v<float> * v1);
    }
};

/// The lowest frequency a crossover is tuned to: a lower one works there,
/// so that the filters' tail stays short (ADR-0386).
inline constexpr double kLowestCrossover = 10.0;

/// The frames a Butterworth pair's ringing at `frequency` takes to fall to
/// -100 dB (ADR-0340): its poles' decay, e^(-2 pi f t / sqrt 2), over 16 of
/// their time constants, the doubled poles of the high-pass in two halves
/// ringing a little longer than one.
[[nodiscard]] inline std::int64_t crossoverTail(double frequency, double rate) noexcept {
    const double decay = 2.0 * std::numbers::pi * frequency / std::numbers::sqrt2;
    return static_cast<std::int64_t>(std::ceil(16.0 / decay * rate));
}

/// A Linkwitz-Riley crossover of the fourth order, on one signal: a
/// Butterworth pair splits it, and each part goes through its own half
/// again, so that the low and the high parts are each -6 dB at the
/// frequency and add up to the allpass of CutState::allpass(): flat, in
/// the phase that an allpass at the same frequency gives another band
/// (ADR-0386, ADR-0389).
struct CrossoverState {
    CutState split;
    CutState low;
    CutState high;

    /// Splits `x` into `below` and `above`.
    void run(const Cut& c, float x, float& below, float& above) noexcept {
        float v1 = 0.0f;
        float v2 = 0.0f;
        split.step(c, x, v1, v2);
        below = low.low(c, v2);
        above = high.high(c, x - (std::numbers::sqrt2_v<float> * v1) - v2);
    }
};

} // namespace ghostnote::audio::detail
