// SPDX-License-Identifier: AGPL-3.0-or-later
// One decibel scale for every display and meter of the effects (ADR-0413):
// the same range and the same ticks, so that a level reads the same
// everywhere. Apart from Qt Quick so that it is tested without a window.
#pragma once

#include <QString>

#include <cstddef>
#include <span>
#include <vector>

namespace ghostnote::app {

/// A tick of the decibel scale: its level, and whether it is labelled (the
/// others are shorter and unlabelled).
struct DecibelTick {
    double decibels = 0.0;
    bool labelled = true;

    friend bool operator==(const DecibelTick&, const DecibelTick&) = default;
};

/// The scale every display and meter of the effects shares.
struct DecibelScale {
    /// The highest and lowest levels shown, in dB.
    static constexpr double kTop = 6.0;
    static constexpr double kBottom = -60.0;

    /// The ticks from the top down: every 6 dB down to -24 dB, then -30,
    /// -36, -48 and -60 dB labelled; every 3 dB from +3 to -21 dB between
    /// them unlabelled.
    [[nodiscard]] static std::span<const DecibelTick> ticks() noexcept;

    /// Where `decibels` stands, from 0 at kBottom (and below, silence
    /// included) to 1 at kTop (and above): straight in decibels.
    [[nodiscard]] static double share(double decibels) noexcept;

    /// The level at `share` (0 to 1, clamped) of the scale: the inverse of
    /// share().
    [[nodiscard]] static double decibelsAt(double share) noexcept;

    /// A tick's label: "+6", "0", "-12".
    [[nodiscard]] static QString label(double decibels);

    /// The lines of the ticks on a scale `length` pixels long, each across
    /// `across` pixels (a labelled tick) or half of it, as pairs of points
    /// (x, y) one after the other, four floats a line: along y from kTop at
    /// the top to kBottom at the bottom when `vertical`, along x from kBottom
    /// at the left to kTop at the right otherwise. Each line sits on the
    /// middle of a device pixel at `ratio`. None for a length under 2.
    [[nodiscard]] static std::vector<float> tickLines(double length, double across, bool vertical,
                                                      double ratio);
};

} // namespace ghostnote::app
