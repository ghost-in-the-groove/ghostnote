// SPDX-License-Identifier: AGPL-3.0-or-later
// The colours a Guitar Pro file gives its tracks (ADR-0419).
#pragma once

#include <ghostnote/core/colour.hpp>
#include <ghostnote/core/song.hpp>

#include <cstddef>
#include <optional>
#include <span>

namespace ghostnote::io::detail {

// Gives the song's tracks the colours read for them, one each in order (none
// where the file has none). Guitar Pro gives every track it adds the same
// colour until its author picks others, so the colours count only when two
// of them differ: otherwise the tracks keep the colours they took as they
// were added, which tell them apart.
inline void giveReadColours(core::Song& song,
                            std::span<const std::optional<core::Colour>> colours) {
    std::optional<core::Colour> first;
    bool differ = false;
    for (const std::optional<core::Colour>& colour : colours) {
        if (!colour) {
            continue;
        }
        if (!first) {
            first = colour;
        } else if (*colour != *first) {
            differ = true;
        }
    }
    if (!differ) {
        return;
    }
    for (std::size_t t = 0; t < colours.size() && t < song.trackCount(); ++t) {
        if (colours[t]) {
            song.track(t).setColour(*colours[t]);
        }
    }
}

} // namespace ghostnote::io::detail
