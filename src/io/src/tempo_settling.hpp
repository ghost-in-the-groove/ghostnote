// SPDX-License-Identifier: AGPL-3.0-or-later
// Internal: the tempo changes an importer reads, settled by core's one rule
// (core::settleTempoChanges(), ADR-0393) and given to the song.
#pragma once

#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo_changes.hpp>

#include "warnings.hpp"

#include <cstddef>
#include <span>

namespace ghostnote::io::detail {

/// Settles `read`, the tempo changes a file gives `song` in the order it gives
/// them, and gives the song what they come to: its start tempo, and each
/// measure's changes (the measures have none yet). Tempos clamped to the range
/// a tempo holds, and those that are no speed, are said.
inline void settleTempos(core::Song& song, std::span<const core::ReadTempo> read,
                         Warnings& warnings) {
    const core::SettledTempos settled = core::settleTempoChanges(song, read);
    song.setStartTempo(settled.start);
    for (const core::PlacedTempo& placed : settled.changes) {
        song.measureHeader(placed.measure).tempoChanges.push_back(placed.change);
    }
    // The warning names the range Tempo::inRange() holds.
    static_assert(core::Tempo::kMinBpm == 10.0 && core::Tempo::kMaxBpm == 999.0);
    for (const std::size_t measure : settled.clamped) {
        warnings.add({}, "tempos outside 10-999 bpm clamped", measure);
    }
    for (const std::size_t measure : settled.dropped) {
        warnings.add({}, "tempos without a speed dropped", measure);
    }
}

} // namespace ghostnote::io::detail
