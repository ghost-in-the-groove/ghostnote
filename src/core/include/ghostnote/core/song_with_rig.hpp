// SPDX-License-Identifier: AGPL-3.0-or-later
// A guitar rig heard on a track before it is chosen (ADR-0441, section 4).
#pragma once

#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>

namespace ghostnote::core {

/// `song` as it would sound with `rig` on track `track` from the first note to
/// the last: the track's rigs are that one alone, and it changes rig nowhere.
/// A pure function, which is what an audition plays (ADR-0441): the song it is
/// given is not touched, and the result shares with it what the model lets it
/// share (the measures of every track, as any copy of a song does).
///
/// `rig.id` is the identifier the rig has on the track; 0 takes the one of the
/// track's first rig, which the rig then replaces, or 1 for a track with none.
/// `snapshot` is the slot of `rig` it plays from the start, none for the rig
/// as it stands. What the rig carries of its own (macros, snapshots, lanes)
/// goes with it; what the track's rigs and its changes carried does not.
///
/// Throws std::out_of_range for a missing track, and std::invalid_argument
/// when `rig` is not one a track may hold (checkRig()), has none of `snapshot`
/// or has lanes outside the song's measures.
[[nodiscard]] Song songWithRig(const Song& song, std::size_t track, Rig rig,
                               std::optional<std::uint8_t> snapshot = std::nullopt);

} // namespace ghostnote::core
