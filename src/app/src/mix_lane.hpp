// SPDX-License-Identifier: AGPL-3.0-or-later
// Geometry and placement for the lower panel's volume and pan lanes, apart
// from Qt Quick so they are tested without a window.
#pragma once

#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include "lower_panel.hpp"
#include <QPointF>
#include <QString>

#include <cstddef>
#include <optional>
#include <vector>

namespace ghostnote::audio {
class Sequence;
} // namespace ghostnote::audio

namespace ghostnote::app {

/// Top and bottom padding in pixels inside a mix lane.
inline constexpr double kMixLanePad = 6.0;

/// Y coordinate in pixels inside a `height`-tall lane for `value` of
/// `parameter`: volume from 1.0 at the top to 0.0 at the bottom, pan from
/// -1.0 (left) at the top through 0.0 at the centre to +1.0 (right) at the
/// bottom.
[[nodiscard]] double mixLaneY(core::MixParameter parameter, double value, double height) noexcept;

/// Value of `parameter` at Y coordinate `y` inside a `height`-tall lane,
/// clamped to the parameter's range; the inverse of mixLaneY().
[[nodiscard]] double mixLaneValue(core::MixParameter parameter, double y, double height) noexcept;

/// A musical place inside a written measure.
struct MixLanePlace {
    std::size_t measure = 0;
    core::Fraction offset{};
    friend bool operator==(const MixLanePlace&, const MixLanePlace&) = default;
};

/// Maps `x` pixels in `window` to a played measure in `sequence` and snaps
/// within that measure to a zoom-aware musical subdivision (pulseLength(),
/// halving down to 1/16 while the grid step is at least 24 pixels), clamped
/// strictly below the measure's length and >= 0. Returns std::nullopt when
/// `sequence` has no measures, `x < 0` or `x` falls past the end of the song.
[[nodiscard]] std::optional<MixLanePlace> mixLanePlaceAt(const audio::Sequence& sequence,
                                                         const core::Song& song,
                                                         const TimeWindow& window, double x);

/// A visible change dot in a mix lane.
struct MixLanePoint {
    std::size_t measure = 0;
    core::Fraction offset{};
    std::size_t pass = 0;
    double value = 0.0;
    bool gradual = false;
    QPointF pos{};
    friend bool operator==(const MixLanePoint&, const MixLanePoint&) = default;
};

/// Live drag preview override for mixLaneGeometry(). When `moving` is true,
/// the point at (`fromMeasure`, `fromOffset`) is shown moved to (`toMeasure`,
/// `toOffset`, `value`, `gradual`); when false, a new point is previewed at
/// (`toMeasure`, `toOffset`, `value`, `gradual`).
struct MixLaneDrag {
    bool moving = true;
    std::size_t fromMeasure = 0;
    core::Fraction fromOffset{};
    std::size_t toMeasure = 0;
    core::Fraction toOffset{};
    double value = 0.0;
    bool gradual = false;
};

/// Visible curve polyline and change points for one mix lane.
struct MixLaneGeometry {
    std::vector<QPointF> line{};
    std::vector<MixLanePoint> points{};
    friend bool operator==(const MixLaneGeometry&, const MixLaneGeometry&) = default;
};

/// Works out the clipped polyline and visible points for `parameter` of
/// `track` in `window` of `sequence` (built from `song`), `height` pixels
/// tall, optionally applying `drag` without copying the song. Only the played
/// measures in `window` (and at most the incoming/outgoing boundary changes)
/// are visited.
[[nodiscard]] MixLaneGeometry mixLaneGeometry(const audio::Sequence& sequence,
                                              const core::Song& song, std::size_t track,
                                              core::MixParameter parameter,
                                              const TimeWindow& window, double height,
                                              const MixLaneDrag* drag = nullptr);

/// Index in `geometry.points` of the closest point within `radius` pixels of
/// (`x`, `y`), or std::nullopt when none is close enough.
[[nodiscard]] std::optional<std::size_t> hitMixLanePoint(const MixLaneGeometry& geometry, double x,
                                                         double y, double radius = 9.0) noexcept;

/// Y coordinate in pixels inside a `height`-tall lane for `value` of `spec`:
/// maximum at the top to minimum at the bottom, logarithmically scaled for
/// Hertz, Quality, and Milliseconds when `min > 0`, asymptotically scaled for
/// Ratio when `max` is infinite, and linearly scaled otherwise.
[[nodiscard]] double effectLaneY(const core::EffectParameter& spec, double value,
                                 double height) noexcept;

/// Value of `spec` at Y coordinate `y` inside a `height`-tall lane, clamped to
/// the parameter's range and rounded for switches and choices; the inverse of
/// effectLaneY().
[[nodiscard]] double effectLaneValue(const core::EffectParameter& spec, double y,
                                     double height) noexcept;

/// Clamps (and rounds for discrete switches/choices) `value` into `spec`'s
/// allowed range.
[[nodiscard]] double effectLaneClampValue(const core::EffectParameter& spec, double value) noexcept;

/// Works out the clipped polyline and visible points for parameter `paramIndex`
/// of effect `effectIndex` on `track` in `window` of `sequence` (built from
/// `song`), `height` pixels tall, optionally applying `drag` without copying
/// the song.
[[nodiscard]] MixLaneGeometry effectLaneGeometry(const audio::Sequence& sequence,
                                                 const core::Song& song, std::size_t track,
                                                 std::size_t effectIndex, std::size_t paramIndex,
                                                 const TimeWindow& window, double height,
                                                 const MixLaneDrag* drag = nullptr);

/// Human-readable text for `value` according to `spec`'s unit and choices.
[[nodiscard]] QString formatEffectValue(const core::EffectParameter& spec, double value);

/// Display name of an effect kind.
[[nodiscard]] QString formatEffectName(core::EffectKind kind);

/// Display name of parameter `paramIndex` of `kind`.
[[nodiscard]] QString formatEffectParamName(core::EffectKind kind, std::size_t paramIndex);

} // namespace ghostnote::app
