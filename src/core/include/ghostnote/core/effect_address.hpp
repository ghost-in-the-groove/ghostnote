// SPDX-License-Identifier: AGPL-3.0-or-later
// One effect at an address (ADR-0464). An effect of a chain and a block of a
// rig are the same model: the same values, macros, presets and bypass. These
// verbs edit "the effect at an address" by one set of rules; the address only
// says how the effect is reached, and each edit is one undo step of what
// holds it (a chain's SetEffects, a track's SetRigs).
#pragma once

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/effect_macros.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>

#include <cstddef>
#include <memory>
#include <span>
#include <string_view>
#include <variant>

namespace ghostnote::core {

class Song;

/// The effect whose identifier is `effect` (ADR-0415) in the chain at `place`.
struct ChainEffectAddress {
    ChainPlace place{};
    EffectId effect = 0;

    friend bool operator==(const ChainEffectAddress&, const ChainEffectAddress&) = default;
};

/// Block `block` of rig `rig` of track `track` (ADR-0410).
struct RigBlockAddress {
    std::size_t track = 0;
    RigId rig = 0;
    RigBlockId block = 0;

    friend bool operator==(const RigBlockAddress&, const RigBlockAddress&) = default;
};

/// Where an effect is: in a chain or in a rig.
using EffectAddress = std::variant<ChainEffectAddress, RigBlockAddress>;

/// The address of effect `index` (its place) of the chain at `place`. Throws
/// std::out_of_range for a missing track or effect.
[[nodiscard]] EffectAddress chainEffectAddress(const Song& song, ChainPlace place,
                                               std::size_t index);

/// The effect at `address`, or null when the song has none there.
[[nodiscard]] const Effect* findEffect(const Song& song, const EffectAddress& address) noexcept;

/// The effect at `address`. Throws std::out_of_range naming what is missing:
/// the track, the effect, the rig or the block.
[[nodiscard]] const Effect& effectAt(const Song& song, const EffectAddress& address);

// Each verb below is one undo step, null when nothing would change, and
// throws std::out_of_range for a missing effect or for a parameter, macro or
// preset its kind lacks. A step is named for what holds the effect: "Change
// effect" in a chain, "Change block" in a rig, and so on.

/// Sets parameter `parameter` of the effect at `address` to `value`, as it
/// is typed: a value the parameter does not allow is refused, naming its
/// range (std::invalid_argument).
[[nodiscard]] std::unique_ptr<Command> setEffectParameter(const Song& song,
                                                          const EffectAddress& address,
                                                          std::size_t parameter, double value);

/// Sets the parameters `values` of the effect at `address` as one step,
/// named `name` (with none, as setEffectParameter() names it). Each value is
/// held to what its parameter allows, as a knob, a macro and a preset hold
/// theirs.
[[nodiscard]] std::unique_ptr<Command> setEffectParameters(const Song& song,
                                                           const EffectAddress& address,
                                                           std::span<const ParameterValue> values,
                                                           std::string_view name = {});

/// Moves macro `macro` (its place in effectMacros(kind)) of the effect at
/// `address` to `position` (0 to 1): what macroValues() sets, as
/// setEffectParameters() sets it. Null when the macro does not apply.
[[nodiscard]] std::unique_ptr<Command>
setEffectMacro(const Song& song, const EffectAddress& address, std::size_t macro, double position);

/// Applies preset `preset` (its place in effectPresets(kind)) to the effect
/// at `address`: "Apply preset".
[[nodiscard]] std::unique_ptr<Command>
setEffectPreset(const Song& song, const EffectAddress& address, std::size_t preset);

/// Puts parameters `parameters` (every one when empty) of the effect at
/// `address` back to their defaults: "Reset effect" or "Reset block". With
/// `to` (a kind's every value, in order: the player's own defaults for it,
/// ADR-0457) back to those instead of the kind's own. Null when they stand
/// there already. Throws std::invalid_argument for another number of values
/// than the kind has.
[[nodiscard]] std::unique_ptr<Command> resetEffect(const Song& song, const EffectAddress& address,
                                                   std::span<const std::size_t> parameters = {},
                                                   std::span<const double> to = {});

/// Bypasses the effect at `address`, or turns it on again: "Bypass effect"
/// or "Turn effect on", "Bypass block" or "Turn block on".
[[nodiscard]] std::unique_ptr<Command> bypassEffect(const Song& song, const EffectAddress& address,
                                                    bool bypassed);

} // namespace ghostnote::core
