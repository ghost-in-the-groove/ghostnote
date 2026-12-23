// SPDX-License-Identifier: AGPL-3.0-or-later
// Internal: the amps and pedals of a Guitar Pro 6 to 8 sound as a rig (ADR-0433).
#pragma once

#include <ghostnote/core/rig.hpp>

#include <pugixml.hpp>

#include <optional>
#include <string>
#include <vector>

namespace ghostnote::io::detail {

/// What a track's sound holds of the Rhythm Section Engine's effect chain.
struct SoundRig {
    /// The rig the chain reads as, in the chain's order; none when no effect of
    /// it is heard (an empty chain, a chain of bypassed effects, or effects
    /// that have no counterpart).
    std::optional<core::Rig> rig;
    /// A fixed studio chain can be edited directly in the mixer.
    bool studioOnly = false;
    /// The ids of the effects heard that have no counterpart, once each, in the
    /// order they were met.
    std::vector<std::string> dropped;
};

/// Older files may name a preset without storing the individual controls.
[[nodiscard]] std::optional<core::Rig> legacyRig(const std::string& label);

/// Read the master bus with the same effect mappings as a track.
[[nodiscard]] SoundRig masterChain(pugi::xml_node master);

/// The name a rig made of a `<Sound>` node has: the sound's label, else its
/// name.
[[nodiscard]] std::string rigNameOf(pugi::xml_node sound);

/// The rig of a `<Sound>` node: its `<RSE><EffectChain>`.
[[nodiscard]] SoundRig rigOfSound(pugi::xml_node sound);

} // namespace ghostnote::io::detail
