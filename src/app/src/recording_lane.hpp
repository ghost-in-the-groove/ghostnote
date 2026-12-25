// SPDX-License-Identifier: AGPL-3.0-or-later
// Pure C++ waveform resampling, sync-marker geometry, attack tick projection,
// and hit-testing for the lower panel's recording lane (ADR-0383), apart from
// Qt Quick so they are tested without a window.
#pragma once

#include <ghostnote/audio/recording_stream.hpp>
#include <ghostnote/audio/recording_sync.hpp>
#include <ghostnote/core/song.hpp>

#include "lower_panel.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::audio {
class Sequence;
} // namespace ghostnote::audio

namespace ghostnote::app {

/// Top and bottom padding in pixels inside the recording waveform lane.
inline constexpr double kRecordingLanePad = 4.0;

/// One vertical min/max waveform column at horizontal pixel `x`.
struct RecordingWaveColumn {
    float x = 0.0f;
    float topY = 0.0f;    ///< Upper peak pixel coordinate inside `height`.
    float bottomY = 0.0f; ///< Lower peak pixel coordinate inside `height`, always `>= topY`.

    friend bool operator==(const RecordingWaveColumn&, const RecordingWaveColumn&) = default;
};

/// Visible measure downbeat or explicit recording sync anchor projected onto
/// the lower panel's time window.
struct RecordingSyncMarker {
    std::size_t measure = 0; ///< Written 0-based measure index (up to song.measureCount()).
    std::size_t pass = 0;    ///< Played pass index in `Sequence::measures()`.
    double sequenceSeconds = 0.0;
    double recordingSeconds = 0.0;
    double x = 0.0;
    bool pinned = false;        ///< True for explicit anchors in `syncPoints`, false when inferred.
    std::size_t occurrence = 0; ///< The one its pins name: audio::RecordingMeasure's.

    friend bool operator==(const RecordingSyncMarker&, const RecordingSyncMarker&) = default;
};

/// Visible detected onset/attack tick inside the recording waveform lane.
struct RecordingAttackTick {
    double recordingSeconds = 0.0;
    double x = 0.0;
    bool suggested = false; ///< True for the nearest suggested snap target while hovering/dragging.

    friend bool operator==(const RecordingAttackTick&, const RecordingAttackTick&) = default;
};

/// Live drag preview override for recordingLaneGeometry() without copying the
/// song or peak cache.
struct RecordingLaneDrag {
    bool moving = true;
    std::size_t measure = 0;
    double targetRecordingSeconds = 0.0;
    std::optional<double> snappedAttackSeconds{};
    std::size_t occurrence = 0;

    friend bool operator==(const RecordingLaneDrag&, const RecordingLaneDrag&) = default;
};

/// Visible waveform columns, measure/sync markers, and attack ticks for one
/// recording lane viewport.
struct RecordingLaneGeometry {
    double centerY = 0.0;
    std::vector<RecordingWaveColumn> columns{};
    std::vector<RecordingSyncMarker> markers{};
    std::vector<RecordingAttackTick> attacks{};

    friend bool operator==(const RecordingLaneGeometry&, const RecordingLaneGeometry&) = default;
};

/// Resamples `peaks` onto `played`'s window (`height` pixels tall) through a
/// `RecordingSyncMap` built from the song its sequence was built from,
/// `syncPoints`, `referenceA4Hz` and `followsPlayOrder`, placing it on the sequence's played
/// measures, optionally applying `drag` in a small scratch vector without
/// copying the song or `peaks`. Work is bounded by visible pixels and
/// binary-searched visible measures/attacks.
[[nodiscard]] RecordingLaneGeometry
recordingLaneGeometry(const PlayedTime& played, const audio::RecordingPeaks& peaks,
                      std::span<const audio::RecordingSyncPoint> syncPoints,
                      std::span<const double> attackSeconds, double height,
                      double referenceA4Hz = 440.0, const RecordingLaneDrag* drag = nullptr,
                      bool followsPlayOrder = false);

/// Index in `geometry.markers` of the closest marker within `radiusPx`
/// horizontally of `x` (breaking distance ties in favor of pinned markers),
/// or std::nullopt when none is within range.
[[nodiscard]] std::optional<std::size_t>
hitRecordingSyncMarker(const RecordingLaneGeometry& geometry, double x, double y,
                       double radiusPx = 10.0) noexcept;

/// Converts `snapRadiusPx` into recording seconds at the local stretch rate
/// around `dragRecordingSeconds` and queries `audio::suggestSyncPointNear()`
/// for an optional, non-binding attack snap candidate.
[[nodiscard]] std::optional<double>
snapRecordingTargetSeconds(const audio::RecordingSyncMap& syncMap,
                           std::span<const double> attackSeconds, const TimeWindow& window,
                           double dragRecordingSeconds, double snapRadiusPx = 10.0) noexcept;

/// Computes the new recording anchor timestamp when dragging a measure handle
/// from `anchorOriginalSeqSeconds` (anchored at `anchorOriginalRecSeconds`) to
/// align a visible peak at `pointerSeqSeconds` using `localStretchRate`.
[[nodiscard]] double computeDraggedSyncSeconds(double anchorOriginalSeqSeconds,
                                               double anchorOriginalRecSeconds,
                                               double pointerSeqSeconds,
                                               double localStretchRate) noexcept;

} // namespace ghostnote::app
