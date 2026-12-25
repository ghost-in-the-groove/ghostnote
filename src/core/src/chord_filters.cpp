// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_filters.hpp>
#include <ghostnote/core/tuning.hpp>

#include <algorithm>
#include <format>
#include <set>

namespace ghostnote::core {

namespace {

int neckAvailableFrets(int capo, int maxPhysicalFret) noexcept {
    const int neckLimit = std::min(maxPhysicalFret, Tuning::kMaxFret);
    return std::max(0, neckLimit - std::max(0, capo));
}

std::set<int> uniqueInRange(const std::vector<int>& strings, int stringCount) {
    std::set<int> result;
    for (int str : strings) {
        if (str >= 1 && str <= stringCount) {
            result.insert(str);
        }
    }
    return result;
}

std::string joinInts(const std::vector<int>& values) {
    std::string out;
    for (int v : values) {
        if (!out.empty()) {
            out += ", ";
        }
        out += std::to_string(v);
    }
    return out;
}

} // namespace

ChordShapeFilters chordFilterPreset(ChordDifficulty difficulty) {
    ChordShapeFilters filters;
    filters.preset = difficulty;
    switch (difficulty) {
    case ChordDifficulty::Beginner:
        filters.minFret = 0;
        filters.maxFret = 4;
        filters.maxSpan = 3;
        filters.maxFingers = 3;
        filters.barres = TriStatePolicy::Forbid;
        filters.openStrings = TriStatePolicy::Allow;
        filters.mutedStrings = TriStatePolicy::Allow;
        filters.minSoundingStrings = 3;
        filters.requireBass = true;
        filters.requireEssentialTones = true;
        filters.allowedOmissions = {5};
        break;
    case ChordDifficulty::Intermediate:
    case ChordDifficulty::Custom:
        filters.minFret = 0;
        filters.maxFret = 12;
        filters.maxSpan = 4;
        filters.maxFingers = 4;
        filters.barres = TriStatePolicy::Allow;
        filters.openStrings = TriStatePolicy::Allow;
        filters.mutedStrings = TriStatePolicy::Allow;
        filters.minSoundingStrings = 3;
        filters.requireBass = true;
        filters.requireEssentialTones = true;
        filters.allowedOmissions = {5};
        break;
    case ChordDifficulty::Advanced:
        filters.minFret = 0;
        filters.maxFret = 15;
        filters.maxSpan = 5;
        filters.maxFingers = 4;
        filters.barres = TriStatePolicy::Allow;
        filters.openStrings = TriStatePolicy::Allow;
        filters.mutedStrings = TriStatePolicy::Allow;
        filters.minSoundingStrings = 3;
        filters.requireBass = true;
        filters.requireEssentialTones = true;
        filters.allowedOmissions = {5, 9, 11};
        break;
    }
    return filters;
}

ChordShapeFilters clipFiltersToNeck(const ChordShapeFilters& filters, int stringCount, int capo,
                                    int maxPhysicalFret) {
    ChordShapeFilters clipped = filters;
    const int availableFrets = neckAvailableFrets(capo, maxPhysicalFret);
    if (filters.minFret >= 0 && filters.minFret <= filters.maxFret) {
        clipped.maxFret = std::min(filters.maxFret, availableFrets);
        clipped.minFret = std::clamp(filters.minFret, 0, availableFrets);
    }
    if (clipped.maxSoundingStrings && stringCount >= 1 &&
        *clipped.maxSoundingStrings > stringCount) {
        clipped.maxSoundingStrings = stringCount;
    }
    return clipped;
}

bool rootLowest(const ChordShapeFilters& filters, const Tuning& tuning) {
    constexpr int kG3 = 55;
    int lowest = kMidiMax;
    for (int string = 1; string <= tuning.stringCount(); ++string) {
        const int open = tuning.midiAt(string, 0);
        if (open > lowest) {
            return false; // re-entrant
        }
        lowest = open;
    }
    return filters.requireBass && lowest < kG3;
}

std::vector<FilterValidationIssue> validateChordFilters(const ChordShapeFilters& filters,
                                                        int stringCount, int capo,
                                                        int maxPhysicalFret) {
    std::vector<FilterValidationIssue> issues;

    if (stringCount < 1 || stringCount > Tuning::kMaxStrings) {
        issues.push_back(FilterValidationIssue{
            .code = "invalid-string-count",
            .message = std::format("String count {} must be between 1 and {}.", stringCount,
                                   Tuning::kMaxStrings),
        });
    }
    if (capo < 0 || capo > Tuning::kMaxFret || maxPhysicalFret < 0) {
        issues.push_back(FilterValidationIssue{
            .code = "invalid-neck",
            .message = "Capo or physical fret limit is outside the neck range.",
        });
    }

    const int availableFrets = neckAvailableFrets(capo, maxPhysicalFret);
    if (filters.minFret < 0 || filters.maxFret < 0 || filters.minFret > filters.maxFret) {
        issues.push_back(FilterValidationIssue{
            .code = "invalid-fret-window",
            .message =
                std::format("Fret window {}..{} is invalid.", filters.minFret, filters.maxFret),
        });
    } else if (filters.minFret > availableFrets) {
        issues.push_back(FilterValidationIssue{
            .code = "fret-window-past-neck",
            .message = std::format("Minimum fret {} exceeds the {} available frets above capo {}.",
                                   filters.minFret, availableFrets, capo),
        });
    }

    if (filters.maxSpan < 0) {
        issues.push_back(FilterValidationIssue{
            .code = "invalid-hand-span",
            .message = "Hand span must be non-negative.",
        });
    }
    if (filters.maxFingers < 1 || filters.maxFingers > 4) {
        issues.push_back(FilterValidationIssue{
            .code = "invalid-max-fingers",
            .message = std::format("Finger limit {} must be between 1 and 4.", filters.maxFingers),
        });
    }

    if (filters.barres == TriStatePolicy::Require &&
        (filters.maxFret == 0 || availableFrets == 0 || stringCount < 2)) {
        issues.push_back(FilterValidationIssue{
            .code = "impossible-barre",
            .message = "Requiring a barre needs at least two strings and one fret above the capo.",
        });
    }

    if (filters.openStrings == TriStatePolicy::Forbid &&
        (filters.maxFret == 0 || availableFrets == 0)) {
        issues.push_back(FilterValidationIssue{
            .code = "no-playable-frets",
            .message = "Forbidding open strings with max fret 0 leaves no playable notes.",
        });
    }

    if (filters.mutedStrings == TriStatePolicy::Forbid && !filters.forcedMutedStrings.empty()) {
        issues.push_back(FilterValidationIssue{
            .code = "muted-conflict",
            .message = "Cannot forbid muted strings while forcing specific strings to stay muted.",
        });
    }

    bool stringOutOfRange = false;
    for (int str : filters.forcedMutedStrings) {
        if (str < 1 || str > stringCount) {
            stringOutOfRange = true;
            break;
        }
    }
    if (!stringOutOfRange) {
        for (int str : filters.requiredStrings) {
            if (str < 1 || str > stringCount) {
                stringOutOfRange = true;
                break;
            }
        }
    }
    if (stringOutOfRange) {
        issues.push_back(FilterValidationIssue{
            .code = "string-out-of-range",
            .message =
                std::format("String constraints must reference strings in 1..{}.", stringCount),
        });
    }

    const std::set<int> mutedSet = uniqueInRange(filters.forcedMutedStrings, stringCount);
    const std::set<int> requiredSet = uniqueInRange(filters.requiredStrings, stringCount);
    for (int str : requiredSet) {
        if (mutedSet.contains(str)) {
            issues.push_back(FilterValidationIssue{
                .code = "string-required-and-muted",
                .message = std::format("String {} cannot be both required and forced muted.", str),
            });
            break;
        }
    }

    const int remainingStrings = std::max(0, stringCount - static_cast<int>(mutedSet.size()));
    if (stringCount >= 1 &&
        (filters.minSoundingStrings < 1 || filters.minSoundingStrings > stringCount ||
         filters.minSoundingStrings > remainingStrings)) {
        issues.push_back(FilterValidationIssue{
            .code = "min-sounding-impossible",
            .message =
                std::format("Minimum {} sounding strings cannot fit in {} available strings.",
                            filters.minSoundingStrings, remainingStrings),
        });
    }

    if (filters.maxSoundingStrings) {
        const int maxSounding = *filters.maxSoundingStrings;
        const int requiredCount = static_cast<int>(requiredSet.size());
        if (maxSounding < filters.minSoundingStrings || maxSounding < requiredCount ||
            (filters.mutedStrings == TriStatePolicy::Forbid && maxSounding < stringCount)) {
            issues.push_back(FilterValidationIssue{
                .code = "max-sounding-conflict",
                .message = std::format("Maximum {} sounding strings conflicts with min sounding, "
                                       "required strings, or muted policy.",
                                       maxSounding),
            });
        }
    }

    if (filters.mutedStrings == TriStatePolicy::Require && stringCount >= 1 &&
        filters.maxSoundingStrings.value_or(stringCount) == stringCount &&
        filters.minSoundingStrings == stringCount && filters.forcedMutedStrings.empty()) {
        issues.push_back(FilterValidationIssue{
            .code = "require-muted-conflict",
            .message = "Requiring muted strings conflicts with requiring all strings to sound.",
        });
    }

    if (filters.requiredInversion &&
        (*filters.requiredInversion < 0 || *filters.requiredInversion > 3)) {
        issues.push_back(FilterValidationIssue{
            .code = "invalid-inversion",
            .message =
                std::format("Inversion {} must be between 0 and 3.", *filters.requiredInversion),
        });
    }

    return issues;
}

std::vector<ActiveFilterSummary> activeChordFilters(const ChordShapeFilters& filters,
                                                    int stringCount, int capo,
                                                    int maxPhysicalFret) {
    const ChordShapeFilters clipped =
        clipFiltersToNeck(filters, stringCount, capo, maxPhysicalFret);
    const int availableFrets = neckAvailableFrets(capo, maxPhysicalFret);
    std::vector<ActiveFilterSummary> active;

    if (clipped.minFret > 0 || clipped.maxFret < availableFrets) {
        active.push_back(ActiveFilterSummary{
            .filter = "fret-window",
            .label = std::format("Frets {}–{}", clipped.minFret, clipped.maxFret),
            .foldedOnly = false,
        });
    }
    if (clipped.barres != TriStatePolicy::Allow) {
        active.push_back(ActiveFilterSummary{
            .filter = "barres",
            .label = clipped.barres == TriStatePolicy::Forbid ? "No barres" : "Barre required",
            .foldedOnly = false,
        });
    }
    if (clipped.maxSpan < 4) {
        active.push_back(ActiveFilterSummary{
            .filter = "hand-span",
            .label = std::format("Span <= {} frets", clipped.maxSpan),
            .foldedOnly = true,
        });
    }
    if (clipped.maxFingers < 4) {
        active.push_back(ActiveFilterSummary{
            .filter = "max-fingers",
            .label = std::format("At most {} fingers", clipped.maxFingers),
            .foldedOnly = true,
        });
    }
    if (clipped.openStrings != TriStatePolicy::Allow) {
        active.push_back(ActiveFilterSummary{
            .filter = "open-strings",
            .label = clipped.openStrings == TriStatePolicy::Require ? "Open strings required"
                                                                    : "No open strings",
            .foldedOnly = true,
        });
    }
    if (clipped.mutedStrings != TriStatePolicy::Allow) {
        active.push_back(ActiveFilterSummary{
            .filter = "muted-strings",
            .label = clipped.mutedStrings == TriStatePolicy::Require ? "Muted strings required"
                                                                     : "No muted strings",
            .foldedOnly = true,
        });
    }
    if (!clipped.forcedMutedStrings.empty()) {
        active.push_back(ActiveFilterSummary{
            .filter = "forced-muted",
            .label = std::format("Mute strings {}", joinInts(clipped.forcedMutedStrings)),
            .foldedOnly = true,
        });
    }
    if (!clipped.requiredStrings.empty()) {
        active.push_back(ActiveFilterSummary{
            .filter = "required-strings",
            .label = std::format("Require strings {}", joinInts(clipped.requiredStrings)),
            .foldedOnly = true,
        });
    }
    if (clipped.minSoundingStrings > 1 ||
        (clipped.maxSoundingStrings && *clipped.maxSoundingStrings < stringCount)) {
        const std::string maxStr = clipped.maxSoundingStrings
                                       ? std::to_string(*clipped.maxSoundingStrings)
                                       : std::to_string(stringCount);
        active.push_back(ActiveFilterSummary{
            .filter = "sounding-count",
            .label = std::format("{}–{} sounding strings", clipped.minSoundingStrings, maxStr),
            .foldedOnly = true,
        });
    }
    if (clipped.requireBass || clipped.requireEssentialTones) {
        std::string label;
        if (clipped.requireBass && clipped.requireEssentialTones) {
            label = "Bass and essential tones";
        } else if (clipped.requireBass) {
            label = "Required bass";
        } else {
            label = "Essential tones";
        }
        active.push_back(ActiveFilterSummary{
            .filter = "harmony",
            .label = std::move(label),
            .foldedOnly = false,
        });
    }
    if (clipped.requiredInversion) {
        active.push_back(ActiveFilterSummary{
            .filter = "inversion",
            .label = std::format("Inversion {}", *clipped.requiredInversion),
            .foldedOnly = true,
        });
    }
    if (!clipped.allowedOmissions.empty()) {
        active.push_back(ActiveFilterSummary{
            .filter = "omissions",
            .label = std::format("Allow omitting {}", joinInts(clipped.allowedOmissions)),
            .foldedOnly = true,
        });
    }

    return active;
}

} // namespace ghostnote::core
