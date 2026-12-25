// SPDX-License-Identifier: AGPL-3.0-or-later
// Playable chord shape filter definitions, difficulty presets, neck clipping,
// pre-search validation, and active-restriction summaries (Milestone 9E, CH-04).
#pragma once

#include <ghostnote/core/names.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

class Tuning;

/// Three-way constraint policy for optional chord-shape characteristics.
enum class TriStatePolicy : std::uint8_t {
    Allow,
    Require,
    Forbid,
};
template <>
struct EnumNames<TriStatePolicy> {
    static constexpr auto kNames = std::to_array<std::string_view>({"allow", "require", "forbid"});
};
static_assert(namesEnd(TriStatePolicy::Forbid));

/// Named difficulty presets that expand into editable ChordShapeFilters values.
enum class ChordDifficulty : std::uint8_t {
    Custom,
    Beginner,
    Intermediate,
    Advanced,
};
template <>
struct EnumNames<ChordDifficulty> {
    static constexpr auto kNames =
        std::to_array<std::string_view>({"custom", "beginner", "intermediate", "advanced"});
};
static_assert(namesEnd(ChordDifficulty::Advanced));

/// Constraints governing which playable chord shapes a search accepts.
struct ChordShapeFilters {
    int minFret = 0;    // inclusive minimum fret above capo
    int maxFret = 12;   // inclusive maximum fret above capo
    int maxSpan = 4;    // highest minus lowest stopped fret (excl. open)
    int maxFingers = 4; // 1..4 independent fingers
    TriStatePolicy barres = TriStatePolicy::Allow;
    TriStatePolicy openStrings = TriStatePolicy::Allow;
    TriStatePolicy mutedStrings = TriStatePolicy::Allow;
    std::vector<int> forcedMutedStrings; // 1-based strings forced silent
    std::vector<int> requiredStrings;    // 1-based strings required to sound
    int minSoundingStrings = 3;
    std::optional<int> maxSoundingStrings;
    bool requireBass = true;
    std::optional<int> requiredInversion; // 0=root, 1=1st, 2=2nd, 3=3rd
    bool requireEssentialTones = true;
    std::vector<int> allowedOmissions{5}; // omitted chord degrees (e.g. 5)
    ChordDifficulty preset = ChordDifficulty::Intermediate;

    friend bool operator==(const ChordShapeFilters&, const ChordShapeFilters&) = default;
};

/// A validation error discovered when checking filter combinations before a search.
struct FilterValidationIssue {
    std::string code;
    std::string message;

    friend bool operator==(const FilterValidationIssue&, const FilterValidationIssue&) = default;
};

/// One active filter restriction surfaced to the UI, even when its section is folded.
struct ActiveFilterSummary {
    std::string filter;
    std::string label;
    bool foldedOnly = false;

    friend bool operator==(const ActiveFilterSummary&, const ActiveFilterSummary&) = default;
};

/// Expands a difficulty preset into editable filter values.
[[nodiscard]] ChordShapeFilters chordFilterPreset(ChordDifficulty difficulty);

/// Clips `filters` to the available neck above `capo` (`min(maxPhysicalFret, Tuning::kMaxFret) -
/// capo`) and clamps `maxSoundingStrings` to `stringCount`.
[[nodiscard]] ChordShapeFilters clipFiltersToNeck(const ChordShapeFilters& filters, int stringCount,
                                                  int capo = 0, int maxPhysicalFret = 24);

/// Whether `filters` ask a chord that names no bass for its root as the lowest
/// note on `tuning`. Never on one with a high string below a low one or
/// nothing under G3 (ukulele, mandolin, banjo): it has no bass to give, and
/// its usual shapes have any chord note lowest. A slash chord's bass is asked
/// for on every tuning.
[[nodiscard]] bool rootLowest(const ChordShapeFilters& filters, const Tuning& tuning);

/// Validates filter ranges and cross-filter contradictions prior to searching.
[[nodiscard]] std::vector<FilterValidationIssue>
validateChordFilters(const ChordShapeFilters& filters, int stringCount, int capo = 0,
                     int maxPhysicalFret = 24);

/// Lists active constraints that currently restrict search results, tagging
/// deeper controls with `foldedOnly = true`.
[[nodiscard]] std::vector<ActiveFilterSummary> activeChordFilters(const ChordShapeFilters& filters,
                                                                  int stringCount, int capo = 0,
                                                                  int maxPhysicalFret = 24);

} // namespace ghostnote::core
