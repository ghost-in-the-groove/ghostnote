// SPDX-License-Identifier: AGPL-3.0-or-later
// An equaliser's display as scene-graph geometry (ADR-0413, section 5;
// ADR-0424): its axes, the curve as an antialiased strip, the area under it,
// a spectrum, the grid and a piano along the frequency axis. Apart from Qt
// Quick so that it is tested without a window.
#pragma once

#include <ghostnote/audio/meters.hpp>

#include "knob_geometry.hpp"

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace ghostnote::app {

/// Where frequencies and gains stand on an equaliser's display: frequency
/// across, from core::kEqLowest at the left edge to core::kEqHighest at the
/// right on a logarithmic scale; gain up, from -range at the bottom to
/// +range at the top, 0 dB in the middle.
struct EqAxes {
    double width = 0.0;
    double height = 0.0;
    double range = 12.0;

    /// The ranges a display shows, in dB either side of 0.
    static constexpr std::array<double, 3> kRanges{12.0, 24.0, 30.0};

    [[nodiscard]] double x(double frequency) const noexcept;
    /// The frequency at `x`, within core::kEqLowest and core::kEqHighest.
    [[nodiscard]] double frequencyAt(double x) const noexcept;
    [[nodiscard]] double y(double decibels) const noexcept;
    /// The gain at `y`, within the range.
    [[nodiscard]] double decibelsAt(double y) const noexcept;

    /// The least range that shows `decibels` up or down with a decibel to
    /// spare, so that a node dragged near the edge makes room for itself.
    [[nodiscard]] static double rangeFor(double decibels) noexcept;
};

/// The frequencies the grid marks, in Hz: 1, 2 and 5 of each decade.
[[nodiscard]] std::span<const double> eqGridFrequencies() noexcept;
/// The gains the grid marks for `range`, in dB, from the top down.
[[nodiscard]] std::vector<double> eqGridGains(double range);

/// Each of these appends to `out` and returns how many vertices it added.

/// The curve of `decibels` at `frequencies` on `axes` as one triangle strip:
/// a core `thickness` pixels wide and a pixel of feather each side (alpha 0
/// on its outer edge), three strips joined by degenerate triangles, always
/// eqCurveVertices(n) vertices for n points. Points far off the display are
/// held a few pixels past its edge.
std::size_t appendEqCurve(std::vector<ArcVertex>& out, std::span<const float> decibels,
                          std::span<const double> frequencies, const EqAxes& axes,
                          double thickness);
[[nodiscard]] constexpr std::size_t eqCurveVertices(std::size_t points) noexcept {
    return points == 0 ? 0 : (6 * points) + 4;
}

/// The area between the curve and the 0 dB line as a triangle strip, two
/// vertices a point, alpha 1.
std::size_t appendEqArea(std::vector<ArcVertex>& out, std::span<const float> decibels,
                         std::span<const double> frequencies, const EqAxes& axes);

/// A spectrum in third octaves (audio::Meter::spectrum()) as a filled
/// triangle strip from the bottom of `axes`, its levels on the one decibel
/// scale of every display (DecibelScale): kSpectrumVertices vertices, a band
/// with nothing in it at the bottom.
inline constexpr std::size_t kSpectrumVertices = 2 * (audio::kSpectrumBands + 2);
std::size_t appendSpectrum(std::vector<ArcVertex>& out,
                           std::span<const float, audio::kSpectrumBands> levels,
                           const EqAxes& axes);

/// The grid's lines as pairs of vertices (a DrawLines node) on device
/// pixels of `ratio`: the frequencies of eqGridFrequencies() (alpha 1 for
/// 100, 1k and 10k, 0.5 for the others) and the gains of eqGridGains() (1
/// for 0 dB, 0.5 for the others).
std::size_t appendEqGrid(std::vector<ArcVertex>& out, const EqAxes& axes, double ratio);

/// Only the frequencies' lines of that grid, for a display that has no gain
/// axis worth marking (the saturation's splits, ADR-0465).
std::size_t appendEqFrequencyGrid(std::vector<ArcVertex>& out, const EqAxes& axes, double ratio);

/// The black keys of a piano from `top` to `top + height` along the
/// frequency axis, each a rectangle of two triangles at its note's place
/// (A4 at 440 Hz), as wide as a semitone; alpha 1. The white keys are what
/// is behind them.
std::size_t appendPianoKeys(std::vector<ArcVertex>& out, const EqAxes& axes, double top,
                            double height);

/// The frequency of MIDI note `key` (A4, 69, at 440 Hz).
[[nodiscard]] double noteFrequency(int key) noexcept;

} // namespace ghostnote::app
