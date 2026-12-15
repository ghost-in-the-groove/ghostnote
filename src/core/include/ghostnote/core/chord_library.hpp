// SPDX-License-Identifier: AGPL-3.0-or-later
// Favourite chords, personal chord libraries, and tuning/instrument recall
// (Milestone 9E, CH-14).
#pragma once

#include <ghostnote/core/chord_description.hpp>
#include <ghostnote/core/chord_filters.hpp>
#include <ghostnote/core/chord_fingering.hpp>
#include <ghostnote/core/chord_instrument.hpp>
#include <ghostnote/core/chord_search.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/tuning.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// Strategy used when recalling a stored chord item on a target track/tuning.
enum class ChordRecallMode : std::uint8_t {
    PhysicalShape,
    SoundingHarmony,
};
template <>
struct EnumNames<ChordRecallMode> {
    static constexpr auto kNames =
        std::to_array<std::string_view>({"physical-shape", "sounding-harmony"});
};
static_assert(namesEnd(ChordRecallMode::SoundingHarmony));

/// Outcome of revalidating or adapting a saved chord item for a target context.
enum class ChordRecallStatus : std::uint8_t {
    Valid,
    RevalidatedPhysical,
    HarmonyMatched,
    NeedsAlternative,
    HarmonyOnly,
    UnsupportedInstrument,
};
template <>
struct EnumNames<ChordRecallStatus> {
    static constexpr auto kNames = std::to_array<std::string_view>(
        {"valid", "revalidated-physical", "harmony-matched", "needs-alternative", "harmony-only",
         "unsupported-instrument"});
};
static_assert(namesEnd(ChordRecallStatus::UnsupportedInstrument));

/// Saved chord definition with optional fingering shape and tuning context.
struct ChordLibraryItem {
    std::string id{};
    std::string name{};
    std::string chordSymbol{};
    std::optional<std::vector<int>> relativeFrets{}; // 1-based string 1 first (-1 = muted)
    std::vector<std::string> tags{};
    std::string tuning{}; // normalized Tuning::toString() when specified
    int stringCount = 0;
    int capo = 0;
    bool favourite = false;
    bool builtin = false;

    friend bool operator==(const ChordLibraryItem&, const ChordLibraryItem&) = default;
};

/// Filter predicates for querying a `ChordLibrary`.
struct ChordLibraryFilter {
    std::string query{};
    std::string tag{};
    bool favouritesOnly = false;
    bool personalOnly = false;
    std::optional<int> stringCount{};
    std::string tuning{};
};

/// Result of a library add/update/duplicate/remove/favourite operation.
struct ChordLibraryMutation {
    bool ok = false;
    std::string code{};
    std::string id{};
    std::string message{};

    friend bool operator==(const ChordLibraryMutation&, const ChordLibraryMutation&) = default;
};

/// Result of recalling a library chord onto a target tuning or resolved instrument.
struct ChordLibraryRecall {
    ChordRecallMode mode = ChordRecallMode::PhysicalShape;
    ChordRecallStatus status = ChordRecallStatus::NeedsAlternative;
    bool validForTarget = false;
    bool contextMatched = false;
    std::string explanation{};
    std::optional<ChordAnalysis> targetHarmony{};
    std::optional<std::vector<int>> recalledFrets{};
    std::optional<FingeringValidation> validation{};
    std::vector<ChordSearchCandidate> alternatives{};
};

/// Curated read-only built-in starter library entries.
[[nodiscard]] std::vector<ChordLibraryItem> builtinChordLibraryItems();

/// In-memory collection of read-only built-in starter chords plus editable
/// personal chord items and favourite markings.
class ChordLibrary {
public:
    explicit ChordLibrary(bool includeBuiltins = true);

    [[nodiscard]] bool includesBuiltins() const noexcept { return includeBuiltins_; }
    [[nodiscard]] std::vector<ChordLibraryItem> items() const;
    [[nodiscard]] std::span<const ChordLibraryItem> personalItems() const noexcept {
        return personal_;
    }
    [[nodiscard]] std::vector<ChordLibraryItem> favourites() const;
    [[nodiscard]] std::optional<ChordLibraryItem> findById(std::string_view id) const;
    [[nodiscard]] std::vector<ChordLibraryItem>
    filter(const ChordLibraryFilter& criteria = {}) const;
    [[nodiscard]] std::vector<std::string> allTags() const;
    [[nodiscard]] const std::vector<std::string>& builtinFavouriteIds() const noexcept {
        return builtinFavourites_;
    }

    ChordLibraryMutation addItem(ChordLibraryItem item, bool replaceExisting = false);
    ChordLibraryMutation updateItem(std::string_view id, const ChordLibraryItem& updated);
    ChordLibraryMutation duplicateItem(std::string_view sourceId, std::string_view newName = {});
    ChordLibraryMutation setFavourite(std::string_view id, bool favourite);
    ChordLibraryMutation toggleFavourite(std::string_view id);
    ChordLibraryMutation removeItem(std::string_view id);

    void setBuiltinFavouriteIds(std::span<const std::string> ids);
    void replacePersonalItems(std::vector<ChordLibraryItem> items);

private:
    [[nodiscard]] const ChordLibraryItem* findRaw(std::string_view id) const noexcept;
    [[nodiscard]] std::size_t findPersonalIndex(std::string_view id) const noexcept;
    [[nodiscard]] std::string allocateUserId();

    bool includeBuiltins_ = true;
    std::vector<ChordLibraryItem> builtins_{};
    std::vector<ChordLibraryItem> personal_{};
    std::vector<std::string> builtinFavourites_{};
    std::size_t nextUserIndex_ = 1;
};

/// Recalls `item` onto `target`, distinguishing physical-shape preservation from
/// finding the same sounding harmony under `target`'s tuning/capo.
[[nodiscard]] ChordLibraryRecall
recallChordItem(const ChordLibraryItem& item, const ResolvedInstrument& target,
                ChordRecallMode mode = ChordRecallMode::PhysicalShape,
                const ChordShapeFilters& filters = chordFilterPreset(ChordDifficulty::Intermediate),
                std::span<const int> reservedStrings = {}, std::size_t maxAlternatives = 8,
                ChordSearchCache* cache = nullptr);

/// Recalls `item` onto explicit fretted target `(targetTuning, targetCapo)`.
[[nodiscard]] ChordLibraryRecall
recallChordItem(const ChordLibraryItem& item, const Tuning& targetTuning, int targetCapo = 0,
                int targetMaxPhysicalFret = 24,
                ChordRecallMode mode = ChordRecallMode::PhysicalShape,
                const ChordShapeFilters& filters = chordFilterPreset(ChordDifficulty::Intermediate),
                std::span<const int> reservedStrings = {}, std::size_t maxAlternatives = 8,
                ChordSearchCache* cache = nullptr);

} // namespace ghostnote::core
