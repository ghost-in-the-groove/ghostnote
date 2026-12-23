// SPDX-License-Identifier: AGPL-3.0-or-later
// An effect's parameters at their defaults, and put back to them as one edit
// (ADR-0413): the reset of an effect's header and of a folded section.
#pragma once

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include <cstddef>
#include <memory>
#include <span>

namespace ghostnote::core {

/// Whether the parameters at the places `parameters` (every one of its
/// kind's when empty) of `effect` stand at their defaults
/// (EffectParameter::initial). Its identifier, its switch and its changes
/// during the song do not count: an effect is not compared with
/// Effect::of(), whose identifier differs (ADR-0415). A place its kind lacks
/// is left out. With `to` (a kind's every value, in order: the player's own
/// defaults for it, ADR-0457) they stand where `to` says instead; `to` of
/// another size than the kind's is not used.
[[nodiscard]] bool effectAtDefaults(const Effect& effect,
                                    std::span<const std::size_t> parameters = {},
                                    std::span<const double> to = {}) noexcept;

/// Puts the parameters at the places `parameters` (every one when empty) of
/// effect `index` of the chain at `place` back to their defaults: "Reset
/// effect". Its identifier, its switch and its changes during the song stay.
/// Null when they stand there already. Throws std::out_of_range for a
/// missing effect or a parameter its kind lacks.
[[nodiscard]] std::unique_ptr<Command> resetEffect(const Song& song, ChainPlace place,
                                                   std::size_t index,
                                                   std::span<const std::size_t> parameters = {},
                                                   std::span<const double> to = {});

/// Puts the parameters at the places `parameters` (every one when empty) of a
/// rig's block back to their defaults: "Reset block". Its identifier, its
/// switch, its place on the board, its cables, the parameters that follow a
/// lane and its changes during the song stay. Null when they stand there
/// already. Throws std::out_of_range for a missing track, rig or block, or a
/// parameter its kind lacks.
[[nodiscard]] std::unique_ptr<Command> resetRigBlock(const Song& song, std::size_t track, RigId rig,
                                                     RigBlockId block,
                                                     std::span<const std::size_t> parameters = {},
                                                     std::span<const double> to = {});

} // namespace ghostnote::core
