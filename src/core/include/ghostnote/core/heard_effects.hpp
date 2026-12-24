// SPDX-License-Identifier: AGPL-3.0-or-later
// What of the chains, the rigs and the sends of a song is heard while it
// plays, and whether two songs hear alike: the question playback asks after an
// edit to know whether to take the song's effects again.
#pragma once

#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

namespace ghostnote::core {

// Two of anything below are alike when playback, handed the one after the
// other, would sound different in nothing it takes at rest (ADR-0441): the
// kinds, switches, values, cables, followed parameters and files of every
// effect of every chain, send and rig, a rig's trim and its macros' values and
// targets. What is left out is named at each function, and is the sequence's
// (what changes during the song, the snapshots a rig change plays) or is not
// sound at all (names, places on the board, identifiers of effects in a
// chain). A file whose bytes could not be read is alike to no file found, even
// with the same digest: it plays nothing (ADR-0447).
//
// Each reads its parts through the types' own `operator==` wherever every
// field of a part is heard; the fields left out are listed in
// tests/core/test_heard_effects.cpp, which changes each field in turn, so that
// a field added to one of these types must be put in or left out there.

/// Alike in kind, bypass and values. Left out: its identifier in its chain
/// and its changes during the song.
[[nodiscard]] bool sameHeard(const Effect& a, const Effect& b) noexcept;

/// Alike in identifier, effect, cables, followed parameters and files. Left
/// out: its place on the board and an amp's circuit.
[[nodiscard]] bool sameHeard(const RigBlock& a, const RigBlock& b) noexcept;

/// Alike in slot, value and targets. Left out: its name and its changes
/// during the song.
[[nodiscard]] bool sameHeard(const RigMacro& a, const RigMacro& b) noexcept;

/// Alike in identifier, trim, blocks and macros. Left out: its name, the
/// identifier its next block gets and its snapshots.
[[nodiscard]] bool sameHeard(const Rig& a, const Rig& b) noexcept;

/// Alike in chain, rigs and sends.
[[nodiscard]] bool sameHeard(const Track& a, const Track& b) noexcept;

/// Alike in every track and in the buses' chains: playback takes nothing
/// else of the song's effects. A song and itself are, without a look.
[[nodiscard]] bool sameHeard(const Song& a, const Song& b);

} // namespace ghostnote::core
