// SPDX-License-Identifier: AGPL-3.0-or-later
// What a transient shaper listens to and what it does about it (ADR-0349,
// ADR-0413, ADR-0449): the two followers of a sound's power, a fast one and a
// slow one that chases it, and the gain that the difference of their levels
// asks for, in dB. The processor in `ghostnote_audio` runs these very
// functions on every sample, and the meters run them over the frames of the
// point before the effect, so that what a window draws of the followers and of
// the gain is what the processor has.
#pragma once

#include <algorithm>
#include <cmath>

namespace ghostnote::core {

/// The seconds, at a speed of 100 %, of the three followers: the sound's power
/// smoothed (the fast follower), which the slow follower chases up and lets go
/// of down. The fast one is slow enough that a low note's waves do not move it
/// much (a rectified wave of 41 Hz moves it by under 1 dB), the slow one stays
/// up long enough after a hit that what falls away from it is a tail.
inline constexpr double kTransientFastSeconds = 0.015;
inline constexpr double kTransientChaseSeconds = 0.025;
inline constexpr double kTransientLetGoSeconds = 0.300;
/// Followers that sit within this many dB of each other move nothing: a steady
/// sound, and the waves of a low note, keep their level.
inline constexpr double kTransientDeadDb = 0.8;
/// Past the dead zone, the dB at which the attack, and the sustain, are all the
/// way in: the shaping grows with how sharp the start or how fast the fall is,
/// up to what was asked.
inline constexpr double kTransientAttackRangeDb = 5.0;
inline constexpr double kTransientSustainRangeDb = 2.5;
/// A power added to both followers before their ratio: silence is not a start
/// (-120 dBFS).
inline constexpr double kTransientFloorPower = 1e-12;
/// The tail, in times the slow follower's: what it remembers of a sound has
/// then fallen by 17 dB, and a start after it is a start.
inline constexpr double kTransientTailTimes = 4.0;

/// What a detector remembers of one signal: the fast follower of its power and
/// the slow one.
struct TransientFollowers {
    double fast = 0.0;
    double slow = 0.0;
};

/// The step of each follower per sample, for a speed in percent (the shaper's
/// `speed`) at `rate`.
struct TransientSteps {
    double fast = 0.0;
    double chase = 0.0;
    double letGo = 0.0;

    [[nodiscard]] static TransientSteps at(double speedPercent, double rate) noexcept {
        const double speed = speedPercent / 100.0;
        return {.fast = stepOf(kTransientFastSeconds / speed, rate),
                .chase = stepOf(kTransientChaseSeconds / speed, rate),
                .letGo = stepOf(kTransientLetGoSeconds / speed, rate)};
    }

    /// A one-pole's step for a time constant of `seconds` at `rate`.
    [[nodiscard]] static double stepOf(double seconds, double rate) noexcept {
        return 1.0 - std::exp(-1.0 / (seconds * rate));
    }
};

/// The followers moved on by one sample of `power` (its square).
inline void advanceFollowers(TransientFollowers& f, const TransientSteps& steps,
                             double power) noexcept {
    f.fast += steps.fast * (power - f.fast);
    f.slow += (f.fast > f.slow ? steps.chase : steps.letGo) * (f.fast - f.slow);
}

/// A follower's level in dB full scale (10 log10 of its power, the floor
/// added).
[[nodiscard]] inline double followerDb(double power) noexcept {
    return 10.0 * std::log10(power + kTransientFloorPower);
}

/// How far above the slow follower the fast one stands, in dB: positive on a
/// start, negative as a sound falls away.
[[nodiscard]] inline double followersDifferenceDb(const TransientFollowers& f) noexcept {
    return 10.0 * std::log10((f.fast + kTransientFloorPower) / (f.slow + kTransientFloorPower));
}

/// The gain a start `differenceDb` above its slow follower gets, past the dead
/// zone: `attackDb` grows in over kTransientAttackRangeDb.
[[nodiscard]] inline double transientAttackGainDb(double differenceDb, double attackDb) noexcept {
    const double over = differenceDb - kTransientDeadDb;
    return attackDb * std::min(over / kTransientAttackRangeDb, 1.0);
}

/// The gain a fall gets (`differenceDb` negative, past the dead zone): `sustainDb`
/// grows in over kTransientSustainRangeDb.
[[nodiscard]] inline double transientSustainGainDb(double differenceDb, double sustainDb) noexcept {
    const double under = -differenceDb - kTransientDeadDb;
    return sustainDb * std::min(under / kTransientSustainRangeDb, 1.0);
}

/// The gain in dB that followers `differenceDb` apart ask for: the attack's
/// above the dead zone, the sustain's below it, none within.
[[nodiscard]] inline double transientGainDb(double differenceDb, double attackDb,
                                            double sustainDb) noexcept {
    if (differenceDb > kTransientDeadDb) {
        return transientAttackGainDb(differenceDb, attackDb);
    }
    if (differenceDb < -kTransientDeadDb) {
        return transientSustainGainDb(differenceDb, sustainDb);
    }
    return 0.0;
}

/// The difference at which the attack is all the way in, and the one at which
/// the sustain is (negative), in dB.
inline constexpr double kTransientAttackFullDb = kTransientDeadDb + kTransientAttackRangeDb;
inline constexpr double kTransientSustainFullDb = -(kTransientDeadDb + kTransientSustainRangeDb);

} // namespace ghostnote::core
