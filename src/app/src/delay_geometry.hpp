// SPDX-License-Identifier: AGPL-3.0-or-later
// A delay's repeats as scene-graph geometry (ADR-0413, section 5; ADR-0446):
// each a bar at its time, as tall as its level on the one decibel scale, over
// the beats and the sixteenths of the tempo where the caret is. Apart from Qt
// Quick so that it is tested without a window.
#pragma once

#include <ghostnote/core/delay_repeats.hpp>

#include "knob_geometry.hpp"

#include <array>
#include <cstddef>
#include <span>
#include <vector>

namespace ghostnote::app {

/// Where repeats stand on the repeats' display: the time across from 0 to
/// `span` seconds, the level up on the decibel scale (DecibelScale: kBottom
/// at the bottom, kTop at the top).
struct RepeatAxes {
    double width = 0.0;
    double height = 0.0;
    /// The seconds the display shows.
    double span = 1.0;
    /// The seconds of a beat (a quarter note) at the tempo shown.
    double beat = 0.5;

    /// The levels the grid marks, in dB.
    static constexpr std::array<double, 6> kGridDb{0.0, -12.0, -24.0, -36.0, -48.0, -60.0};
    /// The fewest and the most beats a display shows.
    static constexpr double kLeastBeats = 4.0;
    static constexpr double kMostBeats = 64.0;
    /// The fewest pixels between two lines of the grid for it to draw them.
    static constexpr double kLeastGap = 6.0;
    /// The widest a bar is, in pixels.
    static constexpr double kMostBar = 10.0;

    /// The span, in whole beats, that holds a repeat at `last` seconds and
    /// room beyond the one after `seconds` for its handle: at least
    /// kLeastBeats, at most kMostBeats.
    [[nodiscard]] static double beatsFor(double last, double seconds, double beat) noexcept;
    /// Where a level stands, 0 at the top to 1 at the bottom (-inf, and
    /// below the scale, at the bottom).
    [[nodiscard]] static double yShare(double decibels) noexcept;
    [[nodiscard]] double x(double seconds) const noexcept {
        return span > 0.0 ? width * seconds / span : 0.0;
    }
    [[nodiscard]] double y(double decibels) const noexcept { return height * yShare(decibels); }
    /// The seconds at pixel `at` across.
    [[nodiscard]] double secondsAt(double at) const noexcept {
        return width > 0.0 ? span * at / width : 0.0;
    }
    /// A bar's width in pixels.
    [[nodiscard]] double bar() const noexcept;
    /// Whether the sixteenths between the beats are drawn.
    [[nodiscard]] bool sixteenths() const noexcept {
        return x(beat / 4.0) >= kLeastGap && beat > 0.0;
    }
};

/// Each appends to `out` and returns how many vertices it added.

/// The grid (a DrawLines node on device pixels of `ratio`): a line at each
/// level of RepeatAxes::kGridDb (alpha 0.5; the bottom edge 1), a line at
/// each beat (alpha 0.6) and, while there is room, at each sixteenth (alpha
/// 0.25).
std::size_t appendRepeatGrid(std::vector<ArcVertex>& out, const RepeatAxes& axes, double ratio);

/// The bars of `repeats` that are on the right side when `right`, else those
/// on the left: each a rectangle of two triangles (six vertices) up from the
/// bottom, centred on its time; a repeat that is silent, or whose bar would
/// fall wholly outside the display, none. Every repeat on the left when the
/// delay is not in ping-pong.
std::size_t appendRepeatBars(std::vector<ArcVertex>& out,
                             std::span<const core::DelayRepeat> repeats, const RepeatAxes& axes,
                             bool right);

/// A tick across each bar of `repeats` at its level at the highs (`highs`) or
/// the lows (as the cuts leave them), a DrawTriangles node: a band of two
/// units, six vertices each, none for a repeat whose tick would stand where its
/// bar's top does, or is silent. Triangles, as not every graphics API draws a
/// line wider than one.
std::size_t appendRepeatTicks(std::vector<ArcVertex>& out,
                              std::span<const core::DelayRepeat> repeats, const RepeatAxes& axes,
                              bool highs);

} // namespace ghostnote::app
