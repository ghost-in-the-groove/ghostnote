// SPDX-License-Identifier: AGPL-3.0-or-later
// The drawn items symbols are made of (symbol.cpp).
#pragma once

#include <ghostnote/notation/caret.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>

#include <cstddef>
#include <span>
#include <vector>

namespace ghostnote::notation::detail {

/// One drawn item of a symbol.
struct Piece {
    Role role{};
    std::size_t measure = 0;
    Rect box;
    SymbolNumber symbol = 0;
    bool words = false; ///< text: the amount of a bend, the name of a mark
};

/// Every item of `roles`, with the rectangle round its ink.
[[nodiscard]] std::vector<Piece> piecesOf(const DisplayList& list, std::span<const Role> roles,
                                          const EngravingFont& font);

} // namespace ghostnote::notation::detail
