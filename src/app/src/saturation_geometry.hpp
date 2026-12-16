// SPDX-License-Identifier: AGPL-3.0-or-later
// A saturation's displays as scene-graph geometry (ADR-0413, section 5;
// ADR-0444): its transfer curve (the sample going in across, the sample coming
// out up, both from -1 to 1 and beyond up the output axis), the live level on
// it, and the harmonics a sine comes out with as bars. Apart from Qt Quick so
// that it is tested without a window.
#pragma once

#include <ghostnote/core/saturation_curve.hpp>

#include "knob_geometry.hpp"

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace ghostnote::app {

/// Where samples stand on a saturation's transfer display: the input across,
/// from -1 at the left to 1 at the right, the output up, from -top at the
/// bottom to top at the top.
struct SaturationAxes {
    double width = 0.0;
    double height = 0.0;
    double top = 1.0;

    static constexpr double kInputTop = 1.0;
    /// The highest sample out a display shows, one of these: the least that
    /// holds every sample the curve puts out.
    static constexpr std::array<double, 5> kTops{1.0, 2.0, 4.0, 8.0, 16.0};

    [[nodiscard]] double x(double input) const noexcept;
    [[nodiscard]] double inputAt(double x) const noexcept;
    [[nodiscard]] double y(double output) const noexcept;
    [[nodiscard]] double outputAt(double y) const noexcept;
    /// The least top that shows `highest` (a sample's size).
    [[nodiscard]] static double topFor(double highest) noexcept;
};

/// The samples the grid marks across the input, then up the output: -1, -1/2,
/// 0, 1/2, 1 of the display's top.
[[nodiscard]] std::array<double, 5> saturationGridLevels(double top) noexcept;

/// Each appends to `out` and returns how many vertices it added.

/// The grid (a DrawLines node on device pixels of `ratio`): a line each of the
/// five levels across and up (alpha 1 for the axes through 0, 0.5 for the
/// others), and the diagonal where the sample out is the sample in (alpha 0.5).
std::size_t appendSaturationGrid(std::vector<ArcVertex>& out, const SaturationAxes& axes,
                                 double ratio);

/// The transfer curve of `output` (SaturationCurve::output()) as a strip
/// (stripVertices(output.size())).
std::size_t appendSaturationCurve(std::vector<ArcVertex>& out, std::span<const float> output,
                                  const SaturationAxes& axes, double thickness);

/// What the live level is on the display: a line from the point (x, y) on the
/// curve to each axis (lines, a DrawLines node): four vertices.
std::size_t appendSaturationGuides(std::vector<ArcVertex>& out, const SaturationAxes& axes,
                                   double x, double y);

/// Where harmonic levels stand on the bars' display, in dB full scale: from
/// kBottom at the bottom to 0 at the top.
struct HarmonicScale {
    static constexpr double kBottom = -72.0;
    static constexpr double kTop = 0.0;
    /// The levels the grid marks, every 24 dB from the top down.
    static constexpr std::array<double, 4> kTicks{0.0, -24.0, -48.0, -72.0};
    /// Where `decibels` stands, 0 at kBottom (and below) to 1 at kTop (and above).
    [[nodiscard]] static double share(double decibels) noexcept;
};

/// The bars of `levels` (dB, the first the fundamental) in a display `width`
/// by `height`: each a rectangle of two triangles (six vertices) standing on
/// the bottom, in a slot of its own with a gap beside it; a level under
/// HarmonicScale::kBottom is a bar of no height, so that the count is always
/// six a level. `from` and `to` select which levels (a half-open range) this
/// call draws.
std::size_t appendHarmonicBars(std::vector<ArcVertex>& out, std::span<const float> levels,
                               std::size_t from, std::size_t to, double width, double height);
inline constexpr std::size_t kBarVertices = 6;

/// The lines of the bars' grid across the display, at HarmonicScale::kTicks, on
/// device pixels of `ratio` (a DrawLines node): two vertices a tick.
std::size_t appendHarmonicGrid(std::vector<ArcVertex>& out, double width, double height,
                               double ratio);

} // namespace ghostnote::app
