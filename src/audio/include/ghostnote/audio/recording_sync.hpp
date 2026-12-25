// SPDX-License-Identifier: AGPL-3.0-or-later
// Recording-to-score synchronization map, fine tuning, relocation, and attack
// snap helpers (Milestone 6, ADR-0381).
#pragma once

#include <ghostnote/core/song.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::audio {

/// Minimum and maximum supported A4 tuning reference for recordings (Hz),
/// spanning roughly one semitone below and above 440 Hz.
inline constexpr double kMinReferenceA4Hz = core::kMinRecordingReferenceA4Hz;
inline constexpr double kMaxReferenceA4Hz = core::kMaxRecordingReferenceA4Hz;

/// Minimum and maximum supported recording mix gain (0 = silent, 2.0 = +6 dB).
inline constexpr double kMinRecordingVolume = core::kMinRecordingVolume;
inline constexpr double kMaxRecordingVolume = core::kMaxRecordingVolume;

/// Supported time-stretch playback rate bounds for synced recording playback.
inline constexpr double kMinRecordingStretchRate = 0.125;
inline constexpr double kMaxRecordingStretchRate = 4.0;

/// Anchors a position in the written score to seconds in a recording.
/// A zero position is a measure boundary, including the end of the song.
struct RecordingSyncPoint {
    std::size_t measure = 0;
    double recordingSeconds = 0.0;
    double position = 0.0; ///< Fraction of the measure, in [0, 1).

    friend bool operator==(const RecordingSyncPoint&, const RecordingSyncPoint&) = default;
};

/// Recording attachment settings stored alongside a song: external file path,
/// content hash for relocation, mix gain/mute, reference tuning, and anchors.
struct RecordingSettings {
    std::string path{};
    std::array<std::uint8_t, 32> sha256{};
    double volume = 0.8;
    bool muted = false;
    double referenceA4Hz = core::kDefaultRecordingReferenceA4Hz;
    std::vector<RecordingSyncPoint> syncPoints{};

    [[nodiscard]] double clampedVolume() const noexcept;
    [[nodiscard]] double clampedReferenceA4Hz() const noexcept;
    [[nodiscard]] double tuningSemitones() const noexcept;
    [[nodiscard]] bool hasSha256() const noexcept;
    [[nodiscard]] bool isValid() const noexcept;

    /// Keeps valid positions and finite non-negative timestamps, sorts stably
    /// by score position keeping the latest entry for duplicates, and drops entries whose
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

/// A played measure in the recording: where it starts and ends there, and how
/// many recording seconds a second of the song takes in it at its written
/// tempo (clamped to [0.125, 4.0]).
struct RecordingMeasure {
    double start = 0.0;
    double end = 0.0;
    double stretchRate = 1.0;

    friend bool operator==(const RecordingMeasure&, const RecordingMeasure&) = default;
};

/// Immutable piecewise-linear synchronization map projecting written-measure
/// recording anchors onto the song's played measures (repeats and jumps
/// unrolled, gradual tempo changes and fermatas walked by `core::TempoMap`).
///
/// It is asked one way (ADR-0392): in seconds of the song as played at its
/// written tempo, with the practice speed beside. A player at speed `s` asks
/// at its own seconds times `s`; a view whose axis is in written-tempo seconds
/// asks at them directly.
///
/// Built away from the audio thread; `at()`, `secondsFor()`, `measure()`,
/// `nextPiece()` and `segmentCount()` are `noexcept` and allocate no memory.
class RecordingSyncMap {
public:
    RecordingSyncMap() = default;
    RecordingSyncMap(const core::Song& song, std::span<const RecordingSyncPoint> syncPoints,
                     double referenceA4Hz = core::kDefaultRecordingReferenceA4Hz);

    /// Maps `seconds` into the played song at its written tempo to recording
    /// time, stretch rate at practice speed `speed` (clamped to [0.125, 4.0]),
    /// pitch shift, and active state. When `recordingDurationSeconds > 0`,
    /// timestamps at or beyond that duration report `active = false`.
    [[nodiscard]] RecordingPosition at(double seconds, double speed = 1.0,
                                       double recordingDurationSeconds = 0.0) const noexcept;

    /// Inverse lookup: searches played measures in play order and returns the
    /// first written-tempo time of the song at `recordingSeconds`, or
    /// `std::nullopt` if no played measure covers that recording time.
    [[nodiscard]] std::optional<double> secondsFor(double recordingSeconds) const noexcept;

    /// Played measure `pass` (its index in `Song::playOrder()`) in the
    /// recording, read whole rather than looked up at its boundary, where a
    /// repeat or a jump changes the recording's time. Past the last, the last.
    [[nodiscard]] RecordingMeasure measure(std::size_t pass) const noexcept;

    /// Where the map's next piece (a played measure, or a part of one between
    /// pins) starts after `seconds`: the recording may jump or change its rate
    /// there. Infinity past the last.
    [[nodiscard]] double nextPiece(double seconds) const noexcept;

    [[nodiscard]] std::size_t segmentCount() const noexcept {
        return firstSegmentOfPass_.empty() ? segments_.size() : firstSegmentOfPass_.size();
    }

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
    std::vector<std::size_t> firstSegmentOfPass_{}; // only for anchors inside measures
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

/// Returns the filename component of `rawPath`, recognizing both `/` and `\`
/// separators and stripping a leading Windows `X:` drive prefix on every OS.
[[nodiscard]] std::string_view crossPlatformBasename(std::string_view rawPath) noexcept;

/// Cross-platform inspection of an external recording path (such as a Guitar
/// Pro `<OriginalFilePath>`), normalizing `\` to `/` and recognizing `X:`
/// drive prefixes on every OS.
struct ExternalRecordingPath {
    std::filesystem::path portablePath{};
    bool relative = false;
    bool explicitFolder = false;
    std::string basename{};

    friend bool operator==(const ExternalRecordingPath&, const ExternalRecordingPath&) = default;
};

/// Inspects `rawPath` for cross-platform path resolution and relocation.
[[nodiscard]] ExternalRecordingPath parseExternalRecordingPath(std::string_view rawPath);

/// Resolves an external recording path from an imported score:
/// 1. Normalizes `\` to `/` and checks `baseDir / portablePath` when `relative`
///    (neither rooted nor `X:` drive-prefixed), or `portablePath` directly.
/// 2. Unless `explicitFolder` is true (a relative path with a parent folder),
///    searches `searchDirs` for the cross-platform basename of `originalPath`
///    and then `suggestedFilename` (excluding `"recording.audio"`).
/// Never throws filesystem exceptions.
[[nodiscard]] std::optional<std::filesystem::path>
findExternalRecordingFile(std::string_view originalPath, std::string_view suggestedFilename,
                          const std::filesystem::path& baseDir,
                          std::span<const std::filesystem::path> searchDirs);

/// Returns the nearest timestamp in sorted `attacks` within `maxDistanceSeconds`
/// of `recordingSeconds`, or `std::nullopt` when none is close enough.
[[nodiscard]] std::optional<double> suggestSyncPointNear(std::span<const double> attacks,
                                                         double recordingSeconds,
                                                         double maxDistanceSeconds = 0.15) noexcept;

} // namespace ghostnote::audio
