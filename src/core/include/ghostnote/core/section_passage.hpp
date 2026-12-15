// SPDX-License-Identifier: AGPL-3.0-or-later
// Turning a selected passage into a named section (Milestone 9C, SE-17).
#pragma once

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/song.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// One named section's inclusive measure span under the song's section model.
struct SectionSpan {
    std::string name{};
    std::size_t startMeasure = 0;
    std::size_t endMeasure = 0;

    [[nodiscard]] std::size_t measureCount() const noexcept {
        return endMeasure >= startMeasure ? (endMeasure - startMeasure + 1) : 0;
    }

    friend bool operator==(const SectionSpan&, const SectionSpan&) = default;
};

/// Preview of turning a measure selection into a named section starting at the
/// first selected measure.
struct SectionPassagePreview {
    bool valid = false;
    std::size_t boundaryMeasure = 0;
    std::size_t selectionEndMeasure = 0;
    std::size_t effectiveEndMeasure = 0;
    std::string existingBoundaryName{};
    bool requiresReplaceConfirmation = false;
    std::vector<SectionSpan> interiorBoundaries{};
    std::string explanation{};

    friend bool operator==(const SectionPassagePreview&, const SectionPassagePreview&) = default;
};

/// Outcome of planning a "Name section" edit from a measure selection.
enum class SectionPassageStatus {
    Applied,
    Unchanged,
    ConfirmationRequired,
    EmptyName,
    OutOfRange,
};

template <>
struct EnumNames<SectionPassageStatus> {
    static constexpr std::array<std::string_view, 5> kNames{{
        "applied",
        "unchanged",
        "confirmation-required",
        "empty-name",
        "out-of-range",
    }};
};
static_assert(namesEnd(SectionPassageStatus::OutOfRange));

/// Result of planSectionFromSelection(), holding preview diagnostics, status,
/// message, and an undoable Command when status == Applied.
struct SectionPassageResult {
    SectionPassageStatus status = SectionPassageStatus::OutOfRange;
    SectionPassagePreview preview{};
    std::string message{};
    std::unique_ptr<Command> command{};
};

/// Computes the canonical section spans across `song` so section navigation,
/// song overview and timeline agree on every boundary.
[[nodiscard]] std::vector<SectionSpan> songSectionSpans(const Song& song);

/// Previews naming a section starting at the first selected measure of
/// `[firstSelectedMeasure, lastSelectedMeasure]`, explaining where it ends under
/// the section model and listing any interior section boundaries in the range.
[[nodiscard]] SectionPassagePreview previewSectionFromSelection(const Song& song,
                                                                std::size_t firstSelectedMeasure,
                                                                std::size_t lastSelectedMeasure);

/// Validates `newName` and builds a `changeSection` command at the first
/// selected measure; asks for confirmation before replacing an existing name.
[[nodiscard]] SectionPassageResult planSectionFromSelection(const Song& song,
                                                            std::size_t firstSelectedMeasure,
                                                            std::size_t lastSelectedMeasure,
                                                            std::string_view newName,
                                                            bool confirmReplace = false);

} // namespace ghostnote::core
