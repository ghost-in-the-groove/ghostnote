// SPDX-License-Identifier: AGPL-3.0-or-later
// Explicit chord symbol and diagram insertion, preview, and deliberate
// replacement on beats (Milestone 9E, CH-11; ADR-0080).
#pragma once

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/song.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ghostnote::core {

/// Explicit user choice between inserting only a chord symbol or a symbol plus
/// a fretboard diagram (CH-11).
enum class ChordSymbolInsertMode : std::uint8_t {
    SymbolOnly,
    SymbolWithDiagram,
};
template <>
struct EnumNames<ChordSymbolInsertMode> {
    static constexpr auto kNames =
        std::to_array<std::string_view>({"symbol", "symbol-with-diagram"});
};
static_assert(namesEnd(ChordSymbolInsertMode::SymbolWithDiagram));

/// Request to attach or deliberately replace a chord symbol/diagram at `caret`.
struct ChordSymbolInsertRequest {
    std::string name{};
    ChordSymbolInsertMode mode = ChordSymbolInsertMode::SymbolOnly;
    std::optional<std::vector<int>> relativeFrets{}; // 1-based string 1 first (-1 = muted)
    std::optional<int> baseFret{};                   // optional explicit diagram grid start
    bool allowReplaceExisting = false;

    friend bool operator==(const ChordSymbolInsertRequest&,
                           const ChordSymbolInsertRequest&) = default;
};

/// Validation and target inspection result before writing a chord symbol/diagram.
struct ChordSymbolInsertPreview {
    bool valid = false;
    std::string code{};
    std::string message{};
    Caret target{};
    bool targetExists = false;
    bool isEmptyBeat = false;
    bool hasExistingSymbol = false;
    std::string existingLabel{};
    bool hasExistingDiagram = false;
    bool requiresReplaceConfirmation = false;
    bool createsRestBeat = false;
    std::optional<ChordSymbol> resultingSymbol{};

    friend bool operator==(const ChordSymbolInsertPreview&,
                           const ChordSymbolInsertPreview&) = default;
};

/// Result of creating an undoable chord-symbol insertion command.
struct ChordSymbolInsertResult {
    ChordSymbolInsertPreview preview{};
    Entry entry{};
};

/// Inspects `caret` and builds a preview for inserting `request` under ADR-0080
/// staff rules without mutating `song`.
[[nodiscard]] ChordSymbolInsertPreview
previewChordSymbolInsert(const Song& song, const Caret& caret,
                         const ChordSymbolInsertRequest& request);

/// Builds an undoable command (`ReplaceMeasure` with `edit_names::kSetChordSymbol`)
/// inserting or replacing the beat's chord symbol/diagram while leaving sounding
/// notes, effects, text, and lyrics intact.
[[nodiscard]] ChordSymbolInsertResult insertChordSymbol(const Song& song, const Caret& caret,
                                                        const ChordSymbolInsertRequest& request);

} // namespace ghostnote::core
