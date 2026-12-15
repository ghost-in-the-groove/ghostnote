// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chord_search_commands.hpp"

#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/chord_filters.hpp>
#include <ghostnote/core/chord_instrument.hpp>
#include <ghostnote/core/chord_search.hpp>
#include <ghostnote/core/names.hpp>

#include "common.hpp"

#include <format>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>

namespace ghostnote::cli {

namespace {

void writeSearchJson(const std::string& chordName, const core::Tuning& tuning, int capo,
                     const core::ChordSearchPage& page) {
    JsonWriter out;
    out.beginObject()
        .field("mode", "search")
        .field("chord", chordName)
        .field("tuning", tuning.toString())
        .field("capo", capo)
        .field("status", core::nameOf(page.status))
        .field("pageOffset", page.pageOffset)
        .field("pageSize", page.pageSize)
        .field("totalRetained", page.totalRetained)
        .field("nextPageOffset", page.nextPageOffset)
        .field("hasMore", page.hasMore)
        .field("limitation", page.limitation)
        .key("stats")
        .beginObject()
        .field("visitedNodes", page.stats.visitedNodes)
        .field("prunedByMissingTones", page.stats.prunedByMissingTones)
        .field("prunedByBass", page.stats.prunedByBass)
        .field("prunedBySpan", page.stats.prunedBySpan)
        .field("prunedByStringCount", page.stats.prunedByStringCount)
        .field("rejectedByFingering", page.stats.rejectedByFingering)
        .field("duplicatesSkipped", page.stats.duplicatesSkipped)
        .field("totalRetained", page.stats.totalRetained)
        .field("estimatedBytes", page.stats.estimatedBytes)
        .field("workLimitHit", page.stats.workLimitHit)
        .field("candidateLimitHit", page.stats.candidateLimitHit)
        .endObject()
        .key("filterIssues")
        .beginArray();
    for (const core::FilterValidationIssue& issue : page.filterIssues) {
        out.beginObject().field("code", issue.code).field("message", issue.message).endObject();
    }
    out.endArray().key("candidates").beginArray();
    for (const core::ChordSearchCandidate& cand : page.candidates) {
        out.beginObject()
            .field("shape", cand.shapeText)
            .field("lowestFret", cand.lowestFret)
            .field("highestFret", cand.highestFret)
            .field("soundingStrings", cand.soundingStrings)
            .field("openStrings", cand.openStrings)
            .field("mutedStrings", cand.mutedStrings)
            .key("lowestSoundingMidi");
        if (cand.lowestSoundingMidi) {
            out.integer(*cand.lowestSoundingMidi);
        } else {
            out.null();
        }
        out.field("fingersUsed", cand.fingering.fingersUsed)
            .field("stoppedSpan", cand.fingering.stoppedSpan)
            .key("relativeFrets")
            .beginArray();
        for (const int fret : cand.relativeFrets) {
            out.integer(fret);
        }
        out.endArray().key("barres").beginArray();
        for (const core::BarreSpan& barre : cand.fingering.barres) {
            out.beginObject()
                .field("finger", barre.finger)
                .field("fret", barre.fret)
                .field("highString", barre.highString)
                .field("lowString", barre.lowString)
                .endObject();
        }
        out.endArray().key("strings").beginArray();
        for (const core::StringFingering& str : cand.fingering.strings) {
            out.beginObject()
                .field("string", str.string)
                .field("fret", str.fret)
                .field("finger", str.finger)
                .key("midi");
            if (str.midi) {
                out.integer(*str.midi);
            } else {
                out.null();
            }
            out.key("pitch");
            if (str.pitch) {
                out.string(str.pitch->toString());
            } else {
                out.null();
            }
            out.endObject();
        }
        out.endArray().endObject();
    }
    out.endArray().endObject();
    std::cout << out.text() << '\n';
}

} // namespace

int runChordSearch(bool json, const ChordSearchCliOptions& options) {
    if (!options.hasChordName) {
        return usageError(Failure{
            .message = "--search requires a chord symbol",
            .hint = "pass a chord symbol such as `ghostnote-cli chord Cmaj7 --search`",
        });
    }
    if (options.maxFret < 0) {
        return usageError("--max-fret must be non-negative");
    }
    if (options.pageSize == 0) {
        return usageError("--page-size must be at least 1");
    }
    const std::optional<core::ChordAnalysis> chord = core::describeChordName(options.chordName);
    if (!chord) {
        return usageError(std::format("unrecognised chord symbol: {}", options.chordName));
    }
    const std::optional<core::ChordDifficulty> difficulty =
        core::parseName<core::ChordDifficulty>(options.preset);
    if (!difficulty) {
        return usageError(std::format("unknown filter preset: {}", options.preset));
    }

    core::Tuning tuning = core::Tuning::standardGuitar();
    int capo = 0;
    if (!options.songFile.empty()) {
        const auto song = openSong(options.songFile);
        if (!song) {
            return fail(song.error());
        }
        if (options.track < 1 || options.track > song->trackCount()) {
            return usageError(
                std::format("track {} out of range (1..{})", options.track, song->trackCount()));
        }
        const core::Track& track = song->track(options.track - 1);
        if (options.staff < 1 || options.staff > track.staffCount()) {
            return usageError(
                std::format("staff {} out of range (1..{})", options.staff, track.staffCount()));
        }
        if (options.measure < 1 || options.measure > song->measureCount()) {
            return usageError(std::format("measure {} out of range (1..{})", options.measure,
                                          song->measureCount()));
        }
        const core::ResolvedInstrument resolved = core::resolveChordInstrument(
            *song, options.track - 1, options.measure - 1, options.staff - 1, options.maxFret);
        capo = resolved.capo;
        if (options.tuning.empty()) {
            if (!resolved.tuning) {
                return usageError("song track has no fretted tuning; pass --tuning explicitly");
            }
            tuning = *resolved.tuning;
        }
    }
    if (!options.tuning.empty()) {
        const auto parsedTuning = readTuning(options.tuning);
        if (!parsedTuning) {
            return usageError(parsedTuning.error());
        }
        tuning = *parsedTuning;
    }
    if (options.capo) {
        capo = *options.capo;
    }

    core::ChordShapeFilters filters = core::chordFilterPreset(*difficulty);
    filters.minSoundingStrings = std::min(filters.minSoundingStrings, tuning.stringCount());
    filters.maxFret = std::min(filters.maxFret, options.maxFret);
    if (options.minFret) {
        filters.minFret = *options.minFret;
        filters.preset = core::ChordDifficulty::Custom;
    }
    if (options.searchMaxFret) {
        filters.maxFret = *options.searchMaxFret;
        filters.preset = core::ChordDifficulty::Custom;
    }
    if (options.maxSpan) {
        filters.maxSpan = *options.maxSpan;
        filters.preset = core::ChordDifficulty::Custom;
    }
    if (options.maxFingers) {
        filters.maxFingers = *options.maxFingers;
        filters.preset = core::ChordDifficulty::Custom;
    }

    const core::ChordSearchRequest request{
        .chord = *chord,
        .tuning = tuning,
        .capo = capo,
        .maxPhysicalFret = options.maxFret,
        .filters = std::move(filters),
        .reservedStrings = {},
        .spelling =
            options.flats ? core::SpellingPreference::Flats : core::SpellingPreference::Sharps,
        .bounds =
            core::ChordSearchBounds{
                .maxVisitedNodes = options.maxNodes,
                .maxRetainedCandidates = options.maxCandidates,
                .pageSize = options.pageSize,
            },
    };
    const core::ChordSearchPage page = core::searchChordShapes(request, options.pageOffset);

    if (json) {
        writeSearchJson(chord->canonicalName, tuning, capo, page);
    } else {
        std::cout << std::format("chord {}  status {}  retained {}  page {}..{}  visited {}\n",
                                 chord->canonicalName, core::nameOf(page.status),
                                 page.totalRetained, page.pageOffset, page.nextPageOffset,
                                 page.stats.visitedNodes);
        for (const core::ChordSearchCandidate& cand : page.candidates) {
            std::cout << std::format("  {}  fingers={}  span={}\n", cand.shapeText,
                                     cand.fingering.fingersUsed, cand.fingering.stoppedSpan);
        }
        if (page.hasMore) {
            std::cout << std::format("more available: --from {}\n", page.nextPageOffset);
        }
    }
    return kExitOk;
}

} // namespace ghostnote::cli
