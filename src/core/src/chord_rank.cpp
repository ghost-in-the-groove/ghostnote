// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_rank.hpp>

#include "hand_model.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ghostnote::core {

namespace {

std::optional<int> centroidDoubled(std::span<const int> relativeFrets) noexcept {
    std::int64_t sum = 0;
    std::int64_t count = 0;
    for (const int fret : relativeFrets) {
        if (fret > 0) {
            sum += fret;
            ++count;
        }
    }
    if (count == 0) {
        return std::nullopt;
    }
    return static_cast<int>((sum * 2 + count / 2) / count);
}

std::int64_t centroidPenalty(std::span<const int> a, std::span<const int> b) noexcept {
    const std::optional<int> ca = centroidDoubled(a);
    const std::optional<int> cb = centroidDoubled(b);
    if (!ca || !cb) {
        return 0;
    }
    return static_cast<std::int64_t>(std::abs(*ca - *cb)) * 2;
}

int countSkippedStrings(std::span<const int> relativeFrets) noexcept {
    std::optional<std::size_t> firstSounding;
    std::optional<std::size_t> lastSounding;
    for (std::size_t i = 0; i < relativeFrets.size(); ++i) {
        if (relativeFrets[i] >= 0) {
            if (!firstSounding) {
                firstSounding = i;
            }
            lastSounding = i;
        }
    }
    if (!firstSounding || !lastSounding || *lastSounding <= *firstSounding + 1) {
        return 0;
    }
    int skipped = 0;
    for (std::size_t i = *firstSounding + 1; i < *lastSounding; ++i) {
        if (relativeFrets[i] < 0) {
            ++skipped;
        }
    }
    return skipped;
}

std::vector<std::string> buildReasons(const ChordShapeMetrics& metrics,
                                      const detail::HandWindow& candWin, bool hasPrev, bool hasNext,
                                      ChordRankingPreference pref) {
    std::vector<std::string> reasons;
    if ((hasPrev || hasNext) && candWin.known) {
        if (metrics.totalMovementFrets == 0) {
            reasons.emplace_back("minimal hand shift (0 frets)");
        } else if (metrics.totalMovementFrets <= 2) {
            reasons.push_back(std::format("small hand shift ({} fret{})",
                                          metrics.totalMovementFrets,
                                          metrics.totalMovementFrets == 1 ? "" : "s"));
        }
    }
    if (metrics.openStrings > 0) {
        reasons.push_back(std::format("uses {} open string{}", metrics.openStrings,
                                      metrics.openStrings == 1 ? "" : "s"));
    }
    if (metrics.barreCount == 0) {
        reasons.emplace_back("no barre");
    }
    if (metrics.stoppedSpan <= 2) {
        reasons.push_back(std::format("compact {}-fret span", metrics.stoppedSpan));
    }
    if (metrics.skippedStrings == 0) {
        reasons.emplace_back("no skipped strings");
    }
    if (metrics.lowestStoppedFret <= 3) {
        reasons.emplace_back("low neck position");
    }
    if (reasons.empty()) {
        if (pref == ChordRankingPreference::MinimalMovement && (hasPrev || hasNext)) {
            reasons.push_back(
                std::format("closest available shift ({} frets)", metrics.totalMovementFrets));
        } else {
            reasons.push_back(std::format("{} fingers across {} frets", metrics.fingersUsed,
                                          metrics.stoppedSpan));
        }
    }
    return reasons;
}

std::string buildSummary(std::span<const std::string> reasons, bool isFirst) {
    if (reasons.empty()) {
        return isFirst ? "Suggested first" : "";
    }
    std::string joined;
    const std::size_t limit = std::min<std::size_t>(3, reasons.size());
    for (std::size_t i = 0; i < limit; ++i) {
        if (i > 0) {
            joined += ", ";
        }
        joined += reasons[i];
    }
    return isFirst ? std::format("Suggested first: {}", joined) : joined;
}

bool compareRankedCandidates(const RankedChordCandidate& a,
                             const RankedChordCandidate& b) noexcept {
    if (a.score.totalPenalty != b.score.totalPenalty) {
        return a.score.totalPenalty < b.score.totalPenalty;
    }
    if (a.score.metrics.totalMovementFrets != b.score.metrics.totalMovementFrets) {
        return a.score.metrics.totalMovementFrets < b.score.metrics.totalMovementFrets;
    }
    if (a.score.metrics.stoppedSpan != b.score.metrics.stoppedSpan) {
        return a.score.metrics.stoppedSpan < b.score.metrics.stoppedSpan;
    }
    if (a.score.metrics.fingersUsed != b.score.metrics.fingersUsed) {
        return a.score.metrics.fingersUsed < b.score.metrics.fingersUsed;
    }
    if (a.score.metrics.barreCount != b.score.metrics.barreCount) {
        return a.score.metrics.barreCount < b.score.metrics.barreCount;
    }
    if (a.score.metrics.skippedStrings != b.score.metrics.skippedStrings) {
        return a.score.metrics.skippedStrings < b.score.metrics.skippedStrings;
    }
    if (a.score.metrics.lowestStoppedFret != b.score.metrics.lowestStoppedFret) {
        return a.score.metrics.lowestStoppedFret < b.score.metrics.lowestStoppedFret;
    }
    if (a.score.metrics.openStrings != b.score.metrics.openStrings) {
        return a.score.metrics.openStrings > b.score.metrics.openStrings;
    }
    return a.candidate.relativeFrets < b.candidate.relativeFrets;
}

} // namespace

bool isValidRankCandidate(const ChordSearchCandidate& candidate) noexcept {
    return candidate.fingering.playable && !candidate.relativeFrets.empty() &&
           candidate.soundingStrings > 0;
}

ChordRankScore scoreChordShape(const ChordSearchCandidate& candidate,
                               const ChordRankContext& context) {
    ChordShapeMetrics metrics;
    metrics.stoppedSpan = candidate.fingering.stoppedSpan;
    metrics.fingersUsed = candidate.fingering.fingersUsed;
    metrics.barreCount = static_cast<int>(candidate.fingering.barres.size());
    for (const BarreSpan& barre : candidate.fingering.barres) {
        metrics.barreStrings += std::max(0, barre.lowString - barre.highString + 1);
    }
    metrics.skippedStrings = countSkippedStrings(candidate.relativeFrets);
    metrics.openStrings = candidate.openStrings;
    metrics.soundingStrings = candidate.soundingStrings;
    metrics.lowestStoppedFret = candidate.lowestFret;
    metrics.highestFret = candidate.highestFret;

    const detail::HandWindow candWin = detail::handWindowForShape(candidate.relativeFrets);
    std::int64_t moveCost = 0;
    bool hasPrev = false;
    bool hasNext = false;

    if (context.previousFrets && !context.previousFrets->empty()) {
        hasPrev = true;
        const detail::HandWindow prevWin = detail::handWindowForShape(*context.previousFrets);
        metrics.handShiftFromPrevious = detail::handShiftDistance(prevWin, candWin);
        moveCost += detail::handShiftCost(metrics.handShiftFromPrevious) +
                    centroidPenalty(*context.previousFrets, candidate.relativeFrets);
    }
    if (context.nextFrets && !context.nextFrets->empty()) {
        hasNext = true;
        const detail::HandWindow nextWin = detail::handWindowForShape(*context.nextFrets);
        metrics.handShiftToNext = detail::handShiftDistance(candWin, nextWin);
        moveCost += detail::handShiftCost(metrics.handShiftToNext) +
                    centroidPenalty(candidate.relativeFrets, *context.nextFrets);
    }
    metrics.totalMovementFrets = metrics.handShiftFromPrevious + metrics.handShiftToNext;

    std::int64_t playPenalty = detail::handStretchCost(metrics.stoppedSpan);
    playPenalty += static_cast<std::int64_t>(metrics.stoppedSpan) * 35;
    playPenalty += static_cast<std::int64_t>(metrics.fingersUsed) * 45;
    playPenalty += static_cast<std::int64_t>(metrics.barreCount) * 110;
    playPenalty += static_cast<std::int64_t>(metrics.barreStrings) * 15;
    playPenalty += static_cast<std::int64_t>(metrics.skippedStrings) * 90;
    playPenalty += static_cast<std::int64_t>(candidate.mutedStrings) * 15;
    playPenalty -= static_cast<std::int64_t>(std::min(metrics.openStrings, 4)) * 40;
    playPenalty += static_cast<std::int64_t>(metrics.lowestStoppedFret) * 22;
    if (context.preferredAnchorFret) {
        const int anchorFret = std::max(0, *context.preferredAnchorFret);
        playPenalty +=
            static_cast<std::int64_t>(std::abs(metrics.lowestStoppedFret - anchorFret)) * 25;
    }

    ChordRankScore score;
    score.playabilityPenalty = playPenalty;
    score.movementPenalty = moveCost;
    switch (context.preference) {
    case ChordRankingPreference::Easy:
        score.totalPenalty = playPenalty * 16 + std::min<std::int64_t>(moveCost / 32, 80);
        break;
    case ChordRankingPreference::Balanced:
        score.totalPenalty = playPenalty * 2 + moveCost;
        break;
    case ChordRankingPreference::MinimalMovement:
        score.totalPenalty = playPenalty + moveCost * 4;
        break;
    }
    score.metrics = metrics;
    score.reasons = buildReasons(metrics, candWin, hasPrev, hasNext, context.preference);
    score.summary = buildSummary(score.reasons, false);
    return score;
}

std::vector<RankedChordCandidate> rankChordShapes(std::span<const ChordSearchCandidate> candidates,
                                                  const ChordRankContext& context) {
    std::vector<RankedChordCandidate> ranked;
    ranked.reserve(candidates.size());
    for (const ChordSearchCandidate& candidate : candidates) {
        if (!isValidRankCandidate(candidate)) {
            continue;
        }
        RankedChordCandidate entry;
        entry.candidate = candidate;
        entry.score = scoreChordShape(candidate, context);
        ranked.push_back(std::move(entry));
    }

    std::ranges::sort(ranked, compareRankedCandidates);
    for (std::size_t i = 0; i < ranked.size(); ++i) {
        ranked[i].rank = i + 1;
        ranked[i].score.summary = buildSummary(ranked[i].score.reasons, i == 0);
    }
    return ranked;
}

RankedChordSearchPage searchAndRankChordShapes(const ChordSearchRequest& request,
                                               const ChordRankContext& context,
                                               std::size_t pageOffset, ChordSearchCache* cache) {
    ChordSearchRequest fullReq = request;
    fullReq.bounds.pageSize = std::max<std::size_t>(1, request.bounds.maxRetainedCandidates);

    const ChordSearchPage fullPage = searchChordShapes(fullReq, 0, cache);

    RankedChordSearchPage page;
    page.status = fullPage.status;
    page.preference = context.preference;
    page.pageSize = std::max<std::size_t>(1, request.bounds.pageSize);
    page.stats = fullPage.stats;
    page.filterIssues = fullPage.filterIssues;
    page.limitation = fullPage.limitation;

    if (fullPage.candidates.empty()) {
        page.totalRetained = 0;
        page.pageOffset = pageOffset;
        page.nextPageOffset = 0;
        page.hasMore = false;
        return page;
    }

    std::vector<RankedChordCandidate> ranked = rankChordShapes(fullPage.candidates, context);
    page.totalRetained = ranked.size();
    page.suggestionReason = ranked.empty() ? std::string{} : ranked.front().score.summary;

    if (pageOffset >= page.totalRetained) {
        page.pageOffset = pageOffset;
        page.nextPageOffset = page.totalRetained;
        page.hasMore = false;
        return page;
    }

    const std::size_t end = std::min(page.totalRetained, pageOffset + page.pageSize);
    page.pageOffset = pageOffset;
    page.candidates.reserve(end - pageOffset);
    for (std::size_t i = pageOffset; i < end; ++i) {
        page.candidates.push_back(std::move(ranked[i]));
    }
    page.nextPageOffset = end;
    page.hasMore = end < page.totalRetained;
    return page;
}

RankedChordSearchPage
searchAndRankChordShapes(const ResolvedInstrument& instrument, const ChordAnalysis& chord,
                         const ChordShapeFilters& filters, const ChordRankContext& context,
                         std::span<const int> reservedStrings, SpellingPreference spelling,
                         const ChordSearchBounds& bounds, std::size_t pageOffset,
                         ChordSearchCache* cache) {
    if (!instrument.supportsHarmony || !instrument.showFrettingControls || !instrument.tuning) {
        RankedChordSearchPage page;
        page.status = ChordSearchStatus::UnsupportedInstrument;
        page.preference = context.preference;
        page.pageOffset = pageOffset;
        page.pageSize = std::max<std::size_t>(1, bounds.pageSize);
        page.limitation = instrument.limitation.empty()
                              ? std::string("Instrument has no fretted chord shapes.")
                              : instrument.limitation;
        return page;
    }

    ChordSearchRequest request;
    request.chord = chord;
    request.tuning = *instrument.tuning;
    request.capo = instrument.capo;
    request.maxPhysicalFret = instrument.maxPhysicalFret;
    request.filters = filters;
    request.reservedStrings.assign(reservedStrings.begin(), reservedStrings.end());
    request.spelling = spelling;
    request.bounds = bounds;
    return searchAndRankChordShapes(request, context, pageOffset, cache);
}

} // namespace ghostnote::core
