// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chord_search_commands.hpp"

#include <ghostnote/core/chord_browser.hpp>
#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/chord_filters.hpp>
#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/chord_instrument.hpp>
#include <ghostnote/core/chord_rank.hpp>
#include <ghostnote/core/chord_search.hpp>
#include <ghostnote/core/names.hpp>

#include "common.hpp"

#include <format>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::cli {

namespace {

void writeCandidateBodyJson(JsonWriter& out, const core::ChordSearchCandidate& cand) {
    out.field("shape", cand.shapeText)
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
    out.endArray();
}

void writeSearchHeaderJson(JsonWriter& out, const std::string& chordName,
                           const core::Tuning& tuning, int capo,
                           const std::vector<int>& reservedStrings, core::ChordSearchStatus status,
                           std::size_t pageOffset, std::size_t pageSize, std::size_t totalRetained,
                           std::size_t nextPageOffset, bool hasMore, const std::string& limitation,
                           const core::ChordSearchStats& stats,
                           const std::vector<core::FilterValidationIssue>& filterIssues) {
    out.field("mode", "search")
        .field("chord", chordName)
        .field("tuning", tuning.toString())
        .field("capo", capo)
        .key("reservedStrings")
        .beginArray();
    for (const int string : reservedStrings) {
        out.integer(string);
    }
    out.endArray()
        .field("status", core::nameOf(status))
        .field("pageOffset", pageOffset)
        .field("pageSize", pageSize)
        .field("totalRetained", totalRetained)
        .field("nextPageOffset", nextPageOffset)
        .field("hasMore", hasMore)
        .field("limitation", limitation)
        .key("stats")
        .beginObject()
        .field("visitedNodes", stats.visitedNodes)
        .field("prunedByMissingTones", stats.prunedByMissingTones)
        .field("prunedByBass", stats.prunedByBass)
        .field("prunedBySpan", stats.prunedBySpan)
        .field("prunedByStringCount", stats.prunedByStringCount)
        .field("rejectedByFingering", stats.rejectedByFingering)
        .field("duplicatesSkipped", stats.duplicatesSkipped)
        .field("totalRetained", stats.totalRetained)
        .field("estimatedBytes", stats.estimatedBytes)
        .field("workLimitHit", stats.workLimitHit)
        .field("candidateLimitHit", stats.candidateLimitHit)
        .endObject()
        .key("filterIssues")
        .beginArray();
    for (const core::FilterValidationIssue& issue : filterIssues) {
        out.beginObject().field("code", issue.code).field("message", issue.message).endObject();
    }
    out.endArray();
}

void writeSearchJson(const std::string& chordName, const core::Tuning& tuning, int capo,
                     const std::vector<int>& reservedStrings, const core::ChordSearchPage& page) {
    JsonWriter out;
    out.beginObject();
    writeSearchHeaderJson(out, chordName, tuning, capo, reservedStrings, page.status,
                          page.pageOffset, page.pageSize, page.totalRetained, page.nextPageOffset,
                          page.hasMore, page.limitation, page.stats, page.filterIssues);
    out.key("candidates").beginArray();
    for (const core::ChordSearchCandidate& cand : page.candidates) {
        out.beginObject();
        writeCandidateBodyJson(out, cand);
        out.endObject();
    }
    out.endArray().endObject();
    std::cout << out.text() << '\n';
}

void writeRankedSearchJson(const std::string& chordName, const core::Tuning& tuning, int capo,
                           const std::vector<int>& reservedStrings,
                           const core::RankedChordSearchPage& page) {
    JsonWriter out;
    out.beginObject();
    writeSearchHeaderJson(out, chordName, tuning, capo, reservedStrings, page.status,
                          page.pageOffset, page.pageSize, page.totalRetained, page.nextPageOffset,
                          page.hasMore, page.limitation, page.stats, page.filterIssues);
    out.field("rankingPreference", core::nameOf(page.preference))
        .field("suggestionReason", page.suggestionReason)
        .key("candidates")
        .beginArray();
    for (const core::RankedChordCandidate& ranked : page.candidates) {
        out.beginObject();
        out.field("rank", ranked.rank);
        writeCandidateBodyJson(out, ranked.candidate);
        out.field("totalPenalty", ranked.score.totalPenalty)
            .field("playabilityPenalty", ranked.score.playabilityPenalty)
            .field("movementPenalty", ranked.score.movementPenalty)
            .field("skippedStrings", ranked.score.metrics.skippedStrings)
            .field("handShiftFromPrevious", ranked.score.metrics.handShiftFromPrevious)
            .field("handShiftToNext", ranked.score.metrics.handShiftToNext)
            .field("summary", ranked.score.summary)
            .key("reasons")
            .beginArray();
        for (const std::string& reason : ranked.score.reasons) {
            out.string(reason);
        }
        out.endArray().endObject();
    }
    out.endArray().endObject();
    std::cout << out.text() << '\n';
}

} // namespace

std::expected<core::Song, int> openChordSong(const ChordOptions& options) {
    auto song = openSong(options.songFile);
    if (!song) {
        return std::unexpected(fail(song.error()));
    }
    const auto outside = [](std::string_view what, std::size_t asked, std::size_t count) {
        return std::unexpected(
            usageError(std::format("{} {} out of range (1..{})", what, asked, count)));
    };
    if (options.track < 1 || options.track > song->trackCount()) {
        return outside("track", options.track, song->trackCount());
    }
    const std::size_t staves = song->track(options.track - 1).staffCount();
    if (options.staff < 1 || options.staff > staves) {
        return outside("staff", options.staff, staves);
    }
    if (options.measure < 1 || options.measure > song->measureCount()) {
        return outside("measure", options.measure, song->measureCount());
    }
    return std::move(*song);
}

int runChordSearch(bool json, const ChordOptions& options) {
    if (!options.hasName) {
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
    const std::optional<core::ChordAnalysis> chord = core::describeChordName(options.name);
    if (!chord) {
        return usageError(std::format("unrecognised chord symbol: {}", options.name));
    }
    const std::optional<core::ChordDifficulty> difficulty =
        core::parseName<core::ChordDifficulty>(options.preset);
    if (!difficulty) {
        return usageError(std::format("unknown filter preset: {}", options.preset));
    }

    if (options.songFile.empty() && options.beat) {
        return usageError("--beat needs --song");
    }
    core::Tuning tuning = core::Tuning::standardGuitar();
    int capo = 0;
    std::vector<int> reservedStrings;
    core::SpellingPreference spelling = core::SpellingPreference::Sharps;
    if (!options.songFile.empty()) {
        const auto song = openChordSong(options);
        if (!song) {
            return song.error();
        }
        if (options.voice < 1 || options.voice > core::Measure::kMaxVoices) {
            return usageError(std::format("voice {} out of range (1..{})", options.voice,
                                          core::Measure::kMaxVoices));
        }
        if (options.beat && *options.beat < 1) {
            return usageError("--beat must be >= 1");
        }
        // The same place the app's chord search reads: the strings other voices
        // hold at the beat and the spelling of the key signature.
        const core::ChordSearchPlace place =
            core::chordSearchPlaceAt(*song,
                                     core::Caret{.track = options.track - 1,
                                                 .staff = options.staff - 1,
                                                 .measure = options.measure - 1,
                                                 .voice = options.voice - 1,
                                                 .beat = options.beat.value_or(1) - 1},
                                     options.maxFret);
        const core::ResolvedInstrument& resolved = place.instrument;
        reservedStrings = place.reservedStrings;
        spelling = place.spelling;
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
        if (filters.minFret > filters.maxFret) { // past the preset's frets: up the neck
            filters.maxFret = options.maxFret;
        }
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
        .reservedStrings = reservedStrings,
        .spelling = spelling,
        .bounds =
            core::ChordSearchBounds{
                .maxVisitedNodes = options.maxNodes,
                .maxRetainedCandidates = options.maxCandidates,
                .pageSize = options.pageSize,
            },
    };

    const bool useRanking =
        !options.rankPreference.empty() || !options.prevShape.empty() || !options.nextShape.empty();
    if (useRanking) {
        core::ChordRankContext rankContext;
        if (!options.rankPreference.empty()) {
            const std::optional<core::ChordRankingPreference> parsedPref =
                core::parseName<core::ChordRankingPreference>(options.rankPreference);
            if (!parsedPref) {
                return usageError(
                    std::format("unknown ranking preference: {}", options.rankPreference));
            }
            rankContext.preference = *parsedPref;
        }
        if (!options.prevShape.empty()) {
            const std::optional<std::vector<int>> parsed =
                core::parseFretShape(options.prevShape, tuning.stringCount());
            if (!parsed) {
                return usageError(std::format("invalid --prev-shape: {}", options.prevShape));
            }
            rankContext.previousFrets = *parsed;
        }
        if (!options.nextShape.empty()) {
            const std::optional<std::vector<int>> parsed =
                core::parseFretShape(options.nextShape, tuning.stringCount());
            if (!parsed) {
                return usageError(std::format("invalid --next-shape: {}", options.nextShape));
            }
            rankContext.nextFrets = *parsed;
        }

        const core::RankedChordSearchPage rankedPage =
            core::searchAndRankChordShapes(request, rankContext, options.pageOffset);
        if (json) {
            writeRankedSearchJson(chord->canonicalName, tuning, capo, reservedStrings, rankedPage);
        } else {
            std::cout << std::format(
                "chord {}  status {}  rank {}  retained {}  page {}..{}  visited {}\n",
                chord->canonicalName, core::nameOf(rankedPage.status),
                core::nameOf(rankedPage.preference), rankedPage.totalRetained,
                rankedPage.pageOffset, rankedPage.nextPageOffset, rankedPage.stats.visitedNodes);
            if (!rankedPage.suggestionReason.empty()) {
                std::cout << std::format("suggestion: {}\n", rankedPage.suggestionReason);
            }
            for (const core::RankedChordCandidate& ranked : rankedPage.candidates) {
                std::cout << std::format("  #{} {}  fingers={}  span={}  penalty={}  {}\n",
                                         ranked.rank, ranked.candidate.shapeText,
                                         ranked.candidate.fingering.fingersUsed,
                                         ranked.candidate.fingering.stoppedSpan,
                                         ranked.score.totalPenalty, ranked.score.summary);
            }
            if (rankedPage.hasMore) {
                std::cout << std::format("more available: --from {}\n", rankedPage.nextPageOffset);
            }
        }
        return kExitOk;
    }

    const core::ChordSearchPage page = core::searchChordShapes(request, options.pageOffset);

    if (json) {
        writeSearchJson(chord->canonicalName, tuning, capo, reservedStrings, page);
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
