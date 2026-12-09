// SPDX-License-Identifier: AGPL-3.0-or-later
// Recording-to-score synchronization map, fine tuning, relocation, and attack
// snap helpers (Milestone 6, ADR-0381).
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ghostnote::core {
class Song;
} // namespace ghostnote::core

namespace ghostnote::audio {

class Sequence;

/// Minimum and maximum supported A4 tuning reference for recordings (Hz),
/// spanning roughly one semitone below and above 440 Hz.
inline constexpr double kMinReferenceA4Hz = 415.0;
inline constexpr double kMaxReferenceA4Hz = 466.0;

/// Supported time-stretch playback rate bounds for synced recording playback.
inline constexpr double kMinRecordingStretchRate = 0.125;
inline constexpr double kMaxRecordingStretchRate = 4.0;

/// Anchors written measure boundary `measure` (`0 <= measure <= song.measureCount()`)
/// to a timestamp in seconds inside an external audio recording.
struct RecordingSyncPoint {
    std::size_t measure = 0;
    double recordingSeconds = 0.0;

    friend bool operator==(const RecordingSyncPoint&, const RecordingSyncPoint&) = default;
};

/// Recording attachment settings stored alongside a song: external file path,
/// content hash for relocation, mix gain/mute, reference tuning, and anchors.
struct RecordingSettings {
    std::string path{};
    std::array<std::uint8_t, 32> sha256{};
    double volume = 0.8;
    bool muted = false;
    double referenceA4Hz = 440.0;
    std::vector<RecordingSyncPoint> syncPoints{};

    [[nodiscard]] double clampedVolume() const noexcept;
    [[nodiscard]] double clampedReferenceA4Hz() const noexcept;
    [[nodiscard]] double tuningSemitones() const noexcept;
    [[nodiscard]] bool hasSha256() const noexcept;
    [[nodiscard]] bool isValid() const noexcept;

    /// Keeps finite non-negative timestamps, sorts stably by measure keeping the
    /// latest entry for duplicate measures, and drops any entries whose
    /// timestamps are not strictly increasing.
    void normalizeSyncPoints();

    friend bool operator==(const RecordingSettings&, const RecordingSettings&) = default;
};

/// Resolved recording playback state at a given position in the played score.
struct RecordingPosition {
    double recordingSeconds = 0.0;
    double stretchRate = 1.0;
    double pitchSemitones = 0.0;
    bool active = false;

    friend bool operator==(const RecordingPosition&, const RecordingPosition&) = default;
};

/// Immutable piecewise-linear synchronization map projecting written-measure
/// recording anchors onto a `Sequence`'s played measures (including repeats,
/// jumps, gradual tempo changes, fermatas, and practice speed).
///
/// Built away from the audio thread; `at()`, `sequenceSecondsFor()`, and
/// `segmentCount()` are `noexcept` and allocate no memory.
class RecordingSyncMap {
public:
    RecordingSyncMap() = default;
    RecordingSyncMap(const core::Song& song, const Sequence& sequence,
                     std::span<const RecordingSyncPoint> syncPoints, double referenceA4Hz = 440.0);

    /// Maps a played-score timestamp `sequenceSeconds` to recording time,
    /// stretch rate (clamped to [0.125, 4.0]), pitch shift, and active state.
    /// When `recordingDurationSeconds > 0`, timestamps at or beyond that
    /// duration report `active = false`.
    [[nodiscard]] RecordingPosition at(double sequenceSeconds, double playbackSpeed = 1.0,
                                       double recordingDurationSeconds = 0.0) const noexcept;

    /// Inverse lookup: searches played segments in play order and returns the
    /// first score timestamp corresponding to `recordingSeconds`, or
    /// `std::nullopt` if no played segment covers that recording time.
    [[nodiscard]] std::optional<double> sequenceSecondsFor(double recordingSeconds) const noexcept;

    [[nodiscard]] std::size_t segmentCount() const noexcept { return segments_.size(); }

    friend bool operator==(const RecordingSyncMap&, const RecordingSyncMap&) = default;

private:
    struct Segment {
        double seqStart = 0.0;
        double seqEnd = 0.0;
        double recStart = 0.0;
        double recDuration = 0.0;
        double baseRate = 1.0;

        friend bool operator==(const Segment&, const Segment&) = default;
    };

    std::vector<Segment> segments_{};
    double pitchSemitones_ = 0.0;
};

using RecordingHashFn =
    std::function<std::optional<std::array<std::uint8_t, 32>>(const std::filesystem::path&)>;

/// Resolves a saved recording file by checking (1) `savedPath` directly,
/// (2) `savedPath.filename()` inside `searchDirs`, and (3) shallow scan of
/// supported audio files in `searchDirs` matching `expectedSha256`.
/// Never throws filesystem exceptions.
[[nodiscard]] std::optional<std::filesystem::path> findRecordingFile(
    const std::filesystem::path& savedPath, std::span<const std::uint8_t, 32> expectedSha256,
    std::span<const std::filesystem::path> searchDirs, const RecordingHashFn& hashFn = {});

/// Returns the nearest timestamp in sorted `attacks` within `maxDistanceSeconds`
/// of `recordingSeconds`, or `std::nullopt` when none is close enough.
[[nodiscard]] std::optional<double> suggestSyncPointNear(std::span<const double> attacks,
                                                         double recordingSeconds,
                                                         double maxDistanceSeconds = 0.15) noexcept;

} // namespace ghostnote::audio
