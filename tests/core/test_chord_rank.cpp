// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/chord_filters.hpp>
#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/chord_instrument.hpp>
#include <ghostnote/core/chord_rank.hpp>
#include <ghostnote/core/chord_search.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <optional>
#include <string_view>
#include <vector>

namespace {

using namespace ghostnote::core;

ChordSearchCandidate makeCandidate(const Tuning& tuning, std::string_view shapeText,
                                   const ChordAnalysis* chord = nullptr) {
    const std::optional<std::vector<int>> frets = parseFretShape(shapeText, tuning.stringCount());
    REQUIRE(frets.has_value());
    const FingeringValidation fingering = validateChordFingering(tuning, *frets, 0, {}, {}, chord);

    ChordSearchCandidate cand;
    cand.relativeFrets = *frets;
    cand.shapeText = formatFretShape(*frets);
    cand.fingering = fingering;

    int lowestStopped = 0;
    int highest = 0;
    std::optional<int> lowestMidi;
    for (const StringFingering& sf : fingering.strings) {
        if (sf.fret < 0) {
            ++cand.mutedStrings;
        } else {
            ++cand.soundingStrings;
            if (sf.fret == 0) {
                ++cand.openStrings;
            } else {
                lowestStopped = lowestStopped == 0 ? sf.fret : std::min(lowestStopped, sf.fret);
            }
            highest = std::max(highest, sf.fret);
            if (sf.midi) {
                lowestMidi = lowestMidi ? std::min(*lowestMidi, *sf.midi) : sf.midi;
            }
        }
    }
    cand.lowestFret = lowestStopped;
    cand.highestFret = highest;
    cand.lowestSoundingMidi = lowestMidi;
    return cand;
}

} // namespace

TEST_CASE("Chord ranking ignores unplayable shapes and never relaxes hard filters",
          "[core][chord][rank]") {
    const Tuning guitar = Tuning::standardGuitar();
    const ChordAnalysis cMajor = *describeChordName("C");

    const ChordSearchCandidate validOpen = makeCandidate(guitar, "x32010", &cMajor);
    ChordSearchCandidate unplayable = makeCandidate(guitar, "x32010", &cMajor);
    unplayable.fingering.playable = false;
    const ChordSearchCandidate impossibleSpan = makeCandidate(guitar, "x30019", &cMajor);

    const std::vector<RankedChordCandidate> filtered =
        rankChordShapes(std::array{unplayable, validOpen, impossibleSpan});
    REQUIRE(filtered.size() == 1);
    CHECK(filtered.front().rank == 1);
    CHECK(filtered.front().candidate.shapeText == "x32010");

    // Hard filter forbidding barres cannot be bypassed by minimal-movement preference
    // even when both neighbours sit in a barre zone.
    ChordShapeFilters noBarres = chordFilterPreset(ChordDifficulty::Advanced);
    noBarres.maxFret = 12;
    noBarres.barres = TriStatePolicy::Forbid;
    const ChordRankContext context{
        .preference = ChordRankingPreference::MinimalMovement,
        .previousFrets = parseFretShape("799777", 6),
        .nextFrets = parseFretShape("799777", 6),
    };
    const RankedChordSearchPage page = searchAndRankChordShapes(
        ChordSearchRequest{
            .chord = cMajor,
            .tuning = guitar,
            .maxPhysicalFret = 12,
            .filters = noBarres,
            .bounds = {.pageSize = 64},
        },
        context);
    REQUIRE(page.status == ChordSearchStatus::Complete);
    REQUIRE_FALSE(page.candidates.empty());
    for (const RankedChordCandidate& ranked : page.candidates) {
        CHECK(ranked.candidate.fingering.barres.empty());
        CHECK(ranked.score.metrics.barreCount == 0);
    }
}

TEST_CASE("Chord ranking scores playability factors and skipped strings in isolation",
          "[core][chord][rank]") {
    const Tuning guitar = Tuning::standardGuitar();
    const ChordAnalysis cMajor = *describeChordName("C");

    const ChordSearchCandidate openC = makeCandidate(guitar, "x32010", &cMajor);
    const ChordSearchCandidate skippedC = makeCandidate(guitar, "x3x010", &cMajor);
    const ChordSearchCandidate barreC = makeCandidate(guitar, "8-10-10-9-8-8", &cMajor);

    const ChordRankScore openScore = scoreChordShape(openC);
    const ChordRankScore skippedScore = scoreChordShape(skippedC);
    const ChordRankScore barreScore = scoreChordShape(barreC);

    CHECK(openScore.metrics.skippedStrings == 0);
    CHECK(skippedScore.metrics.skippedStrings == 1);
    CHECK(barreScore.metrics.barreCount == 1);
    CHECK(openScore.metrics.openStrings == 2);
    CHECK(barreScore.metrics.openStrings == 0);
    CHECK(openScore.totalPenalty < skippedScore.totalPenalty);
    CHECK(openScore.totalPenalty < barreScore.totalPenalty);

    const std::vector<RankedChordCandidate> ranked =
        rankChordShapes(std::array{barreC, skippedC, openC});
    REQUIRE(ranked.size() == 3);
    CHECK(ranked[0].candidate.shapeText == "x32010");
    CHECK(ranked[0].rank == 1);
    CHECK_FALSE(ranked[0].score.reasons.empty());
    CHECK(ranked[0].score.summary.starts_with("Suggested first:"));
}

TEST_CASE("Chord ranking balances passage movement and handles absent boundary neighbours",
          "[core][chord][rank]") {
    const Tuning guitar = Tuning::standardGuitar();
    const ChordAnalysis cMajor = *describeChordName("C");
    ChordShapeFilters filters = chordFilterPreset(ChordDifficulty::Advanced);
    filters.maxFret = 12;

    const std::optional<std::vector<int>> bMinorBarre = parseFretShape("799777", 6);
    const std::optional<std::vector<int>> allOpen = parseFretShape("000000", 6);
    REQUIRE(bMinorBarre.has_value());
    REQUIRE(allOpen.has_value());

    const ChordSearchRequest req{
        .chord = cMajor,
        .tuning = guitar,
        .maxPhysicalFret = 12,
        .filters = filters,
        .bounds = {.pageSize = 32},
    };
    ChordSearchCache cache;

    // Easy preference with high-neck neighbours keeps open C first.
    const RankedChordSearchPage easyPage =
        searchAndRankChordShapes(req,
                                 ChordRankContext{
                                     .preference = ChordRankingPreference::Easy,
                                     .previousFrets = bMinorBarre,
                                     .nextFrets = bMinorBarre,
                                 },
                                 0, &cache);
    REQUIRE(easyPage.status == ChordSearchStatus::Complete);
    REQUIRE_FALSE(easyPage.candidates.empty());
    CHECK(easyPage.candidates.front().candidate.shapeText == "x32010");
    CHECK_FALSE(easyPage.suggestionReason.empty());

    // MinimalMovement with both neighbours flips the order away from open position.
    const RankedChordSearchPage minimalBoth =
        searchAndRankChordShapes(req,
                                 ChordRankContext{
                                     .preference = ChordRankingPreference::MinimalMovement,
                                     .previousFrets = bMinorBarre,
                                     .nextFrets = bMinorBarre,
                                 },
                                 0, &cache);
    REQUIRE(minimalBoth.status == ChordSearchStatus::Complete);
    REQUIRE_FALSE(minimalBoth.candidates.empty());
    CHECK(minimalBoth.candidates.front().candidate.shapeText != "x32010");
    CHECK(minimalBoth.candidates.front().candidate.lowestFret >= 7);
    CHECK(minimalBoth.candidates.front().score.metrics.totalMovementFrets == 0);
    CHECK(minimalBoth.candidates.front().score.metrics.handShiftFromPrevious == 0);
    CHECK(minimalBoth.candidates.front().score.metrics.handShiftToNext == 0);

    // Absent next neighbour (end of passage) is safe.
    const RankedChordSearchPage endOnly =
        searchAndRankChordShapes(req,
                                 ChordRankContext{
                                     .preference = ChordRankingPreference::MinimalMovement,
                                     .previousFrets = bMinorBarre,
                                     .nextFrets = std::nullopt,
                                 },
                                 0, &cache);
    REQUIRE(endOnly.status == ChordSearchStatus::Complete);
    REQUIRE_FALSE(endOnly.candidates.empty());
    CHECK(endOnly.candidates.front().candidate.lowestFret >= 7);
    CHECK(endOnly.candidates.front().score.metrics.handShiftToNext == 0);

    // Absent previous neighbour (start of passage) is safe.
    const RankedChordSearchPage startOnly =
        searchAndRankChordShapes(req,
                                 ChordRankContext{
                                     .preference = ChordRankingPreference::MinimalMovement,
                                     .previousFrets = std::nullopt,
                                     .nextFrets = bMinorBarre,
                                 },
                                 0, &cache);
    REQUIRE(startOnly.status == ChordSearchStatus::Complete);
    REQUIRE_FALSE(startOnly.candidates.empty());
    CHECK(startOnly.candidates.front().candidate.lowestFret >= 7);
    CHECK(startOnly.candidates.front().score.metrics.handShiftFromPrevious == 0);

    // Open-only neighbour leaves the hand free (zero shift penalty).
    const ChordSearchCandidate openC = makeCandidate(guitar, "x32010", &cMajor);
    const ChordRankScore fromOpen = scoreChordShape(
        openC, ChordRankContext{.preference = ChordRankingPreference::MinimalMovement,
                                .previousFrets = allOpen});
    CHECK(fromOpen.metrics.handShiftFromPrevious == 0);
    CHECK(fromOpen.movementPenalty == 0);
}

TEST_CASE("Chord ranking tie-breaks are deterministic regardless of candidate input order",
          "[core][chord][rank]") {
    const Tuning guitar = Tuning::standardGuitar();
    const ChordAnalysis cMajor = *describeChordName("C");

    std::vector<ChordSearchCandidate> forward{
        makeCandidate(guitar, "x32010", &cMajor),
        makeCandidate(guitar, "x32013", &cMajor),
        makeCandidate(guitar, "8-10-10-9-8-8", &cMajor),
        makeCandidate(guitar, "x35553", &cMajor),
    };
    std::vector<ChordSearchCandidate> reversed = forward;
    std::ranges::reverse(reversed);

    const std::vector<RankedChordCandidate> rankedForward = rankChordShapes(forward);
    const std::vector<RankedChordCandidate> rankedReversed = rankChordShapes(reversed);
    REQUIRE(rankedForward == rankedReversed);
    for (std::size_t i = 0; i < rankedForward.size(); ++i) {
        CHECK(rankedForward[i].rank == i + 1);
    }
}

TEST_CASE("Chord search-and-rank preserves paging, cache reuse, and non-playable statuses",
          "[core][chord][rank]") {
    const Tuning guitar = Tuning::standardGuitar();
    const ChordAnalysis cMajor = *describeChordName("C");
    ChordShapeFilters filters = chordFilterPreset(ChordDifficulty::Intermediate);
    filters.maxFret = 5;

    ChordSearchCache cache;
    const ChordSearchRequest req{
        .chord = cMajor,
        .tuning = guitar,
        .maxPhysicalFret = 5,
        .filters = filters,
        .bounds = {.pageSize = 2},
    };
    const RankedChordSearchPage page0 = searchAndRankChordShapes(req, {}, 0, &cache);
    REQUIRE(page0.status == ChordSearchStatus::Complete);
    REQUIRE(page0.candidates.size() == 2);
    CHECK(cache.entryCount() == 1);

    const RankedChordSearchPage page1 =
        searchAndRankChordShapes(req, {}, page0.nextPageOffset, &cache);
    CHECK(cache.entryCount() == 1);
    CHECK(page1.suggestionReason == page0.suggestionReason);
    if (!page1.candidates.empty()) {
        CHECK(page1.candidates.front().rank == page0.nextPageOffset + 1);
        CHECK(page1.candidates.front().candidate.shapeText !=
              page0.candidates.front().candidate.shapeText);
    }

    // Unsupported instrument status passes through cleanly.
    Song song;
    song.addTrack(Track::fromPreset(*findInstrumentPreset("drum-kit")));
    song.appendMeasures(1);
    const ResolvedInstrument drums = resolveChordInstrument(song, 0, 0);
    const RankedChordSearchPage unsupported = searchAndRankChordShapes(drums, cMajor);
    CHECK(unsupported.status == ChordSearchStatus::UnsupportedInstrument);
    CHECK_FALSE(unsupported.limitation.empty());
}
