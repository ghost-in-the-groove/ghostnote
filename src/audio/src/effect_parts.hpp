// SPDX-License-Identifier: AGPL-3.0-or-later
// Small parts the time-based effects share as the audio thread runs them
// (the reverb, ADR-0345; the delay, ADR-0346): a value gliding over the grid,
// states flushed before they turn denormal, the low and high cuts, and times
// in note values.
#pragma once

#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include "effect_processor.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <optional>

namespace ghostnote::audio::detail {

/// A state below this is silence (ADR-0340): flushed as it is written.
inline constexpr float kTiny = 1e-20f;

/// `x`, or 0 below kTiny, so that nothing turns denormal (ADR-0340).
[[nodiscard]] inline float flush(float x) noexcept {
    return std::abs(x) < kTiny ? 0.0f : x;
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
        const double g = std::tan(std::numbers::pi * std::min(frequency, 0.45 * rate) / rate);
        const double k = std::numbers::sqrt2;
        const double b1 = 1.0 / (1.0 + (g * (g + k)));
        a1 = static_cast<float>(b1);
        a2 = static_cast<float>(g * b1);
        a3 = static_cast<float>(g * g * b1);
    }
};

/// What a Cut remembers of one signal.
struct CutState {
    float ic1 = 0.0f;
    float ic2 = 0.0f;

    /// The band below and the band above, from `x`.
    [[nodiscard]] float low(const Cut& c, float x) noexcept {
        const float v3 = x - ic2;
        const float v1 = (c.a1 * ic1) + (c.a2 * v3);
        const float v2 = ic2 + (c.a2 * ic1) + (c.a3 * v3);
        ic1 = flush((2.0f * v1) - ic1);
        ic2 = flush((2.0f * v2) - ic2);
        return v2;
    }
    [[nodiscard]] float high(const Cut& c, float x) noexcept {
        const float v3 = x - ic2;
        const float v1 = (c.a1 * ic1) + (c.a2 * v3);
        const float v2 = ic2 + (c.a2 * ic1) + (c.a3 * v3);
        ic1 = flush((2.0f * v1) - ic1);
        ic2 = flush((2.0f * v2) - ic2);
        return x - (std::numbers::sqrt2_v<float> * v1) - v2;
    }
};

} // namespace ghostnote::audio::detail
