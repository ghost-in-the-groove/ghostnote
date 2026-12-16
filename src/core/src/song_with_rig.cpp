// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/song_with_rig.hpp>

#include <format>
#include <stdexcept>
#include <utility>
#include <vector>

namespace ghostnote::core {

Song songWithRig(const Song& song, std::size_t track, Rig rig,
                 std::optional<std::uint8_t> snapshot) {
    if (track >= song.trackCount()) {
        throw std::out_of_range(std::format("songWithRig: no track {}", track));
    }
    if (rig.id == 0) {
        const std::vector<Rig>& held = song.track(track).rigs();
        rig.id = held.empty() ? RigId{1} : held.front().id;
    }
    if (snapshot && rig.snapshot(*snapshot) == nullptr) {
        throw std::invalid_argument(
            std::format("songWithRig: the rig has no snapshot in slot {}", int{*snapshot}));
    }
    const RigId id = rig.id;
    Song heard = song;
    // The changes go first: they name rigs the track is about to lose.
    heard.setRigChanges(track, {});
    std::vector<Rig> rigs;
    rigs.push_back(std::move(rig));
    heard.setRigs(track, std::move(rigs));
    if (snapshot) {
        heard.setRigChanges(
            track,
            {RigChange{.measure = 0, .offset = Fraction{}, .rig = id, .snapshot = snapshot}});
    }
    return heard;
}

} // namespace ghostnote::core
