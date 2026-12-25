// SPDX-License-Identifier: AGPL-3.0-or-later
// Bounded, deduplicated chord-shape search with pruning, paging and LRU result
// cache (Milestone 9E, CH-06).
#pragma once

#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/chord_filters.hpp>
#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/chord_instrument.hpp>
#include <ghostnote/core/fret_shape.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/tuning.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// Outcome of a bounded chord-shape search.
enum class ChordSearchStatus : std::uint8_t {
    Complete,
    NoValidShape,
    SearchLimitReached,
    InvalidFilters,
    UnsupportedInstrument,
};
template <>
struct EnumNames<ChordSearchStatus> {
    static constexpr auto kNames =
        std::to_array<std::string_view>({"complete", "no-valid-shape", "search-limit-reached",
                                         "invalid-filters", "unsupported-instrument"});
};
static_assert(namesEnd(ChordSearchStatus::UnsupportedInstrument));

/// Explicit work, candidate, paging and cache memory bounds for chord search.
struct ChordSearchBounds {
    std::size_t maxVisitedNodes = 250'000;
    // Room for every shape of a common chord on seven and eight strings: a
    // search cut short loses those that mute the low strings, found last.
    std::size_t maxRetainedCandidates = 16'384;
    std::size_t pageSize = 24;
    std::size_t maxCacheBytes = 8 * 1024 * 1024; // 8 MiB
    std::size_t maxCacheEntries = 64;

    friend constexpr bool operator==(const ChordSearchBounds&,
                                     const ChordSearchBounds&) noexcept = default;
};

/// One deduplicated playable chord shape with a deterministic fingering.
struct ChordSearchCandidate {
    std::vector<int> relativeFrets; // 1-based string 1 first (-1 = muted, 0 = open/capo)
    std::string shapeText;          // low-to-high display ("x32010" or "10-12-12-11-10-10")
    FingeringValidation fingering;
    int lowestFret = 0;  // lowest stopped fret (>0), or 0 when all sounding notes are open
    int highestFret = 0; // highest fret played (>=0)
    int soundingStrings = 0;
    int openStrings = 0;
    int mutedStrings = 0;
    std::optional<int> lowestSoundingMidi;

    friend bool operator==(const ChordSearchCandidate&, const ChordSearchCandidate&) = default;
};

/// Pruning, fingering, deduplication and budget measurements for a search run.
struct ChordSearchStats {
    std::size_t visitedNodes = 0;
    std::size_t prunedByMissingTones = 0;
    std::size_t prunedByBass = 0;
    std::size_t prunedBySpan = 0;
    std::size_t prunedByStringCount = 0;
    std::size_t rejectedByFingering = 0;
    std::size_t duplicatesSkipped = 0;
    std::size_t totalRetained = 0;
    std::size_t estimatedBytes = 0;
    bool workLimitHit = false;
    bool candidateLimitHit = false;

    friend constexpr bool operator==(const ChordSearchStats&,
                                     const ChordSearchStats&) noexcept = default;
};

/// One page of bounded chord-shape search results plus search diagnostics.
struct ChordSearchPage {
    ChordSearchStatus status = ChordSearchStatus::NoValidShape;
    std::vector<ChordSearchCandidate> candidates;
    std::size_t pageOffset = 0;
    std::size_t pageSize = 24;
    std::size_t totalRetained = 0;
    std::size_t nextPageOffset = 0;
    bool hasMore = false;
    ChordSearchStats stats{};
    std::vector<FilterValidationIssue> filterIssues;
    std::string limitation;

    friend bool operator==(const ChordSearchPage&, const ChordSearchPage&) = default;
};

/// Inputs for a bounded chord-shape search on a fretted tuning.
struct ChordSearchRequest {
    ChordAnalysis chord;
    Tuning tuning = Tuning::standardGuitar();
    int capo = 0;
    int maxPhysicalFret = 24;
    ChordShapeFilters filters{};
    std::vector<int> reservedStrings{};
    SpellingPreference spelling = SpellingPreference::Sharps;
    ChordSearchBounds bounds{};
};

/// Bounded LRU cache of completed chord searches keyed by harmony, tuning,
/// capo, neck range, filters, reserved strings, spelling and search limits.
class ChordSearchCache {
public:
    explicit ChordSearchCache(std::size_t maxBytes = ChordSearchBounds{}.maxCacheBytes,
                              std::size_t maxEntries = ChordSearchBounds{}.maxCacheEntries);
    ~ChordSearchCache();
    ChordSearchCache(const ChordSearchCache&) = delete;
    ChordSearchCache& operator=(const ChordSearchCache&) = delete;
    ChordSearchCache(ChordSearchCache&&) noexcept;
    ChordSearchCache& operator=(ChordSearchCache&&) noexcept;

    void clear() noexcept;

    [[nodiscard]] std::size_t cachedBytes() const noexcept { return cachedBytes_; }
    [[nodiscard]] std::size_t entryCount() const noexcept;
    [[nodiscard]] std::size_t maxBytes() const noexcept { return maxBytes_; }
    [[nodiscard]] std::size_t maxEntries() const noexcept { return maxEntries_; }

    struct StoredSearch {
        ChordSearchStatus status = ChordSearchStatus::NoValidShape;
        std::vector<ChordSearchCandidate> candidates;
        ChordSearchStats stats{};
        std::vector<FilterValidationIssue> filterIssues;
    };

    struct Impl;

private:
    friend class ChordSearchCacheAccess;

    std::size_t maxBytes_;
    std::size_t maxEntries_;
    std::size_t cachedBytes_ = 0;
    std::unique_ptr<Impl> impl_;
};

/// Searches bounded, deduplicated, playable shapes for `request`, returning page
/// `[pageOffset, pageOffset + bounds.pageSize)`. Reuses cached results when
/// `cache` is provided.
[[nodiscard]] ChordSearchPage searchChordShapes(const ChordSearchRequest& request,
                                                std::size_t pageOffset = 0,
                                                ChordSearchCache* cache = nullptr);

/// Convenience overload taking a `ResolvedInstrument`. Returns
/// `ChordSearchStatus::UnsupportedInstrument` when `instrument` is percussion or
/// lacks a fretted tuning.
[[nodiscard]] ChordSearchPage
searchChordShapes(const ResolvedInstrument& instrument, const ChordAnalysis& chord,
                  const ChordShapeFilters& filters = {}, std::span<const int> reservedStrings = {},
                  const ChordSearchBounds& bounds = {}, std::size_t pageOffset = 0,
                  SpellingPreference spelling = SpellingPreference::Sharps,
                  ChordSearchCache* cache = nullptr);

} // namespace ghostnote::core
