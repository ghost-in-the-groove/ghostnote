// SPDX-License-Identifier: AGPL-3.0-or-later
// Batch measure insertion, trailing duplication and repeated selections
// (Milestone 9C, SE-16).
#pragma once

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/song.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <string>

namespace ghostnote::core {

/// Upper bound on total measures in a song for batch insertion/duplication.
inline constexpr std::size_t kMaxSongMeasures = 10'000;
/// Maximum number of measures or selection copies created in one batch call.
inline constexpr std::size_t kMaxMeasureBatchCount = 512;

/// Whether inserted empty measures go before or after the anchor measure.
enum class MeasureInsertSide {
    Before,
    After,
};

template <>
struct EnumNames<MeasureInsertSide> {
    static constexpr std::array<std::string_view, 2> kNames{{
        "before",
        "after",
    }};
};
static_assert(namesEnd(MeasureInsertSide::After));

/// Eligibility and bound check outcome for a batch measure edit.
enum class MeasureBatchStatus {
    Ready,
    InvalidCount,
    EmptySong,
    OutOfRange,
    ExceedsMeasureLimit,
};

template <>
struct EnumNames<MeasureBatchStatus> {
    static constexpr std::array<std::string_view, 5> kNames{{
        "ready",
        "invalid-count",
        "empty-song",
        "out-of-range",
        "exceeds-measure-limit",
    }};
};
static_assert(namesEnd(MeasureBatchStatus::ExceedsMeasureLimit));

/// Non-allocating preview of inserting, duplicating or physically repeating measures.
struct MeasureBatchPreview {
    MeasureBatchStatus status = MeasureBatchStatus::OutOfRange;
    std::size_t insertAt = 0;
    std::size_t addedMeasures = 0;
    std::size_t currentMeasureCount = 0;
    std::size_t resultingMeasureCount = 0;
    bool isPhysicalCopy = false;
    std::string summary{};

    friend bool operator==(const MeasureBatchPreview&, const MeasureBatchPreview&) = default;
};

/// Planned batch measure edit holding preview metadata and a single undo step.
struct MeasureBatchPlan {
    MeasureBatchPreview preview{};
    std::unique_ptr<Command> command{};
};

/// Previews inserting `count` empty measures before or after `anchorMeasure`.
[[nodiscard]] MeasureBatchPreview
previewInsertMeasuresBatch(const Song& song, std::size_t anchorMeasure, MeasureInsertSide side,
                           std::size_t count, std::size_t maxSongMeasures = kMaxSongMeasures);

/// Plans inserting `count` empty measures via shared insertion rules without
/// allocating when overflow or count bounds fail.
[[nodiscard]] MeasureBatchPlan
planInsertMeasuresBatch(const Song& song, std::size_t anchorMeasure, MeasureInsertSide side,
                        std::size_t count, std::size_t maxSongMeasures = kMaxSongMeasures);

/// Previews physically copying `[firstMeasure, lastMeasure]` `copyCount` times
/// right after the selection (distinct from a written repeat sign).
[[nodiscard]] MeasureBatchPreview
previewRepeatSelectionMeasures(const Song& song, std::size_t firstMeasure, std::size_t lastMeasure,
                               std::size_t copyCount,
                               std::size_t maxSongMeasures = kMaxSongMeasures);

/// Plans repeating `[firstMeasure, lastMeasure]` `copyCount` times across all
/// tracks, tempo/tuning changes and shifted references in one undo step.
[[nodiscard]] MeasureBatchPlan
planRepeatSelectionMeasures(const Song& song, std::size_t firstMeasure, std::size_t lastMeasure,
                            std::size_t copyCount, std::size_t maxSongMeasures = kMaxSongMeasures);

/// Previews physically duplicating the final measure `copyCount` times at song end.
[[nodiscard]] MeasureBatchPreview
previewDuplicateLastMeasure(const Song& song, std::size_t copyCount = 1,
                            std::size_t maxSongMeasures = kMaxSongMeasures);

/// Plans physically duplicating the final measure `copyCount` times at song end
/// in one undo step.
[[nodiscard]] MeasureBatchPlan
planDuplicateLastMeasure(const Song& song, std::size_t copyCount = 1,
                         std::size_t maxSongMeasures = kMaxSongMeasures);

} // namespace ghostnote::core
