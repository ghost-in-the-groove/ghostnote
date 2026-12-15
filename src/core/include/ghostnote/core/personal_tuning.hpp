// SPDX-License-Identifier: AGPL-3.0-or-later
// Personal tuning presets library and built-in read-only catalogue wrapper (IT-09).
#pragma once

#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/tuning.hpp>

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// Error codes returned by PersonalTuningLibrary mutations.
enum class TuningPresetError {
    None,
    EmptyName,
    DuplicateName,
    BuiltInReadOnly,
    NotFound,
    InvalidTuning,
    ConfirmationRequired,
};

template <>
struct EnumNames<TuningPresetError> {
    static constexpr std::array<std::string_view, 7> kNames{{
        "none",
        "empty-name",
        "duplicate-name",
        "built-in-read-only",
        "not-found",
        "invalid-tuning",
        "confirmation-required",
    }};
};
static_assert(namesEnd(TuningPresetError::ConfirmationRequired));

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

/// Result of saving, duplicating, renaming or removing a tuning preset.
struct TuningPresetOperationResult {
    bool ok = false;
    TuningPresetError error = TuningPresetError::None;
    std::string message{};
    std::optional<TuningPresetEntry> entry{};
    std::optional<std::string> conflictingId{};
};

/// Returns every built-in preset derived from Tuning::presetNames(), marked
/// read-only (`builtIn = true`).
[[nodiscard]] std::vector<TuningPresetEntry> builtInTuningPresets();

/// Parses whitespace-separated pitches in either lowest-to-highest
/// (`Tuning::toString()`) or highest-to-lowest (string 1 first) order.
[[nodiscard]] std::optional<Tuning> parseTuningInOrder(std::string_view text,
                                                       TuningStringOrder order);

/// Manages editable personal tuning presets separately from read-only built-in
/// presets. Tracks and songs hold values copied from presets, so renaming or
/// removing a preset leaves existing documents intact.
class PersonalTuningLibrary {
public:
    /// Returns read-only built-ins followed by saved personal presets.
    [[nodiscard]] std::vector<TuningPresetEntry> allPresets() const;

    /// Returns saved personal presets only.
    [[nodiscard]] std::span<const TuningPresetEntry> personalPresets() const noexcept {
        return personal_;
    }

    /// Returns built-in and personal presets belonging to `family`.
    [[nodiscard]] std::vector<TuningPresetEntry> presetsForFamily(InstrumentFamily family) const;

    /// Finds a preset (built-in or personal) by exact identifier.
    [[nodiscard]] std::optional<TuningPresetEntry> findById(std::string_view id) const;

    /// Finds a preset (built-in or personal) by trimmed case-insensitive name
    /// or identifier.
    [[nodiscard]] std::optional<TuningPresetEntry> findByName(std::string_view name) const;

    /// Saves a named personal tuning. Rejects empty or built-in names; when an
    /// editable preset already has that name, fails with ConfirmationRequired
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
    /// is empty, picks "<name> (Copy)" or "<name> (Copy N)".
    [[nodiscard]] TuningPresetOperationResult duplicate(std::string_view sourceId,
                                                        std::string_view newName = {});

    /// Renames a personal preset; rejects built-in presets and colliding names.
    [[nodiscard]] TuningPresetOperationResult rename(std::string_view id, std::string_view newName);

    /// Deletes a personal preset; rejects built-in presets.
    [[nodiscard]] TuningPresetOperationResult remove(std::string_view id);

    /// Adds a persisted personal entry when loading from storage (`builtIn`
    /// forced false). Returns false and skips on invalid or colliding ids/names.
    bool addLoadedEntry(TuningPresetEntry entry);

private:
    std::string makeUniqueId(std::string_view name) const;
    std::string makeCopyName(std::string_view baseName) const;

    std::vector<TuningPresetEntry> personal_{};
};

} // namespace ghostnote::core
