// SPDX-License-Identifier: AGPL-3.0-or-later
// A reverb's displays as scene-graph geometry (ADR-0413, section 5; ADR-0446):
// the seconds its tail takes to fall 60 dB at each frequency (the frequency
// across on a log axis, the seconds up on a log axis), and, beside it, the
// tail as a level against time, a line a band, starting after the pre-delay.
// Apart from Qt Quick so that it is tested without a window.
#pragma once

#include "knob_geometry.hpp"

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace ghostnote::app {

/// How many frequencies the decay curve is worked out at, from kLowestHz to
/// kHighestHz in equal steps of a log axis.
inline constexpr std::size_t kDecayPoints = 96;

/// Where decays stand on the decay display: the frequency across from
/// kLowestHz at the left to kHighestHz at the right, the seconds up from
/// kBottom at the bottom to kTop at the top, both axes logarithmic.
struct DecayAxes {
    double width = 0.0;
    double height = 0.0;

    static constexpr double kLowestHz = 20.0;
    static constexpr double kHighestHz = 20000.0;
    static constexpr double kBottom = 0.05;
    static constexpr double kTop = 40.0;
    /// The marks of the grid: the frequencies in Hz and the times in s.
    static constexpr std::array<double, 3> kGridHz{100.0, 1000.0, 10000.0};
    static constexpr std::array<double, 3> kGridSeconds{0.1, 1.0, 10.0};

    /// The shares, 0 to 1, from the left and from the top (what QML places
    /// by); the first clamps what lies outside the axis.
    [[nodiscard]] static double xShare(double hz) noexcept;
    [[nodiscard]] static double hzAt(double share) noexcept;
    [[nodiscard]] static double yShare(double seconds) noexcept;
    [[nodiscard]] static double secondsAt(double share) noexcept;
    /// The decades the axes span.
    [[nodiscard]] static double decadesAcross() noexcept;
    [[nodiscard]] static double decadesUp() noexcept;

    [[nodiscard]] double x(double hz) const noexcept { return width * xShare(hz); }
    [[nodiscard]] double y(double seconds) const noexcept { return height * yShare(seconds); }
};

/// The frequency of point `i` of the curve.
[[nodiscard]] double decayPointHz(std::size_t i) noexcept;

/// Each appends to `out` and returns how many vertices it added.

/// The grid (a DrawLines node on device pixels of `ratio`): a line each of the
/// frequencies and times of DecayAxes (alpha 0.5; the bottom edge 1).
std::size_t appendDecayGrid(std::vector<ArcVertex>& out, const DecayAxes& axes, double ratio);

/// The decay curve of `seconds` (one for each of the kDecayPoints
/// frequencies) as a strip (stripVertices(seconds.size())).
std::size_t appendDecayCurve(std::vector<ArcVertex>& out, std::span<const float> seconds,
                             const DecayAxes& axes, double thickness);

/// A vertical line at each of `frequencies` (the crossovers), the height of
/// the display (a DrawLines node): two vertices each.
std::size_t appendCrossovers(std::vector<ArcVertex>& out, const DecayAxes& axes,
                             std::span<const double> frequencies, double ratio);

/// Where the tail's levels stand on its display: the time across from 0 to
/// `span` seconds, the level down from 0 dB at the top to kBottom at the
/// bottom, straight in dB.
struct TailAxes {
    double width = 0.0;
    double height = 0.0;
    double span = 1.0;

    static constexpr double kBottom = -60.0;
    /// The levels the grid marks.
    static constexpr std::array<double, 4> kGridDb{0.0, -20.0, -40.0, -60.0};
    /// The spans a display takes, in seconds: the least that holds the tail.
    static constexpr std::array<double, 8> kSpans{0.5, 1.0, 2.0, 5.0, 10.0, 20.0, 50.0, 100.0};

    [[nodiscard]] static double spanFor(double seconds) noexcept;
    [[nodiscard]] static double yShare(double decibels) noexcept;
    [[nodiscard]] double x(double seconds) const noexcept {
        return span > 0.0 ? width * seconds / span : 0.0;
    }
    [[nodiscard]] double y(double decibels) const noexcept { return height * yShare(decibels); }
};

/// The tail's grid (a DrawLines node): a line at each level of
/// TailAxes::kGridDb, and a vertical line at each fifth of the span.
std::size_t appendTailGrid(std::vector<ArcVertex>& out, const TailAxes& axes, double ratio);

/// The stretch before the tail begins, from 0 to `preDelay` seconds, as a
/// rectangle (a DrawTriangles node): six vertices, none for no pre-delay.
std::size_t appendTailGap(std::vector<ArcVertex>& out, const TailAxes& axes, double preDelay);

/// The tail of a band that takes `decay` seconds to fall 60 dB, from 0 dB at
/// `preDelay` seconds to its end or the display's, as a strip
/// (stripVertices(2)).
std::size_t appendTailLine(std::vector<ArcVertex>& out, const TailAxes& axes, double preDelay,
                           double decay, double thickness);

} // namespace ghostnote::app
