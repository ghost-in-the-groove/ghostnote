// SPDX-License-Identifier: AGPL-3.0-or-later
#include "song_memory.hpp"

#include <ghostnote/core/names.hpp>

#include "score_document.hpp"

#include <algorithm>
#include <unordered_set>

namespace ghostnote::app {

SongMemory& SongMemory::of(ScoreDocument& document) {
    auto* memory = document.findChild<SongMemory*>(Qt::FindDirectChildrenOnly);
    if (memory == nullptr) {
        memory = new SongMemory(&document); // the document's child, gone with it
    } else if (memory->song_ != document.documentNumber()) {
        memory->effects.clear();
        memory->offInserts.clear();
        memory->copiedEffect.reset();
        memory->recalledSolos.clear();
        memory->console.reset();
    }
    memory->song_ = document.documentNumber();
    return *memory;
}

QString keptPlace(const ScoreDocument& document, const core::ChainPlace& place) {
    return place.track ? QStringLiteral("track:%1").arg(document.trackNumbers().of(*place.track))
                       : QString::fromUtf8(core::nameOf(place.bus));
}

bool addingEffects(ScoreDocument& document, const std::function<bool()>& edit) {
    SongMemory* memory = &SongMemory::of(document);
    const core::Song& song = *document.editedSong();

    // Each chain by the console's channel, a track by its number and a bus by
    // -1, -2 or -3, and what is kept under its effects.
    std::map<std::int64_t, const std::vector<core::Effect>*> chains;
    std::unordered_set<std::string> live;
    const auto look = [&](std::int64_t channel, const core::ChainPlace& place) {
        const std::vector<core::Effect>& chain = song.effects(place);
        chains.emplace(channel, &chain);
        const QString at = keptPlace(document, place);
        for (const core::Effect& effect : chain) {
            live.insert(QStringLiteral("%1:%2").arg(at).arg(effect.id).toStdString());
        }
    };
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        look(static_cast<std::int64_t>(document.trackNumbers().of(t)),
             core::ChainPlace::ofTrack(t));
    }
    for (const core::Bus bus : {core::Bus::Reverb, core::Bus::Delay, core::Bus::Master}) {
        look(-1 - static_cast<std::int64_t>(bus), core::ChainPlace::ofBus(bus));
    }

    // What is under none of them. A rig's blocks are the rig editor's.
    std::vector<std::pair<std::string, std::shared_ptr<KeptEffect>>> kept;
    for (const auto& each : memory->effects) {
        if (!each.first.starts_with("rig:") && !live.contains(each.first)) {
            kept.emplace_back(each.first, nullptr);
        }
    }
    struct Off {
        std::int64_t channel;
        core::EffectId id;
        bool stood = false;
    };
    std::vector<Off> off;
    for (const auto& [channel, ids] : memory->offInserts) {
        const auto chain = chains.find(channel);
        for (const core::EffectId id : ids) {
            if (chain == chains.end() ||
                std::ranges::find(*chain->second, id, &core::Effect::id) == chain->second->end()) {
                off.push_back({.channel = channel, .id = id});
            }
        }
    }

    // Done or undone, what is kept and what stood aside change places.
    document.followNextEdit([memory, kept = std::move(kept), off = std::move(off)](bool) mutable {
        for (auto& [key, aside] : kept) {
            std::shared_ptr<KeptEffect> was;
            if (const auto found = memory->effects.find(key); found != memory->effects.end()) {
                was = std::move(found->second);
                memory->effects.erase(found);
            }
            if (aside) {
                memory->effects.emplace(key, std::move(aside));
            }
            aside = std::move(was);
        }
        for (Off& each : off) {
            std::vector<core::EffectId>& ids = memory->offInserts[each.channel];
            const bool stood = std::erase(ids, each.id) > 0;
            if (each.stood) {
                ids.push_back(each.id);
            }
            each.stood = stood;
        }
    });
    const bool done = edit();
    document.followNextEdit({});
    return done;
}

} // namespace ghostnote::app
