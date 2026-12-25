// SPDX-License-Identifier: AGPL-3.0-or-later
#include "mix_console.hpp"

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/names.hpp>

#include "effect_pages.hpp"
#include "mix_lane.hpp"
#include "song_memory.hpp"
#include "track_icons.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <utility>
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

/// How far along its range the value that says most of `effect` is, from 0 to
/// 1; -1 for a kind without one.
double amountOf(const Effect& effect) {
    // Every channel's inserts are read at each change of the mix.
    static const auto kMain = [] {
        std::array<std::optional<std::size_t>, kEnumCount<EffectKind>> main{};
        for (std::size_t kind = 0; kind < main.size(); ++kind) {
            main[kind] = mainParameter(static_cast<EffectKind>(kind));
        }
        return main;
    }();
    const auto at = kMain[static_cast<std::size_t>(effect.kind)];
    return at && *at < effect.values.size()
               ? effectShare(effectParameters(effect.kind)[*at], effect.values[*at])
               : -1.0;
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
        connect(document_, &ScoreDocument::songChanged, this, &MixConsole::followTracks);
        connect(document_, &ScoreDocument::songChanged, this, &MixConsole::changed);
        connect(document_, &ScoreDocument::songReplaced, this, &MixConsole::followTracks);
        connect(document_, &ScoreDocument::songReplaced, this, &MixConsole::clipboardChanged);
    }
    numbers_ = trackNumbers();
    emit tracksChanged();
    emit clipboardChanged();
    emit changed();
}

std::vector<std::uint64_t> MixConsole::trackNumbers() const {
    std::vector<std::uint64_t> numbers;
    if (document_ && document_->editedSong()) {
        const std::size_t count = document_->editedSong()->trackCount();
        numbers.reserve(count);
        for (std::size_t i = 0; i < count; ++i) {
            numbers.push_back(document_->trackNumbers().of(i));
        }
    }
    return numbers;
}

void MixConsole::followTracks() {
    std::vector<std::uint64_t> now = trackNumbers();
    if (now != numbers_) {
        numbers_ = std::move(now);
        emit tracksChanged();
    }
}

QVariantMap MixConsole::keptView() const {
    if (!document_) {
        return {};
    }
    const std::optional<KeptConsole>& kept = SongMemory::of(*document_).console;
    if (!kept) {
        return {};
    }
    const auto& numbers = document_->trackNumbers();
    const auto places = [&](const std::vector<std::uint64_t>& of) {
        QVariantList list;
        for (const std::uint64_t number : of) {
            if (const auto track = numbers.at(number)) {
                list.append(static_cast<int>(*track));
            }
        }
        return list;
    };
    // A track that came since goes after the one before it in the score.
    QVariantList order = places(kept->order);
    if (!order.isEmpty()) {
        for (int track = 0; track < static_cast<int>(numbers_.size()); ++track) {
            if (!order.contains(track)) {
                order.insert(track == 0 ? 0 : order.indexOf(track - 1) + 1, track);
            }
        }
    }
    QVariantMap sideEffects;
    for (const auto& [number, effect] : kept->sideEffects) {
        if (const auto track = numbers.at(number)) {
            sideEffects.insert(QString::number(*track), effect);
        }
    }
    QVariantMap view{{QStringLiteral("automating"), kept->automating},
                     {QStringLiteral("mode"), kept->mode},
                     {QStringLiteral("order"), order},
                     {QStringLiteral("hidden"), places(kept->hidden)},
                     {QStringLiteral("linked"), places(kept->linked)},
                     {QStringLiteral("sides"), places(kept->sides)},
                     {QStringLiteral("sideEffects"), sideEffects}};
    if (kept->channel < 0) {
        view.insert(QStringLiteral("channel"), static_cast<int>(kept->channel));
    } else if (const auto track = numbers.at(static_cast<std::uint64_t>(kept->channel))) {
        view.insert(QStringLiteral("channel"), static_cast<int>(*track));
    }
    return view;
}

void MixConsole::keepView(const QVariantMap& view) {
    if (!document_ || trackNumbers() != numbers_) {
        return;
    }
    const auto number = [this](int track) -> std::uint64_t {
        return track >= 0 && static_cast<std::size_t>(track) < numbers_.size()
                   ? numbers_[static_cast<std::size_t>(track)]
                   : 0;
    };
    const auto list = [&](const QString& name) {
        std::vector<std::uint64_t> numbered;
        for (const QVariant& track : view.value(name).toList()) {
            if (const std::uint64_t n = number(track.toInt()); n != 0) {
                numbered.push_back(n);
            }
        }
        return numbered;
    };
    const int channel = view.value(QStringLiteral("channel")).toInt();
    KeptConsole kept{.automating = view.value(QStringLiteral("automating")).toBool(),
                     .mode = view.value(QStringLiteral("mode")).toInt(),
                     .channel = channel < 0 ? channel : static_cast<std::int64_t>(number(channel)),
                     .order = list(QStringLiteral("order")),
                     .hidden = list(QStringLiteral("hidden")),
                     .linked = list(QStringLiteral("linked")),
                     .sides = list(QStringLiteral("sides"))};
    const QVariantMap effects = view.value(QStringLiteral("sideEffects")).toMap();
    for (auto each = effects.begin(); each != effects.end(); ++each) {
        if (const std::uint64_t n = number(each.key().toInt()); n != 0) {
            kept.sideEffects.insert_or_assign(n, each.value().toInt());
        }
    }
    SongMemory::of(*document_).console = std::move(kept);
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
    return addingEffects(*document_, [&] {
        return document_->executeEdit(std::make_unique<core::SetEffects>(
            *place, std::move(chain), std::string(core::edit_names::kAddEffect)));
    });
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
                            {QStringLiteral("amount"), amountOf(effect)},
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
    return addingEffects(*document_, [&] { return commit(*document_, std::move(edits), name); });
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
    // A round trip through chain bypass preserves individually muted inserts:
    // what stood off goes with the edit, and comes back when it is undone.
    SongMemory* memory = &SongMemory::of(*document_);
    const std::int64_t key =
        place->track ? static_cast<std::int64_t>(document_->trackNumbers().of(*place->track))
                     : channel;
    std::vector<core::EffectId> aside;
    if (bypassed) {
        for (auto& e : effects) {
            if (faderOfReturn(*place, e)) {
                continue;
            }
            if (e.bypassed) {
                aside.push_back(e.id);
            }
            e.bypassed = true;
        }
    } else {
        const auto mask = memory->offInserts.find(key);
        for (auto& e : effects) {
            if (!faderOfReturn(*place, e)) {
                e.bypassed = mask != memory->offInserts.end() &&
                             std::ranges::find(mask->second, e.id) != mask->second.end();
            }
        }
    }
    document_->followNextEdit([memory, key, aside = std::move(aside)](bool) mutable {
        memory->offInserts[key].swap(aside);
    });
    document_->executeEdit(std::make_unique<core::SetEffects>(
        *place, std::move(effects),
        std::string(bypassed ? core::edit_names::kBypassEffect : core::edit_names::kTurnEffectOn)));
    document_->followNextEdit({});
}

QVariantList MixConsole::sendsTo(int channel) const {
    QVariantList sends;
    if ((channel != -1 && channel != -2) || !document_ || !document_->editedSong()) {
        return sends;
    }
    const auto& song = *document_->editedSong();
    sends.reserve(static_cast<qsizetype>(song.trackCount()));
    const auto moved =
        channel == -1 ? core::MixParameter::ReverbSend : core::MixParameter::DelaySend;
    for (std::size_t i = 0; i < song.trackCount(); ++i) {
        const auto& track = song.track(i);
        double most = channel == -1 ? track.sends().reverb : track.sends().delay;
        for (const auto& change : track.mixChanges()) {
            most = change.parameter == moved ? std::max(most, change.value) : most;
        }
        sends.append(most);
    }
    return sends;
}

bool MixConsole::soloing() const {
    if (!document_ || !document_->editedSong()) {
        return false;
    }
    const auto& song = *document_->editedSong();
    for (std::size_t i = 0; i < song.trackCount(); ++i) {
        if (song.track(i).mix().solo) {
            return true;
        }
    }
    return false;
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
