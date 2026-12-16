// SPDX-License-Identifier: AGPL-3.0-or-later
#include "track_card.hpp"

#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/song.hpp>

#include "eq_geometry.hpp"
#include <QLocale>

#include <algorithm>
#include <cmath>
#include <utility>

namespace ghostnote::app {

namespace {

// The display's frequencies, made once for every card.
const std::vector<double>& cardFrequencies() {
    static const std::vector<double> frequencies = [] {
        std::vector<double> out(TrackCard::kPoints);
        core::logFrequencies(core::kEqLowest, core::kEqHighest, out);
        return out;
    }();
    return frequencies;
}

// A frequency as a player says it: "120 Hz", "3.2 kHz".
QString hertzText(double hertz) {
    if (hertz < 1000.0) {
        return TrackCard::tr("%1 Hz").arg(std::lround(hertz));
    }
    return TrackCard::tr("%1 kHz").arg(
        QLocale().toString(hertz / 1000.0, 'f', hertz < 10000.0 ? 1 : 0));
}

QString decibelText(double decibels) {
    return TrackCard::tr("%1 dB").arg(QLocale().toString(decibels, 'f', 1));
}

} // namespace

bool reducesGain(core::EffectKind kind) noexcept {
    return kind == core::EffectKind::Compressor || kind == core::EffectKind::Limiter ||
           kind == core::EffectKind::Multiband || kind == core::EffectKind::Gate;
}

TrackCard::TrackCard(QObject* parent) : QObject(parent) {}

void TrackCard::setDocument(ScoreDocument* document) {
    if (document_ == document) {
        return;
    }
    QObject::disconnect(songConnection_);
    QObject::disconnect(previewConnection_);
    document_ = document;
    if (document_) {
        songConnection_ = connect(document_, &ScoreDocument::songChanged, this, [this] {
            if (active_) {
                sync();
            } else {
                dirty_ = true;
            }
        });
        previewConnection_ =
            connect(document_, &ScoreDocument::effectPreviewed, this, &TrackCard::previewed);
    }
    dirty_ = true;
    if (active_) {
        sync();
    }
    emit documentChanged();
}

void TrackCard::setTrack(int track) {
    if (track_ == track) {
        return;
    }
    track_ = track;
    clear(); // the identifiers of another chain mean other effects
    dirty_ = true;
    if (active_) {
        sync();
    }
    emit trackChanged();
}

void TrackCard::setActive(bool active) {
    if (active_ == active) {
        return;
    }
    active_ = active;
    if (active_ && dirty_) {
        sync();
    }
    emit activeChanged();
}

void TrackCard::clear() {
    held_.clear();
    sum_.clear();
    equaliserId_ = 0;
    dynamicsId_ = 0;
    reverb_ = 0.0;
    delay_ = 0.0;
    range_ = 12.0;
}

std::span<const double> TrackCard::frequencies() const noexcept {
    return cardFrequencies();
}

QString TrackCard::reductionPoint() const {
    return dynamicsId_ != 0 && track_ >= 0 ? QStringLiteral("track:%1").arg(track_) : QString();
}

TrackCard::Held* TrackCard::heldWith(core::EffectId id) noexcept {
    const auto at = std::ranges::find(held_, id, &Held::id);
    return at == held_.end() ? nullptr : &*at;
}

void TrackCard::sync() {
    dirty_ = false;
    ++reads_;
    const core::Song* song = document_ ? document_->editedSong() : nullptr;
    if (song == nullptr || track_ < 0 || static_cast<std::size_t>(track_) >= song->trackCount()) {
        const bool had = shows();
        clear();
        if (had) {
            ++version_;
            emit curveChanged();
            emit changed();
        }
        return;
    }
    const auto track = static_cast<std::size_t>(track_);
    const std::vector<core::Effect>& chain = song->effects(core::ChainPlace::ofTrack(track));

    bool moved = false; // the curve must be added up again
    int equaliser = 0;
    int dynamics = 0;
    // Equalisers gone from the chain take their curves with them.
    std::erase_if(held_, [&](const Held& held) {
        const bool gone = std::ranges::none_of(chain, [&](const core::Effect& effect) {
            return effect.id == held.id && effect.kind == core::EffectKind::Equalizer;
        });
        moved = moved || (gone && held.on);
        return gone;
    });
    for (const core::Effect& effect : chain) {
        if (effect.bypassed) {
            if (Held* held = heldWith(effect.id); held != nullptr && held->on) {
                held->on = false; // an equaliser turned off leaves the curve
                moved = true;
            }
            continue;
        }
        if (reducesGain(effect.kind)) {
            dynamics = dynamics != 0 ? dynamics : static_cast<int>(effect.id);
            continue;
        }
        if (effect.kind != core::EffectKind::Equalizer) {
            continue;
        }
        Held* held = heldWith(effect.id);
        if (held == nullptr) {
            held =
                &held_.emplace_back(Held{.id = effect.id,
                                         .on = false,
                                         .curve = core::EqCurve(kSampleRate, cardFrequencies())});
        }
        if (!held->on) {
            held->on = true;
            moved = true;
        }
        if (held->curve.take(effect.values)) {
            ++works_;
            moved = true;
        }
        equaliser = equaliser != 0 ? equaliser : static_cast<int>(effect.id);
    }
    if (moved) {
        add();
    }
    const core::TrackSends& sends = song->track(track).sends();
    const bool different = equaliser != equaliserId_ || dynamics != dynamicsId_ ||
                           sends.reverb != reverb_ || sends.delay != delay_;
    equaliserId_ = equaliser;
    dynamicsId_ = dynamics;
    reverb_ = sends.reverb;
    delay_ = sends.delay;
    if (equaliser == 0 && !sum_.empty()) {
        sum_.clear();
    }
    if (different || moved) {
        emit changed();
    }
}

void TrackCard::add() {
    ++sums_;
    sum_.assign(kPoints, 0.0f);
    double most = 0.0;
    bool any = false;
    for (const Held& held : held_) {
        if (!held.on) {
            continue;
        }
        any = true;
        const std::span<const float> bands = held.curve.bands();
        for (std::size_t i = 0; i < kPoints; ++i) {
            sum_[i] += bands[i];
        }
    }
    if (!any) {
        sum_.clear();
    }
    for (const float decibels : sum_) {
        most = std::max(most, static_cast<double>(std::fabs(decibels)));
    }
    range_ = EqAxes::kRanges.back();
    for (const double range : EqAxes::kRanges) {
        if (most <= range) {
            range_ = range;
            break;
        }
    }
    ++version_;
    emit curveChanged();
}

void TrackCard::previewed() {
    if (!active_ || equaliserId_ == 0 || !document_) {
        return;
    }
    const ScoreDocument::EffectPreview& heard = document_->effectPreview();
    if (track_ < 0 || heard.place != core::ChainPlace::ofTrack(static_cast<std::size_t>(track_))) {
        return;
    }
    Held* held = heldWith(heard.id);
    const core::Song* song = document_->editedSong();
    if (held == nullptr || !held->on || song == nullptr) {
        return;
    }
    const std::vector<core::Effect>& chain =
        song->effects(core::ChainPlace::ofTrack(static_cast<std::size_t>(track_)));
    const auto effect = std::ranges::find(chain, heard.id, &core::Effect::id);
    if (effect == chain.end() || heard.parameter >= effect->values.size()) {
        return;
    }
    scratch_.assign(effect->values.begin(), effect->values.end());
    scratch_[heard.parameter] = heard.value;
    if (held->curve.take(scratch_)) {
        ++works_;
        add();
        emit changed();
    }
}

QString TrackCard::curveWords() const {
    if (sum_.empty()) {
        return {};
    }
    const auto high = std::ranges::max_element(sum_);
    const auto low = std::ranges::min_element(sum_);
    constexpr float kHeard = 0.5f; // under this, a curve is flat to the ear
    QStringList parts;
    const auto frequency = [this](std::vector<float>::const_iterator at) {
        return cardFrequencies()[static_cast<std::size_t>(at - sum_.begin())];
    };
    if (*high >= kHeard) {
        parts << tr("raises up to %1 around %2")
                     .arg(decibelText(static_cast<double>(*high)), hertzText(frequency(high)));
    }
    if (*low <= -kHeard) {
        parts << tr("lowers down to %1 around %2")
                     .arg(decibelText(static_cast<double>(*low)), hertzText(frequency(low)));
    }
    return parts.isEmpty() ? tr("Equaliser: flat") : tr("Equaliser: %1").arg(parts.join(tr(", ")));
}

void TrackCard::setSend(const QString& bus, double value) {
    if (!document_ || track_ < 0 || !std::isfinite(value)) {
        return;
    }
    const core::Song* song = document_->editedSong();
    if (song == nullptr || static_cast<std::size_t>(track_) >= song->trackCount()) {
        return;
    }
    core::TrackSends sends = song->track(static_cast<std::size_t>(track_)).sends();
    const double kept = std::clamp(std::round(value * 1000.0) / 1000.0, 0.0, 1.0);
    if (bus == QLatin1String("reverb")) {
        sends.reverb = kept;
    } else if (bus == QLatin1String("delay")) {
        sends.delay = kept;
    } else {
        return;
    }
    if (auto change = core::changeTrackSends(*song, static_cast<std::size_t>(track_), sends)) {
        document_->executeEdit(std::move(change));
    }
}

} // namespace ghostnote::app
