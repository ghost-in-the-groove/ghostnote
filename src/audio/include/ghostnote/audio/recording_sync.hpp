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

/// An anchor of the score in a recording: the song's own (core).
using RecordingSyncPoint = core::RecordingSyncAnchor;

/// Recording attachment settings stored alongside a song: external file path,
/// content hash for relocation, mix gain/mute, reference tuning, and anchors.
struct RecordingSettings {
    std::string path{};
    std::array<std::uint8_t, 32> sha256{};
    double volume = 0.8;
    bool muted = false;
    double referenceA4Hz = core::kDefaultRecordingReferenceA4Hz;
    std::vector<RecordingSyncPoint> syncPoints{};
    /// As in core::RecordingAttachment: the recording runs on through repeats.
    bool followsPlayOrder = false;

    [[nodiscard]] double clampedVolume() const noexcept;
    [[nodiscard]] double clampedReferenceA4Hz() const noexcept;
    [[nodiscard]] double tuningSemitones() const noexcept;
    [[nodiscard]] bool hasSha256() const noexcept;
    [[nodiscard]] bool isValid() const noexcept;

    /// Keeps finite non-negative timestamps at valid places in the score
    /// (inside `measureCount` measures when given), sorted by
    /// core::anchoredBefore() with the latest entry of each place. Pinned by
    /// written measure, an entry's occurrence is dropped, and so is one whose
    /// timestamp does not increase.
    void normalizeSyncPoints(std::optional<std::size_t> measureCount = std::nullopt);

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
/// tempo (clamped to [0.125, 4.0]). `occurrence` is the one its pins name in a
/// recording that follows the play order, 0 in one pinned by written measure.
struct RecordingMeasure {
    double start = 0.0;
    double end = 0.0;
    double stretchRate = 1.0;
    std::size_t occurrence = 0;

    friend bool operator==(const RecordingMeasure&, const RecordingMeasure&) = default;
};

/// Immutable piecewise-linear synchronization map projecting recording anchors
/// onto the song's played measures (repeats and jumps unrolled, gradual tempo
/// changes and fermatas walked by `core::TempoMap`). Pinned by written measure,
/// each pass of a measure plays the same piece of the recording; following the
/// play order, the recording runs on from pin to pin as the song is played. A
/// pin on an occurrence that is never played, or whose timestamp does not go on
/// from the one before it, does nothing there.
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
                     double referenceA4Hz = core::kDefaultRecordingReferenceA4Hz,
                     bool followsPlayOrder = false);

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
    std::vector<std::size_t> firstSegmentOfPass_{}; // only when a measure can take several
    std::vector<std::size_t> occurrenceOfPass_{};   // only when following the play order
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
