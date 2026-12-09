// SPDX-License-Identifier: AGPL-3.0-or-later
// The parts of dynamics the compressor (ADR-0343) and the multiband dynamics
// (ADR-0389) share: the gain computer's curve with its soft knee, the smooth
// detector that turns what the curve asks for into what is taken off
// (Giannoulis, Massberg and Reiss, 2012), its timing, and a value gliding over
// the grid in doubles.
#pragma once

#include <algorithm>
#include <cmath>

namespace ghostnote::audio::detail {

// dB per unit of log2 of a level, and its inverse.
inline constexpr double kDbPerLog2 = 6.020599913279624;
inline constexpr double kLog2PerDb = 1.0 / kDbPerLog2;
// Below this a reduction in dB is none, and a state is silence (ADR-0340).
inline constexpr double kTinyDb = 1e-9;

// The static curve (Giannoulis, Massberg and Reiss, 2012, the soft knee): what it
// takes off a level of x dB, at most its range.
struct Curve {
    double threshold = 0.0;
    double slope = 1.0; // 1 / ratio: 0 for a limiter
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

// A one-pole's coefficient for a time constant of `seconds` at `rate`: 0
// (at once) for none.
[[nodiscard]] inline double pole(double seconds, double rate) noexcept {
    return seconds > 0.0 ? std::exp(-1.0 / (seconds * rate)) : 0.0;
}

// How a detector moves, at the rate it runs.
struct Timing {
    double attack = 0.0;
    double release = 0.0;
    double slowCharge = 0.0;
    double slowRelease = 0.0;
    double follows = 0.0; // how much the slow stage counts, 0 to 1
    int hold = 0;         // samples
    bool decoupled = false;
};

// One detector's memory: the reduction (dB) it smooths, the slow stage of a
// release that follows the music, the peak stage of a decoupled one, and the
// hold still to run.
struct Detector {
    double fast = 0.0;
    double slow = 0.0;
    double peak = 0.0;
    int held = 0;

    // The smoothed reduction, from the reduction `r` the curve gives this
    // sample (the smooth branching or decoupled peak detector, in dB).
    double next(double r, const Timing& t) noexcept {
        if (t.decoupled) {
            if (r >= peak) {
                peak = r;
                held = t.hold;
            } else if (held > 0) {
                --held;
            } else {
                peak = (t.release * peak) + ((1.0 - t.release) * r);
            }
            fast = (t.attack * fast) + ((1.0 - t.attack) * peak);
            peak = peak < kTinyDb ? 0.0 : peak;
        } else if (r > fast) {
            fast = (t.attack * fast) + ((1.0 - t.attack) * r);
            held = t.hold;
        } else if (held > 0) {
            --held;
        } else {
            fast = (t.release * fast) + ((1.0 - t.release) * r);
        }
        fast = fast < kTinyDb ? 0.0 : fast;
        if (t.follows <= 0.0) {
            return fast;
        }
        const double a = r > slow ? t.slowCharge : t.slowRelease;
        slow = (a * slow) + ((1.0 - a) * r);
        slow = slow < kTinyDb ? 0.0 : slow;
        return std::max(fast, t.follows * slow);
    }

    [[nodiscard]] bool idle() const noexcept { return fast == 0.0 && slow == 0.0 && peak == 0.0; }
};

// A value that glides to new values over kGlideFrames base frames.
struct Moving {
    double now = 0.0;
    double to = 0.0;
    double step = 0.0;
    int left = 0;

    void retune(double target, int samples, bool snap) noexcept {
        if (snap) {
            now = target;
            to = target;
            left = 0;
            return;
        }
        if (target == to) {
            return;
        }
        to = target;
        step = (to - now) / samples;
        left = samples;
    }

    void advance() noexcept {
        if (left > 0) {
            now = --left == 0 ? to : now + step;
        }
    }
};

} // namespace ghostnote::audio::detail
