// SPDX-License-Identifier: AGPL-3.0-or-later
// Playability and passage-movement ranking for valid chord shapes
// (Milestone 9E, CH-07; hand movement model from ADR-0196).
#pragma once

#include <ghostnote/core/chord_search.hpp>
#include <ghostnote/core/names.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// Player preference governing how playability and hand movement are weighted.
enum class ChordRankingPreference : std::uint8_t {
    Easy,
    MinimalMovement,
    Balanced,
};
template <>
struct EnumNames<ChordRankingPreference> {
    static constexpr auto kNames =
        std::to_array<std::string_view>({"easy", "minimal-movement", "balanced"});
};
static_assert(namesEnd(ChordRankingPreference::Balanced));

/// Passage and neck-position context for ranking candidate chord shapes.
struct ChordRankContext {
    ChordRankingPreference preference = ChordRankingPreference::Easy;
    std::optional<std::vector<int>> previousFrets{}; // 1-based string 1 first (-1 muted, 0 open)
    std::optional<std::vector<int>> nextFrets{};     // 1-based string 1 first (-1 muted, 0 open)
    std::optional<int> preferredAnchorFret{};
};

/// Measured physical playability and passage movement factors for one shape.
struct ChordShapeMetrics {
    int stoppedSpan = 0;
    int fingersUsed = 0;
    int barreCount = 0;
    int barreStrings = 0;
    int skippedStrings = 0; // muted strings strictly between highest & lowest sounding strings
    int openStrings = 0;
    int soundingStrings = 0;
    int lowestStoppedFret = 0;
    int highestFret = 0;
    int handShiftFromPrevious = 0;
    int handShiftToNext = 0;
    int totalMovementFrets = 0;

    friend constexpr bool operator==(const ChordShapeMetrics&,
                                     const ChordShapeMetrics&) noexcept = default;
};

/// Deterministic breakdown explaining why a shape scored as it did.
struct ChordRankScore {
    std::int64_t totalPenalty = 0;
    std::int64_t playabilityPenalty = 0;
    std::int64_t movementPenalty = 0;
    ChordShapeMetrics metrics{};
    std::vector<std::string> reasons{};
    std::string summary{};

    friend bool operator==(const ChordRankScore&, const ChordRankScore&) = default;
};

/// One valid candidate shape paired with its rank and explanation.
struct RankedChordCandidate {
    ChordSearchCandidate candidate{};
    ChordRankScore score{};
    std::size_t rank = 1;

    friend bool operator==(const RankedChordCandidate&, const RankedChordCandidate&) = default;
};

/// Paged, ranked chord-search results preserving hard filters and diagnostics.
struct RankedChordSearchPage {
    ChordSearchStatus status = ChordSearchStatus::NoValidShape;
    ChordRankingPreference preference = ChordRankingPreference::Easy;
    std::vector<RankedChordCandidate> candidates{};
    std::size_t pageOffset = 0;
    std::size_t pageSize = 24;
    std::size_t totalRetained = 0;
    std::size_t nextPageOffset = 0;
    bool hasMore = false;
    ChordSearchStats stats{};
    std::vector<FilterValidationIssue> filterIssues{};
    std::string limitation{};
    std::string suggestionReason{};

    friend bool operator==(const RankedChordSearchPage&, const RankedChordSearchPage&) = default;
};

/// True when `candidate` represents a playable fretted shape suitable for ranking.
[[nodiscard]] bool isValidRankCandidate(const ChordSearchCandidate& candidate) noexcept;

/// Computes the deterministic playability and passage-movement score for one candidate.
[[nodiscard]] ChordRankScore scoreChordShape(const ChordSearchCandidate& candidate,
                                             const ChordRankContext& context = {});

/// Ranks only valid candidates according to `context` with deterministic tie-breaks
/// and assigns 1-based ranks and first-choice explanations.
[[nodiscard]] std::vector<RankedChordCandidate>
rankChordShapes(std::span<const ChordSearchCandidate> candidates,
                const ChordRankContext& context = {});

/// Searches bounded shapes for `request`, ranks all retained valid candidates for
/// `context`, and returns page `[pageOffset, pageOffset + request.bounds.pageSize)`.
[[nodiscard]] RankedChordSearchPage searchAndRankChordShapes(const ChordSearchRequest& request,
                                                             const ChordRankContext& context = {},
                                                             std::size_t pageOffset = 0,
                                                             ChordSearchCache* cache = nullptr);

/// Convenience overload taking a `ResolvedInstrument`.
[[nodiscard]] RankedChordSearchPage searchAndRankChordShapes(
    const ResolvedInstrument& instrument, const ChordAnalysis& chord,
    const ChordShapeFilters& filters = chordFilterPreset(ChordDifficulty::Intermediate),
    const ChordRankContext& context = {}, std::span<const int> reservedStrings = {},
    SpellingPreference spelling = SpellingPreference::Sharps, const ChordSearchBounds& bounds = {},
    std::size_t pageOffset = 0, ChordSearchCache* cache = nullptr);

} // namespace ghostnote::core
