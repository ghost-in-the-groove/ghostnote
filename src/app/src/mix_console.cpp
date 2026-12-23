// SPDX-License-Identifier: AGPL-3.0-or-later
#include "mix_console.hpp"

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/names.hpp>

#include "mix_lane.hpp"
#include "song_memory.hpp"
#include "track_icons.hpp"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ghostnote::app {
namespace {
using namespace ghostnote::core;

std::optional<ChainPlace> channelPlace(const ScoreDocument* document, int channel) {
    if (!document || !document->editedSong()) {
        return {};
    }
    if (channel >= 0 && static_cast<std::size_t>(channel) < document->editedSong()->trackCount()) {
        return ChainPlace::ofTrack(static_cast<std::size_t>(channel));
    }
    switch (channel) {
    case -1:
        return ChainPlace::ofBus(Bus::Reverb);
    case -2:
        return ChainPlace::ofBus(Bus::Delay);
    case -3:
        return ChainPlace::ofBus(Bus::Master);
    default:
        return {};
    }
}

// A return's fader is no insert: switching its chain off leaves it be.
bool faderOfReturn(const ChainPlace& place, const Effect& effect) {
    return !place.track && place.bus != Bus::Master && isReturnFader(effect);
}

using Edits = std::vector<std::unique_ptr<Command>>;
bool commit(ScoreDocument& document, Edits edits, std::string_view name) {
    if (edits.empty()) {
        return false;
    }
    if (edits.size() == 1) {
        return document.executeEdit(std::move(edits.front()));
    }
    return document.executeEdit(
        std::make_unique<CommandGroup>(std::string(name), std::move(edits)));
}
} // namespace

void MixConsole::setDocument(ScoreDocument* document) {
    if (document_ == document) {
        return;
    }
    if (document_) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    if (document_) {
        connect(document_, &ScoreDocument::songChanged, this, &MixConsole::changed);
        connect(document_, &ScoreDocument::songReplaced, this, &MixConsole::clipboardChanged);
    }
    emit clipboardChanged();
    emit changed();
}

bool MixConsole::canPaste() const {
    return document_ && SongMemory::of(*document_).copiedEffect.has_value();
}

void MixConsole::copyEffect(int channel, int id) {
    const auto place = channelPlace(document_, channel);
    if (!place || id <= 0) {
        return;
    }
    const auto& chain = document_->editedSong()->effects(*place);
    if (const auto index = core::effectIndexOf(chain, static_cast<core::EffectId>(id))) {
        SongMemory::of(*document_).copiedEffect = chain[*index];
        emit clipboardChanged();
    }
}

bool MixConsole::pasteEffect(int channel) {
    const auto place = channelPlace(document_, channel);
    if (!place || !canPaste()) {
        return false;
    }
    const core::Effect& copied = *SongMemory::of(*document_).copiedEffect;
    auto chain = document_->editedSong()->effects(*place);
    if (chain.size() >= core::kMaxEffects) {
        document_->refuse(tr("The destination chain is full."));
        return false;
    }
    const auto id = core::nextEffectId(chain);
    chain.push_back(copied);
    chain.back().id = id;
    // Changes of measures removed since it was copied, or past the end of one
    // now shorter, stay behind.
    const core::Song& song = *document_->editedSong();
    std::erase_if(chain.back().changes, [&song](const core::EffectChange& change) {
        return change.measure >= song.measureCount() ||
               change.offset >= song.measureHeader(change.measure).timeSignature.measureLength();
    });
    return document_->executeEdit(std::make_unique<core::SetEffects>(
        *place, std::move(chain), std::string(core::edit_names::kAddEffect)));
}

QVariantMap MixConsole::channelMix(int channel) const {
    const auto place = channelPlace(document_, channel);
    if (!place || !place->track) {
        return {};
    }
    const auto& track = document_->editedSong()->track(*place->track);
    const auto& mix = track.mix();
    return {{QStringLiteral("icon"), trackIcon(track, automaticIcon(track))},
            {QStringLiteral("volume"), mix.volume},
            {QStringLiteral("pan"), mix.pan},
            {QStringLiteral("mute"), mix.mute},
            {QStringLiteral("solo"), mix.solo},
            {QStringLiteral("reverb"), track.sends().reverb},
            {QStringLiteral("delay"), track.sends().delay}};
}

QVariantList MixConsole::inserts(int channel) const {
    QVariantList result;
    if (const auto place = channelPlace(document_, channel)) {
        const auto& chain = document_->editedSong()->effects(*place);
        result.reserve(static_cast<qsizetype>(chain.size()));
        for (const auto& effect : chain) {
            result.append(
                QVariantMap{{QStringLiteral("effectId"), static_cast<int>(effect.id)},
                            {QStringLiteral("name"), formatEffectName(effect.kind)},
                            {QStringLiteral("kind"), QString::fromUtf8(core::nameOf(effect.kind))},
                            {QStringLiteral("off"), effect.bypassed},
                            {QStringLiteral("fader"), faderOfReturn(*place, effect)}});
        }
    }
    return result;
}

bool MixConsole::transfer(int from, int id, int to, int before, bool copy) {
    const auto src = channelPlace(document_, from);
    const auto dst = channelPlace(document_, to);
    if (!src || !dst || id <= 0 || before < 0) {
        return false;
    }
    const auto& song = *document_->editedSong();
    const auto& original = song.effects(*src);
    const auto index = core::effectIndexOf(original, static_cast<core::EffectId>(id));
    const auto& dest = song.effects(*dst);
    auto slot = static_cast<std::size_t>(before);
    if (!index || slot > dest.size()) {
        return false;
    }
    if (from == to && !copy) {
        if (slot > *index) {
            --slot;
        }
        return slot != *index && document_->executeEdit(core::moveEffect(song, *src, *index, slot));
    }
    if (dest.size() >= core::kMaxEffects) {
        document_->refuse(tr("The destination chain is full."));
        return false;
    }
    auto next = dest;
    auto effect = original[*index];
    effect.id = core::nextEffectId(dest);
    next.insert(next.begin() + static_cast<std::ptrdiff_t>(slot), std::move(effect));
    const auto name = copy ? core::edit_names::kAddEffect : core::edit_names::kMoveEffect;
    Edits edits;
    edits.push_back(std::make_unique<core::SetEffects>(*dst, std::move(next), std::string(name)));
    if (!copy) {
        edits.push_back(core::removeEffect(song, *src, *index));
    }
    return commit(*document_, std::move(edits), name);
}

void MixConsole::bypass(int channel, bool bypassed) {
    const auto place = channelPlace(document_, channel);
    if (!place) {
        return;
    }
    auto effects = document_->editedSong()->effects(*place);
    if (std::ranges::all_of(effects, [bypassed, &place](const auto& e) {
            return faderOfReturn(*place, e) || e.bypassed == bypassed;
        })) {
        return;
    }
    // A round trip through chain bypass preserves individually muted inserts.
    auto& memory = SongMemory::of(*document_).offInserts;
    const std::int64_t key =
        place->track ? static_cast<std::int64_t>(document_->trackNumbers().of(*place->track))
                     : channel;
    if (bypassed) {
        auto& off = memory[key];
        off.clear();
        for (auto& e : effects) {
            if (faderOfReturn(*place, e)) {
                continue;
            }
            if (e.bypassed) {
                off.push_back(e.id);
            }
            e.bypassed = true;
        }
    } else {
        const auto mask = memory.find(key);
        for (auto& e : effects) {
            if (!faderOfReturn(*place, e)) {
                e.bypassed = mask != memory.end() &&
                             std::ranges::find(mask->second, e.id) != mask->second.end();
            }
        }
        memory.erase(key);
    }
    document_->executeEdit(std::make_unique<core::SetEffects>(
        *place, std::move(effects),
        std::string(bypassed ? core::edit_names::kBypassEffect : core::edit_names::kTurnEffectOn)));
}

// Inspect a return on demand. A track whose send starts at zero can still
// feed the return later in the song.
QVariantList MixConsole::senders(int channel) const {
    QVariantList senders;
    if ((channel != -1 && channel != -2) || !document_ || !document_->editedSong()) {
        return senders;
    }
    const auto& song = *document_->editedSong();
    const auto parameter =
        channel == -1 ? core::MixParameter::ReverbSend : core::MixParameter::DelaySend;
    for (std::size_t i = 0; i < song.trackCount(); ++i) {
        const auto& track = song.track(i);
        const double initial = channel == -1 ? track.sends().reverb : track.sends().delay;
        if (initial > 0 ||
            std::ranges::any_of(track.mixChanges(), [parameter](const core::MixChange& change) {
                return change.parameter == parameter && change.value > 0;
            })) {
            senders.append(static_cast<int>(i));
        }
    }
    return senders;
}

bool MixConsole::toggleSolos() {
    if (!document_ || !document_->editedSong()) {
        return false;
    }
    const auto& song = *document_->editedSong();
    auto& memory = SongMemory::of(*document_);
    std::vector<std::uint64_t> active;
    for (std::size_t i = 0; i < song.trackCount(); ++i) {
        if (song.track(i).mix().solo) {
            active.push_back(document_->trackNumbers().of(i));
        }
    }
    const bool recall = active.empty();
    Edits edits;
    for (const std::uint64_t number : recall ? memory.recalledSolos : active) {
        const std::optional<std::size_t> track = document_->trackNumbers().at(number);
        if (!track) {
            continue; // removed since
        }
        auto updated = song.track(*track).mix();
        updated.solo = recall;
        edits.push_back(core::changeTrackMix(song, *track, updated));
    }
    if (!commit(*document_, std::move(edits), core::edit_names::kChangeMix)) {
        return false;
    }
    memory.recalledSolos = std::move(active);
    return true;
}
} // namespace ghostnote::app
