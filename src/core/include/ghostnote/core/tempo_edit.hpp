// SPDX-License-Identifier: AGPL-3.0-or-later
// Pure validation and atomic single-undo command planners for editing written
// tempo points across the song (SE-23).
#pragma once

#include <ghostnote/core/document.hpp>
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/tempo.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>

namespace ghostnote::core {

class Song;

/// Exact location of a written tempo point in the song.
struct TempoPointKey {
    std::size_t measure = 0;
    Fraction offset{};

    friend auto operator<=>(const TempoPointKey&, const TempoPointKey&) = default;
};

/// Desired properties for creating or updating a written tempo point.
struct TempoPointSpec {
    TempoPointKey at{};
    double bpm = 120.0;
    Duration beatUnit{};
    bool gradual = false;
};

/// Outcome of validating or planning a precise tempo-point edit.
enum class TempoEditStatus : std::uint8_t {
    Ok,
    NoChange,
    PositionOccupied,
    InvalidMeasure,
    InvalidOffset,
    InvalidBpm,
    InvalidBeatUnit,
    CannotRemoveInitial,
    CannotMoveInitial,
    PointNotFound,
};

/// Description of an existing tempo point returned on lookup or conflict.
struct TempoPointSummary {
    TempoPointKey at{};
    Tempo tempo{};
    bool gradual = false;
    bool initial = false;

    friend bool operator==(const TempoPointSummary&, const TempoPointSummary&) = default;
};

/// Planned edit result: contains a single-undo Command when status is Ok.
struct TempoEditResult {
    TempoEditStatus status = TempoEditStatus::Ok;
    std::optional<TempoPointSummary> existingAtTarget{};
    std::unique_ptr<Command> command{};
};

/// True for the song's opening tempo position (measure 0, offset 0).
[[nodiscard]] bool isInitialTempoPoint(const TempoPointKey& at) noexcept;

/// Converts a standard metronome denominator (1..64) and dot flag to Duration.
[[nodiscard]] std::optional<Duration> tempoBeatUnitFromDenominator(int denominator,
                                                                   bool dotted) noexcept;

/// Looks up the written tempo point stored at `at`, or std::nullopt if absent.
[[nodiscard]] std::optional<TempoPointSummary> findTempoPoint(const Song& song,
                                                              const TempoPointKey& at);

/// Plans adding a tempo point at `spec.at`, requiring `replaceExisting` if a
/// point already occupies that exact position.
[[nodiscard]] TempoEditResult planAddTempoPoint(const Song& song, const TempoPointSpec& spec,
                                                bool replaceExisting = false);

/// Plans editing (and optionally moving) the tempo point at `original` to
/// `updated`, preserving the initial position and guarding occupied targets.
[[nodiscard]] TempoEditResult planEditTempoPoint(const Song& song, const TempoPointKey& original,
                                                 const TempoPointSpec& updated,
                                                 bool replaceExisting = false);

/// Plans removing the interior tempo point at `at`, rejecting the initial point.
[[nodiscard]] TempoEditResult planRemoveTempoPoint(const Song& song, const TempoPointKey& at);

} // namespace ghostnote::core
