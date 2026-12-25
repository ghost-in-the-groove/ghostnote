// SPDX-License-Identifier: AGPL-3.0-or-later
// Geometry and placement for the lower panel's volume and pan lanes, apart
// from Qt Quick so they are tested without a window.
#pragma once

#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/parameter_text.hpp>
#include <ghostnote/core/song.hpp>

#include "lower_panel.hpp"
#include <QPointF>
#include <QString>

#include <cstddef>
#include <optional>
#include <string_view>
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

/// Maps `x` pixels in `played`'s window to a played measure of its sequence
/// and snaps within that measure to a zoom-aware musical subdivision
/// (pulseLength(), halving down to 1/16 while the grid step is at least 24
/// pixels, or adapting to tuplets and compound pulses in the measure), clamped
/// strictly below the measure's length and >= 0. Returns std::nullopt when the
/// sequence has no measures, `x < 0` or `x` falls past the end of the song.
[[nodiscard]] std::optional<MixLanePlace> mixLanePlaceAt(const PlayedTime& played, double x);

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
/// `track` as `played` shows it (the changes of the song its sequence was
/// built from), `height` pixels tall, optionally applying `drag` without
/// copying the song. Only the played measures in the window (and at most the
/// incoming/outgoing boundary changes) are visited.
[[nodiscard]] MixLaneGeometry mixLaneGeometry(const PlayedTime& played, std::size_t track,
                                              core::MixParameter parameter, double height,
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

/// `text`, a value formatEffectValue() wrote, with the decimal sign of the
/// interface's language, as the mixer writes its own; parseEffectValue() reads
/// either.
[[nodiscard]] QString withLocalDecimals(QString text);

/// Where `value` of `spec` stands along its travel, from 0 (its least) to 1
/// (its most), as a lane and a knob show it: logarithmically for Hertz,
/// Quality, Milliseconds and Seconds when `min > 0` (Milliseconds from 0 too),
/// asymptotically for a
/// Ratio whose `max` is infinite, linearly otherwise (ADR-0375, ADR-0413).
[[nodiscard]] double effectShare(const core::EffectParameter& spec, double value) noexcept;

/// The value of `spec` at `share` of its travel (0 to 1, clamped), clamped
/// and rounded as effectLaneClampValue(); the inverse of effectShare().
[[nodiscard]] double effectValueAt(const core::EffectParameter& spec, double share) noexcept;

/// Clamps (and rounds for discrete switches/choices) `value` into `spec`'s
/// allowed range.
[[nodiscard]] double effectLaneClampValue(const core::EffectParameter& spec, double value) noexcept;

/// Works out the clipped polyline and visible points for parameter `paramIndex`
/// of effect `effectIndex` on `track` as `played` shows it, `height` pixels
/// tall, optionally applying `drag` without copying the song.
[[nodiscard]] MixLaneGeometry effectLaneGeometry(const PlayedTime& played, std::size_t track,
                                                 std::size_t effectIndex, std::size_t paramIndex,
                                                 double height, const MixLaneDrag* drag = nullptr);

/// Human-readable text for `value` according to `spec`'s unit and choices.
[[nodiscard]] QString formatEffectValue(const core::EffectParameter& spec, double value);

/// The value of `spec` that `text` writes, as a person types it into a knob
/// (ADR-0413): the window's own words for a switch and a choice, in the
/// language shown (formatEffectValue()), else as core reads a typed value
/// (core::parseParameterValue(): "-6 dB", "2k", "A4", "1/8."), read against
/// `reading`; clamped into its range (effectLaneClampValue()). None for text
/// that writes no value of its unit. What formatEffectValue() writes reads
/// back to a value it writes the same.
[[nodiscard]] std::optional<double> parseEffectValue(const core::EffectParameter& spec,
                                                     const QString& text,
                                                     const core::ValueReading& reading = {});

/// Display name of an effect kind.
[[nodiscard]] QString formatEffectName(core::EffectKind kind);

/// Display name of parameter `paramIndex` of `kind`.
[[nodiscard]] QString formatEffectParamName(core::EffectKind kind, std::size_t paramIndex);

/// The same without the band it is of: "Frequency", not "Band 2 Frequency".
[[nodiscard]] QString formatEffectFieldName(core::EffectKind kind, std::size_t paramIndex);

/// Whether the window names `kind`, each word of its parameters and each word
/// its choices are written with itself,
/// rather than writing the identifier `ghostnote-cli` uses in title case:
/// what the test that walks every kind holds a new kind to.
[[nodiscard]] bool effectNamed(core::EffectKind kind) noexcept;
[[nodiscard]] bool effectParamNamed(core::EffectKind kind, std::size_t paramIndex) noexcept;
[[nodiscard]] bool effectChoiceNamed(std::string_view choice) noexcept;

} // namespace ghostnote::app
