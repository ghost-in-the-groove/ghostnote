// SPDX-License-Identifier: AGPL-3.0-or-later
// Where the symbols of a note are taken hold of to change them (ADR-0476).
#pragma once

#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/symbol_colours.hpp>

#include <vector>

namespace ghostnote::notation {

/// A point of a symbol that a hand can drag, and what for: the top of a bend,
/// or the note it reaches on a staff, up for a bend that goes further; the end of a vibrato, up for
/// a wider one; the end of a palm mute, along for a longer passage.
struct SymbolHandle {
    SymbolKind kind{};
    Point at;

    friend bool operator==(const SymbolHandle&, const SymbolHandle&) = default;
};

/// The handles of the note `caret` is on, on the page `list`: on its tablature
/// where the page has one, else on its staff. None on a note without those
/// symbols, or that the page does not show; a bend drawn by hand
/// (core::BendForm::Custom) has none, for no one height says what it is.
[[nodiscard]] std::vector<SymbolHandle> symbolHandles(const DisplayList& list,
                                                      const core::Song& song,
                                                      const core::Caret& caret,
                                                      const EngravingFont& font);

} // namespace ghostnote::notation
