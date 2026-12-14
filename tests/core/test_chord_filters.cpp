// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_filters.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <string_view>
#include <vector>

namespace {

using ghostnote::core::activeChordFilters;
using ghostnote::core::ActiveFilterSummary;
using ghostnote::core::ChordDifficulty;
using ghostnote::core::chordFilterPreset;
using ghostnote::core::ChordShapeFilters;
using ghostnote::core::clipFiltersToNeck;
using ghostnote::core::FilterValidationIssue;
using ghostnote::core::TriStatePolicy;
using ghostnote::core::validateChordFilters;

bool hasIssue(const std::vector<FilterValidationIssue>& issues, std::string_view code) {
    return std::ranges::any_of(issues, [code](const auto& issue) { return issue.code == code; });
}

bool hasActive(const std::vector<ActiveFilterSummary>& active, std::string_view filter,
               bool foldedOnly) {
    return std::ranges::any_of(active, [filter, foldedOnly](const auto& summary) {
        return summary.filter == filter && summary.foldedOnly == foldedOnly;
    });
}

} // namespace

TEST_CASE("Chord filter presets expand into editable constraints", "[core][chord]") {
    const ChordShapeFilters beginner = chordFilterPreset(ChordDifficulty::Beginner);
    CHECK(beginner.preset == ChordDifficulty::Beginner);
    CHECK(beginner.minFret == 0);
    CHECK(beginner.maxFret == 4);
    CHECK(beginner.maxSpan == 3);
    CHECK(beginner.maxFingers == 3);
    CHECK(beginner.barres == TriStatePolicy::Forbid);
    CHECK(validateChordFilters(beginner, 6).empty());

    ChordShapeFilters editable = beginner;
    editable.barres = TriStatePolicy::Allow;
    editable.maxSpan = 4;
    editable.preset = ChordDifficulty::Custom;
    CHECK(editable.maxFret == 4);
    CHECK(validateChordFilters(editable, 6).empty());

    const ChordShapeFilters intermediate = chordFilterPreset(ChordDifficulty::Intermediate);
    CHECK(intermediate.maxFret == 12);
    CHECK(intermediate.maxSpan == 4);
    CHECK(intermediate.maxFingers == 4);
    CHECK(intermediate.barres == TriStatePolicy::Allow);
    CHECK(validateChordFilters(intermediate, 6).empty());

    const ChordShapeFilters advanced = chordFilterPreset(ChordDifficulty::Advanced);
    CHECK(advanced.maxFret == 15);
    CHECK(advanced.maxSpan == 5);
    CHECK(advanced.allowedOmissions == std::vector<int>{5, 9, 11});
    CHECK(validateChordFilters(advanced, 6).empty());
}

TEST_CASE("Chord filters clip fret window to actual neck above capo", "[core][chord]") {
    ChordShapeFilters filters = chordFilterPreset(ChordDifficulty::Advanced);
    filters.minFret = 2;
    filters.maxSoundingStrings = 8;

    const ChordShapeFilters clipped = clipFiltersToNeck(filters, 6, 5, 14);
    CHECK(clipped.minFret == 2);
    CHECK(clipped.maxFret == 9); // 14 physical - 5 capo = 9
    CHECK(clipped.maxSoundingStrings == 6);
    CHECK(validateChordFilters(clipped, 6, 5, 14).empty());
}

TEST_CASE("Chord filters validate contradictory combinations before searching", "[core][chord]") {
    {
        ChordShapeFilters bad = chordFilterPreset(ChordDifficulty::Intermediate);
        bad.minFret = 7;
        bad.maxFret = 4;
        CHECK(hasIssue(validateChordFilters(bad, 6), "invalid-fret-window"));
    }
    {
        ChordShapeFilters bad = chordFilterPreset(ChordDifficulty::Intermediate);
        bad.minFret = 12;
        bad.maxFret = 14;
        CHECK(hasIssue(validateChordFilters(bad, 6, 5, 14), "fret-window-past-neck"));
    }
    {
        ChordShapeFilters bad = chordFilterPreset(ChordDifficulty::Intermediate);
        bad.barres = TriStatePolicy::Require;
        bad.maxFret = 0;
        CHECK(hasIssue(validateChordFilters(bad, 6), "impossible-barre"));
    }
    {
        ChordShapeFilters bad = chordFilterPreset(ChordDifficulty::Intermediate);
        bad.openStrings = TriStatePolicy::Forbid;
        bad.maxFret = 0;
        CHECK(hasIssue(validateChordFilters(bad, 6), "no-playable-frets"));
    }
    {
        ChordShapeFilters bad = chordFilterPreset(ChordDifficulty::Intermediate);
        bad.mutedStrings = TriStatePolicy::Forbid;
        bad.forcedMutedStrings = {6};
        CHECK(hasIssue(validateChordFilters(bad, 6), "muted-conflict"));
    }
    {
        ChordShapeFilters bad = chordFilterPreset(ChordDifficulty::Intermediate);
        bad.requiredStrings = {6, 1};
        bad.forcedMutedStrings = {6};
        CHECK(hasIssue(validateChordFilters(bad, 6), "string-required-and-muted"));
    }
    {
        ChordShapeFilters bad = chordFilterPreset(ChordDifficulty::Intermediate);
        bad.forcedMutedStrings = {5, 6};
        bad.minSoundingStrings = 5;
        CHECK(hasIssue(validateChordFilters(bad, 6), "min-sounding-impossible"));
    }
    {
        ChordShapeFilters bad = chordFilterPreset(ChordDifficulty::Intermediate);
        bad.requiredStrings = {1, 2, 3, 4};
        bad.maxSoundingStrings = 3;
        CHECK(hasIssue(validateChordFilters(bad, 6), "max-sounding-conflict"));
    }
    {
        ChordShapeFilters bad = chordFilterPreset(ChordDifficulty::Intermediate);
        bad.requiredStrings = {7};
        CHECK(hasIssue(validateChordFilters(bad, 6), "string-out-of-range"));
    }
    {
        ChordShapeFilters bad = chordFilterPreset(ChordDifficulty::Intermediate);
        bad.requiredInversion = 4;
        CHECK(hasIssue(validateChordFilters(bad, 6), "invalid-inversion"));
    }
    {
        ChordShapeFilters bad = chordFilterPreset(ChordDifficulty::Intermediate);
        bad.mutedStrings = TriStatePolicy::Require;
        bad.minSoundingStrings = 6;
        CHECK(hasIssue(validateChordFilters(bad, 6), "require-muted-conflict"));
    }
}

TEST_CASE("Chord filters summarize active and folded restrictions", "[core][chord]") {
    ChordShapeFilters filters = chordFilterPreset(ChordDifficulty::Beginner);
    filters.openStrings = TriStatePolicy::Require;
    filters.mutedStrings = TriStatePolicy::Forbid;
    filters.requiredStrings = {4, 3, 2};
    filters.maxSoundingStrings = 5;
    filters.requiredInversion = 1;

    const auto active = activeChordFilters(filters, 6, 0, 24);
    CHECK(hasActive(active, "fret-window", false));
    CHECK(hasActive(active, "barres", false));
    CHECK(hasActive(active, "harmony", false));
    CHECK(hasActive(active, "hand-span", true));
    CHECK(hasActive(active, "max-fingers", true));
    CHECK(hasActive(active, "open-strings", true));
    CHECK(hasActive(active, "muted-strings", true));
    CHECK(hasActive(active, "required-strings", true));
    CHECK(hasActive(active, "sounding-count", true));
    CHECK(hasActive(active, "inversion", true));
    CHECK(hasActive(active, "omissions", true));
}
