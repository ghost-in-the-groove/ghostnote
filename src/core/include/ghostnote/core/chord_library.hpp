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
#include <ghostnote/core/personal_library.hpp>
#include <ghostnote/core/tuning.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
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

/// Curated read-only built-in starter library entries, made once.
[[nodiscard]] std::span<const ChordLibraryItem> builtinChordLibraryItems();

/// How chords live in a personal library (personal_library.hpp). A personal
/// chord may share a built-in's name: "C" is a voicing of one's own as often
/// as the program's.
struct ChordLibraryTraits {
    using Entry = ChordLibraryItem;
    static constexpr std::string_view kNoun = "chord";
    static constexpr bool kBuiltInNamesReserved = false;

    static std::string& id(Entry& entry) noexcept { return entry.id; }
    static const std::string& id(const Entry& entry) noexcept { return entry.id; }
    static std::string& name(Entry& entry) noexcept { return entry.name; }
    static const std::string& name(const Entry& entry) noexcept { return entry.name; }
    static std::span<const Entry> builtIns() { return builtinChordLibraryItems(); }
    /// Checks the symbol, capo, tuning and shape, and tidies them (trimmed
    /// text, normalised tuning, tags in small letters without repeats).
    static std::optional<std::string> validate(Entry& entry);
};

/// Result of a library add/update/duplicate/remove/favourite operation.
using ChordLibraryMutation = PersonalLibraryResult<ChordLibraryItem>;

/// Read-only built-in starter chords, which may be marked favourite, beside
/// the player's own chords kept under the rules of a personal library.
class ChordLibrary {
public:
    explicit ChordLibrary(bool includeBuiltins = true);

    [[nodiscard]] bool includesBuiltins() const noexcept { return includeBuiltins_; }
    [[nodiscard]] std::vector<ChordLibraryItem> items() const;
    [[nodiscard]] std::span<const ChordLibraryItem> personalItems() const noexcept {
        return library_.entries();
    }
    [[nodiscard]] std::vector<ChordLibraryItem> favourites() const;
    [[nodiscard]] std::optional<ChordLibraryItem> findById(std::string_view id) const;
    [[nodiscard]] std::vector<ChordLibraryItem>
    filter(const ChordLibraryFilter& criteria = {}) const;
    [[nodiscard]] std::vector<std::string> allTags() const;
    [[nodiscard]] const std::vector<std::string>& builtinFavouriteIds() const noexcept {
        return builtinFavourites_;
    }

    /// Saves a personal chord; one with the same name is replaced only when
    /// `replaceExisting`, else the result asks for confirmation.
    ChordLibraryMutation addItem(ChordLibraryItem item, bool replaceExisting = false) {
        return library_.save(std::move(item), replaceExisting);
    }
    /// Keeps `item`'s voicing as a favourite: a personal chord that already
    /// holds it (symbol, shape, tuning and capo) is marked again, and else it
    /// is saved, its name numbered ("(2)") when another voicing has it.
    ChordLibraryMutation saveFavourite(ChordLibraryItem item);
    ChordLibraryMutation updateItem(std::string_view id, const ChordLibraryItem& updated) {
        return library_.replace(id, updated);
    }
    ChordLibraryMutation duplicateItem(std::string_view sourceId, std::string_view newName = {},
                                       std::string_view copyWord = "Copy") {
        return library_.duplicate(sourceId, newName, copyWord);
    }
    ChordLibraryMutation setFavourite(std::string_view id, bool favourite);
    ChordLibraryMutation toggleFavourite(std::string_view id);
    ChordLibraryMutation removeItem(std::string_view id) { return library_.remove(id); }

    void setBuiltinFavouriteIds(std::span<const std::string> ids);
    /// Adds a chord read from a file; says why it was not added.
    [[nodiscard]] std::optional<std::string> addLoadedItem(ChordLibraryItem item) {
        return library_.addLoaded(std::move(item));
    }

private:
    [[nodiscard]] const ChordLibraryItem* findRaw(std::string_view id) const noexcept;

    bool includeBuiltins_ = true;
    std::vector<ChordLibraryItem> builtins_{};
    PersonalLibrary<ChordLibraryTraits> library_{};
    std::vector<std::string> builtinFavourites_{};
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
