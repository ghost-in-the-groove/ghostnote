// SPDX-License-Identifier: AGPL-3.0-or-later
// One shared chord symbol for the beats that name the same chord (ADR-0080).
#pragma once

#include <ghostnote/core/measure.hpp>

#include "key_index.hpp"

#include <cstddef>
#include <utility>
#include <vector>

namespace ghostnote::io::detail {

/// Hands out one shared symbol for equal chord symbols, so the beats of a song
/// that name the same chord point to one. Not for use from several threads.
class ChordPool {
public:
    [[nodiscard]] core::SharedOptional<core::ChordSymbol> share(core::ChordSymbol symbol) {
        const std::size_t found = index_.find(
            chords_.size(), [&] { return hashChord(symbol); },
            [&](std::size_t i) { return *chords_[i] == symbol; });
        if (found != KeyIndex::kNotFound) {
            return chords_[found];
        }
        chords_.emplace_back(std::move(symbol));
        index_.record(chords_.size(), [&](std::size_t i) { return hashChord(*chords_[i]); });
        return chords_.back();
    }

private:
    [[nodiscard]] static std::size_t hashChord(const core::ChordSymbol& symbol) noexcept {
        std::size_t seed = hashText(symbol.name);
        seed = hashCombine(seed, symbol.diagram.has_value() ? 1U : 0U);
        if (symbol.diagram) {
            seed = hashCombine(seed, symbol.diagram->firstFret);
            seed = hashCombine(seed, symbol.diagram->frets.size());
            for (const std::int8_t fret : symbol.diagram->frets) {
                seed =
                    hashCombine(seed, static_cast<std::size_t>(static_cast<unsigned char>(fret)));
            }
        }
        return seed;
    }

    std::vector<core::SharedOptional<core::ChordSymbol>> chords_;
    KeyIndex index_;
};

} // namespace ghostnote::io::detail
