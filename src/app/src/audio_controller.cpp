// SPDX-License-Identifier: AGPL-3.0-or-later
#include "audio_controller.hpp"

#include <ghostnote/audio/audio_files.hpp>
#include <ghostnote/audio/bank_loader.hpp>
#include <ghostnote/audio/export_request.hpp>
#include <ghostnote/audio/gp_bank.hpp>
#include <ghostnote/audio/gp_resolver.hpp>
#include <ghostnote/audio/nam_captures.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/recording_stream.hpp>
#include <ghostnote/audio/recording_sync.hpp>
#include <ghostnote/audio/sample_rate.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/sound_bank_chain.hpp>
#include <ghostnote/audio/sound_font.hpp>
#include <ghostnote/audio/sound_level.hpp>
#include <ghostnote/audio/system_audio.hpp>
#include <ghostnote/core/heard_effects.hpp>
#include <ghostnote/core/midi.hpp>
#include <ghostnote/core/names.hpp>
#include <ghostnote/core/percussion.hpp>
#include <ghostnote/core/song_with_rig.hpp>
#include <ghostnote/core/song_without_effects.hpp>
#include <ghostnote/core/tuning.hpp>

#include "failure_text.hpp"
#include "general_midi.hpp"
#include "included_sound.hpp"
#include "panel_sample.hpp"
#include "recording_controller.hpp"
#include "recording_lane_item.hpp"
#include "score_common.hpp"
#include "start_times.hpp"
#include "track_sample.hpp"
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSettings>
#include <QUrl>
#include <QVariantMap>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <filesystem>
#include <memory>
#include <optional>
#include <ranges>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

namespace {

const QString kSampleRateKey = QStringLiteral("audio/sampleRate");

} // namespace

struct AudioController::RecordingOpenResult {
    std::shared_ptr<ghostnote::audio::RecordingStream> stream;
    std::string error;
};

AudioController::AudioController(QObject* parent)
    : AudioController([] { return std::make_unique<ghostnote::audio::SystemAudio>(); }, parent) {}

AudioController::AudioController(DeviceFactory makeDevice, QObject* parent)
    : QObject(parent), device_(std::move(makeDevice), this),
      bank_(ghostnote::audio::levelledBank(nullptr)),
      loader_(std::make_shared<ghostnote::audio::BankLoader>()),
      includedSoundFont_(ghostnote::app::includedSoundFont(QCoreApplication::applicationDirPath())),
      includedGuitarSfz_(ghostnote::app::includedGuitarSfz(QCoreApplication::applicationDirPath())),
      recordingGenerationToken_(std::make_shared<std::atomic<std::uint64_t>>(0)) {
    using namespace std::chrono_literals;
    connect(&device_, &ghostnote::app::OutputDeviceSession::choiceChanged, this,
            &AudioController::outputDeviceChanged);
    connect(&device_, &ghostnote::app::OutputDeviceSession::descriptionChanged, this,
            &AudioController::deviceDescriptionChanged);
    connect(&device_, &ghostnote::app::OutputDeviceSession::outputsChanged, this,
            &AudioController::outputDevicesChanged);
    connect(&device_, &ghostnote::app::OutputDeviceSession::openingChanged, this,
            &AudioController::openingDeviceChanged);
    connect(&device_, &ghostnote::app::OutputDeviceSession::openSettled, this,
            &AudioController::deviceOpened);
    connect(&device_, &ghostnote::app::OutputDeviceSession::toneStarted, this, [this] {
        setErrorMessage({});
        if (std::exchange(pendingTestTone_, false)) {
            setPlaying(true);
            pollTimer_.start();
        }
    });
    connect(&device_, &ghostnote::app::OutputDeviceSession::disconnected, this,
            &AudioController::deviceDisconnected);
    connect(&device_, &ghostnote::app::OutputDeviceSession::listFailed, this,
            [this](const QString& error) {
                setErrorMessage(tr("The audio devices could not be listed: %1").arg(error));
            });
    auditionTimer_.setSingleShot(true);
    auditionTimer_.setTimerType(Qt::PreciseTimer);
    auditionTimer_.setInterval(kAuditionDelay);
    connect(&auditionTimer_, &QTimer::timeout, this, &AudioController::applyAudition);
    pollTimer_.setInterval(50ms);
    connect(&pollTimer_, &QTimer::timeout, this, &AudioController::pollPlayback);
    instrumentAuditionTimer_.setInterval(50ms);
    connect(&instrumentAuditionTimer_, &QTimer::timeout, this,
            &AudioController::pollInstrumentAudition);
    // About one screen refresh: the cursor follows the position.
    transportTimer_.setInterval(16ms);
    transportTimer_.setTimerType(Qt::PreciseTimer);
    connect(&transportTimer_, &QTimer::timeout, this, &AudioController::pollTransport);
    // One-shot sweep after publishing while paused so retired songs and banks
    // are freed without waiting for the next Play, Seek, or Edit (AUDIO-3).
    tidyTimer_.setSingleShot(true);
    tidyTimer_.setInterval(100ms);
    connect(&tidyTimer_, &QTimer::timeout, this, &AudioController::tidyRetired);
    loadingTimer_.setInterval(100ms);
    connect(&loadingTimer_, &QTimer::timeout, this, &AudioController::followLoading);
    // Once for the songs closed together.
    purgeTimer_.setSingleShot(true);
    purgeTimer_.setInterval(500ms);
    connect(&purgeTimer_, &QTimer::timeout, this, &AudioController::purgeSamples);
    // The score is laid out and shown first.
    aheadTimer_.setSingleShot(true);
    aheadTimer_.setInterval(500ms);
    connect(&aheadTimer_, &QTimer::timeout, this, &AudioController::prepareAhead);
    setRigTimings(std::make_unique<ghostnote::app::RigTimings>());
}

AudioController::~AudioController() {
    if (recordingGenerationToken_) {
        recordingGenerationToken_->fetch_add(1, std::memory_order_acq_rel);
    }
    tidyTimer_.stop();
    recordingLane_.drop();
    if (recordingController_) {
        disconnect(recordingController_, nullptr, this, nullptr);
    }
    device_.shutdown(); // wait for any device job and release player_ before it dies
}

void AudioController::setDocument(ghostnote::app::ScoreDocument* document) {
    if (document_ == document) {
        return;
    }
    if (document_) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    if (document_) {
        connect(document_, &ghostnote::app::ScoreDocument::songReplaced, this,
                &AudioController::loadSong);
        connect(document_, &ghostnote::app::ScoreDocument::songChanged, this,
                &AudioController::songEdited);
        connect(document_, &ghostnote::app::ScoreDocument::sequenceChanged, this,
                &AudioController::songEdited);
        // The position and the loop are told in its time.
        connect(document_, &ghostnote::app::ScoreDocument::sequenceChanged, this,
                &AudioController::positionChanged);
        connect(document_, &ghostnote::app::ScoreDocument::sequenceChanged, this,
                &AudioController::loopChanged);
        connect(document_, &ghostnote::app::ScoreDocument::sequenceSongChanged, this,
                &AudioController::songEdited);
        connect(document_, &ghostnote::app::ScoreDocument::noteEntered, this,
                &AudioController::hearEntry);
        connect(document_, &ghostnote::app::ScoreDocument::mixPreviewed, this,
                &AudioController::previewMix);
        connect(document_, &ghostnote::app::ScoreDocument::effectPreviewed, this,
                &AudioController::previewEffect);
        connect(document_, &ghostnote::app::ScoreDocument::rigPreviewed, this,
                &AudioController::previewRig);
        connect(document_, &ghostnote::app::ScoreDocument::effectSoloed, this,
                &AudioController::soloEffect);
    }
    loadSong();
    emit documentChanged();
}

ghostnote::app::RecordingController* AudioController::recordingController() const noexcept {
    return recordingController_.data();
}

void AudioController::setRecordingController(ghostnote::app::RecordingController* controller) {
    if (recordingController_ == controller) {
        return;
    }
    if (recordingController_) {
        disconnect(recordingController_, nullptr, this, nullptr);
    }
    recordingController_ = controller;
    if (recordingController_) {
        connect(recordingController_, &ghostnote::app::RecordingController::recordingChanged, this,
                &AudioController::recordingAttachmentChanged);
        connect(recordingController_, &ghostnote::app::RecordingController::syncPointsChanged, this,
                &AudioController::recordingSyncPointsChanged);
        connect(recordingController_, &ghostnote::app::RecordingController::settingsChanged, this,
                &AudioController::recordingSettingsChanged);
        connect(recordingController_, &QObject::destroyed, this, [this] {
            recordingController_.clear();
            clearActiveRecording();
            emit recordingControllerChanged();
        });
    }
    emit recordingControllerChanged();
    recordingAttachmentChanged();
}

void AudioController::clearActiveRecording() {
    ++recordingGeneration_;
    if (recordingGenerationToken_) {
        recordingGenerationToken_->store(recordingGeneration_, std::memory_order_release);
    }
    tidyTimer_.stop();
    recordingLane_.drop();
    activeRecordingPath_.clear();
    activeRecordingStream_.reset();
    recordingErrorReported_ = false;
    if (player_) {
        player_->clearRecording();
    }
    if (next_) {
        next_->clearRecording();
    }
}

void AudioController::recordingAttachmentChanged() {
    if (!recordingController_ || !recordingController_->hasRecording() ||
        recordingController_->resolvedPath().isEmpty()) {
        clearActiveRecording();
        return;
    }
    const QString resolved = recordingController_->resolvedPath();
    if (activeRecordingStream_ && !recordingLane_.busy() && activeRecordingPath_ == resolved &&
        !activeRecordingStream_->hasError()) {
        if (player_) {
            if (!player_->hasRecording()) {
                attachRecordingToPlayer(player_.get());
            } else {
                player_->setRecordingSyncMap(buildRecordingSyncMap());
                recordingSettingsChanged();
            }
        }
        return;
    }

    const std::uint64_t generation = ++recordingGeneration_;
    if (recordingGenerationToken_) {
        recordingGenerationToken_->store(generation, std::memory_order_release);
    }
    activeRecordingPath_.clear();
    activeRecordingStream_.reset();
    recordingErrorReported_ = false;
    if (player_) {
        player_->clearRecording();
    }
    if (next_) {
        next_->clearRecording();
    }

    const std::filesystem::path fsPath(resolved.toStdU16String());
    const std::shared_ptr<std::atomic<std::uint64_t>> token = recordingGenerationToken_;
    recordingLane_.request(
        [fsPath, generation, token]() {
            auto result = std::make_shared<RecordingOpenResult>();
            if (token && token->load(std::memory_order_acquire) != generation) {
                return result;
            }
            auto opened = ghostnote::audio::openRecordingStream(fsPath);
            if (!opened) {
                result->error = opened.error();
                return result;
            }
            auto stream = std::make_shared<ghostnote::audio::RecordingStream>(std::move(*opened));
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(200);
            while (!stream->ready() && !stream->hasError() &&
                   (!token || token->load(std::memory_order_acquire) == generation) &&
                   std::chrono::steady_clock::now() < deadline) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            if (stream->hasError()) {
                result->error = stream->error().value_or("The recording could not be opened.");
                return result;
            }
            result->stream = std::move(stream);
            return result;
        },
        [this, resolved, generation](const std::shared_ptr<RecordingOpenResult>& result) {
            if (generation != recordingGeneration_ || !recordingController_ ||
                !recordingController_->hasRecording() ||
                recordingController_->resolvedPath() != resolved) {
                return;
            }
            if (!result || !result->stream) {
                const QString err = result && !result->error.empty()
                                        ? QString::fromStdString(result->error)
                                        : QString();
                clearActiveRecording();
                if (!err.isEmpty()) {
                    setErrorMessage(err);
                }
                return;
            }
            activeRecordingPath_ = resolved;
            activeRecordingStream_ = result->stream;
            recordingErrorReported_ = false;
            attachRecordingToPlayer(player_.get());
        },
        [this, generation](std::exception_ptr error) {
            if (generation != recordingGeneration_) {
                return;
            }
            clearActiveRecording();
            setErrorMessage(ghostnote::app::workerError(error));
        });
}

void AudioController::recordingSyncPointsChanged() {
    if (!recordingController_ || !activeRecordingStream_) {
        return;
    }
    if (player_ && player_->hasRecording()) {
        player_->setRecordingSyncMap(buildRecordingSyncMap());
    }
}

void AudioController::recordingSettingsChanged() {
    if (!recordingController_ || !player_) {
        return;
    }
    const auto& settings = recordingController_->settings();
    player_->setRecordingVolume(settings.volume);
    player_->setRecordingMuted(settings.muted);
    player_->setRecordingReferenceA4Hz(settings.referenceA4Hz);
}

ghostnote::audio::RecordingSyncMap AudioController::buildRecordingSyncMap() const {
    if (!recordingController_ || !document_) {
        return {};
    }
    const std::shared_ptr<const ghostnote::core::Song> song =
        document_->sequenceSong() ? document_->sequenceSong() : document_->song();
    if (!song) {
        return {};
    }
    const auto& settings = recordingController_->settings();
    return ghostnote::audio::RecordingSyncMap(*song, settings.syncPoints, settings.referenceA4Hz,
                                              settings.followsPlayOrder);
}

void AudioController::attachRecordingToPlayer(ghostnote::audio::Player* target) {
    if (target == nullptr || !activeRecordingStream_ || !recordingController_) {
        return;
    }
    const auto& settings = recordingController_->settings();
    target->setRecording(activeRecordingStream_, buildRecordingSyncMap(), settings.volume,
                         settings.muted, settings.referenceA4Hz);
}

void AudioController::applyRecordingExportChoice(ghostnote::audio::ExportRequest& request) const {
    if (request.stems || !recordingController_ || !recordingController_->hasRecording() ||
        recordingController_->resolvedPath().isEmpty()) {
        return;
    }
    const auto& settings = recordingController_->settings();
    request.recording = ghostnote::audio::ExportRecording{
        .path = std::filesystem::path(recordingController_->resolvedPath().toStdU16String()),
        .syncPoints = settings.syncPoints,
        .volume = settings.volume,
        .muted = settings.muted,
        .referenceA4Hz = settings.referenceA4Hz,
        .followsPlayOrder = settings.followsPlayOrder,
    };
}

void AudioController::deviceDisconnected() {
    playWhenOpen_ = false;
    playWhenLoaded_ = false;
    stopInstrumentAudition();
    endListening(false);
    followTimings();
    if (player_) {
        player_->pause();
    }
    setErrorMessage(tr("The audio output was disconnected."));
}

void AudioController::listOutputDevices() {
    device_.listOutputs();
}

// The device opened, or did not and `error` says why: playback asked for
// meanwhile starts, unless another device was chosen since.
void AudioController::deviceOpened(const QString& error) {
    const int drum = std::exchange(pendingDrum_, -1);
    std::optional<ghostnote::app::Phrase> phrase = std::exchange(pendingPhrase_, std::nullopt);
    if (!error.isEmpty()) {
        setErrorMessage(tr("Audio device unavailable: %1").arg(error));
        playWhenOpen_ = false;
        playWhenLoaded_ = false;
        stopInstrumentAudition();
        endListening(false);
        if (player_) {
            player_->pause();
            pollTransport();
        }
        followTimings();
        return;
    }
    setErrorMessage({});
    followTimings();
    if (const double rate = device_.sampleRate(); rate > 0.0 && rate != likelyRate_) {
        likelyRate_ = rate;
        if (rememberSound_) {
            QSettings().setValue(kSampleRateKey, rate);
        }
    }
    if (player_ && ahead_) {
        if (player_->sampleRate() == device_.sampleRate()) {
            ahead_ = false;
            device_.setSource(player_.get());
        } else {
            makePlayer(); // it was made for another rate
        }
    } else if (player_) {
        followDeviceRate(); // the new device may run at another rate
    }
    if (playWhenOpen_) {
        playWhenOpen_ = false;
        togglePlayback();
    } else if (drum >= 0) {
        auditionDrum(drum);
    } else if (phrase) {
        startPhrase(*std::move(phrase));
    }
}

QString AudioController::outputDeviceType() const {
    return device_.deviceType();
}

QString AudioController::outputDeviceName() const {
    return device_.deviceName();
}

// The player renders at the device's rate and plays the document's song,
// which is prepared on a worker as an edited one is: a SoundFont's sounds
// read their samples as they are made, a second for a band through MuseScore
// General, and the interface goes on meanwhile. The player is silent until
// the song is published. Made before a device is open (prepareAhead()), it
// renders at the rate the last one had and waits for deviceOpened().
void AudioController::makePlayer() {
    tidyTimer_.stop();
    mayHaveRetired_ = false;
    dropNextPass();
    session_.reset(); // it drives the player that goes
    ahead_ = !device_.isReady();
    loaded_.reset();
    player_ =
        std::make_unique<ghostnote::audio::Player>(ahead_ ? likelyRate_ : device_.sampleRate());
    player_->setSoundBank(bank_);
    player_->setCaptureSource(ghostnote::audio::namCaptures());
    player_->setCostStore(timings_->store());
    player_->setMasterVolume(masterVolume_);
    applyClickVolume(*player_);
    attachRecordingToPlayer(player_.get());
    preparing_.drop();
    if (training_ && loop_ == Loop::Looping) {
        makeTrainerSession();
    }
    if (!ahead_) {
        device_.setSource(player_.get());
    }
    loadSequence();
    followTimings();
    emit playerChanged();
}

// Makes the player, and its song's sounds, while the song is only looked at, so
// that the first Play waits for the device alone. The device stays closed until
// something is played.
void AudioController::prepareAhead() {
    if (player_ || !document_ || !document_->song() || !document_->sequence()) {
        return; // a sequence on its way asks again (songEdited())
    }
    if (loading_ || gpLane_.busy() || device_.isBusy()) {
        aheadTimer_.start(); // for the sounds chosen and the device's own rate
        return;
    }
    makePlayer();
}

std::optional<ghostnote::audio::Meter> AudioController::meter(ghostnote::audio::MeterPoint point) {
    return player_ ? player_->meter(point) : std::nullopt;
}

std::size_t AudioController::effectIds(const ghostnote::core::ChainPlace& place,
                                       std::span<ghostnote::core::EffectId> ids) const noexcept {
    return player_ ? player_->effectIds(place, ids) : 0;
}

std::vector<ghostnote::audio::RigClips> AudioController::rigClips() const {
    return player_ ? player_->rigClips() : std::vector<ghostnote::audio::RigClips>{};
}

void AudioController::resetRigClips(std::size_t track, ghostnote::core::RigId rig,
                                    std::optional<ghostnote::core::RigBlockId> only) {
    if (player_) {
        player_->resetRigClips(track, rig, only);
    }
}

std::vector<ghostnote::audio::RigLevel> AudioController::rigLevels() const {
    return player_ ? player_->rigLevels() : std::vector<ghostnote::audio::RigLevel>{};
}

void AudioController::measureRig(std::size_t track, ghostnote::core::RigId rig, bool on) {
    if (player_) {
        player_->measureRig(track, rig, on);
    }
}

ghostnote::audio::MeasuredRig AudioController::rigCosts(std::size_t track,
                                                        ghostnote::core::RigId rig) {
    return player_ ? player_->rigCosts(track, rig) : ghostnote::audio::MeasuredRig{};
}

// The song was edited. When it plays as before (the document kept its
// sequence: the mix, the chains of effects or the song's info changed),
// playback carries on with the new mix (ADR-0039) and the new values of the
// effects (takeEffects()); otherwise it plays the new sequence from where it
// is, playing or paused as it was. Only another song moves it, to its caret
// (loadSong()).
namespace {

// Where playback stopped at `seconds` of `from` waits in `to`: the same place,
// as carriedPosition(), but not at the end when it was in a measure an edit took
// away. Play would start the song over from there; it starts at the last measure
// there is.
double stoppedPosition(const ghostnote::audio::Sequence& from, double seconds,
                       const ghostnote::audio::Sequence& to) {
    const double carried = ghostnote::audio::carriedPosition(from, seconds, to);
    if (seconds < from.duration() && carried >= to.duration() && !to.measures().empty()) {
        return to.measures().back().start;
    }
    return carried;
}

// `seconds` of `from` at the same place in the music of `to`, or the same time
// when an edit changed the measures between them.
double sameMusic(const std::shared_ptr<const ghostnote::audio::Sequence>& from, double seconds,
                 const std::shared_ptr<const ghostnote::audio::Sequence>& to) {
    using ghostnote::audio::PlayedMeasure;
    if (!from || !to || from == to ||
        !std::ranges::equal(from->measures(), to->measures(), {}, &PlayedMeasure::measure,
                            &PlayedMeasure::measure)) {
        return seconds;
    }
    return ghostnote::audio::carriedPosition(*from, seconds, *to);
}

} // namespace

// What plays is a moment behind the document while another speed or an edit is
// prepared. The window asks and is told in the document's time.
double AudioController::toPlaying(double seconds) const {
    return document_ ? sameMusic(document_->sequence(), seconds, placed_) : seconds;
}

double AudioController::toDocument(double seconds) const {
    return document_ ? sameMusic(placed_, seconds, document_->sequence()) : seconds;
}

void AudioController::songEdited() {
    followTimings();
    if (!document_ || !document_->song() || !document_->sequence()) {
        return;
    }
    // The track an audition is on is gone: the songs play as written.
    if ((audition_ || pendingAudition_) &&
        std::max(audition_ ? audition_->track : std::size_t{0},
                 pendingAudition_ ? pendingAudition_->track : std::size_t{0}) >=
            document_->song()->trackCount()) {
        dropAudition(tr("The track is not in the song any more."));
    }
    if (!player_ || !loaded_) {
        // The position waits for the device, or for the player to have the
        // song, at the same place in the music when only the timing changed,
        // and inside the song.
        const auto& sequence = document_->sequence();
        const double position = placed_ ? stoppedPosition(*placed_, position_, *sequence)
                                        : std::clamp(position_, 0.0, document_->duration());
        if (placed_) {
            carryLoop(*placed_, *sequence);
        }
        placed_ = sequence;
        if (position != position_) {
            position_ = position;
            emit positionChanged();
        }
        // A song whose sounds are being made is brought up to date once it
        // is published, with those sounds kept, rather than made again.
        if (player_ && !preparing_.busy()) {
            loadSequence();
        } else if (!player_ && !aheadTimer_.isActive()) {
            aheadTimer_.start();
        }
        return;
    }
    if (document_->sequence() == loaded_) {
        player_->updateMix(*document_->song());
        if (!takeEffects(*player_, false) && !preparing_.busy()) {
            loadSequence();
        }
        letRigsGo();
        return;
    }
    loadSequence();
}

// Hands playback the values, bypasses and sends of the edited song's chains,
// which it takes over its next block with no reload (ADR-0340, ADR-0413). A
// chain whose effects were added, removed or moved cannot be taken so: the
// song is to load again, once its sequence follows the edited song
// (sequenceSongChanged()), so that what loads is the song edited. Returns
// false when it is to load again now.
bool AudioController::takeEffects(ghostnote::audio::Player& player, bool always) {
    // What the player plays is the song, or the song with the rig an audition
    // put on a track: its values are what is handed over.
    const std::shared_ptr<const ghostnote::core::Song> heard =
        heardSong(document_->song(), auditionLoaded_);
    if (!heard) {
        return true; // the audition ended: the song loads again as written
    }
    const ghostnote::core::Song& song = *heard;
    // An edit of the notes or of the mix leaves the chains, the rigs and the
    // sends as they were: playback is not handed them again. The song last
    // handed over is held to ask the model whether it hears alike
    // (sameHeard()); an equal song takes its place, so that the one held is
    // never more than a step or two behind the song edited.
    if (!always && handedEffects_ && ghostnote::core::sameHeard(*handedEffects_, song)) {
        handedEffects_ = heard;
        return true;
    }
    if (player.updateEffects(song)) {
        handedEffects_ = heard;
        return true;
    }
    handedEffects_.reset();
    return document_->sequenceSong() != document_->song();
}

// What the player is to play for `song` when `audition` is on it, or `song`
// itself with none. The songs of the last two asked about are kept: an edit
// asks about the song of the sequence and the song itself, which differ until
// the edit is sequenced.
std::shared_ptr<const ghostnote::core::Song>
AudioController::auditionedSong(const std::shared_ptr<const ghostnote::core::Song>& song,
                                const std::shared_ptr<const Audition>& audition) {
    if (!audition || !song) {
        return song;
    }
    for (const Auditioned& kept : auditioned_) {
        if (kept.from == song && kept.by == audition) {
            return kept.song;
        }
    }
    try {
        auto heard = std::make_shared<const ghostnote::core::Song>(ghostnote::core::songWithRig(
            *song, audition->track, audition->rig, audition->snapshot));
        auditioned_[auditionedNext_] = {.from = song, .by = audition, .song = heard};
        auditionedNext_ = (auditionedNext_ + 1) % auditioned_.size();
        return heard;
    } catch (const std::exception& error) {
        dropAudition(tr("The rig cannot be heard on this track: %1")
                         .arg(ghostnote::app::failureText(error)));
        return nullptr;
    }
}

std::shared_ptr<const ghostnote::core::Song>
AudioController::heardSong(const std::shared_ptr<const ghostnote::core::Song>& song,
                           const std::shared_ptr<const Audition>& audition) {
    std::shared_ptr<const ghostnote::core::Song> heard = auditionedSong(song, audition);
    if (!heard || (!dry_ && !compared_)) {
        return heard;
    }
    for (const Dried& kept : dried_) {
        if (kept.from == heard) {
            return kept.song;
        }
    }
    auto dried = std::make_shared<const ghostnote::core::Song>(comparedSong(*heard));
    dried_[driedNext_] = {.from = std::move(heard), .song = dried};
    driedNext_ = (driedNext_ + 1) % dried_.size();
    return dried;
}

ghostnote::core::Song AudioController::comparedSong(const ghostnote::core::Song& song) const {
    return dry_ ? ghostnote::core::songWithoutEffects(song)
                : ghostnote::core::songWithEffectFlipped(song, *compared_);
}

void AudioController::setDry(bool dry) {
    if (dry_ == dry) {
        return;
    }
    dry_ = dry;
    emit dryChanged();
    hearAgain(true);
}

void AudioController::compare(int channel, int effect) {
    namespace core = ghostnote::core;
    std::optional<core::ChainEffectAddress> wanted;
    if (effect > 0) {
        const core::Bus bus = channel == -1   ? core::Bus::Reverb
                              : channel == -2 ? core::Bus::Delay
                                              : core::Bus::Master;
        wanted = core::ChainEffectAddress{
            .place = channel >= 0 ? core::ChainPlace::ofTrack(static_cast<std::size_t>(channel))
                                  : core::ChainPlace::ofBus(bus),
            .effect = static_cast<core::EffectId>(effect)};
    }
    if (compared_ != wanted) {
        compared_ = wanted;
        hearAgain(false);
    }
}

// The bypasses and the sends go over as an edit's do, so that the change is
// heard at once and without a click. A send that moves with the song is part
// of what was prepared: that song is prepared again, and so is one on its way.
void AudioController::hearAgain(bool sends) {
    dried_ = {};
    if (!player_ || !document_ || !document_->song()) {
        return; // the song is prepared as it is to be heard when it loads
    }
    dropNextPass(); // the trainer's was made as the song was heard
    const bool moves = sends && ghostnote::core::movesSends(*document_->song());
    if (preparing_.busy() || (loaded_ && (moves || !takeEffects(*player_, true)))) {
        loadSequence();
    }
}

// ---- The timings of the rigs' blocks (ADR-0441, sections 8 and 10) ---------------

void AudioController::setRigTimings(std::unique_ptr<ghostnote::app::RigTimings> timings) {
    if (timings_) {
        disconnect(timings_.get(), nullptr, this, nullptr);
    }
    timings_ = std::move(timings);
    if (timings_) {
        connect(timings_.get(), &ghostnote::app::RigTimings::changed, this,
                &AudioController::handTimings);
    }
    handTimings();
    followTimings();
}

// What the timings need to know of the transport. Cheap: three comparisons.
// Nothing plays, or is about to, while a block may be timed.
void AudioController::followTimings() {
    if (!timings_) {
        return;
    }
    timings_->setSampleRate(device_.sampleRate());
    timings_->setSong(document_ ? document_->song() : nullptr);
    timings_->setBusy(playingSong_ || playing_ || playWhenOpen_ || playWhenLoaded_ ||
                      listen_.has_value());
}

// The players choose the size of their automatic captures with them, when the
// next song is prepared; a rig they keep keeps its sizes.
void AudioController::handTimings() {
    if (!timings_) {
        return;
    }
    const std::shared_ptr<const ghostnote::audio::CostStore> store = timings_->store();
    for (ghostnote::audio::Player* player : {player_.get(), next_.get()}) {
        if (player != nullptr) {
            player->setCostStore(store);
        }
    }
}

// A fader moves: playback hears it at once.
void AudioController::previewMix() {
    if (player_ && document_) {
        player_->updateMix(document_->previewMixes());
    }
}

// A knob is dragged (ADR-0413): playback hears its value at once, the player
// about to take over at a device's new rate too.
void AudioController::previewEffect() {
    if (!document_) {
        return;
    }
    const ghostnote::app::ScoreDocument::EffectPreview& preview = document_->effectPreview();
    for (ghostnote::audio::Player* player : {player_.get(), next_.get()}) {
        if (player != nullptr) {
            static_cast<void>(
                player->previewEffect(preview.place, preview.id, preview.parameter, preview.value));
        }
    }
}

// A knob of a rig is dragged (ADR-0441): playback holds it there, over the
// lanes that move it, until it is let go.
void AudioController::previewRig() {
    if (!document_ || !document_->song()) {
        return;
    }
    const ghostnote::app::ScoreDocument::RigPreview& preview = document_->rigPreview();
    std::erase(lettingGo_, preview.knob);
    if (!preview.value) {
        lettingGo_.push_back(preview.knob);
        letRigsGo();
        return;
    }
    // The track plays another rig while it is auditioned: a hand on the
    // song's rig is heard when the audition ends. Where the audition is the
    // song's rig with other values, the hand is on the rig the player has.
    std::shared_ptr<const ghostnote::core::Song> audited;
    if (audition_ && audition_->track == preview.knob.track) {
        audited = auditionHoldSong(preview.knob);
        if (!audited) {
            return;
        }
    }
    if (std::ranges::find(heldKnobs_, preview.knob) == heldKnobs_.end()) {
        heldKnobs_.push_back(preview.knob);
    }
    const ghostnote::core::Song& song = audited ? *audited : *document_->song();
    for (ghostnote::audio::Player* player : {player_.get(), next_.get()}) {
        if (player != nullptr) {
            static_cast<void>(player->previewRig(song, preview.knob, *preview.value));
        }
    }
}

namespace {

// Whether `heard` is `rig` with other values: the same blocks, files, cables,
// macros and lanes, differing only in what a hand turns on a knob (a block's
// values, a macro's value, the trim, the snapshots' values).
bool withOtherValues(const ghostnote::core::Rig& rig, const ghostnote::core::Rig& heard) {
    if (rig.blocks.size() != heard.blocks.size() || rig.macros.size() != heard.macros.size()) {
        return false;
    }
    ghostnote::core::Rig same = heard;
    same.trim = rig.trim;
    same.snapshots = rig.snapshots;
    for (std::size_t block = 0; block < same.blocks.size(); ++block) {
        same.blocks[block].effect.values = rig.blocks[block].effect.values;
    }
    for (std::size_t macro = 0; macro < same.macros.size(); ++macro) {
        same.macros[macro].value = rig.macros[macro].value;
    }
    return same == rig;
}

} // namespace

// The rig the player has for the track is the audition's once it is loaded.
// A knob of the song's rig is that rig's knob only when the audition is that
// rig with other values: a snapshot heard in its place, or a knob turned in
// it. The song is looked up in as the player's is, with the audition's rig.
std::shared_ptr<const ghostnote::core::Song>
AudioController::auditionHoldSong(const ghostnote::audio::RigKnob& knob) {
    const std::shared_ptr<const Audition>& loaded = auditionLoaded_;
    if (!loaded || loaded->track != knob.track || !document_ || !document_->song()) {
        return nullptr;
    }
    const std::shared_ptr<const ghostnote::core::Song>& song = document_->song();
    if (holdSong_.from != song || holdSong_.by != loaded) {
        holdSong_ = {.from = song, .by = loaded, .song = nullptr, .values = false};
        try {
            holdSong_.song = std::make_shared<const ghostnote::core::Song>(
                ghostnote::core::songWithRig(*song, loaded->track, loaded->rig, loaded->snapshot));
            const ghostnote::core::Rig& heard = holdSong_.song->track(loaded->track).rigs().front();
            const ghostnote::core::Rig* own =
                ghostnote::core::findRig(song->track(loaded->track).rigs(), heard.id);
            holdSong_.values = own != nullptr && withOtherValues(*own, heard);
        } catch (const std::exception&) {
            holdSong_.song = nullptr;
        }
    }
    if (!holdSong_.values || holdSong_.song == nullptr ||
        holdSong_.song->track(knob.track).rigs().front().id != knob.rig) {
        return nullptr;
    }
    return holdSong_.song;
}

// The edit a drag ended in may still be on its way to the player: its
// sequence being made, its song being prepared. Let go before it, the knob
// would fall back to the song before the edit and then go to the edited one.
void AudioController::letRigsGo(bool now) {
    if (lettingGo_.empty()) {
        return;
    }
    // A hand on a rig heard in place of the song's lets go once the player
    // plays the audition asked last, which has the value the hand gave it.
    const bool onItsWay =
        player_ && document_ && document_->song() &&
        (preparing_.busy() || pendingAudition_ || (audition_ && audition_ != auditionLoaded_) ||
         (loaded_ &&
          (loaded_ != document_->sequence() || document_->sequenceSong() != document_->song())));
    if (onItsWay && !now) {
        return;
    }
    for (ghostnote::audio::Player* player : {player_.get(), next_.get()}) {
        for (const ghostnote::audio::RigKnob& knob : lettingGo_) {
            if (player != nullptr) {
                player->endRigPreview(knob);
            }
        }
    }
    for (const ghostnote::audio::RigKnob& knob : lettingGo_) {
        std::erase(heldKnobs_, knob);
    }
    lettingGo_.clear();
}

// A node held (ADR-0424): playback hears one part of an effect alone, the
// player about to take over too; never the song.
void AudioController::soloEffect() {
    if (!document_) {
        return;
    }
    const ghostnote::app::ScoreDocument::EffectSolo& solo = document_->effectSolo();
    for (ghostnote::audio::Player* player : {player_.get(), next_.get()}) {
        if (player != nullptr) {
            static_cast<void>(player->soloEffect(solo.place, solo.id, solo.part));
        }
    }
}

// The document's sequence with the song it was built from, then the edited
// song's mix. The player is prepared on a worker (ADR-0112): its events and
// any new sounds, which can mean reading samples. Playback goes on with what
// it has until the newest prepared song is published. With an audition on,
// the song is the one with its rig on the track (core::songWithRig()), and
// the sequence of that song, which differs from the document's in what the
// rig does, is made on the worker with the same speed and clicks.
void AudioController::loadSequence() {
    const std::shared_ptr<const Audition> audition = audition_;
    std::shared_ptr<const ghostnote::core::Song> heard =
        heardSong(document_->sequenceSong(), audition);
    // The audition could not be had and ended itself: it asked for the song
    // again, as written, which is the newest request.
    if (audition && !heard) {
        return;
    }
    // What it reads goes with the song, whether or not it gets to play.
    connect(document_.data(), &QObject::destroyed, &purgeTimer_, qOverload<>(&QTimer::start),
            Qt::UniqueConnection);
    preparing_.request(
        [prepare = player_->preparer(), song = std::move(heard), sequence = document_->sequence(),
         withRig = audition != nullptr] {
            if (withRig) {
                const ghostnote::audio::Sequence made(
                    *song, {.speed = sequence->speed(), .metronome = sequence->metronome()});
                return std::make_shared<ghostnote::audio::PreparedSong>(prepare(*song, made));
            }
            return std::make_shared<ghostnote::audio::PreparedSong>(prepare(*song, *sequence));
        },
        [this, sequence = document_->sequence(),
         audition](const std::shared_ptr<ghostnote::audio::PreparedSong>& prepared) {
            if (!player_ || !document_ || !document_->song()) {
                return;
            }
            if (audition != audition_) {
                loadSequence(); // cannot be: every change of audition asks again
                return;
            }
            publishSequence(sequence, std::move(*prepared), audition);
        },
        [this](std::exception_ptr error) {
            playWhenLoaded_ = false;
            letRigsGo(true); // the edit does not come
            setErrorMessage(ghostnote::app::workerError(error));
            if (audition_) {
                // Not the rig's fault as likely as the song's, but the song
                // as written is the one to have.
                dropAudition(tr("The song could not be prepared with that rig."));
            }
        });
}

void AudioController::publishSequence(
    const std::shared_ptr<const ghostnote::audio::Sequence>& sequence,
    ghostnote::audio::PreparedSong prepared, const std::shared_ptr<const Audition>& audition) {
    // The trainer's next pass was made for the song playing: it gives way,
    // unless the player has taken it already.
    dropNextPass();
    // Another speed or a tempo edit moves the time of every note: playback
    // goes on from the same place in the music. A player without the
    // document's song yet starts where the transport was put meanwhile.
    const double before = loaded_ ? player_->position() : position_;
    const auto& from = loaded_ ? loaded_ : placed_;
    const double after = !from ? before
                         : player_->isPlaying()
                             ? ghostnote::audio::carriedPosition(*from, before, *sequence)
                             : stoppedPosition(*from, before, *sequence);
    const bool moves = after != (loaded_ ? before : player_->position());
    if (!player_->publish(std::move(prepared), moves ? std::optional(after) : std::nullopt)) {
        return; // prepared for the player before a device rate change
    }
    mayHaveRetired_ = true;
    if (placed_) {
        carryLoop(*placed_, *sequence); // so does the loop
    }
    loaded_ = sequence;
    placed_ = sequence;
    // What the player plays has the rig of that audition on its track, or
    // none: the values it is handed from now on are those of that song.
    if (auditionLoaded_ != audition) {
        auditionLoaded_ = audition;
        emit auditionChanged();
    }
    // The position counts in the new sequence from now.
    if (const double position = player_->position(); position != position_) {
        position_ = position;
        emit positionChanged();
    }
    player_->updateMix(*document_->song());
    // Reading what the song now strikes may have found samples it cannot read.
    for (SfzPart* const part : {&guitars_, &basses_, &drums_}) {
        const auto bank = part->sampled.lock();
        if (bank && bank->unreadSamples() > part->unread) {
            part->unread = bank->unreadSamples();
            setErrorMessage(tr("%n sample(s) of the SFZ instrument could not be read", "",
                               static_cast<int>(part->unread)));
        }
    }
    const bool effectsTaken = takeEffects(*player_, true);
    if (activeRecordingStream_ && recordingController_) {
        if (!player_->hasRecording()) {
            attachRecordingToPlayer(player_.get());
        } else {
            player_->setRecordingSyncMap(buildRecordingSyncMap());
        }
    }
    applyLoop();
    if (document_->sequence() && document_->sequence() != sequence && !preparing_.busy()) {
        loadSequence(); // edited while it was prepared: the sounds are kept now
    } else if (!effectsTaken && !preparing_.busy()) {
        loadSequence(); // a chain was added to, cut or reordered while it was prepared
    }
    letRigsGo();
    if (playWhenLoaded_ && !waitingForAudition()) {
        playWhenLoaded_ = false;
        playLoaded();
    } else if (!player_->isPlaying()) {
        tidyTimer_.start();
    }
}

// A new song (or none): the transport goes to its caret, paused: the start of
// one just opened, where it was left of one shown again.
void AudioController::loadSong() {
    if (autoGp_) {
        // Until its own sounds are read, the song plays through those chosen.
        // The players let go of the song before's bank, so that its samples go
        // with its last sound and leave their memory to this one's.
        gpBank_.reset();
        bank_ = ghostnote::audio::levelledBank(chosenBank());
        for (ghostnote::audio::Player* player : {player_.get(), next_.get()}) {
            if (player != nullptr) {
                player->setSoundBank(bank_);
            }
        }
        gpReport_.clear();
        emit autoGpChanged();
        refreshGpSounds();
    }
    clearLoop();
    // Another song: no rig of the song before is heard on its tracks.
    dropAudition({}, false);
    auditionLoaded_.reset();
    // The knobs a hand held were the song's before.
    lettingGo_.clear();
    heldKnobs_.clear();
    for (ghostnote::audio::Player* player : {player_.get(), next_.get()}) {
        if (player != nullptr) {
            player->endRigPreviews();
        }
    }
    loaded_.reset();
    playWhenOpen_ = false; // Play was asked for the song before
    playWhenLoaded_ = false;
    placed_ = document_ ? document_->sequence() : nullptr;
    if (player_) {
        player_->pause();
        player_->seek(0.0);
        if (activeRecordingStream_ && recordingController_) {
            player_->setRecordingSyncMap(buildRecordingSyncMap());
        }
        if (document_ && document_->song() && document_->sequence()) {
            loadSequence();
        }
    } else {
        aheadTimer_.start();
    }
    pollTransport();
    // The player goes there once it has the song (publishSequence()).
    position_ = document_ ? document_->caretPlaysAt() : 0.0;
    emit positionChanged(); // its speed may be another though it is not
    followTimings();
}

void AudioController::togglePlayback() {
    if (!document_ || !document_->song() || !document_->sequence()) {
        return;
    }
    stopInstrumentAudition();
    // Whatever is timed gives way, whether the press starts or stops playback:
    // followTimings() says which once the transport has moved.
    timings_->setBusy(true);
    device_.checkDisconnected();
    // A player whose device is changing plays or pauses at once; without a
    // device ready, playback starts once it is, and a second press while it
    // opens takes that back.
    if (!device_.isReady() && !(player_ && !ahead_ && device_.isBusy())) {
        playWhenOpen_ = !playWhenOpen_;
        if (playWhenOpen_) {
            device_.open();
        }
        followTimings();
        return;
    }
    if (!player_) {
        makePlayer();
    } else {
        if (!switching_.busy()) {
            next_.reset(); // Play can retry a replacement that failed at this rate
        }
        followDeviceRate(); // the device may have restarted while paused
    }
    setErrorMessage({});
    // The player does not have the document's song yet (the first time,
    // another song): playback starts once it has, and a second press while
    // it is prepared takes that back.
    if (!loaded_ || waitingForAudition()) {
        playWhenLoaded_ = !playWhenLoaded_;
        if (playWhenLoaded_ && !preparing_.busy()) {
            loadSequence();
        }
        followTimings();
        return;
    }
    if (player_->isPlaying()) {
        player_->pause();
        pollTransport();
    } else {
        playLoaded();
    }
}

// The player plays the song it has from where it is, after a measure of
// clicks when asked.
void AudioController::playLoaded() {
    loopPassage();
    if (countIn()) {
        // From the end it plays from the start, and is counted in there.
        const double from = player_->position();
        player_->play(
            loaded_->countInAt(from < player_->duration() ? from : 0.0, countInMeasures_));
    } else {
        player_->play();
    }
    if (listen_) {
        listen_->started = true;
    }
    tidyTimer_.stop();
    transportTimer_.start();
    pollTransport();
}

void AudioController::stopPlayback() {
    passageNew_ = false;
    playWhenOpen_ = false;
    playWhenLoaded_ = false;
    endListening(false);
    if (player_) {
        player_->pause();
        player_->seek(0.0);
    }
    pollTransport();
    if (position_ != 0.0) {
        position_ = 0.0;
        emit positionChanged();
    }
    followTimings();
}

void AudioController::seek(double seconds) {
    goTo(toPlaying(seconds));
}

void AudioController::goTo(double seconds) {
    endListening(false); // the transport is somewhere else now
    passageNew_ = false;
    if (player_ && loaded_) {
        player_->seek(seconds);
        transportTimer_.start();
        pollTransport();
    } else if (document_) {
        // Remembered until the device opens and the player has the song.
        const double clamped = std::clamp(seconds, 0.0, document_->duration());
        if (clamped != position_) {
            position_ = clamped;
            emit positionChanged();
        }
    }
}

double AudioController::positionSpeed() const {
    return document_ && document_->sequence() ? document_->sequence()->speed() : 1.0;
}

void AudioController::pollTransport() {
    if (!player_) {
        return;
    }
    device_.checkDisconnected();
    followDeviceRate();
    player_->tidy();
    retryGpSounds();
    if (activeRecordingStream_ && activeRecordingStream_->hasError() && !recordingErrorReported_) {
        if (const auto err = activeRecordingStream_->error()) {
            setErrorMessage(QString::fromStdString(*err));
        }
        recordingErrorReported_ = true;
    }
    // A Listen plays its passage and stops; a pause in it, or the end of the
    // song, ends it as well.
    if (listen_ && listen_->started) {
        if (!player_->isPlaying()) {
            endListening(false);
        } else if (player_->position() >= listen_->to) {
            endListening(true);
        }
    }
    const bool playing = player_->isPlaying();
    // Until the player has the document's song, the position is the one the
    // transport keeps for it.
    bool moved = false;
    if (const double position = player_->position(); loaded_ && position != position_) {
        position_ = position;
        moved = true;
    }
    if (playing != playingSong_) {
        playingSong_ = playing;
        emit playingSongChanged();
        followTimings();
    }
    if (const bool counting = playing && player_->isCountingIn(); counting != countingIn_) {
        countingIn_ = counting;
        emit countingInChanged();
    }
    followTrainer();
    // Told once the trainer's next pass, if it came, is taken: the position
    // counts in it.
    if (moved) {
        emit positionChanged();
    }
    if (!playing) {
        transportTimer_.stop();
        if (mayHaveRetired_ && !tidyTimer_.isActive()) {
            tidyTimer_.start();
        }
        if (purgeDue_) {
            purgeTimer_.start();
        }
    }
}

void AudioController::tidyRetired() {
    mayHaveRetired_ = false;
    if (player_) {
        player_->tidy();
    }
    retryGpSounds();
}

// The player renders at the rate the device had when it was made. A device
// that restarts at another one (headphones plugged in, Bluetooth switching
// profiles, the system's format changed) would play the music at the wrong
// pitch and speed: a player made at the new rate takes over, from the same
// place in the music. Its sounds are made on a worker meanwhile, as the
// first Play's are.
void AudioController::followDeviceRate() {
    const double rate = device_.sampleRate();
    if (rate <= 0.0 || rate == player_->sampleRate() || !document_ || !loaded_ ||
        loaded_ != document_->sequence() || !document_->sequenceSong() ||
        (next_ && next_->sampleRate() == rate)) {
        return; // nothing to follow, or a player for that rate is on its way
    }
    // What the player plays is the song with the audition it was made with.
    const std::shared_ptr<const Audition> audition = auditionLoaded_;
    std::shared_ptr<const ghostnote::core::Song> heard =
        heardSong(document_->sequenceSong(), audition);
    if (!heard) {
        return; // the audition ended: the song loads again as written
    }
    next_ = std::make_unique<ghostnote::audio::Player>(rate);
    next_->setSoundBank(bank_);
    next_->setCaptureSource(ghostnote::audio::namCaptures());
    next_->setCostStore(timings_->store());
    switching_.request(
        [prepare = next_->preparer(), song = std::move(heard), sequence = loaded_,
         withRig = audition != nullptr] {
            if (withRig) {
                const ghostnote::audio::Sequence made(
                    *song, {.speed = sequence->speed(), .metronome = sequence->metronome()});
                return std::make_shared<ghostnote::audio::PreparedSong>(prepare(*song, made));
            }
            return std::make_shared<ghostnote::audio::PreparedSong>(prepare(*song, *sequence));
        },
        [this, sequence = loaded_, bank = bank_,
         audition](const std::shared_ptr<ghostnote::audio::PreparedSong>& prepared) {
            std::unique_ptr<ghostnote::audio::Player> next = std::move(next_);
            if (!player_ || !next || !document_ || !document_->song()) {
                return;
            }
            dropNextPass(); // made for the old player's rate
            // The device, the song or its sound changed while it was
            // prepared: a player for what is current now, if any.
            if (!device_.isReady() || device_.sampleRate() != next->sampleRate() ||
                loaded_ != sequence || bank_ != bank || auditionLoaded_ != audition) {
                followDeviceRate();
                return;
            }
            next->publish(std::move(*prepared));
            next->updateMix(*document_->song());
            const bool effectsTaken = takeEffects(*next, true);
            next->takeOver(*player_);
            // The trainer goes on counting passes in the new player.
            if (session_) {
                session_->moveTo(*next);
            }
            if (activeRecordingStream_ && recordingController_) {
                attachRecordingToPlayer(next.get());
            }
            // Once the device plays the new player, the old one is no longer
            // called.
            device_.setSource(next.get());
            player_ = std::move(next);
            tidyTimer_.stop();
            mayHaveRetired_ = false;
            emit playerChanged();
            // A song still being prepared for the old player is prepared
            // again for this one.
            if (preparing_.busy()) {
                preparing_.drop();
                loadSequence();
            } else if (!effectsTaken) {
                loadSequence(); // a chain was added to, cut or reordered meanwhile
            }
        },
        [this](std::exception_ptr error) {
            // Until Play retries or the rate changes, keep next_ so the
            // transport timer does not retry the same preparation every tick.
            setErrorMessage(ghostnote::app::workerError(error));
        });
}

void AudioController::setMasterVolume(double volume) {
    const double clamped = std::clamp(volume, 0.0, 1.0);
    if (std::abs(clamped - masterVolume_) < 1e-9) {
        return;
    }
    masterVolume_ = clamped;
    if (player_) {
        player_->setMasterVolume(masterVolume_);
    }
    emit masterVolumeChanged();
}

void AudioController::setCountIn(bool countIn) {
    setCountInMeasures(countIn ? countInChosen_ : 0);
}

void AudioController::setCountInMeasures(int measures) {
    measures = std::clamp(measures, 0, kMostCountIn);
    if (countInMeasures_ == measures) {
        return;
    }
    countInMeasures_ = measures;
    if (measures > 0) {
        countInChosen_ = measures;
    }
    emit countInChanged();
}

int AudioController::countInClicksAt(double seconds) const {
    const auto sequence = document_ != nullptr ? document_->sequence() : nullptr;
    return sequence ? sequence->countInAt(seconds < sequence->duration() ? seconds : 0.0).perMeasure
                    : 0;
}

void AudioController::setClickVolume(int volume) {
    volume = std::clamp(volume, 0, 100);
    if (clickVolume_ == volume) {
        return;
    }
    clickVolume_ = volume;
    if (player_) {
        applyClickVolume(*player_);
    }
    emit clickVolumeChanged();
}

namespace {
// As a track's fader: the square of its travel, one at kClickVolume.
double clickGain(int volume) {
    const double travel = static_cast<double>(volume) / AudioController::kClickVolume;
    return travel * travel;
}
} // namespace

void AudioController::applyClickVolume(ghostnote::audio::Player& player) const {
    player.setClickGain(clickGain(clickVolume_));
}

void AudioController::auditionClicks() {
    ghostnote::core::Song silent;
    silent.appendMeasures(1);
    silent.setStartTempo(ghostnote::core::Tempo(120.0));
    silent.addTrack(ghostnote::core::Track("", {}, {ghostnote::core::Staff()}));
    playPhrase({.song = std::make_shared<const ghostnote::core::Song>(std::move(silent)),
                .to = 2.0,
                .counted = true,
                .gain = clickGain(clickVolume_)});
}

bool AudioController::loopsSelection() const {
    constexpr double kSame = 1e-3; // seconds, as an edit carries the loop
    return passage_.size() == 2 &&
           (loop_ != Loop::Looping || std::abs(passage_[0].toDouble() - loopFrom()) > kSame ||
            std::abs(passage_[1].toDouble() - loopTo()) > kSame);
}

void AudioController::markLoop() {
    if (loopsSelection()) {
        setLoop(passage_[0].toDouble(), passage_[1].toDouble());
        return;
    }
    dropNextPass();
    switch (loop_) {
    case Loop::None:
    case Loop::Passage:
        loop_ = Loop::Marked;
        loopFrom_ = position_;
        break;
    case Loop::Marked:
        if (position_ > loopFrom_) {
            loop_ = Loop::Looping;
            loopTo_ = position_;
        } else {
            loopFrom_ = position_; // B must come after A: this is A
        }
        break;
    case Loop::Looping:
        clearLoop();
        return;
    }
    applyLoop();
    emit loopChanged();
    if (loop_ == Loop::Looping) {
        // B is where playback is: it goes back to A, as reaching B does. By
        // the time the mark arrives the audio thread is past B, and a loop
        // that playback starts after would run on to the end.
        goTo(loopFrom_);
        if (training_) {
            startTraining();
        }
    }
}

void AudioController::setLoop(double from, double to) {
    if (!(to > from)) {
        return;
    }
    dropNextPass();
    loop_ = Loop::Looping;
    loopFrom_ = toPlaying(from);
    loopTo_ = toPlaying(to);
    applyLoop();
    emit loopChanged();
    goTo(loopFrom_);
    if (training_) {
        startTraining();
    }
}

void AudioController::clearLoop() {
    if (loop_ == Loop::None) {
        return;
    }
    dropNextPass();
    loop_ = Loop::None;
    loopFrom_ = 0.0;
    loopTo_ = 0.0;
    applyLoop();
    emit loopChanged();
    setTrainerPass(0);
}

void AudioController::setPassage(const QVariantList& passage) {
    if (passage == passage_) {
        return;
    }
    const bool looped = loopsSelection();
    passage_ = passage;
    passageNew_ = true;
    emit passageChanged();
    if (loopsSelection() != looped) {
        emit loopChanged();
    }
    if (loop_ == Loop::Passage && player_ && player_->isPlaying()) {
        loopPassage();
    }
}

void AudioController::loopPassage() {
    if (loop_ == Loop::Marked || loop_ == Loop::Looping || listen_) {
        return;
    }
    const auto sequence = document_ ? document_->sequence() : nullptr;
    if (passage_.size() != 2 || !sequence || !loaded_) {
        clearLoop();
        return;
    }
    const double from =
        ghostnote::audio::carriedPosition(*sequence, passage_[0].toDouble(), *loaded_);
    const double to =
        ghostnote::audio::carriedPosition(*sequence, passage_[1].toDouble(), *loaded_);
    const auto outside = [&] {
        const double at = player_->position();
        return at < from - 1e-3 || at >= to;
    };
    if (std::exchange(passageNew_, false) && outside()) {
        player_->seek(from);
    }
    if (outside()) {
        clearLoop();
        return;
    }
    loop_ = Loop::Passage;
    loopFrom_ = from;
    loopTo_ = to;
    applyLoop();
}

// ---- A rig heard before it is chosen (ADR-0441, section 4) ----------------------

namespace {

// The seconds of written measure `first` and the three after it (fewer at the
// end of the song) as they play the first time, and whether `track` strikes a
// note in them; nothing when they never play.
struct Passage {
    double from = 0.0;
    double to = 0.0;
    bool notes = false;
    std::size_t last = 0; // the last measure of it
};

std::optional<Passage> listenPassage(const ghostnote::audio::Sequence& sequence, std::size_t first,
                                     std::size_t measureCount, std::size_t track) {
    if (first >= measureCount) {
        return std::nullopt;
    }
    const std::size_t last = std::min(first + 3, measureCount - 1);
    const auto span = sequence.passage(first, last);
    if (!span) {
        return std::nullopt;
    }
    Passage passage{.from = span->first, .to = span->second, .notes = false, .last = last};
    // By where they are due: a hand may strike the first of them before its bar line.
    const auto& notes = sequence.notes();
    for (std::size_t i = 0; i < notes.size() && notes[i].start < passage.to && !passage.notes;
         ++i) {
        const auto& note = notes[i];
        const double due = std::max(note.start, sequence.dueAt(i));
        passage.notes =
            note.track == track && note.struck && due >= passage.from && due < passage.to;
    }
    return passage;
}

bool sameAudition(const auto& a, const auto& b) {
    return a.track == b.track && a.snapshot == b.snapshot && a.rig == b.rig;
}

} // namespace

void AudioController::auditionRig(int track, ghostnote::core::Rig rig,
                                  std::optional<std::uint8_t> snapshot) {
    if (!document_ || !document_->song() || track < 0 ||
        static_cast<std::size_t>(track) >= document_->song()->trackCount()) {
        dropAudition(tr("There is no such track in the song."));
        return;
    }
    auto asked = std::make_shared<const Audition>(Audition{
        .track = static_cast<std::size_t>(track), .rig = std::move(rig), .snapshot = snapshot});
    if (audition_ && sameAudition(*audition_, *asked)) {
        // Back to the rig that is asked of the songs: what waited is no longer
        // wanted, and nothing is prepared.
        if (pendingAudition_) {
            pendingAudition_.reset();
            auditionTimer_.stop();
            emit auditionChanged();
        }
        letRigsGo(); // a hand that let go waited for the audition
        return;
    }
    pendingAudition_ = std::move(asked);
    auditionTimer_.start(); // a newer request restarts the wait
    emit auditionChanged();
}

// The request that waited long enough is asked of every song from now on, and
// the song is prepared again with it: the one request that reaches the lane.
void AudioController::applyAudition() {
    auditionTimer_.stop();
    if (!pendingAudition_) {
        return;
    }
    std::shared_ptr<const Audition> asked = std::move(pendingAudition_);
    pendingAudition_.reset();
    // The same rig with other values keeps the knobs a hand holds in it: they
    // are the values asked, which are heard once the song is published.
    const bool sameRig = audition_ && audition_->track == asked->track &&
                         audition_->snapshot == asked->snapshot &&
                         withOtherValues(audition_->rig, asked->rig);
    audition_ = std::move(asked);
    auditioned_ = {};
    auditionedNext_ = 0;
    holdSong_ = {};
    if (!sameRig) {
        releaseKnobsOf(audition_->track);
    }
    emit auditionChanged();
    if (player_ && document_ && document_->song() && document_->sequence()) {
        loadSequence();
    }
}

void AudioController::endAudition() {
    dropAudition();
}

// The songs are played as written again: at once when the audition has been
// asked of them (the song is prepared again, the lane publishing only that
// one), and with nothing to do when it only waited.
void AudioController::dropAudition(const QString& why, bool reload) {
    auditionTimer_.stop();
    const bool asked = audition_ != nullptr;
    const bool was = asked || pendingAudition_;
    if (asked) {
        releaseKnobsOf(audition_->track); // a hand on the audition's rig
    }
    audition_.reset();
    pendingAudition_.reset();
    auditioned_ = {};
    auditionedNext_ = 0;
    holdSong_ = {};
    endListening(true);
    if (!was) {
        return;
    }
    emit auditionChanged();
    if (!why.isEmpty()) {
        emit auditionLost(why);
    }
    if (asked && reload && player_ && document_ && document_->song() && document_->sequence()) {
        loadSequence();
    }
}

// A hand on a knob of the track's rigs is let go: the track plays another rig.
void AudioController::releaseKnobsOf(std::size_t track) {
    for (const ghostnote::audio::RigKnob& knob : heldKnobs_) {
        if (knob.track != track) {
            continue;
        }
        for (ghostnote::audio::Player* player : {player_.get(), next_.get()}) {
            if (player != nullptr) {
                player->endRigPreview(knob);
            }
        }
    }
    std::erase_if(heldKnobs_,
                  [track](const ghostnote::audio::RigKnob& knob) { return knob.track == track; });
}

int AudioController::auditionTrack() const {
    if (pendingAudition_) {
        return static_cast<int>(pendingAudition_->track);
    }
    return audition_ ? static_cast<int>(audition_->track) : -1;
}

std::optional<AudioController::AuditionAsked> AudioController::auditionAsked() const {
    const std::shared_ptr<const Audition>& asked = pendingAudition_ ? pendingAudition_ : audition_;
    if (!asked) {
        return std::nullopt;
    }
    return AuditionAsked{
        .track = static_cast<int>(asked->track), .rig = asked->rig, .snapshot = asked->snapshot};
}

QString AudioController::listenProblem(int track) const {
    if (!document_ || !document_->song() || !document_->sequence()) {
        return tr("Open a song to listen to it.");
    }
    if (document_->caretTrack() < 0) {
        return tr("Put the caret in a measure to listen to it.");
    }
    const auto first = static_cast<std::size_t>(document_->caretMeasure());
    const auto measures = document_->song()->measureCount();
    if (track < 0 || static_cast<std::size_t>(track) >= document_->song()->trackCount()) {
        return tr("There is no such track in the song.");
    }
    const auto passage =
        listenPassage(*document_->sequence(), first, measures, static_cast<std::size_t>(track));
    if (passage && passage->notes) {
        return {};
    }
    if (passage && passage->last > first) {
        return tr("This track plays no note in measures %1 to %2.")
            .arg(first + 1)
            .arg(passage->last + 1);
    }
    return tr("This track plays no note in measure %1.").arg(first + 1);
}

bool AudioController::listenToAudition() {
    if (!auditioning() || listen_ || playingSong_ || playWhenOpen_ || playWhenLoaded_ ||
        !listenProblem(auditionTrack()).isEmpty()) {
        return false;
    }
    const auto passage =
        listenPassage(*document_->sequence(), static_cast<std::size_t>(document_->caretMeasure()),
                      document_->song()->measureCount(), static_cast<std::size_t>(auditionTrack()));
    if (!passage) {
        return false;
    }
    applyAudition(); // Listen is asked for: no more waiting for a newer request
    const double before = position_;
    seek(passage->from);
    listen_ = Listen{.from = passage->from, .to = passage->to, .before = before, .started = false};
    applyLoop();
    emit listeningChanged();
    togglePlayback();
    if (!playWhenOpen_ && !playWhenLoaded_ && !(player_ && player_->isPlaying())) {
        endListening(false); // nothing came of it: a device that does not open
    }
    return true;
}

// The Listen is over: its passage played, or it was taken over. With `restore`
// it stops and puts the transport back where it was before.
void AudioController::endListening(bool restore) {
    if (!listen_) {
        return;
    }
    const Listen listen = *listen_;
    listen_.reset();
    applyLoop();
    emit listeningChanged();
    if (!listen.started) {
        playWhenOpen_ = false;
        playWhenLoaded_ = false;
    }
    if (restore && player_) {
        player_->pause();
        if (listen.started) {
            player_->seek(listen.before);
        }
        pollTransport();
    }
}

// ---- The speed trainer (ADR-0195) ---------------------------------------------

void AudioController::setTrainer(bool on) {
    if (on == training_) {
        return;
    }
    training_ = on;
    emit trainerChanged();
    if (!on) {
        dropNextPass();
        session_.reset();
        setTrainerPass(0);
    } else if (loop_ == Loop::Looping) {
        startTraining();
    }
}

void AudioController::setTrainerFrom(int percent) {
    ghostnote::audio::SpeedTrainer trainer = trainer_;
    trainer.from = std::clamp(percent, 25, 200);
    changeTrainer(trainer);
}

void AudioController::setTrainerTo(int percent) {
    ghostnote::audio::SpeedTrainer trainer = trainer_;
    trainer.to = std::clamp(percent, 25, 200);
    changeTrainer(trainer);
}

void AudioController::setTrainerStep(int percent) {
    ghostnote::audio::SpeedTrainer trainer = trainer_;
    trainer.step = std::clamp(percent, 1, 175);
    changeTrainer(trainer);
}

void AudioController::setTrainerEvery(int passes) {
    ghostnote::audio::SpeedTrainer trainer = trainer_;
    trainer.every = std::clamp(passes, 1, 100);
    changeTrainer(trainer);
}

int AudioController::trainerPasses() const {
    return static_cast<int>(ghostnote::audio::trainerLength(trainer_)) + 1;
}

// Another trainer starts over while the loop plays.
void AudioController::changeTrainer(ghostnote::audio::SpeedTrainer trainer) {
    if (trainer == trainer_) {
        return;
    }
    trainer_ = trainer;
    emit trainerChanged();
    if (training_ && loop_ == Loop::Looping) {
        startTraining();
    }
}

// The pass under way is the trainer's first, at its first speed.
void AudioController::startTraining() {
    dropNextPass();
    session_.reset();
    if (player_) {
        makeTrainerSession();
    }
    setTrainerPass(1);
    if (document_) {
        document_->setSpeed(ghostnote::audio::trainerSpeed(trainer_, 0));
    }
}

// On each tick of the transport: the pass under way, the next pass's song
// taken by the player as the loop went back to A, and the one after that
// handed over when it plays at another speed (the session's schedule).
void AudioController::followTrainer() {
    if (!training_ || loop_ != Loop::Looping || !player_ || !loaded_ || !document_) {
        return;
    }
    if (!session_) {
        makeTrainerSession();
    }
    if (auto taken = session_->takeHandedOver()) {
        followPass(*taken);
    }
    setTrainerPass(session_->pass());
    session_->prepareNext(trainerSource());
}

// The trainer's session on the player: the passes' songs are made on a
// worker, and handed to the player when they come.
void AudioController::makeTrainerSession() {
    session_.emplace(
        *player_, trainer_,
        [this](ghostnote::audio::TrainerSession::Request request) {
            // The pass is of the document's song, which followPass() hands back
            // to it; what is heard of it is made ready as the rest: on the
            // worker, so with what is asked for now.
            if (dry_ || compared_) {
                request.prepare = [prepare = std::move(request.prepare),
                                   heard = dry_ ? std::nullopt : compared_](
                                      const ghostnote::core::Song& song,
                                      const ghostnote::audio::Sequence& sequence) {
                    return prepare(heard ? ghostnote::core::songWithEffectFlipped(song, *heard)
                                         : ghostnote::core::songWithoutEffects(song),
                                   sequence);
                };
            }
            nextPassLane_.request(
                [request = std::move(request)] {
                    return std::make_shared<ghostnote::audio::TrainerSession::MadePass>(
                        request.make());
                },
                [this](const std::shared_ptr<ghostnote::audio::TrainerSession::MadePass>& made) {
                    if (!session_ || !training_ || loop_ != Loop::Looping || !player_ ||
                        !document_) {
                        if (session_) {
                            session_->failed();
                        }
                        return;
                    }
                    session_->prepared(std::move(*made), trainerSource());
                },
                [this](std::exception_ptr error) {
                    if (session_) {
                        session_->failed();
                    }
                    setTrainer(false);
                    setErrorMessage(ghostnote::app::workerError(error));
                });
        },
        [this] { nextPassLane_.drop(); });
}

// What plays, as the trainer's session needs it.
ghostnote::audio::TrainerSession::Source AudioController::trainerSource() const {
    // Not while an audition is played: its song is not the document's, which
    // takes the pass's sequence as its own (followPass()).
    return {.loaded = loaded_,
            .song = loaded_ == document_->sequence() && !auditionLoaded_ ? document_->sequenceSong()
                                                                         : nullptr,
            .from = loopFrom_,
            .to = loopTo_};
}

// The player plays the next pass's song: so do the transport, the loop and
// the document, whose speed and sequence it now is.
void AudioController::followPass(const ghostnote::audio::TrainerSession::Pass& pass) {
    loaded_ = pass.sequence;
    placed_ = pass.sequence;
    if (pass.from != loopFrom_ || pass.to != loopTo_) {
        loopFrom_ = pass.from;
        loopTo_ = pass.to;
        emit loopChanged();
    }
    if (document_) {
        document_->takeSequence(pass.song, pass.sequence);
    }
}

// The next pass's song no longer fits what plays: dropped, or, when the
// player took it first, taken.
void AudioController::dropNextPass() {
    if (!session_) {
        return;
    }
    if (const auto taken = session_->drop()) {
        followPass(*taken);
    }
}

void AudioController::setTrainerPass(int pass) {
    if (pass != trainerPass_) {
        trainerPass_ = pass;
        emit trainerPassChanged();
    }
}

// A and B keep their places in the music, as the position does.
void AudioController::carryLoop(const ghostnote::audio::Sequence& from,
                                const ghostnote::audio::Sequence& to) {
    if (loop_ == Loop::None) {
        return;
    }
    const double a = ghostnote::audio::carriedPosition(from, loopFrom_, to);
    const double b =
        loop_ != Loop::Marked ? ghostnote::audio::carriedPosition(from, loopTo_, to) : 0.0;
    // Its measures went from the end of the song: nothing of it is left to play,
    // or only the last notes ringing on.
    if (loop_ != Loop::Marked &&
        (b - a < 1e-3 || (!to.measures().empty() && a >= to.measures().back().end - 1e-3))) {
        clearLoop();
        return;
    }
    if (a != loopFrom_ || b != loopTo_) {
        loopFrom_ = a;
        loopTo_ = b;
        emit loopChanged();
    }
}

void AudioController::applyLoop() {
    if (!player_) {
        return;
    }
    // A Listen plays its passage once, whatever loops.
    if ((loop_ == Loop::Looping || loop_ == Loop::Passage) && !listen_) {
        player_->setLoop(loopFrom_, loopTo_);
    } else {
        player_->setLoop(0.0, 0.0);
    }
}

namespace {

const QString kSoundFontKey = QStringLiteral("audio/soundFont");
const QString kGuitarSfzKey = QStringLiteral("audio/guitarSfz");
const QString kBassSfzKey = QStringLiteral("audio/bassSfz");
const QString kDrumSfzKey = QStringLiteral("audio/drumSfz");
const QString kOutputTypeKey = QStringLiteral("audio/outputDeviceType");
const QString kOutputNameKey = QStringLiteral("audio/outputDeviceName");
const QString kBufferKey = QStringLiteral("audio/bufferFrames");
const QString kAudioFormatKey = QStringLiteral("export/audioFormat");

// The formats an audio export writes, as the CLI names them (ADR-0252).
constexpr std::array kAudioFormats{"wav16", "wav24", "wav32f", "flac16", "flac24", "mp3", "ogg"};

bool knownAudioFormat(const QString& format) {
    return std::ranges::any_of(
        kAudioFormats, [&format](const char* known) { return format == QLatin1StringView(known); });
}

// A local path from a path or a file URL, as file dialogs give them.
QString localPath(const QString& file) {
    const QUrl url(file);
    return url.isLocalFile() ? url.toLocalFile() : file;
}

QString baseName(const QString& file) {
    return file.isEmpty() ? QString() : QFileInfo(file).completeBaseName();
}

} // namespace

QString AudioController::soundFontName() const {
    return baseName(soundFont_.file);
}

QString AudioController::guitarSfzName() const {
    return baseName(guitars_.file);
}

QString AudioController::bassSfzName() const {
    return baseName(basses_.file);
}

QString AudioController::drumSfzName() const {
    return baseName(drums_.file);
}

void AudioController::tellLoading() {
    const bool loading = soundFont_.opening.busy() || guitars_.opening.busy() ||
                         basses_.opening.busy() || drums_.opening.busy() || gpLane_.busy();
    if (loading_ != loading) {
        loading_ = loading;
        emit loadingSoundFontChanged();
    }
    if ((loading || preparing_.busy()) && !loadingTimer_.isActive()) {
        loadingSince_.start();
        loadingTimer_.start();
    }
}

// Preparing a song reads files only when it plays what no song did: an edit is
// not told as loading.
QString AudioController::beingLoaded() const {
    QStringList files;
    const auto opening = [&files](const auto& part) {
        if (part.opening.busy()) {
            files.append(baseName(part.asked));
        }
    };
    opening(soundFont_);
    opening(guitars_);
    opening(basses_);
    opening(drums_);
    files.removeDuplicates();
    if (!files.isEmpty()) {
        return tr("Loading %1").arg(files.join(QStringLiteral(", ")));
    }
    const ghostnote::audio::ReadingProgress reading = loader_->reading();
    return gpLane_.busy() || (preparing_.busy() && reading.read < reading.asked)
               ? tr("Loading the song's sounds")
               : QString();
}

// Told once it has gone on for long enough to be waited for: most ends sooner,
// and would only flash.
void AudioController::followLoading() {
    constexpr qint64 kWaitedFor = 300; // ms
    QString text = beingLoaded();
    if (text.isEmpty()) {
        loadingSince_.start();
        if (!loading_ && !preparing_.busy()) {
            loadingTimer_.stop();
        }
    } else if (loadingSince_.elapsed() < kWaitedFor) {
        text.clear();
    }
    const ghostnote::audio::ReadingProgress reading = loader_->reading();
    const double progress =
        !text.isEmpty() && reading.read < reading.asked
            ? static_cast<double>(reading.read) / static_cast<double>(reading.asked)
            : -1.0;
    if (text != loadingText_ || progress != loadingProgress_) {
        loadingText_ = std::move(text);
        loadingProgress_ = progress;
        emit loadingProgressChanged();
    }
}

// Lets go the samples that only songs closed since played. Each instrument is
// opened anew beside the one played: it shares what the song shown plays, reads
// nothing of it again, and the rest goes with the one before. Another song still
// open has its own read again once it is shown.
void AudioController::purgeSamples() {
    // Other sounds would cut the notes that ring: pollTransport() asks again.
    purgeDue_ = player_ && player_->isPlaying();
    if (purgeDue_) {
        return;
    }
    struct Played {
        SfzPart* part;
        std::filesystem::path file;
        std::weak_ptr<const ghostnote::audio::SfzBank> bank;
    };
    std::vector<Played> played;
    for (SfzPart* const part : {&guitars_, &basses_, &drums_}) {
        if (part->bank) {
            played.push_back({part, QFileInfo(part->file).filesystemFilePath(), part->sampled});
        }
    }
    if (played.empty()) {
        return;
    }
    purging_.request(
        [played, loader = loader_](const ghostnote::audio::StopFlag& stop) {
            std::vector<std::shared_ptr<const ghostnote::audio::SfzBank>> fresh;
            for (const Played& one : played) {
                loader->forget(one.bank);
                fresh.push_back(ghostnote::audio::openSampleBank(one.file, *loader, stop, true)
                                    .value_or(nullptr));
            }
            return fresh;
        },
        [this, played](const auto& fresh) {
            if (player_ && player_->isPlaying()) {
                purgeDue_ = true;
                return;
            }
            bool changed = false;
            for (std::size_t i = 0; i < played.size(); ++i) {
                SfzPart& part = *played[i].part;
                // Another may have been chosen meanwhile.
                if (fresh[i] && part.bank && part.bank == played[i].bank.lock()) {
                    part.bank = fresh[i];
                    part.sampled = fresh[i];
                    part.unread = fresh[i]->unreadSamples();
                    changed = true;
                }
            }
            if (!changed) {
                return;
            }
            if (autoGp_) {
                refreshGpSounds();
            }
            useSoundBank();
            if (player_ && !(document_ && document_->song())) {
                // No song takes the place of the one closed in the player.
                const ghostnote::core::Song none;
                player_->load(none, ghostnote::audio::Sequence(none));
            }
        });
}

namespace {

using SoundFontOpened = ghostnote::app::OpenedSound<ghostnote::audio::SoundBank>;

// A SoundFont, or a Guitar Pro bank in its place: an instrument plays the
// pitched tracks, the drums stay the synthesizer's.
std::expected<SoundFontOpened, std::string>
openSoundFontPart(const std::filesystem::path& file, ghostnote::audio::BankLoader& loader,
                  const ghostnote::audio::StopFlag& stop) {
    if (!ghostnote::audio::isGpBank(file)) {
        return ghostnote::audio::SoundFont::open(file).transform(
            [](auto font) { return SoundFontOpened{.bank = std::move(font), .sampled = {}}; });
    }
    return ghostnote::audio::openSampleBank(file, loader, stop).transform([](const auto& bank) {
        const ghostnote::audio::SfzLayer layer{.bank = bank};
        return SoundFontOpened{.bank =
                                   ghostnote::audio::stackSoundBanks(nullptr, std::span(&layer, 1)),
                               .sampled = bank};
    });
}

} // namespace

// `part` plays through `file` once it is open. Reading the presets of a large
// font, or the samples of an instrument, on every core, takes a moment: away
// from the interface thread.
template <typename Bank>
void AudioController::openSoundPart(SoundPart<Bank>& part, const QString& file) {
    const QString path = localPath(file);
    const auto failed = [this](const QString& why) {
        if constexpr (std::is_same_v<Bank, ghostnote::audio::SoundBank>) {
            setErrorMessage(tr("The sound bank did not open: %1").arg(why));
        } else {
            setErrorMessage(tr("The instrument did not open: %1").arg(why));
        }
    };
    // Chosen again, the samples it plays may have changed: read again, unless
    // another part has had them read again since.
    std::weak_ptr<const ghostnote::audio::SfzBank> played;
    if (path == part.file) {
        played = part.sampled;
    }
    part.asked = path;
    part.opening.request(
        [path, played, loader = loader_](const ghostnote::audio::StopFlag& stop) ->
        typename SoundPart<Bank>::Opened {
            const std::filesystem::path local = QFileInfo(path).filesystemFilePath();
            loader->forget(played);
            if constexpr (std::is_same_v<Bank, ghostnote::audio::SoundBank>) {
                auto opened = openSoundFontPart(local, *loader, stop);
                // The first font tried is the one a start restores, stamped
                // here, where it is ready, not when the interface hears of it.
                ghostnote::app::stampStart(ghostnote::app::StartPoint::SoundRestored);
                return opened;
            } else {
                // It reads the samples each song plays with it (ADR-0512).
                return ghostnote::audio::openSampleBank(local, *loader, stop, true)
                    .transform([](const auto& bank) {
                        return ghostnote::app::OpenedSound<Bank>{.bank = bank, .sampled = bank};
                    });
            }
        },
        [this, &part, path, failed](const typename SoundPart<Bank>::Opened& opened) {
            if (!opened) {
                failed(QString::fromStdString(opened.error()));
                return;
            }
            QString message;
            if constexpr (std::is_same_v<Bank, ghostnote::audio::SfzBank>) {
                if (const std::size_t missing = opened->bank->missingSamples().size();
                    missing > 0) {
                    message = tr("%n sample(s) of the SFZ instrument could not be read", "",
                                 static_cast<int>(missing));
                }
            }
            setErrorMessage(message);
            part.sampled = opened->sampled;
            if constexpr (std::is_same_v<Bank, ghostnote::audio::SfzBank>) {
                part.unread = opened->bank->unreadSamples();
            }
            useSoundPart(part, opened->bank, path);
        },
        [failed](const std::exception_ptr& failure) {
            failed(ghostnote::app::workerError(failure));
        });
}

void AudioController::setSoundFont(const QString& file) {
    openSoundPart(soundFont_, file);
}

AudioController::SfzPart* AudioController::sfzPart(const QString& tracks) {
    if (tracks == QStringLiteral("guitars")) {
        return &guitars_;
    }
    if (tracks == QStringLiteral("basses")) {
        return &basses_;
    }
    if (tracks == QStringLiteral("percussion")) {
        return &drums_;
    }
    return nullptr;
}

void AudioController::setSfz(const QString& tracks, const QString& file) {
    if (SfzPart* part = sfzPart(tracks); part != nullptr) {
        openSoundPart(*part, file);
    }
}

void AudioController::clearSfz(const QString& tracks) {
    if (SfzPart* part = sfzPart(tracks); part != nullptr) {
        part->opening.drop(); // an instrument still opening is no longer wanted
        useSoundPart(*part, nullptr, {});
    }
}

void AudioController::useBuiltinSound() {
    setAutoGp(false);
    const auto clear = [this](auto& part) {
        part.opening.drop(); // a sound still opening is no longer wanted
        return setSoundPart(part, nullptr, {});
    };
    const bool font = clear(soundFont_);
    const int sfz = clear(guitars_) + clear(basses_) + clear(drums_);
    useSoundBank(); // once, for all the parts
    if (font) {
        emit soundFontChanged();
    }
    if (sfz > 0) {
        emit sfzChanged();
    }
}

void AudioController::setSoundBank(std::shared_ptr<const ghostnote::audio::SoundBank> bank) {
    soundFont_.opening.drop(); // a SoundFont still opening is no longer wanted
    useSoundPart(soundFont_, std::move(bank), {});
}

void AudioController::setAutoGp(bool enabled) {
    if (autoGp_ == enabled) {
        return;
    }
    autoGp_ = enabled;
    if (rememberSound_) {
        QSettings().setValue(QStringLiteral("audio/autoGp"), enabled);
    }
    emit autoGpChanged();
    refreshGpSounds();
}

// Finds a song's automatic sounds in the libraries and reads them, over the bank
// chosen now: for a worker.
AudioController::GpResolver AudioController::gpResolver() const {
    using namespace ghostnote::audio;
    const auto folders =
        rememberSound_ && !gpFolders_
            ? QSettings().value(QStringLiteral("Sound/libraryFolders")).toStringList().mid(0, 32)
            : QStringList{};
    return [base = chosenBank(), folders, only = gpFolders_,
            loader = loader_](const ghostnote::core::Song& song, const StopFlag& stop) {
        auto roots = only ? *only : libraryRoots();
        for (const auto& folder : folders) {
            if (QFileInfo(folder).isAbsolute() &&
                !QDir::fromNativeSeparators(folder).startsWith(QStringLiteral("//"))) {
                roots.push_back(QFileInfo(folder).filesystemFilePath());
            }
        }
        return resolveGpSounds(song, scanLibraries(roots, stop.get()), base, *loader, stop);
    };
}

// One song's sounds at a time: another song, or another bank under them, takes
// the place of the one being read.
void AudioController::refreshGpSounds() {
    using namespace ghostnote::audio;
    const auto song = document_ ? document_->song() : nullptr;
    gpCrowdedBy_.clear();
    if (!autoGp_ || !song) {
        if (!autoGp_) {
            loader_->letKeptGo();
        }
        gpLane_.drop();
        gpBank_.reset();
        gpReport_.clear();
        useSoundBank();
        emit autoGpChanged();
        return;
    }
    gpLane_.request(
        [song, resolve = gpResolver()](const StopFlag& stop) {
            return std::make_shared<const GpResolution>(resolve(*song, stop));
        },
        [this](const std::shared_ptr<const GpResolution>& result) {
            gpBank_ = result->bank;
            keepGpSounds(*result);
            QStringList lines;
            for (const auto& route : result->routes) {
                if (lines.size() >= 12) {
                    lines.append(QStringLiteral("…"));
                    break;
                }
                const QString name = route.choice.method == "fallback"
                                         ? tr("Previous sound")
                                         : QString::fromStdString(route.choice.id);
                lines.append(
                    tr("Track %1 · %2").arg(static_cast<qulonglong>(route.track + 1)).arg(name));
            }
            gpReport_ = lines.join(QStringLiteral("\n"));
            gpCrowdedBy_ = result->crowdedBy;
            emit autoGpChanged();
            useSoundBank();
            retryGpSounds(); // what was in the way may have gone meanwhile
        },
        [this](const std::exception_ptr& failure) {
            setErrorMessage(ghostnote::app::workerError(failure));
        });
}

// Reads the song's sounds again when one did not fit in memory beside something
// that is gone by now. Those that opened are shared, not read again. Sounds too
// large by themselves are refused again beside less, and once nothing else goes
// they are not asked for any more.
void AudioController::retryGpSounds() {
    if (std::ranges::any_of(gpCrowdedBy_, [](const auto& held) { return held.expired(); })) {
        refreshGpSounds();
    }
}

void AudioController::setGpLibrary(std::vector<std::filesystem::path> folders, std::size_t memory) {
    gpFolders_ = std::move(folders);
    loader_ = std::make_shared<ghostnote::audio::BankLoader>(memory);
}

std::size_t AudioController::sampleBytes() const {
    return loader_->memory().used();
}

// The instruments of the song shown stay decoded while it is open, whichever
// song plays, as far as the loader's memory goes.
void AudioController::keepGpSounds(const ghostnote::audio::GpResolution& result) {
    const QObject* song = document_;
    if (song == nullptr) {
        return;
    }
    loader_->keep(song, result.instruments);
    if (std::ranges::find(gpKeptFor_, song) == gpKeptFor_.end()) {
        gpKeptFor_.push_back(song);
        connect(song, &QObject::destroyed, &gpKeeper_, [this, song] {
            std::erase(gpKeptFor_, song);
            loader_->keep(song, {});
            tidyTimer_.start(); // the song shown may have waited for that memory
        });
    }
}

void AudioController::restoreSound() {
    if (!rememberSound_) {
        return;
    }
    const QSettings settings;
    setAutoGp(settings.value(QStringLiteral("audio/autoGp"), false).toBool());
    QStringList gone; // files chosen that are no longer there
    const auto saved = [&settings, &gone](const QString& key) {
        const QString file = settings.value(key).toString();
        if (file.isEmpty() || QFileInfo::exists(file)) {
            return file;
        }
        gone.append(QFileInfo(file).fileName());
        return QString();
    };
    static_cast<void>(saved(kSoundFontKey));
    const QString font = ghostnote::app::startingSoundFont(
        settings.contains(kSoundFontKey)
            ? std::optional<QString>(settings.value(kSoundFontKey).toString())
            : std::nullopt,
        includedSoundFont_);
    if (!font.isEmpty()) {
        setSoundFont(font);
    }
    if (const QString file = saved(kGuitarSfzKey); !file.isEmpty()) {
        setSfz(QStringLiteral("guitars"), file);
    }
    if (const QString file = saved(kBassSfzKey); !file.isEmpty()) {
        setSfz(QStringLiteral("basses"), file);
    }
    if (const QString file = saved(kDrumSfzKey); !file.isEmpty()) {
        setSfz(QStringLiteral("percussion"), file);
    }
    // Not looked for now: a device that is gone says so on the first play.
    setOutputDevice(settings.value(kOutputTypeKey).toString(),
                    settings.value(kOutputNameKey).toString());
    setBufferFrames(settings.value(kBufferKey, 0).toInt());
    if (const double rate = settings.value(kSampleRateKey).toDouble();
        rate >= 8000.0 && rate <= 768000.0) {
        likelyRate_ = rate;
    }
    setAudioFormat(settings.value(kAudioFormatKey, audioFormat_).toString());
    if (!gone.isEmpty()) {
        setErrorMessage(tr("Not found: %1. Another sound plays in its place; choose the file again "
                           "in Settings, Audio.")
                            .arg(gone.join(QStringLiteral(", "))));
    }
}

void AudioController::setOutputDevice(const QString& type, const QString& name) {
    if (!device_.setChoice(type, name)) {
        return;
    }
    setErrorMessage({});
    if (rememberSound_) {
        QSettings settings;
        settings.setValue(kOutputTypeKey, outputDeviceType());
        settings.setValue(kOutputNameKey, outputDeviceName());
    }
}

void AudioController::setBufferFrames(int frames) {
    if (!device_.setBufferFrames(frames)) {
        return;
    }
    setErrorMessage({});
    if (rememberSound_) {
        QSettings().setValue(kBufferKey, bufferFrames());
    }
}

QString AudioController::trackSound(int track) const {
    const auto song = document_ ? document_->song() : nullptr;
    if (!song || track < 0 || static_cast<std::size_t>(track) >= song->trackCount()) {
        return {};
    }
    // Without the bank's drive on a track with a rig, as it is played (ADR-0410).
    const auto& played = song->track(static_cast<std::size_t>(track));
    return QString::fromStdString(
        soundBank()->choose(played.instrument()).title(played.rigs().empty()));
}

std::shared_ptr<const ghostnote::audio::SoundBank> AudioController::soundBank() const {
    return bank_;
}

void AudioController::exportAudio(const QUrl& file) {
    if (document_) {
        startExport(file, {});
    }
}

// Exports the open song as `request` asks, through the sounds it plays with.
void AudioController::startExport(const QUrl& file, ghostnote::audio::ExportRequest request) {
    request.bank = bank_;
    request.captures = ghostnote::audio::namCaptures();
    applyRecordingExportChoice(request);
    ghostnote::app::ScoreDocument::OpenSounds sounds;
    // The song's automatic sounds are not all here yet: the export asks for
    // them itself, sharing what is being read, so that it has them whichever
    // song is shown meanwhile.
    if (autoGp_ && (gpLane_.busy() || !gpCrowdedBy_.empty())) {
        sounds = [resolve = gpResolver()](const ghostnote::core::Song& song,
                                          const ghostnote::audio::StopFlag& stop) {
            return ghostnote::audio::levelledBank(resolve(song, stop).bank);
        };
    }
    // Its sounds take memory until it ends, which another song may wait for.
    connect(document_, &ghostnote::app::ScoreDocument::exportFinished, &tidyTimer_,
            qOverload<>(&QTimer::start), Qt::UniqueConnection);
    document_->exportAudio(file, std::move(request), std::move(sounds));
}

void AudioController::setAudioFormat(const QString& format) {
    if (format == audioFormat_ || !knownAudioFormat(format)) {
        return;
    }
    audioFormat_ = format;
    emit audioFormatChanged();
    if (rememberSound_) {
        QSettings().setValue(kAudioFormatKey, audioFormat_);
    }
}

void AudioController::exportAudioNow() {
    if (!document_) {
        return;
    }
    ghostnote::audio::ExportRequest request{.format = audioFormat_.toStdString()};
    const QUrl file =
        document_->exportFile(QString::fromLatin1(ghostnote::audio::formatSuffix(request.format)));
    startExport(file, std::move(request));
}

void AudioController::exportAudioAs(const QUrl& file, const QVariantMap& choices) {
    if (!document_) {
        return;
    }
    using ghostnote::audio::Normalisation;
    const auto text = [&choices](const char* key, const char* otherwise) {
        return choices.value(QLatin1StringView(key), QLatin1StringView(otherwise)).toString();
    };
    const auto number = [&choices](const char* key, double otherwise) {
        return choices.value(QLatin1StringView(key), otherwise).toDouble();
    };
    if (const QString format = text("format", ""); knownAudioFormat(format)) {
        setAudioFormat(format);
    }
    ghostnote::audio::ExportRequest request{.format = audioFormat_.toStdString()};
    if (const QVariant quality = choices.value(QStringLiteral("quality"));
        quality.isValid() && !quality.isNull()) {
        request.quality = std::clamp(quality.toDouble(), 0.0, 1.0);
    }
    const auto rate =
        static_cast<std::uint32_t>(number("sampleRate", ghostnote::audio::kDefaultSampleRate));
    if (std::ranges::contains(std::array{44100U, 48000U, 88200U, 96000U}, rate)) {
        request.sampleRate = rate;
    }
    const QString range = text("range", "song");
    if (range == QStringLiteral("selection") && document_->hasSelection()) {
        request.range =
            ghostnote::audio::WrittenMeasures{static_cast<std::size_t>(document_->selectionFirst()),
                                              static_cast<std::size_t>(document_->selectionLast())};
    } else if (range == QStringLiteral("loop") && looping()) {
        // In what plays, at the practice speed: carried to the song as
        // written by the export.
        request.range = ghostnote::audio::PlayedSeconds{
            .from = loopFrom_, .to = loopTo_, .playing = placed_ ? placed_ : document_->sequence()};
    } else if (range == QStringLiteral("named")) {
        // A name the song has none of is refused by the export, with the
        // wording the command line gives (ADR-0401).
        request.range = ghostnote::audio::LoopNamed{text("loop", "").toStdString()};
    }
    request.stems = choices.value(QStringLiteral("stems"), false).toBool();
    request.master = choices.value(QStringLiteral("master"), true).toBool();
    const QString normalise = text("normalise", "off");
    if (normalise == QStringLiteral("peak")) {
        request.normalisation = {.kind = Normalisation::Kind::Peak,
                                 .target = std::clamp(number("peak", -1.0), -70.0, 0.0)};
    } else if (normalise == QStringLiteral("loudness")) {
        request.normalisation = {.kind = Normalisation::Kind::Loudness,
                                 .target = std::clamp(number("loudness", -14.0), -70.0, 0.0)};
    }
    startExport(file, std::move(request));
}

// `part` plays through `bank`, from `file`, from now on.
template <typename Bank>
void AudioController::useSoundPart(SoundPart<Bank>& part,
                                   std::type_identity_t<std::shared_ptr<const Bank>> bank,
                                   const QString& file) {
    const bool changed = setSoundPart(part, std::move(bank), file);
    if (autoGp_) {
        refreshGpSounds();
    }
    useSoundBank();
    // Told once the tracks play it: who hears asks what each track plays.
    if (changed) {
        if constexpr (std::is_same_v<Bank, ghostnote::audio::SoundBank>) {
            emit soundFontChanged();
        } else {
            emit sfzChanged();
        }
    }
}

// `part` is `bank`, from `file`, which is remembered when rememberSound is
// on; useSoundBank() makes the tracks play through it. Whether the file is
// another one, which is to be told after that.
template <typename Bank>
bool AudioController::setSoundPart(SoundPart<Bank>& part,
                                   std::type_identity_t<std::shared_ptr<const Bank>> bank,
                                   const QString& file) {
    constexpr bool font = std::is_same_v<Bank, ghostnote::audio::SoundBank>;
    part.bank = std::move(bank);
    const bool changed = part.file != file;
    part.file = file;
    if (rememberSound_) {
        if constexpr (font) {
            QSettings().setValue(kSoundFontKey, file);
        } else {
            QSettings().setValue(&part == &guitars_  ? kGuitarSfzKey
                                 : &part == &basses_ ? kBassSfzKey
                                                     : kDrumSfzKey,
                                 file);
        }
    }
    return changed;
}

// The SoundFont's bank with the guitars', the basses' and the drums'
// instruments over it; null when none is chosen.
std::shared_ptr<const ghostnote::audio::SoundBank> AudioController::chosenBank() const {
    using ghostnote::audio::SfzLayer;
    using ghostnote::audio::SfzTracks;
    const SfzLayer layers[] = {{basses_.bank, SfzTracks::Basses},
                               {guitars_.bank, SfzTracks::Guitars},
                               {drums_.bank, SfzTracks::Percussion}};
    return ghostnote::audio::stackSoundBanks(soundFont_.bank, layers);
}

// The tracks play through the SoundFont, or the built-in synthesizer, and
// the guitars, basses and drums through their SFZ instruments, from now on,
// playing or not, at the same place: the player makes again, as it loads the
// sequence, the sounds of the tracks whose part changed. The instruments
// share their samples with the banks they had.
void AudioController::useSoundBank() {
    bank_ = ghostnote::audio::levelledBank(gpBank_ ? gpBank_ : chosenBank());
    QVariantList keys;
    const ghostnote::audio::SoundChoice drums =
        bank_->choose({.kind = ghostnote::core::InstrumentKind::Percussion});
    for (const ghostnote::audio::KitKey& key : drums.kit) {
        keys.append(QVariantMap{{QStringLiteral("key"), key.key},
                                {QStringLiteral("stroke"), key.stroke},
                                {QStringLiteral("name"), QString::fromStdString(key.name)},
                                {QStringLiteral("pedal"), key.pedal}});
    }
    if (keys != drumKeys_) {
        drumKeys_ = std::move(keys);
        emit drumKeysChanged();
    }
    QVariantList microphones;
    for (const ghostnote::audio::KitMicrophone& microphone : drums.microphones) {
        microphones.append(
            QVariantMap{{QStringLiteral("controller"), microphone.controller},
                        {QStringLiteral("level"), microphone.level},
                        {QStringLiteral("full"), microphone.full},
                        {QStringLiteral("name"), ghostnote::app::drumSoundName(microphone.name)}});
    }
    if (microphones != drumMicrophones_) {
        drumMicrophones_ = std::move(microphones);
        emit drumMicrophonesChanged();
    }
    if (player_) {
        player_->setSoundBank(bank_);
        if (document_ && document_->song() && document_->sequence()) {
            loadSequence();
        } else if (!player_->isPlaying()) {
            mayHaveRetired_ = true;
            tidyTimer_.start();
        }
    }
}

void AudioController::playTestTone(double frequencyHz, double seconds) {
    pendingTestTone_ = true;
    if (device_.playTone(frequencyHz, seconds)) {
        pendingTestTone_ = false;
        setErrorMessage({});
        setPlaying(true);
        pollTimer_.start();
    }
}

void AudioController::previewMicrophone(int controller, int level) {
    if (!player_ || !document_ || !document_->editedSong()) {
        return;
    }
    const auto& song = *document_->editedSong();
    const auto track = document_->caret().track;
    if (track >= song.trackCount()) {
        return;
    }
    const auto kept = ghostnote::core::drumMicrophones(song.track(track).instrument());
    std::vector<ghostnote::core::DrumMicrophone> levels(kept.begin(), kept.end());
    std::erase_if(levels, [&](const auto& other) { return other.controller == controller; });
    levels.push_back({.controller = controller, .level = level});
    player_->updateMicrophones(track, levels);
}

void AudioController::auditionDrum(int id, bool ofKit) {
    if (playingSong_ || id < 0 || id > 127 || !document_ || !document_->editedSong()) {
        return;
    }
    const auto track = document_->caret().track;
    const auto& song = *document_->editedSong();
    if (track >= song.trackCount()) {
        return;
    }
    const auto& instrument = song.track(track).instrument();
    if (instrument.kind != ghostnote::core::InstrumentKind::Percussion) {
        return;
    }
    if (!soundBank()->choose(instrument).kit.empty()) {
        // As the kit plays it.
        playPhrase(
            ghostnote::app::drumPhrase(song.track(track), ofKit ? ghostnote::core::drumNoteOfKey(id)
                                                                : ghostnote::core::drumNote(id)));
        return;
    }
    const bool brushes = instrument.kit && instrument.kit->brushes;
    if (!device_.isReady()) {
        if (!device_.isOpening() && device_.isBusy()) {
            return;
        }
        pendingDrum_ = id;
        if (!device_.isOpening()) {
            device_.open();
        }
        return;
    }
    if (!player_) {
        makePlayer();
    }
    player_->previewDrum(id, brushes);
}

void AudioController::playPhrase(ghostnote::app::Phrase phrase) {
    stopInstrumentAudition();
    startPhrase(std::move(phrase));
}

bool AudioController::startPhrase(ghostnote::app::Phrase phrase) {
    if (playingSong_ || !phrase.song || !document_ || !document_->editedSong()) {
        return false;
    }
    if (!device_.isReady()) {
        if (!device_.isOpening() && device_.isBusy()) {
            return false;
        }
        pendingPhrase_ = std::move(phrase);
        if (!device_.isOpening()) {
            device_.open();
        }
        return true;
    }
    if (!player_) {
        makePlayer();
    }
    constexpr double kTail = 0.8; // seconds a note rings on
    const double rate = device_.sampleRate();
    phrases_.request(
        [phrase = std::move(phrase), rate, bank = bank_] {
            const ghostnote::audio::Sequence sequence(*phrase.song, {.metronome = phrase.counted});
            ghostnote::audio::OfflineRenderer renderer(
                *phrase.song, sequence,
                {.sampleRate = rate,
                 .tail = kTail,
                 .threads = 1,
                 .bank = bank,
                 .range = std::pair(phrase.from, phrase.to)});
            auto made = std::make_shared<std::vector<float>>(renderer.renderRest());
            if (phrase.gain != 1.0) {
                for (float& sample : *made) {
                    sample *= static_cast<float>(phrase.gain);
                }
            }
            return made;
        },
        [this, rate](const std::shared_ptr<std::vector<float>>& made) {
            if (player_ && !playingSong_ && rate == device_.sampleRate()) {
                player_->playPhrase(std::move(*made));
                if (instrumentAuditioning_) {
                    instrumentSounding_ = true;
                    instrumentAuditionTimer_.start();
                    emit instrumentAuditionChanged();
                }
            } else {
                stopInstrumentAudition();
            }
        },
        [this](std::exception_ptr error) {
            stopInstrumentAudition();
            setErrorMessage(ghostnote::app::workerError(error));
        });
    return true;
}

void AudioController::hearEntry() {
    if (!hearEntries_ || playingSong_ || !document_ || !document_->editedSong()) {
        return;
    }
    constexpr double kLongest = 1.0; // seconds: a whole note need not hold the next one back
    if (auto phrase =
            ghostnote::app::beatPhrase(*document_->editedSong(), document_->caret(), false)) {
        phrase->to = std::min(phrase->to, phrase->from + kLongest);
        playPhrase(*std::move(phrase));
    }
}

void AudioController::auditionMidi(int midiKey) {
    if (playingSong_ || midiKey < 0 || midiKey > 127) {
        return;
    }
    pendingTestTone_ = false;
    const double hz = 440.0 * std::pow(2.0, (static_cast<double>(midiKey) - 69.0) / 12.0);
    device_.playTone(hz, 0.18);
}

void AudioController::auditionNote(int midi, int string, int fret, bool rings, bool soft) {
    const auto song = document_ ? document_->editedSong() : nullptr;
    if (!song || song->trackCount() == 0) {
        return;
    }
    ghostnote::app::Phrase phrase = ghostnote::app::notePhrase(
        song->track(document_->caret().track), midi, string, fret, rings);
    phrase.gain = soft ? 0.5 : 1.0;
    playPhrase(std::move(phrase));
}

void AudioController::auditionTrack(ghostnote::app::TrackDraft* draft) {
    stopInstrumentAudition();
    if (draft == nullptr || !draft->isReady()) {
        return;
    }
    auditionPhrase(draft->sound());
}

void AudioController::auditionSongTrack(int track) {
    stopInstrumentAudition();
    const auto song = document_ ? document_->editedSong() : nullptr;
    if (song && track >= 0 && static_cast<std::size_t>(track) < song->trackCount()) {
        auditionPhrase(song->track(static_cast<std::size_t>(track)));
    }
}

void AudioController::auditionPhrase(const ghostnote::core::Track& track) {
    instrumentAuditioning_ = true;
    if (!startPhrase(ghostnote::app::trackPhrase(track))) {
        instrumentAuditioning_ = false;
        return;
    }
    emit instrumentAuditionChanged();
}

void AudioController::stopInstrumentAudition() {
    if (!instrumentAuditioning_) {
        return;
    }
    instrumentAuditioning_ = false;
    instrumentAuditionTimer_.stop();
    pendingPhrase_.reset();
    phrases_.drop();
    if (std::exchange(instrumentSounding_, false) && player_) {
        player_->playPhrase({});
    }
    emit instrumentAuditionChanged();
}

void AudioController::pollInstrumentAudition() {
    if (device_.checkDisconnected() || playingSong_ || !player_ || !player_->isPhrasePlaying()) {
        stopInstrumentAudition();
    }
}

QVariantMap AudioController::instrumentSoundStatus(const QString& kind, int midiProgram) const {
    const auto parsedKind =
        ghostnote::core::parseName<ghostnote::core::InstrumentKind>(kind.trimmed().toStdString());
    const auto resolvedKind = parsedKind.value_or(ghostnote::core::InstrumentKind::Pitched);
    const bool percussion = resolvedKind == ghostnote::core::InstrumentKind::Percussion;
    const int program = ghostnote::core::clampMidi(midiProgram);
    const ghostnote::core::Instrument instrument{
        .name = {},
        .kind = resolvedKind,
        .midiProgram = program,
        .writtenOffset = 0,
    };

    const QString expectedName = percussion ? tr("Drum kit") : ghostnote::app::soundName(program);

    QVariantMap out{
        {QStringLiteral("missing"), false},     {QStringLiteral("usingBuiltin"), false},
        {QStringLiteral("loading"), loading_},  {QStringLiteral("sourceName"), QString()},
        {QStringLiteral("takes"), false},       {QStringLiteral("resolvedSound"), expectedName},
        {QStringLiteral("message"), QString()}, {QStringLiteral("deviceError"), errorMessage_},
    };

    if (loading_) {
        out.insert(QStringLiteral("message"), tr("The sounds are still loading."));
        return out;
    }

    const ghostnote::audio::SoundChoice sound = soundBank()->choose(instrument);
    const QString resolved = QString::fromStdString(sound.title());
    const QString library = QString::fromStdString(sound.library);
    out.insert(QStringLiteral("resolvedSound"), resolved);
    if (sound.origin != ghostnote::audio::SoundOrigin::Builtin) {
        out.insert(QStringLiteral("sourceName"), library.isEmpty() ? tr("Sound bank") : library);
        out.insert(QStringLiteral("takes"), sound.origin == ghostnote::audio::SoundOrigin::Library);
        if (sound.missingSamples > 0) {
            out.insert(QStringLiteral("missing"), true);
            out.insert(QStringLiteral("message"), tr("%n sample(s) of “%1” could not be read.", "",
                                                     static_cast<int>(sound.missingSamples))
                                                      .arg(library));
        } else if (sound.reason == ghostnote::audio::SoundReason::Nearest) {
            out.insert(QStringLiteral("missing"), true);
            out.insert(
                QStringLiteral("message"),
                tr("%1 has no “%2”: “%3” plays instead.").arg(library, expectedName, resolved));
        }
        return out;
    }

    out.insert(QStringLiteral("missing"), true);
    out.insert(QStringLiteral("usingBuiltin"), true);
    out.insert(QStringLiteral("sourceName"), tr("Built-in synthesizer"));
    out.insert(QStringLiteral("message"),
               tr("Without a SoundFont, the built-in synthesizer plays it."));
    return out;
}

bool AudioController::trackInStereo(int track) const {
    const auto song = document_ ? document_->song() : nullptr;
    return song && !loading_ && track >= 0 &&
           static_cast<std::size_t>(track) < song->trackCount() &&
           ghostnote::audio::soundsInStereo(*soundBank(),
                                            song->track(static_cast<std::size_t>(track)));
}

void AudioController::pollPlayback() {
    device_.checkDisconnected();
    if (!device_.isTonePlaying()) {
        pollTimer_.stop();
        setPlaying(false);
    }
}

void AudioController::setPlaying(bool playing) {
    if (playing_ != playing) {
        playing_ = playing;
        emit playingChanged();
    }
}

void AudioController::setErrorMessage(const QString& message) {
    if (errorMessage_ != message) {
        errorMessage_ = message;
        emit errorMessageChanged();
    }
}

ghostnote::audio::BlockTiming AudioController::blockTiming() const {
    return device_.blockTiming();
}
