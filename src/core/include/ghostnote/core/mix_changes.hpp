// SPDX-License-Identifier: AGPL-3.0-or-later
// A track's mix changes (ADR-0191, ADR-0208) asked by parameter, place and play
// order, and settled from what a file gives. The track keeps them as one list
// in order (Track::mixChanges()); these questions are what readers of that list
// need, so that none of them searches or filters it itself.
#pragma once

#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/placed_changes.hpp>
#include <ghostnote/core/song.hpp>

#include <algorithm>
#include <cstddef>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace ghostnote::core {

/// The changes of `parameter` among `changes` (a track's, in order), in order:
/// a view of them, nothing copied.
[[nodiscard]] inline auto changesOf(std::span<const MixChange> changes, MixParameter parameter) {
    return changes | std::views::filter([parameter](const MixChange& change) {
               return change.parameter == parameter;
           });
}
[[nodiscard]] inline auto changesOf(const Track& track, MixParameter parameter) {
    return changesOf(track.mixChanges(), parameter);
}

/// Whether `track` changes `parameter` during the song.
[[nodiscard]] bool hasChanges(const Track& track, MixParameter parameter) noexcept;

/// Whether `track` changes its volume or its pan during the song: what a
/// lane of the mix draws (the program is drawn in the score, ADR-0208).
[[nodiscard]] bool hasLevelChanges(const Track& track) noexcept;

/// Whether `track` changes a send (to the reverb or the delay) during the
/// song (ADR-0456).
[[nodiscard]] bool hasSendChanges(const Track& track) noexcept;

/// The changes of `changes` (a track's, in order) in measure `measure`, in
/// order: a part of the list, nothing copied.
[[nodiscard]] inline std::span<const MixChange> changesIn(std::span<const MixChange> changes,
                                                          std::size_t measure) noexcept {
    return placedIn(changes, measure);
}
[[nodiscard]] inline std::span<const MixChange> changesIn(const Track& track,
                                                          std::size_t measure) noexcept {
    return changesIn(track.mixChanges(), measure);
}

/// What `parameter` of `track` is before its first change: its mix's volume
/// or pan, its instrument's program or its sends' level.
[[nodiscard]] double startValue(const Track& track, MixParameter parameter) noexcept;

/// The value of `parameter` of track `track` `offset` whole notes into
/// `measure`, as written: the last change's at or before it, moving in a
/// straight line in the score's time after a gradual change to the next
/// change's value, and startValue() before the first change. Throws
/// std::out_of_range for a missing track.
[[nodiscard]] double mixValueAt(const Song& song, std::size_t track, MixParameter parameter,
                                std::size_t measure, const Fraction& offset);

/// The program `track` plays just before `offset` whole notes into
/// `measure` (ADR-0208): its last sound change before that place, or its
/// instrument's. A sound change there that names it is none.
[[nodiscard]] int programBefore(const Track& track, std::size_t measure,
                                const Fraction& offset) noexcept;

/// Where each of `changes` (a track's, in order) is in whole notes from the
/// start of `song`, as written: one walk over the measures.
[[nodiscard]] std::vector<Fraction> writtenPlaces(const Song& song,
                                                  std::span<const MixChange> changes);

/// Calls `visit(k, change)` for each of `track`'s changes every time its
/// measure is played, `order` being the measures as played
/// (Song::playOrder()) and `k` the index in it of that time: in order of
/// play, then of place (ADR-0191).
template <class Visit>
void forEachPlayed(const Track& track, std::span<const std::size_t> order, Visit&& visit) {
    forEachPlayedChange(std::span<const MixChange>(track.mixChanges()), order,
                        std::forward<Visit>(visit));
}

/// Whether two versions of a track's changes hold the same sound changes
/// (ADR-0208): the same programs at the same places.
[[nodiscard]] bool sameSoundChanges(std::span<const MixChange> a,
                                    std::span<const MixChange> b) noexcept;

/// The measures where the sound changes of two versions of a track's changes
/// differ: one added, taken away or to another program. In order, each once.
[[nodiscard]] std::vector<std::size_t> soundChangeMeasures(std::span<const MixChange> was,
                                                           std::span<const MixChange> is);

/// How a format's mix changes are settled (settleMixChanges()).
struct MixSettling {
    /// A sudden volume or pan change stays where it repeats the value in
    /// force, as Guitar Pro's mix tables are read (ADR-0194).
    bool keepRepeatedLevels = false;
};

/// A track's mix changes as a file gives them, settled for
/// Song::setMixChanges().
struct SettledMix {
    TrackMix mix{};     ///< the track's, its volume and pan set by changes at the very start
    TrackSends sends{}; ///< the track's, set by send changes at the very start
    int program = 0;    ///< its instrument's, set by a program change at the very start
    std::vector<MixChange> changes{}; ///< in order, at most one per place and parameter
    /// The measures of a drum track's program changes that would have played
    /// another program than its kit's after the start: it plays its kit, so
    /// they go, said as "instrument changes dropped". In order, a measure
    /// once for each such change.
    std::vector<std::size_t> droppedSounds{};
};

/// Settles `read`, the mix changes a file gives track `track` of `song`
/// (whose measures are in place), in the order the file gives them; one rule
/// for every format:
///
/// - one outside the song's measures (past its last measure, or before the
///   start or past the end of its own) changes nothing;
/// - of several of one parameter at one place, the last read counts;
/// - one at the very start of the song is the track's own: a volume or pan
///   sets its mix, a program its instrument's (ADR-0191, ADR-0208); a gradual
///   one sets it and stays, moving on from there;
/// - a sudden one that leaves the value in force as it was is none, unless
///   the change before it of its parameter is gradual (it is where that one
///   arrives) or `settling` keeps it;
/// - a drum track plays its kit: its program changes go, those after the
///   start that name another program than the kit's in `droppedSounds`.
///
/// Throws std::out_of_range for a missing track.
[[nodiscard]] SettledMix settleMixChanges(const Song& song, std::size_t track,
                                          std::span<const MixChange> read,
                                          MixSettling settling = {});

} // namespace ghostnote::core
