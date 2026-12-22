// SPDX-License-Identifier: AGPL-3.0-or-later
// A few beats of tablature that show one symbol, so that Settings and the
// symbol's menu show its drawings instead of telling them (ADR-0476).
#pragma once

#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>
#include <ghostnote/notation/symbol_drawings.hpp>

#include <string_view>

namespace ghostnote::app {

/// An empty measure of guitar and one with the symbol called `symbol`, one of
/// notation::kSymbolKindNames; with each of them for "".
[[nodiscard]] core::Song symbolSong(std::string_view symbol);

/// What of a sample is shown: the beats, past the clef and the time signature,
/// and the height every mark over them takes.
struct SymbolSample {
    notation::DisplayList list;
    double left = 0.0;
    double right = 0.0;
};

/// symbolSong() on tablature, its symbols drawn as `drawings` says.
[[nodiscard]] SymbolSample symbolSample(std::string_view symbol,
                                        const notation::SymbolDrawings& drawings,
                                        const notation::EngravingFont& font);

} // namespace ghostnote::app
