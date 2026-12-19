// SPDX-License-Identifier: AGPL-3.0-or-later
// Internal: the reverb sends MIDI and Guitar Pro files hold (ADR-0347).
#pragma once

#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

namespace ghostnote::io::detail {

/// A send from a file's own scale, 0 to `top`, as TrackSends holds it: 0 to 1,
/// by level (a half-way controller is half the level, as a fader is).
[[nodiscard]] constexpr double sendOf(int value, int top) noexcept {
    return std::clamp(static_cast<double>(value) / static_cast<double>(top), 0.0, 1.0);
}

/// Whether any track of `song` sends to the reverb bus, from its start or in
/// a change of its send during the song (ADR-0456).
[[nodiscard]] inline bool sendsToReverb(const core::Song& song) noexcept {
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const core::Track& track = song.track(t);
        if (track.sends().reverb > 0.0 ||
            std::ranges::any_of(core::changesOf(track, core::MixParameter::ReverbSend),
                                [](const core::MixChange& change) { return change.value > 0.0; })) {
            return true;
        }
    }
    return false;
}

/// The reverb the file's sends go to. A send into an empty bus returns the
/// track dry on top of itself, so a song read with sends and no reverb of its
/// own gets one at its defaults: the player's, as General MIDI holds it.
/// Changes nothing when no track sends or the bus already has an effect.
inline void addReverbForSends(core::Song& song) {
    const core::ChainPlace bus = core::ChainPlace::ofBus(core::Bus::Reverb);
    if (song.effects(bus).empty() && sendsToReverb(song)) {
        song.setEffects(bus, {core::Effect::of(core::EffectKind::Reverb)});
    }
}

} // namespace ghostnote::io::detail
