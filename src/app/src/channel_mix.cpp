// SPDX-License-Identifier: AGPL-3.0-or-later
#include "channel_mix.hpp"

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/edit_names.hpp>
#include <ghostnote/core/fader_law.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/mix_parameter_facts.hpp>

#include <algorithm>
#include <cmath>
#include <memory>
#include <optional>
#include <string>

namespace ghostnote::app {

namespace {

bool isReturn(int channel) {
    return channel == ChannelMix::kReverbReturn || channel == ChannelMix::kDelayReturn;
}

core::ChainPlace returnPlace(int channel) {
    return core::ChainPlace::ofBus(channel == ChannelMix::kReverbReturn ? core::Bus::Reverb
                                                                        : core::Bus::Delay);
}

double unityOf(int channel) {
    return channel == ChannelMix::kMaster ? core::kMasterUnity : core::TrackMix::kDefaultVolume;
}

const core::EffectParameter& utilityGain() {
    return core::effectParameters(core::EffectKind::Utility)[core::UtilityParameter::kGain];
}

// What a return is turned up or down by: the gain of every utility it is heard
// through, the fader's and any of the player's, but for `leftOut`.
double utilityGains(const std::vector<core::Effect>& chain, const core::Effect* leftOut) {
    double sum = 0.0;
    for (const core::Effect& effect : chain) {
        if (&effect != leftOut && !effect.bypassed && effect.kind == core::EffectKind::Utility) {
            sum += effect.values[core::UtilityParameter::kGain];
        }
    }
    return sum;
}

double held(core::MixParameter parameter, double value) {
    const core::MixParameterFacts& facts = core::mixParameterFacts(parameter);
    return std::clamp(value, facts.low, facts.high);
}

} // namespace

void ChannelMix::setDocument(ScoreDocument* document) {
    if (document_ == document) {
        return;
    }
    cancel();
    if (document_) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    tracks_ = trackCount();
    if (document_) {
        connect(document_, &ScoreDocument::songReplaced, this, &ChannelMix::letGo);
        connect(document_, &ScoreDocument::songChanged, this, [this] {
            if (const std::size_t now = trackCount(); now != tracks_) {
                tracks_ = now;
                letGo();
            }
        });
    }
    emit rebound();
}

void ChannelMix::setChannel(int channel) {
    if (channel_ == channel) {
        return;
    }
    cancel();
    channel_ = channel;
    emit rebound();
}

void ChannelMix::setLinked(const QVariantList& linked) {
    if (linked_ == linked) {
        return;
    }
    linked_ = linked;
    emit linkedChanged();
}

void ChannelMix::letGo() {
    cancel();
    emit rebound();
}

const core::Song* ChannelMix::song() const {
    return document_ ? document_->editedSong() : nullptr;
}

std::size_t ChannelMix::trackCount() const {
    const core::Song* edited = song();
    return edited != nullptr ? edited->trackCount() : 0;
}

bool ChannelMix::onTrack() const {
    return channel_ >= 0 && static_cast<std::size_t>(channel_) < trackCount();
}

ChannelMix::Mixes ChannelMix::moved(const QString& parameter, double value) const {
    double core::TrackMix::* level = nullptr;
    bool core::TrackMix::* flag = nullptr;
    core::MixParameter facts = core::MixParameter::Volume;
    if (parameter == QLatin1String("volume")) {
        level = &core::TrackMix::volume;
    } else if (parameter == QLatin1String("pan")) {
        level = &core::TrackMix::pan;
        facts = core::MixParameter::Pan;
    } else if (parameter == QLatin1String("mute")) {
        flag = &core::TrackMix::mute;
    } else if (parameter == QLatin1String("solo")) {
        flag = &core::TrackMix::solo;
    }
    Mixes mixes;
    if ((level == nullptr && flag == nullptr) || !onTrack() || !std::isfinite(value)) {
        return mixes;
    }
    const auto own = static_cast<std::size_t>(channel_);
    const core::TrackMix& base = song()->track(own).mix();
    const auto move = [&](std::size_t track) {
        core::TrackMix mix = song()->track(track).mix();
        if (flag != nullptr) {
            mix.*flag = value != 0.0;
        } else {
            // The channel takes the value as given; a linked one moves as far.
            mix.*level = held(facts, track == own ? value : mix.*level + (value - base.*level));
        }
        mixes.emplace_back(track, mix);
    };
    move(own);
    if (linked_.contains(channel_)) {
        for (qsizetype at = 0; at < linked_.size(); ++at) {
            const int other = linked_[at].toInt();
            if (other >= 0 && other != channel_ && static_cast<std::size_t>(other) < trackCount() &&
                linked_.indexOf(linked_[at]) == at) {
                move(static_cast<std::size_t>(other));
            }
        }
    }
    return mixes;
}

void ChannelMix::preview(const QString& parameter, double value) {
    // Playback previews a fader and a pan (ADR-0039); the rest is heard once kept.
    if (parameter != QLatin1String("volume") && parameter != QLatin1String("pan")) {
        return;
    }
    const Mixes mixes = moved(parameter, value);
    if (!mixes.empty()) {
        document_->previewTrackMixes(mixes);
        heard_ = true;
    }
}

void ChannelMix::commit(const QString& parameter, double value) {
    if (!keep(parameter, value)) {
        cancel();
    }
    heard_ = false;
}

void ChannelMix::toggle(const QString& parameter) {
    if (!onTrack()) {
        return;
    }
    const core::TrackMix& mix = song()->track(static_cast<std::size_t>(channel_)).mix();
    if (parameter == QLatin1String("mute")) {
        commit(parameter, mix.mute ? 0.0 : 1.0);
    } else if (parameter == QLatin1String("solo")) {
        commit(parameter, mix.solo ? 0.0 : 1.0);
    }
}

void ChannelMix::cancel() {
    if (heard_ && document_) {
        document_->previewTrackMixes({});
    }
    heard_ = false;
}

bool ChannelMix::keep(const QString& parameter, double value) {
    if (song() == nullptr || !std::isfinite(value)) {
        return false;
    }
    if (isReturn(channel_)) {
        return parameter == QLatin1String("gain") && keepReturnGain(value);
    }
    if (!onTrack()) {
        return false;
    }
    const auto own = static_cast<std::size_t>(channel_);
    const bool reverb = parameter == QLatin1String("reverb");
    if (reverb || parameter == QLatin1String("delay")) {
        core::TrackSends sends = song()->track(own).sends();
        // To a tenth of a percent, more than any control shows.
        const double send =
            std::round(held(reverb ? core::MixParameter::ReverbSend : core::MixParameter::DelaySend,
                            value) *
                       1000.0) /
            1000.0;
        (reverb ? sends.reverb : sends.delay) = send;
        auto edit = core::changeTrackSends(*song(), own, sends);
        return edit && document_->executeEdit(std::move(edit));
    }
    std::vector<std::unique_ptr<core::Command>> edits;
    for (const auto& [track, mix] : moved(parameter, value)) {
        if (auto edit = core::changeTrackMix(*song(), track, mix)) {
            edits.push_back(std::move(edit));
        }
    }
    if (edits.empty()) {
        return false;
    }
    if (edits.size() == 1) {
        return document_->executeEdit(std::move(edits.front()));
    }
    return document_->executeEdit(std::make_unique<core::CommandGroup>(
        std::string(core::edit_names::kChangeMix), std::move(edits)));
}

// A return has no gain of its own in the song: a Utility holds it, so that
// playback, export and undo see the same signal path. The fader's own is marked
// (core::isReturnFader()) and stays where it was put; the player's utilities are
// never written, the fader's making up the rest of the level asked for.
bool ChannelMix::keepReturnGain(double db) {
    const core::ChainPlace place = returnPlace(channel_);
    auto effects = song()->effects(place);
    auto fader = std::ranges::find_if(effects, core::isReturnFader);
    const core::Effect* own = fader != effects.end() ? &*fader : nullptr;
    const double kept = std::clamp(std::clamp(db, utilityGain().min, utilityGain().max) -
                                       utilityGains(effects, own),
                                   utilityGain().min, utilityGain().max);
    if (fader == effects.end()) {
        if (kept == 0.0) {
            return false;
        }
        if (effects.size() >= core::kMaxEffects) {
            document_->refuse(tr("The destination chain is full."));
            return false;
        }
        core::Effect added = core::Effect::of(core::EffectKind::Utility);
        added.id = core::kReturnFaderId;
        fader = effects.insert(effects.end(), std::move(added));
    } else if (fader->values[core::UtilityParameter::kGain] == kept && !fader->bypassed) {
        return false;
    }
    fader->values[core::UtilityParameter::kGain] = kept;
    fader->bypassed = false; // a fader moved is heard
    return document_->executeEdit(std::make_unique<core::SetEffects>(
        place, std::move(effects), std::string(core::edit_names::kChangeEffect)));
}

double ChannelMix::returnGain(int channel) const {
    if (const core::Song* edited = song(); edited != nullptr && isReturn(channel)) {
        return std::clamp(utilityGains(edited->effects(returnPlace(channel)), nullptr),
                          utilityGain().min, utilityGain().max);
    }
    return 0.0;
}

double ChannelMix::decibels(int channel, double at) {
    if (isReturn(channel)) {
        return utilityGain().min +
               (std::clamp(at, 0.0, 1.0) * (utilityGain().max - utilityGain().min));
    }
    return core::faderDecibels(at, unityOf(channel));
}

double ChannelMix::position(int channel, double db) {
    if (isReturn(channel)) {
        return std::clamp((db - utilityGain().min) / (utilityGain().max - utilityGain().min), 0.0,
                          1.0);
    }
    return core::faderPosition(db, unityOf(channel));
}

} // namespace ghostnote::app
