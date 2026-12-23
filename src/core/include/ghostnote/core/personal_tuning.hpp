// SPDX-License-Identifier: AGPL-3.0-or-later
// Personal tuning presets library and built-in read-only catalogue wrapper (IT-09).
#pragma once

#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/personal_library.hpp>
#include <ghostnote/core/tuning.hpp>

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ghostnote::core {

/// Order in which open strings are displayed or typed when saving a tuning.
enum class TuningStringOrder {
    LowestToHighest,
    HighestToLowest,
};

template <>
struct EnumNames<TuningStringOrder> {
    static constexpr std::array<std::string_view, 2> kNames{{
        "lowest-to-highest",
        "highest-to-lowest",
    }};
};
static_assert(namesEnd(TuningStringOrder::HighestToLowest));

/// A built-in or user-saved tuning preset.
struct TuningPresetEntry {
    std::string id{};
    std::string name{};
    InstrumentFamily family = InstrumentFamily::Guitars;
    Tuning tuning = Tuning::standardGuitar();
    TuningStringOrder stringOrder = TuningStringOrder::LowestToHighest;
    bool builtIn = false;

    [[nodiscard]] int stringCount() const noexcept { return tuning.stringCount(); }
    [[nodiscard]] std::string formattedOpenStrings() const;

    friend bool operator==(const TuningPresetEntry&, const TuningPresetEntry&) = default;
};

/// How tuning presets live in a personal library (personal_library.hpp).
struct TuningPresetTraits {
    using Entry = TuningPresetEntry;
    static constexpr std::string_view kNoun = "tuning";
    static constexpr bool kBuiltInNamesReserved = true;

    static std::string& id(Entry& entry) noexcept { return entry.id; }
    static const std::string& id(const Entry& entry) noexcept { return entry.id; }
    static std::string& name(Entry& entry) noexcept { return entry.name; }
    static const std::string& name(const Entry& entry) noexcept { return entry.name; }
    /// builtInTuningPresets().
    static std::span<const Entry> builtIns();
    /// Marks the entry personal; a tuning is always valid once parsed.
    static std::optional<std::string> validate(Entry& entry);
};

/// Result of saving, duplicating, renaming or removing a tuning preset.
using TuningPresetOperationResult = PersonalLibraryResult<TuningPresetEntry>;

/// Every built-in preset derived from Tuning::presetNames(), marked read-only
/// (`builtIn = true`), made once.
[[nodiscard]] std::span<const TuningPresetEntry> builtInTuningPresets();

/// Parses whitespace-separated pitches in either lowest-to-highest
/// (`Tuning::toString()`) or highest-to-lowest (string 1 first) order.
[[nodiscard]] std::optional<Tuning> parseTuningInOrder(std::string_view text,
                                                       TuningStringOrder order);

/// Editable personal tuning presets beside the read-only built-in ones, under
/// the rules of a personal library. Tracks and songs hold values copied from
/// presets, so renaming or removing a preset leaves existing documents intact.
class PersonalTuningLibrary {
public:
    /// Returns read-only built-ins followed by saved personal presets.
    [[nodiscard]] std::vector<TuningPresetEntry> allPresets() const;

    /// Returns saved personal presets only.
    [[nodiscard]] std::span<const TuningPresetEntry> personalPresets() const noexcept {
        return library_.entries();
    }

    /// Returns built-in and personal presets belonging to `family`.
    [[nodiscard]] std::vector<TuningPresetEntry> presetsForFamily(InstrumentFamily family) const;

    /// Finds a preset (personal or built-in) by exact identifier.
    [[nodiscard]] std::optional<TuningPresetEntry> findById(std::string_view id) const;

    /// Finds a preset (personal or built-in) by trimmed name or identifier,
    /// ASCII case ignored.
    [[nodiscard]] std::optional<TuningPresetEntry> findByName(std::string_view name) const;

    /// Saves a named personal tuning. Rejects empty or built-in names; when a
    /// personal preset already has that name, fails with ConfirmationRequired
    /// unless `confirmReplace` is true.
    [[nodiscard]] TuningPresetOperationResult
    save(std::string_view name, InstrumentFamily family, const Tuning& tuning,
         TuningStringOrder order = TuningStringOrder::LowestToHighest, bool confirmReplace = false);

    /// Saves open strings from a track separately from the track's capo setting.
    [[nodiscard]] TuningPresetOperationResult
    saveFromTrack(std::string_view name, InstrumentFamily family, const Tuning& openStrings,
                  int trackCapo, TuningStringOrder order = TuningStringOrder::LowestToHighest,
                  bool confirmReplace = false);

    /// Creates an editable copy of a built-in or personal preset. When `newName`
    /// is empty, picks "<name> (Copy)" or "<name> (Copy N)", with `copyWord`
    /// for "Copy".
    [[nodiscard]] TuningPresetOperationResult duplicate(std::string_view sourceId,
                                                        std::string_view newName = {},
                                                        std::string_view copyWord = "Copy") {
        return library_.duplicate(sourceId, newName, copyWord);
    }

    /// Renames a personal preset; rejects built-in presets and colliding names.
    [[nodiscard]] TuningPresetOperationResult rename(std::string_view id,
                                                     std::string_view newName) {
        return library_.rename(id, newName);
    }

    /// Deletes a personal preset; rejects built-in presets.
    [[nodiscard]] TuningPresetOperationResult remove(std::string_view id) {
        return library_.remove(id);
    }

    /// Adds an entry read from a file; says why it was not added.
    [[nodiscard]] std::optional<std::string> addLoadedEntry(TuningPresetEntry entry) {
        return library_.addLoaded(std::move(entry));
    }

private:
    PersonalLibrary<TuningPresetTraits> library_{};
};

} // namespace ghostnote::core
