// SPDX-License-Identifier: AGPL-3.0-or-later
// Numbers that stray as a hand does (ADR-0513). None is drawn by chance: each comes from
// its seed, the same on every machine, so a song is always played the same.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace ghostnote::core {

/// A seed for each pair of `seed` and `value` (SplitMix64).
[[nodiscard]] constexpr std::uint64_t mixed(std::uint64_t seed, std::uint64_t value) noexcept {
    std::uint64_t bits = (seed ^ value) + 0x9E3779B97F4A7C15ULL;
    bits = (bits ^ (bits >> 30U)) * 0xBF58476D1CE4E5B9ULL;
    bits = (bits ^ (bits >> 27U)) * 0x94D049BB133111EBULL;
    return bits ^ (bits >> 31U);
}

/// The number of `seed`, one of mixed()'s: near a normal one of deviation 1, and never
/// further from 0 than `most`.
[[nodiscard]] constexpr double strayed(std::uint64_t seed, double most = 2.5) noexcept {
    std::uint32_t sum = 0; // four even draws added
    for (std::uint32_t part = 0; part < 4; ++part) {
        sum += static_cast<std::uint32_t>(seed >> (16U * part)) & 0xFFFFU;
    }
    return std::clamp((sum / 65535.0 - 2.0) * 1.7320508075688772, -most, most);
}

/// How much a hand strays in time, `gap` seconds from the stroke nearest: 1 where it has the
/// time to, and hardly anything in a quick run, which is one movement and is heard for being
/// even.
[[nodiscard]] constexpr double looseness(double gap) noexcept {
    const double slow = std::clamp(gap / 0.1875, 0.0, 1.0); // sixteenths at 80 a minute
    return slow * slow * slow;
}

/// Where the curve of `seed` is at `seconds`: it wanders about 0 with a deviation of 1, by as
/// much over a second as over half a minute, as the pulse of a player does (1/f noise, Hennig
/// et al. 2011).
[[nodiscard]] inline double wandered(std::uint64_t seed, double seconds) noexcept {
    double sum = 0.0;
    double every = 1.0; // seconds from one turn to the next
    for (std::uint64_t octave = 0; octave < 6; ++octave, every *= 2.0) {
        const std::uint64_t wave = mixed(seed, octave);
        const double turns = seconds / every;
        const double from = std::floor(turns);
        const double into = turns - from;
        const auto turn = static_cast<std::uint64_t>(static_cast<std::int64_t>(from));
        const double a = strayed(mixed(wave, turn));
        const double b = strayed(mixed(wave, turn + 1));
        sum += a + ((b - a) * into * into * (3.0 - (2.0 * into)));
    }
    return sum / 2.11; // the deviation of the six together
}

} // namespace ghostnote::core
