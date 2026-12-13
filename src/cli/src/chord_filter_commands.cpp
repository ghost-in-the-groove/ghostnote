// SPDX-License-Identifier: AGPL-3.0-or-later
// Inspect and validate playable chord shape filters (Milestone 9E, CH-04).
#include <ghostnote/core/chord_filters.hpp>
#include <ghostnote/core/names.hpp>

#include "common.hpp"
#include <CLI/CLI.hpp>

#include <cstddef>
#include <format>
#include <iostream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::cli {

namespace {

struct FilterOptions {
    std::string preset = "intermediate";
    int strings = 6;
    int capo = 0;
    int maxPhysicalFret = 24;
    std::optional<int> minFret;
    std::optional<int> maxFret;
    std::optional<int> maxSpan;
    std::optional<int> maxFingers;
    std::optional<std::string> barres;
    std::optional<std::string> openStrings;
    std::optional<std::string> mutedStrings;
    std::vector<int> muteStrings;
    std::vector<int> requireStrings;
    std::optional<int> minSounding;
    std::optional<int> maxSounding;
    bool noRequireBass = false;
    bool noRequireEssential = false;
    std::optional<int> inversion;
    std::vector<int> allowOmit;
};

void writeIntArray(JsonWriter& out, const std::vector<int>& values) {
    out.beginArray();
    for (int value : values) {
        out.integer(value);
    }
    out.endArray();
}

void writeFiltersObject(JsonWriter& out, const core::ChordShapeFilters& filters) {
    out.beginObject()
        .field("preset", core::nameOf(filters.preset))
        .field("minFret", filters.minFret)
        .field("maxFret", filters.maxFret)
        .field("maxSpan", filters.maxSpan)
        .field("maxFingers", filters.maxFingers)
        .field("barres", core::nameOf(filters.barres))
        .field("openStrings", core::nameOf(filters.openStrings))
        .field("mutedStrings", core::nameOf(filters.mutedStrings))
        .key("forcedMutedStrings");
    writeIntArray(out, filters.forcedMutedStrings);
    out.key("requiredStrings");
    writeIntArray(out, filters.requiredStrings);
    out.field("minSoundingStrings", filters.minSoundingStrings).key("maxSoundingStrings");
    if (filters.maxSoundingStrings) {
        out.integer(*filters.maxSoundingStrings);
    } else {
        out.null();
    }
    out.field("requireBass", filters.requireBass).key("requiredInversion");
    if (filters.requiredInversion) {
        out.integer(*filters.requiredInversion);
    } else {
        out.null();
    }
    out.field("requireEssentialTones", filters.requireEssentialTones).key("allowedOmissions");
    writeIntArray(out, filters.allowedOmissions);
    out.endObject();
}

int runChordFilters(bool json, const FilterOptions& options) {
    const auto parsedPreset = core::parseName<core::ChordDifficulty>(options.preset);
    if (!parsedPreset) {
        return usageError(std::format("unknown preset: {}", options.preset));
    }

    core::ChordShapeFilters filters = core::chordFilterPreset(*parsedPreset);
    bool overridden = false;

    if (options.minFret) {
        filters.minFret = *options.minFret;
        overridden = true;
    }
    if (options.maxFret) {
        filters.maxFret = *options.maxFret;
        overridden = true;
    }
    if (options.maxSpan) {
        filters.maxSpan = *options.maxSpan;
        overridden = true;
    }
    if (options.maxFingers) {
        filters.maxFingers = *options.maxFingers;
        overridden = true;
    }
    if (options.barres) {
        const auto policy = core::parseName<core::TriStatePolicy>(*options.barres);
        if (!policy) {
            return usageError(std::format("unknown --barres policy: {}", *options.barres));
        }
        filters.barres = *policy;
        overridden = true;
    }
    if (options.openStrings) {
        const auto policy = core::parseName<core::TriStatePolicy>(*options.openStrings);
        if (!policy) {
            return usageError(std::format("unknown --open policy: {}", *options.openStrings));
        }
        filters.openStrings = *policy;
        overridden = true;
    }
    if (options.mutedStrings) {
        const auto policy = core::parseName<core::TriStatePolicy>(*options.mutedStrings);
        if (!policy) {
            return usageError(std::format("unknown --muted policy: {}", *options.mutedStrings));
        }
        filters.mutedStrings = *policy;
        overridden = true;
    }
    if (!options.muteStrings.empty()) {
        filters.forcedMutedStrings = options.muteStrings;
        overridden = true;
    }
    if (!options.requireStrings.empty()) {
        filters.requiredStrings = options.requireStrings;
        overridden = true;
    }
    if (options.minSounding) {
        filters.minSoundingStrings = *options.minSounding;
        overridden = true;
    }
    if (options.maxSounding) {
        filters.maxSoundingStrings = *options.maxSounding;
        overridden = true;
    }
    if (options.noRequireBass) {
        filters.requireBass = false;
        overridden = true;
    }
    if (options.noRequireEssential) {
        filters.requireEssentialTones = false;
        overridden = true;
    }
    if (options.inversion) {
        filters.requiredInversion = *options.inversion;
        overridden = true;
    }
    if (!options.allowOmit.empty()) {
        filters.allowedOmissions = options.allowOmit;
        overridden = true;
    }
    if (overridden) {
        filters.preset = core::ChordDifficulty::Custom;
    }

    const core::ChordShapeFilters clipped =
        core::clipFiltersToNeck(filters, options.strings, options.capo, options.maxPhysicalFret);
    const std::vector<core::FilterValidationIssue> issues =
        core::validateChordFilters(clipped, options.strings, options.capo, options.maxPhysicalFret);
    const std::vector<core::ActiveFilterSummary> active =
        core::activeChordFilters(clipped, options.strings, options.capo, options.maxPhysicalFret);
    const bool valid = issues.empty();

    if (json) {
        JsonWriter out;
        out.beginObject().field("valid", valid).key("issues").beginArray();
        for (const core::FilterValidationIssue& issue : issues) {
            out.beginObject().field("code", issue.code).field("message", issue.message).endObject();
        }
        out.endArray().key("clipped");
        writeFiltersObject(out, clipped);
        out.key("activeFilters").beginArray();
        for (const core::ActiveFilterSummary& summary : active) {
            out.beginObject()
                .field("filter", summary.filter)
                .field("label", summary.label)
                .field("foldedOnly", summary.foldedOnly)
                .endObject();
        }
        out.endArray().endObject();
        std::cout << out.text() << '\n';
    } else {
        std::cout << std::format(
            "preset {}  frets {}..{}  span {}  fingers {}  barres {}  valid {}\n",
            core::nameOf(clipped.preset), clipped.minFret, clipped.maxFret, clipped.maxSpan,
            clipped.maxFingers, core::nameOf(clipped.barres), valid ? "yes" : "no");
        for (const core::ActiveFilterSummary& summary : active) {
            std::cout << std::format("  active: {}{}\n", summary.label,
                                     summary.foldedOnly ? " [folded]" : "");
        }
        for (const core::FilterValidationIssue& issue : issues) {
            std::cout << std::format("  issue [{}]: {}\n", issue.code, issue.message);
        }
    }
    return kExitOk;
}

} // namespace

void registerChordFilterCommands(CLI::App& app, Context& context) {
    auto options = std::make_shared<FilterOptions>();
    auto* cmd = app.add_subcommand("chord-filters", "Inspect and validate chord shape filters");
    cmd->preparse_callback([cmd, options, attached = std::make_shared<bool>(false)](std::size_t) {
        if (*attached) {
            return;
        }
        *attached = true;
        cmd->add_option("--preset", options->preset,
                        "Difficulty preset: beginner, intermediate, advanced, custom");
        cmd->add_option("--strings", options->strings, "Instrument string count (default 6)");
        cmd->add_option("--capo", options->capo, "Capo fret (default 0)");
        cmd->add_option("--max-physical-fret", options->maxPhysicalFret,
                        "Highest physical fret on the neck (default 24)");
        cmd->add_option("--min-fret", options->minFret, "Inclusive minimum fret above capo");
        cmd->add_option("--max-fret", options->maxFret, "Inclusive maximum fret above capo");
        cmd->add_option("--max-span", options->maxSpan, "Maximum stopped fret span");
        cmd->add_option("--max-fingers", options->maxFingers, "Maximum fingers (1..4)");
        cmd->add_option("--barres", options->barres, "Barre policy: allow, require, forbid");
        cmd->add_option("--open", options->openStrings,
                        "Open strings policy: allow, require, forbid");
        cmd->add_option("--muted", options->mutedStrings,
                        "Muted strings policy: allow, require, forbid");
        cmd->add_option("--mute-string", options->muteStrings, "Force a 1-based string muted");
        cmd->add_option("--require-string", options->requireStrings, "Require a 1-based string");
        cmd->add_option("--min-sounding", options->minSounding, "Minimum sounding strings");
        cmd->add_option("--max-sounding", options->maxSounding, "Maximum sounding strings");
        cmd->add_flag("--no-require-bass", options->noRequireBass, "Allow omitting the chord bass");
        cmd->add_flag("--no-require-essential", options->noRequireEssential,
                      "Allow omitting essential chord tones");
        cmd->add_option("--inversion", options->inversion, "Required inversion (0..3)");
        cmd->add_option("--allow-omit", options->allowOmit, "Allowed omitted chord degree");
    });
    cmd->callback(
        [&context, options] { context.exitCode = runChordFilters(context.json, *options); });
}

} // namespace ghostnote::cli
