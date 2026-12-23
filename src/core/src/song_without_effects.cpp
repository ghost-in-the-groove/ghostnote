// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/song_without_effects.hpp>

#include <algorithm>
#include <cstddef>
#include <utility>
#include <vector>

namespace ghostnote::core {
namespace {

bool movesSend(const MixChange& change) noexcept {
    return change.parameter == MixParameter::ReverbSend ||
           change.parameter == MixParameter::DelaySend;
}

} // namespace

Song songWithoutEffects(const Song& song) {
    Song heard = song;
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        const Track& track = song.track(t);
        if (!std::ranges::all_of(track.effects(), &Effect::bypassed)) {
            std::vector<Effect> effects = track.effects();
            for (Effect& effect : effects) {
                effect.bypassed = true;
            }
            heard.setEffects(ChainPlace::ofTrack(t), std::move(effects));
        }
        if (std::ranges::any_of(track.mixChanges(), movesSend)) {
            std::vector<MixChange> changes = track.mixChanges();
            std::erase_if(changes, movesSend);
            heard.setMixChanges(t, std::move(changes));
        }
        if (track.sends() != TrackSends{}) {
            heard.track(t).setSends({});
        }
    }
    return heard;
}

Song songWithEffectFlipped(const Song& song, const ChainEffectAddress& address) {
    Song heard = song;
    if (address.place.track && *address.place.track >= song.trackCount()) {
        return heard;
    }
    std::vector<Effect> effects = song.effects(address.place);
    const auto found = std::ranges::find(effects, address.effect, &Effect::id);
    if (found != effects.end()) {
        found->bypassed = !found->bypassed;
        heard.setEffects(address.place, std::move(effects));
    }
    return heard;
}

bool movesSends(const Song& song) noexcept {
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        if (std::ranges::any_of(song.track(t).mixChanges(), movesSend)) {
            return true;
        }
    }
    return false;
}

} // namespace ghostnote::core
