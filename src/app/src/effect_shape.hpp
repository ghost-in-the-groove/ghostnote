// SPDX-License-Identifier: AGPL-3.0-or-later
// The small drawing of an effect that has no graph of its own: what a drive
// does to a wave, how a modulation swings, where a pedal stands, what a gate
// lets through. Points are shares of the display, 0 to 1 across and down, and
// a drag on its handle is turned back into values here. Apart from Qt Quick so
// that it is tested without a window.
#pragma once

#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include <array>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::app {

/// A point of a shape: shares of the width and of the height.
using ShapePoint = std::array<float, 2>;

/// A rectangle of a shape, in shares.
struct ShapeBar {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;
};

/// What is dragged on a shape: where it stands and the places, in the kind's
/// parameters, of the values a drag moves across (`xPlace`) and up and down
/// (`yPlace`), -1 for none. `place` is the one the handle is named for.
struct ShapeHandle {
    float x = 0.0f;
    float y = 0.0f;
    int xPlace = -1;
    int yPlace = -1;
    int place = -1;
};

struct EffectShape {
    /// Hairlines, two points each.
    std::vector<ShapePoint> grid;
    /// Lines: the clean or the other side's wave, the wave or response itself,
    /// and a drive's transfer curve.
    std::vector<ShapePoint> faint;
    std::vector<ShapePoint> wave;
    std::vector<ShapePoint> curve;
    std::vector<ShapeBar> bars;
    /// A range shaded behind the rest.
    std::optional<ShapeBar> range;
    /// The height the wave is filled to; negative for no fill.
    float floor = -1.0f;
    std::optional<ShapeHandle> handle;

    [[nodiscard]] bool empty() const noexcept { return wave.empty() && bars.empty(); }
};

/// The seconds of a whole note at 120 beats a minute.
inline constexpr double kShapeWholeSeconds = 2.0;

/// Whether a kind has a drawing here.
[[nodiscard]] bool effectHasShape(core::EffectKind kind) noexcept;

/// The drawing of an effect of `kind` with `values` (its kind's parameters, in
/// order) in a display `width` by `height` pixels; empty for a kind without
/// one, a display of no size or too few values. `secondsPerWhole` is what a
/// rate in note values is worked out at.
[[nodiscard]] EffectShape effectShape(core::EffectKind kind, std::span<const double> values,
                                      double width, double height,
                                      double secondsPerWhole = kShapeWholeSeconds);

/// What an effect of `kind` with `values` does, small and without a handle, for
/// a picture of it where it is offered: the drawing above for a kind that has
/// one, else the line its own view draws. Empty for a kind with neither.
[[nodiscard]] EffectShape effectSketch(core::EffectKind kind, std::span<const double> values,
                                       double width, double height);

/// The values a drag of the handle by (dx, dy) pixels from where it was pressed
/// gives, from the values it was pressed with: those that differ, each within
/// its parameter's range. `fine` moves a tenth as far.
[[nodiscard]] std::vector<core::ParameterValue>
dragShape(core::EffectKind kind, std::span<const double> start, double dx, double dy, double width,
          double height, double secondsPerWhole = kShapeWholeSeconds, bool fine = false);

/// The values after `stepsX` notches to the right and `stepsY` notches up from
/// `values` (a tenth of each with `fine`): those that differ. A kind whose
/// handle moves one value takes both.
[[nodiscard]] std::vector<core::ParameterValue>
nudgeShape(core::EffectKind kind, std::span<const double> values, double stepsX, double stepsY,
           bool fine, double secondsPerWhole = kShapeWholeSeconds);

} // namespace ghostnote::app
