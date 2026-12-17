// SPDX-License-Identifier: AGPL-3.0-or-later
#include "rig_load.hpp"

#include <ghostnote/audio/block_timer.hpp>
#include <ghostnote/core/song.hpp>

#include <algorithm>
#include <cmath>
#include <memory>

namespace ghostnote::app {

namespace {

constexpr int kReadMs = 500;
// A dropout lights the warning for this many readings (five seconds).
constexpr int kWarnReads = 10;

} // namespace

RigLoad::RigLoad(QObject* parent) : QObject(parent) {
    timer_.setInterval(kReadMs);
    connect(&timer_, &QTimer::timeout, this, &RigLoad::tick);
}

void RigLoad::setDocument(ScoreDocument* document) {
    if (document_ == document) {
        return;
    }
    if (document_) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    if (document_) {
        connect(document_, &ScoreDocument::songChanged, this, &RigLoad::look);
    }
    look();
    emit documentChanged();
}

void RigLoad::setAudio(AudioController* audio) {
    if (audio_ == audio) {
        return;
    }
    if (audio_) {
        disconnect(audio_, nullptr, this, nullptr);
    }
    audio_ = audio;
    if (audio_) {
        connect(audio_, &AudioController::playingSongChanged, this, &RigLoad::arm);
    }
    arm();
    emit audioChanged();
}

// Whether some track of the song has a rig: a pass over the tracks, with no
// song held and nothing made.
void RigLoad::look() {
    bool found = false;
    if (document_) {
        if (const std::shared_ptr<const core::Song> song = document_->song()) {
            for (std::size_t track = 0; track < song->trackCount() && !found; ++track) {
                found = !song->track(track).rigs().empty();
            }
        }
    }
    if (found != present_) {
        present_ = found;
        if (!present_) {
            read_ = false;
            overruns_ = 0;
            warnTicks_ = 0;
        }
        emit changed();
    }
    arm();
}

// The timer runs only while a song with a rig plays.
void RigLoad::arm() {
    const bool wanted = present_ && audio_ && audio_->playingSong();
    if (wanted && !timer_.isActive()) {
        timer_.start();
        tick();
    } else if (!wanted && timer_.isActive()) {
        timer_.stop();
    }
}

void RigLoad::tick() {
    if (!audio_) {
        return;
    }
    ++reads_;
    const audio::BlockTiming timing = audio_->blockTiming();
    if (timing.count == 0) {
        return;
    }
    const bool grew = read_ && timing.overruns > overruns_;
    const bool different = !read_ || std::lround(timing.medianPercent) != std::lround(percent_) ||
                           timing.overruns != overruns_;
    read_ = true;
    percent_ = timing.medianPercent;
    overruns_ = timing.overruns;
    const int before = warnTicks_;
    warnTicks_ = grew ? kWarnReads : std::max(0, warnTicks_ - 1);
    if (different || (before > 0) != (warnTicks_ > 0)) {
        emit changed();
    }
}

QString RigLoad::text() const {
    if (!present_) {
        return {};
    }
    if (!read_) {
        return tr("Rig: play to measure");
    }
    const QString load = tr("Rig %1 %").arg(std::lround(percent_));
    return overruns_ > 0 ? tr("%1 · %2 dropouts").arg(load).arg(overruns_) : load;
}

QString RigLoad::tip() const {
    if (!present_) {
        return {};
    }
    return read_ ? tr("The time the whole song takes of each block of sound, in the middle, and "
                      "the blocks that took longer than they had since playback began")
                 : tr("The time the song takes of each block of sound is shown while it plays");
}

} // namespace ghostnote::app
