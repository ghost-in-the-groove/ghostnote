// SPDX-License-Identifier: AGPL-3.0-or-later
// Internal: a track's mix changes as an importer reads them, settled by core's
// one rule (core::settleMixChanges()) and given to the song.
#pragma once

#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/song.hpp>

#include "warnings.hpp"

#include <cstddef>
#include <span>
#include <utility>

namespace ghostnote::io::detail {

/// Settles `read`, the mix changes a file gives track `track` of `song` in the
/// order it gives them, and gives the track what they come to: its mix and its
/// instrument's program at the very start, and its changes after it. A drum
/// track's program changes that would have played another program are said
/// as "instrument changes dropped".
inline void settleMix(core::Song& song, std::size_t track, std::span<const core::MixChange> read,
                      Warnings& warnings, core::MixSettling settling = {}) {
    core::SettledMix settled = core::settleMixChanges(song, track, read, settling);
    core::Track& of = song.track(track);
    of.setMix(settled.mix);
    if (settled.sends != of.sends()) {
        of.setSends(settled.sends);
    }
    if (settled.program != of.instrument().midiProgram) {
        of.setMidiProgram(settled.program); // never a drum track's: it keeps its kit
    }
    for (const std::size_t measure : settled.droppedSounds) {
        warnings.add(of.name(), "instrument changes dropped", measure);
    }
    song.setMixChanges(track, std::move(settled.changes));
}

} // namespace ghostnote::io::detail
