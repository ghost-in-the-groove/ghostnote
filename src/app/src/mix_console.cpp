// SPDX-License-Identifier: AGPL-3.0-or-later
#include "mix_console.hpp"

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/names.hpp>

#include "general_midi.hpp"
#include "mix_lane.hpp"

#include <algorithm>
#include <cmath>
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
    reset();
    if (document_) {
        connect(document_, &ScoreDocument::songChanged, this, &MixConsole::changed);
        connect(document_, &ScoreDocument::songReplaced, this, &MixConsole::reset);
    }
    emit changed();
}

void MixConsole::reset() {
    disabled_.clear();
    recalledSolos_.clear();
    clipboard_.reset();
    emit clipboardChanged();
}

void MixConsole::copyEffect(int channel, int id) {
    const auto place = channelPlace(document_, channel);
    if (!place || id <= 0) {
        return;
    }
    const auto& chain = document_->editedSong()->effects(*place);
    if (const auto index = core::effectIndexOf(chain, static_cast<core::EffectId>(id))) {
        clipboard_ = chain[*index];
        emit clipboardChanged();
    }
}

bool MixConsole::pasteEffect(int channel) {
    const auto place = channelPlace(document_, channel);
    if (!place || !clipboard_) {
        return false;
    }
    auto chain = document_->editedSong()->effects(*place);
    if (chain.size() >= core::kMaxEffects) {
        document_->refuse(tr("The destination chain is full."));
        return false;
    }
    const auto id = core::nextEffectId(chain);
    chain.push_back(*clipboard_);
    chain.back().id = id;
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
    const auto& staff = track.staff(0);
    const int strings = staff.tuning() ? static_cast<int>(staff.tuning()->stringCount()) : 0;
    const auto icon = instrumentIcon(track.instrument().kind, track.instrument().midiProgram,
                                     staff.clef(), strings);
    return {{QStringLiteral("icon"), icon},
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
                            {QStringLiteral("off"), effect.bypassed}});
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
    if (std::ranges::all_of(effects,
                            [bypassed](const auto& e) { return e.bypassed == bypassed; })) {
        return;
    }
    // A round trip through chain bypass preserves individually muted inserts.
    if (bypassed) {
        auto& off = disabled_[channel];
        off.clear();
        for (auto& e : effects) {
            if (e.bypassed) {
                off.push_back(e.id);
            }
            e.bypassed = true;
        }
    } else {
        const auto mask = disabled_.find(channel);
        for (auto& e : effects) {
            e.bypassed = mask != disabled_.end() &&
                         std::ranges::find(mask->second, e.id) != mask->second.end();
        }
        disabled_.erase(channel);
    }
    document_->executeEdit(std::make_unique<core::SetEffects>(
        *place, std::move(effects),
        std::string(bypassed ? core::edit_names::kBypassEffect : core::edit_names::kTurnEffectOn)));
}

void MixConsole::mix(int channel, const QVariantList& linked, const QString& field, double value) {
    const auto place = channelPlace(document_, channel);
    if (!place || !place->track || !std::isfinite(value)) {
        return;
    }
    const auto& song = *document_->editedSong();
    const auto& base = song.track(*place->track).mix();
    Edits edits;
    const auto apply = [&](std::size_t index) {
        auto updated = song.track(index).mix();
        if (field == QLatin1String("volume")) {
            updated.volume = std::clamp(updated.volume + (value - base.volume), 0.0, 1.0);
        } else if (field == QLatin1String("pan")) {
            updated.pan = std::clamp(updated.pan + (value - base.pan), -1.0, 1.0);
        } else if (field == QLatin1String("reverb") || field == QLatin1String("delay")) {
            auto sends = song.track(index).sends();
            (field == QLatin1String("reverb") ? sends.reverb : sends.delay) =
                std::clamp(value, 0.0, 1.0);
            if (auto edit = core::changeTrackSends(song, index, sends)) {
                edits.push_back(std::move(edit));
            }
            return;
        } else if (field == QLatin1String("mute")) {
            updated.mute = value != 0;
        } else if (field == QLatin1String("solo")) {
            updated.solo = value != 0;
        }
        if (auto edit = core::changeTrackMix(song, index, updated)) {
            edits.push_back(std::move(edit));
        }
    };
    apply(*place->track);
    if ((field == QLatin1String("volume") || field == QLatin1String("pan") ||
         field == QLatin1String("mute") || field == QLatin1String("solo")) &&
        linked.contains(channel)) {
        for (qsizetype pos = 0; pos < linked.size(); ++pos) {
            const int other = linked[pos].toInt();
            if (other < 0 || other == channel || linked.indexOf(linked[pos]) != pos) {
                continue;
            }
            if (static_cast<std::size_t>(other) < song.trackCount()) {
                apply(static_cast<std::size_t>(other));
            }
        }
    }
    commit(*document_, std::move(edits), core::edit_names::kChangeMix);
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
    const auto count = song.trackCount();
    std::vector<std::size_t> active;
    for (std::size_t i = 0; i < count; ++i) {
        if (song.track(i).mix().solo) {
            active.push_back(i);
        }
    }
    const bool recall = active.empty();
    if (recall && (recalledCount_ != count || recalledSolos_.empty())) {
        return false;
    }
    Edits edits;
    for (const auto track : recall ? recalledSolos_ : active) {
        auto updated = song.track(track).mix();
        updated.solo = recall;
        edits.push_back(core::changeTrackMix(song, track, updated));
    }
    if (!commit(*document_, std::move(edits), core::edit_names::kChangeMix)) {
        return false;
    }
    recalledSolos_ = std::move(active);
    recalledCount_ = count;
    return true;
}

// Returns have no separate gain in the song. Use an ordinary final Utility
// so playback, export and undo all see exactly the same signal path.
double MixConsole::returnGain(int channel) const {
    if (const auto place = channelPlace(document_, channel)) {
        const auto& effects = document_->editedSong()->effects(*place);
        if (!effects.empty() && effects.back().kind == core::EffectKind::Utility) {
            return effects.back().values[core::UtilityParameter::kGain];
        }
    }
    return 0.0;
}

void MixConsole::setReturnGain(int channel, double db) {
    const auto place = channelPlace(document_, channel);
    if (!place || (channel != -1 && channel != -2) || !std::isfinite(db)) {
        return;
    }
    db = std::clamp(db, -48.0, 24.0);
    const auto& song = *document_->editedSong();
    auto effects = song.effects(*place);
    if (effects.empty() || effects.back().kind != core::EffectKind::Utility) {
        if (db == 0.0) {
            return;
        }
        if (effects.size() >= core::kMaxEffects) {
            document_->refuse(tr("The destination chain is full."));
            return;
        }
        effects.push_back(core::Effect::of(core::EffectKind::Utility));
    }
    auto& gain = effects.back().values[core::UtilityParameter::kGain];
    if (gain == db) {
        return;
    }
    gain = db;
    document_->executeEdit(std::make_unique<core::SetEffects>(
        *place, std::move(effects), std::string(core::edit_names::kChangeEffect)));
}
} // namespace ghostnote::app
