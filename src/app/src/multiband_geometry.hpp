// SPDX-License-Identifier: AGPL-3.0-or-later
// A multiband's display as scene-graph geometry (ADR-0413, section 5;
// ADR-0450): the bands as columns between the crossovers, each with its gain
// as a line across it and the gain reduction it takes off hanging from that
// line, on the frequency axis of the equaliser's display and a gain axis of
// its own. Apart from Qt Quick so that it is tested without a window.
#pragma once

#include "eq_geometry.hpp"

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace ghostnote::app {

/// The gains the display shows, in dB either side of 0: a band's gain
/// (-24 to 24) with room above and below to grab its handle.
inline constexpr double kBandGainRange = 30.0;

/// How many dB of gain reduction fill the whole height of the display.
inline constexpr double kBandReductionSpan = 2.0 * kBandGainRange;

/// The axes of a multiband display `width` by `height` pixels: the
/// equaliser's frequency axis and a gain axis of kBandGainRange.
[[nodiscard]] constexpr EqAxes bandAxes(double width, double height) noexcept {
    return EqAxes{.width = width, .height = height, .range = kBandGainRange};
}

/// Where one band stands across the display, as shares of its width.
struct BandSpan {
    double left = 0.0;
    double right = 0.0;
};

/// The bands heard, left to right: two or three of them, from the left edge
/// to the first crossover, between the crossovers, and from the last to the
/// right edge. With two bands the middle one runs to the edge (what the
/// processor does, ADR-0389), and the high crossover is not heard.
struct BandSpans {
    std::array<BandSpan, 3> span{};
    std::size_t count = 0;

    /// The band that holds the share `x` of the width; the later one on a
    /// crossover, and the last for any share beyond it.
    [[nodiscard]] std::size_t bandAt(double x) const noexcept;
};

/// The spans of `bands` (2 or 3) bands split at `lowCrossover` and
/// `highCrossover` Hz.
[[nodiscard]] BandSpans bandSpans(double lowCrossover, double highCrossover,
                                  std::size_t bands) noexcept;

/// Each of these appends triangles (six vertices a rectangle, alpha 1) to
/// `out` and returns how many vertices it added. `mask` has a bit for each
/// band to draw (bit 0 the low band).

/// The columns of the bands in `mask`, the whole height of `axes`.
std::size_t appendBandColumns(std::vector<ArcVertex>& out, const BandSpans& spans,
                              const EqAxes& axes, unsigned mask);

/// A line `thickness` pixels thick across each band of `mask` at its gain.
std::size_t appendBandGains(std::vector<ArcVertex>& out, const BandSpans& spans,
                            std::span<const double> gains, const EqAxes& axes, double thickness,
                            unsigned mask);

/// What each band takes off (`reductions` in dB, one a band) as a rectangle
/// hanging from its gain line down by that much on the axes' scale, held to
/// the display; a band that takes nothing adds none.
std::size_t appendBandReductions(std::vector<ArcVertex>& out, const BandSpans& spans,
                                 std::span<const double> gains, std::span<const float> reductions,
                                 const EqAxes& axes);

/// A line `thickness` pixels thick, the whole height, at each crossover
/// the bands have.
std::size_t appendCrossoverLines(std::vector<ArcVertex>& out, const BandSpans& spans,
                                 const EqAxes& axes, double thickness);

/// The vertices a rectangle takes.
inline constexpr std::size_t kRectVertices = 6;

} // namespace ghostnote::app
