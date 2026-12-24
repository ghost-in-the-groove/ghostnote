// SPDX-License-Identifier: AGPL-3.0-or-later
#include "output_device_session.hpp"

#include "score_common.hpp"
#include "when_done.hpp"
#include <QVariantMap>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <exception>

namespace ghostnote::app {

OutputDeviceSession::OutputDeviceSession(DeviceFactory makeDevice, QObject* parent)
    : QObject(parent), makeDevice_(std::move(makeDevice)) {}

OutputDeviceSession::~OutputDeviceSession() {
    shutdown();
}

void OutputDeviceSession::shutdown() {
    try {
        job_.waitForFinished(); // a device job uses audio_ until it ends
    } catch (...) {
        // Qt rethrows worker exceptions from waitForFinished(); shutdown()
        // runs from ~OutputDeviceSession() and only needs the worker stopped.
    }
    job_ = {};
    if (audio_) {
        audio_->setSource(nullptr); // let the audio thread release any source first
    }
}

QString OutputDeviceSession::deviceType() const {
    return QString::fromStdString(choice_.type);
}

QString OutputDeviceSession::deviceName() const {
    return QString::fromStdString(choice_.name);
}

bool OutputDeviceSession::setChoice(const QString& type, const QString& name) {
    return choose({
        .type = name.isEmpty() ? std::string() : type.toStdString(),
        .name = name.toStdString(),
        .bufferFrames = choice_.bufferFrames,
    });
}

bool OutputDeviceSession::setBufferFrames(int frames) {
    audio::OutputDeviceChoice next = choice_;
    next.bufferFrames = std::max(frames, 0);
    return choose(std::move(next));
}

bool OutputDeviceSession::choose(audio::OutputDeviceChoice next) {
    if (next == choice_) {
        return false;
    }
    choice_ = std::move(next);
    emit choiceChanged();
    if (open_ || opening_) {
        open();
    }
    return true;
}

double OutputDeviceSession::sampleRate() const {
    return isReady() ? audio_->sampleRate() : 0.0;
}

bool OutputDeviceSession::isTonePlaying() const noexcept {
    return audio_ && audio_->isPlaying();
}

audio::BlockTiming OutputDeviceSession::blockTiming() const {
    if (!audio_ || busy_) {
        return {};
    }
    return audio_->blockTiming();
}

void OutputDeviceSession::open() {
    if (opening_ && openingDevice_ == choice_) {
        return; // already opening this choice
    }
    openWanted_ = true;
    nextJob();
}

void OutputDeviceSession::listOutputs() {
    if (listWanted_ || listing_) {
        return;
    }
    listWanted_ = true;
    emit outputsChanged();
    nextJob();
}

bool OutputDeviceSession::checkDisconnected() {
    if (!isReady() || audio_->sampleRate() > 0.0) {
        return false;
    }
    open_ = false;
    pendingTone_.reset();
    if (!description_.isEmpty()) {
        description_.clear();
        emit descriptionChanged();
    }
    emit disconnected();
    return true;
}

void OutputDeviceSession::setSource(audio::AudioSource* source) {
    if (audio_) {
        audio_->setSource(source);
    }
}

bool OutputDeviceSession::playTone(double frequencyHz, double seconds) {
    checkDisconnected();
    if (!isReady()) {
        pendingTone_ = {frequencyHz, seconds};
        open();
        return false;
    }
    audio_->playTone(frequencyHz, seconds);
    return true;
}

bool OutputDeviceSession::prepare() {
    if (audio_) {
        return false;
    }
    // Created on the owning thread so the audio runtime stays bound to it.
    audio_ = makeDevice_();
    return true;
}

void OutputDeviceSession::nextJob() {
    if (busy_ || (!openWanted_ && !listWanted_)) {
        return;
    }
    busy_ = true; // reserve before openingChanged() can request a listing (ADR-0292)
    prepare();
    audio::OutputDevice* audio = audio_.get(); // outlives the job: see shutdown()
    if (openWanted_) {
        openWanted_ = false;
        opening_ = true;
        openingDevice_ = choice_;
        open_ = false;
        emit openingChanged();
        job_ = QtConcurrent::run([audio, device = openingDevice_] {
            JobResult result;
            if (auto opened = audio->open(device); !opened) {
                result.error = QString::fromStdString(opened.error());
            } else {
                result.description = QString::fromStdString(audio->deviceDescription());
            }
            return result;
        });
    } else {
        listWanted_ = false;
        listing_ = true;
        job_ = QtConcurrent::run([audio] {
            JobResult result;
            for (const auto& device : audio->outputDevices()) {
                result.outputs.append(
                    QVariantMap{{QStringLiteral("type"), QString::fromStdString(device.type)},
                                {QStringLiteral("name"), QString::fromStdString(device.name)},
                                {QStringLiteral("isDefault"), device.isDefault}});
            }
            return result;
        });
    }
    const auto finished = [this](const JobResult& result) {
        job_ = {};
        busy_ = false;
        if (opening_) {
            handleOpenFinished(result);
        } else {
            handleListFinished(result);
        }
        nextJob();
    };
    whenDone(job_, this, finished, [finished](const std::exception_ptr& failure) {
        JobResult failed;
        failed.error = workerError(failure);
        finished(failed);
    });
}

void OutputDeviceSession::handleOpenFinished(const JobResult& result) {
    opening_ = false;
    if (description_ != result.description) {
        description_ = result.description;
        emit descriptionChanged();
    }
    open_ = result.error.isEmpty();
    if (!openWanted_) {
        if (!open_) {
            pendingTone_.reset();
        }
        emit openSettled(result.error);
        if (open_ && pendingTone_) {
            const auto [frequencyHz, seconds] = *pendingTone_;
            pendingTone_.reset();
            if (playTone(frequencyHz, seconds)) {
                emit toneStarted();
            }
        }
    }
    emit openingChanged();
}

void OutputDeviceSession::handleListFinished(const JobResult& result) {
    listing_ = false;
    outputs_ = result.outputs;
    emit outputsChanged();
    if (!result.error.isEmpty()) {
        emit listFailed(result.error);
    }
}

} // namespace ghostnote::app
