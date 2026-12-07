// SPDX-License-Identifier: AGPL-3.0-or-later
#include "audio_controller.hpp"

#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sample_rate.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/sound_font.hpp>
#include <ghostnote/audio/system_audio.hpp>

#include "included_sound.hpp"
#include "score_common.hpp"
#include "start_times.hpp"
#include "when_done.hpp"
#include <QCoreApplication>
#include <QFileInfo>
#include <QSettings>
#include <QUrl>
#include <QVariantMap>
#include <QtConcurrent/QtConcurrentRun>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <optional>

AudioController::AudioController(QObject* parent)
    : AudioController([] { return std::make_unique<ghostnote::audio::SystemAudio>(); }, parent) {}

AudioController::AudioController(DeviceFactory makeDevice, QObject* parent)
    : QObject(parent), makeDevice_(std::move(makeDevice)),
      includedSoundFont_(ghostnote::app::includedSoundFont(QCoreApplication::applicationDirPath())),
      includedGuitarSfz_(
          ghostnote::app::includedGuitarSfz(QCoreApplication::applicationDirPath())) {
    using namespace std::chrono_literals;
    pollTimer_.setInterval(50ms);
    connect(&pollTimer_, &QTimer::timeout, this, &AudioController::pollPlayback);
    // About one screen refresh: the cursor follows the position.
    transportTimer_.setInterval(16ms);
    transportTimer_.setTimerType(Qt::PreciseTimer);
    connect(&transportTimer_, &QTimer::timeout, this, &AudioController::pollTransport);
}

AudioController::~AudioController() {
    deviceJob_.waitForFinished(); // a device job uses audio_ until it ends
    if (audio_) {
        audio_->setSource(nullptr); // the audio thread lets go of the player first
    }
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
        connect(document_, &ghostnote::app::ScoreDocument::mixPreviewed, this,
                &AudioController::previewMix);
    }
    loadSong();
    emit documentChanged();
}

// The device is open and no device job holds audio_: this thread may use it.
bool AudioController::deviceReady() const {
    return audio_ && deviceOpen_ && !deviceBusy_;
}

void AudioController::checkDevice() {
    if (!deviceReady() || audio_->sampleRate() > 0.0) {
        return;
    }
    deviceOpen_ = false;
    playWhenOpen_ = false;
    playWhenLoaded_ = false;
    if (player_) {
        player_->pause();
    }
    deviceDescription_.clear();
    emit deviceDescriptionChanged();
    setErrorMessage(tr("The audio output was disconnected."));
}

// Opening a device can take a moment, or seconds when it wakes up, so it
// happens on a worker; what waits for it starts once it has (ADR-0122).
void AudioController::openDevice() {
    if (opening_ && openingDevice_ == outputDevice_) {
        return; // already on its way
    }
    openWanted_ = true;
    nextDeviceJob();
}

void AudioController::listOutputDevices() {
    if (listWanted_ || listing_) {
        return;
    }
    listWanted_ = true;
    emit outputDevicesChanged();
    nextDeviceJob();
}

// One device job at a time, opening before listing. While one runs, only the
// worker uses audio_.
void AudioController::nextDeviceJob() {
    if (deviceBusy_ || (!openWanted_ && !listWanted_)) {
        return;
    }
    deviceBusy_ = true; // reserve before the opening signal can request a listing
    if (!audio_) {
        // Made on this thread, which the audio runtime then belongs to.
        audio_ = makeDevice_();
    }
    ghostnote::audio::OutputDevice* audio = audio_.get(); // outlives the job: see the destructor
    if (openWanted_) {
        openWanted_ = false;
        opening_ = true;
        openingDevice_ = outputDevice_;
        deviceOpen_ = false;
        emit openingDeviceChanged();
        deviceJob_ = QtConcurrent::run([audio, device = openingDevice_] {
            DeviceJobResult result;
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
        deviceJob_ = QtConcurrent::run([audio] {
            DeviceJobResult result;
            for (const auto& device : audio->outputDevices()) {
                result.outputs.append(
                    QVariantMap{{QStringLiteral("type"), QString::fromStdString(device.type)},
                                {QStringLiteral("name"), QString::fromStdString(device.name)},
                                {QStringLiteral("isDefault"), device.isDefault}});
            }
            return result;
        });
    }
    // A job that throws opens nothing and lists nothing; the device is free
    // again either way.
    const auto finished = [this](const DeviceJobResult& result) {
        deviceBusy_ = false;
        if (opening_) {
            opening_ = false;
            if (deviceDescription_ != result.description) {
                deviceDescription_ = result.description;
                emit deviceDescriptionChanged();
            }
            deviceOpened(result.error);
            emit openingDeviceChanged();
        } else {
            listing_ = false;
            outputDevices_ = result.outputs;
            emit outputDevicesChanged();
            if (!result.error.isEmpty()) {
                setErrorMessage(tr("The audio devices could not be listed: %1").arg(result.error));
            }
        }
        nextDeviceJob();
    };
    ghostnote::app::whenDone(deviceJob_, this, finished,
                             [finished](const std::exception_ptr& failure) {
                                 DeviceJobResult failed;
                                 failed.error = ghostnote::app::workerError(failure);
                                 finished(failed);
                             });
}

// The device opened, or did not and `error` says why: playback and the test
// tone asked for meanwhile start, unless another device was chosen since.
void AudioController::deviceOpened(const QString& error) {
    deviceOpen_ = error.isEmpty();
    if (openWanted_) {
        return; // what waits for a device waits for that one
    }
    if (!deviceOpen_) {
        setErrorMessage(tr("Audio device unavailable: %1").arg(error));
        playWhenOpen_ = false;
        playWhenLoaded_ = false;
        toneWhenOpen_.reset();
        if (player_) {
            player_->pause();
            pollTransport();
        }
        return;
    }
    if (player_) {
        followDeviceRate(); // the new device may run at another rate
    }
    if (playWhenOpen_) {
        playWhenOpen_ = false;
        togglePlayback();
    }
    if (toneWhenOpen_) {
        const auto [frequencyHz, seconds] = *toneWhenOpen_;
        toneWhenOpen_.reset();
        playTestTone(frequencyHz, seconds);
    }
}

QString AudioController::outputDeviceType() const {
    return QString::fromStdString(outputDevice_.type);
}

QString AudioController::outputDeviceName() const {
    return QString::fromStdString(outputDevice_.name);
}

// The player renders at the device's rate and plays the document's song,
// which is prepared on a worker as an edited one is: a SoundFont's sounds
// read their samples as they are made, a second for a band through MuseScore
// General, and the interface goes on meanwhile. The player is silent until
// the song is published.
void AudioController::makePlayer() {
    player_ = std::make_unique<ghostnote::audio::Player>(audio_->sampleRate());
    player_->setSoundBank(bank_);
    preparing_.drop();
    audio_->setSource(player_.get());
    loadSequence();
}

// The song was edited. When it plays as before (the document kept its
// sequence: the mix or the song's info changed), playback carries on with the
// new mix (ADR-0039); otherwise it plays the new sequence from where it is,
// playing or paused as it was. Only another song goes back to the start
// (loadSong()).
void AudioController::songEdited() {
    if (!document_ || !document_->song() || !document_->sequence()) {
        return;
    }
    if (!player_ || !loaded_) {
        // The position waits for the device, or for the player to have the
        // song, at the same place in the music when only the timing changed,
        // and inside the song.
        const auto& sequence = document_->sequence();
        const double position =
            placed_ ? ghostnote::audio::carriedPosition(*placed_, position_, *sequence)
                    : std::clamp(position_, 0.0, document_->duration());
        if (placed_) {
            carryLoop(*placed_, *sequence);
        }
        const double speed = positionSpeed();
        placed_ = sequence;
        if (position != position_ || positionSpeed() != speed) {
            position_ = position;
            emit positionChanged();
        }
        // A song whose sounds are being made is brought up to date once it
        // is published, with those sounds kept, rather than made again.
        if (player_ && !preparing_.busy()) {
            loadSequence();
        }
        return;
    }
    if (document_->sequence() == loaded_) {
        player_->updateMix(*document_->song());
        return;
    }
    loadSequence();
}

// A fader moves: playback hears it at once.
void AudioController::previewMix() {
    if (player_ && document_) {
        player_->updateMix(document_->previewMixes());
    }
}

// The document's sequence with the song it was built from, then the edited
// song's mix. The player is prepared on a worker (ADR-0112): its events and
// any new sounds, which can mean reading samples. Playback goes on with what
// it has until the newest prepared song is published.
void AudioController::loadSequence() {
    preparing_.request(
        [prepare = player_->preparer(), song = document_->sequenceSong(),
         sequence = document_->sequence()] {
            return std::make_shared<ghostnote::audio::PreparedSong>(prepare(*song, *sequence));
        },
        [this, sequence = document_->sequence()](
            const std::shared_ptr<ghostnote::audio::PreparedSong>& prepared) {
            if (player_ && document_ && document_->song()) {
                publishSequence(sequence, std::move(*prepared));
            }
        },
        [this](std::exception_ptr error) {
            playWhenLoaded_ = false;
            setErrorMessage(ghostnote::app::workerError(error));
        });
}

void AudioController::publishSequence(
    const std::shared_ptr<const ghostnote::audio::Sequence>& sequence,
    ghostnote::audio::PreparedSong prepared) {
    // The trainer's next pass was made for the song playing: it gives way,
    // unless the player has taken it already.
    dropNextPass();
    // Another speed or a tempo edit moves the time of every note: playback
    // goes on from the same place in the music. A player without the
    // document's song yet starts where the transport was put meanwhile.
    const double before = loaded_ ? player_->position() : position_;
    const auto& from = loaded_ ? loaded_ : placed_;
    const double after =
        from ? ghostnote::audio::carriedPosition(*from, before, *sequence) : before;
    if (!player_->publish(std::move(prepared))) {
        return; // prepared for the player before a device rate change
    }
    if (placed_) {
        carryLoop(*placed_, *sequence); // so does the loop
    }
    if (after != player_->position()) {
        player_->seek(after);
    }
    const double speed = positionSpeed();
    loaded_ = sequence;
    placed_ = sequence;
    // The position counts in the new sequence from now: told with its speed.
    if (const double position = player_->position();
        position != position_ || positionSpeed() != speed) {
        position_ = position;
        emit positionChanged();
    }
    player_->updateMix(*document_->song());
    applyLoop();
    if (document_->sequence() && document_->sequence() != sequence && !preparing_.busy()) {
        loadSequence(); // edited while it was prepared: the sounds are kept now
    }
    if (playWhenLoaded_) {
        playWhenLoaded_ = false;
        playLoaded();
    }
}

// A new song (or none): the transport goes back to its start, paused.
void AudioController::loadSong() {
    clearLoop();
    loaded_.reset();
    playWhenLoaded_ = false;
    const double speed = positionSpeed();
    placed_ = document_ ? document_->sequence() : nullptr;
    if (player_) {
        player_->pause();
        player_->seek(0.0);
        if (document_ && document_->song() && document_->sequence()) {
            loadSequence();
        }
    }
    pollTransport();
    if (position_ != 0.0 || positionSpeed() != speed) {
        position_ = 0.0;
        emit positionChanged();
    }
}

void AudioController::togglePlayback() {
    if (!document_ || !document_->song() || !document_->sequence()) {
        return;
    }
    checkDevice();
    // A player whose device is changing plays or pauses at once; without a
    // device ready, playback starts once it is, and a second press while it
    // opens takes that back.
    if (!deviceReady() && !(player_ && deviceBusy_)) {
        playWhenOpen_ = !playWhenOpen_;
        if (playWhenOpen_) {
            openDevice();
        }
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
    if (!loaded_) {
        playWhenLoaded_ = !playWhenLoaded_;
        if (playWhenLoaded_ && !preparing_.busy()) {
            loadSequence();
        }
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
    if (countIn_) {
        player_->play(loaded_->countInAt(player_->position()));
    } else {
        player_->play();
    }
    transportTimer_.start();
    pollTransport();
}

void AudioController::stopPlayback() {
    playWhenOpen_ = false;
    playWhenLoaded_ = false;
    if (player_) {
        player_->pause();
        player_->seek(0.0);
    }
    pollTransport();
    if (position_ != 0.0) {
        position_ = 0.0;
        emit positionChanged();
    }
}

void AudioController::seek(double seconds) {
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
    if (placed_) {
        return placed_->speed();
    }
    return document_ && document_->sequence() ? document_->sequence()->speed() : 1.0;
}

void AudioController::pollTransport() {
    if (!player_) {
        return;
    }
    checkDevice();
    followDeviceRate();
    player_->tidy();
    const bool playing = player_->isPlaying();
    // Until the player has the document's song, the position is the one the
    // transport keeps for it.
    const double speed = positionSpeed();
    bool moved = false;
    if (const double position = player_->position(); loaded_ && position != position_) {
        position_ = position;
        moved = true;
    }
    if (playing != playingSong_) {
        playingSong_ = playing;
        emit playingSongChanged();
    }
    if (const bool counting = playing && player_->isCountingIn(); counting != countingIn_) {
        countingIn_ = counting;
        emit countingInChanged();
    }
    followTrainer();
    // Told once the trainer's next pass, if it came, is taken: the position
    // with the speed it counts at.
    if (moved || positionSpeed() != speed) {
        emit positionChanged();
    }
    if (!playing) {
        transportTimer_.stop();
    }
}

// The player renders at the rate the device had when it was made. A device
// that restarts at another one (headphones plugged in, Bluetooth switching
// profiles, the system's format changed) would play the music at the wrong
// pitch and speed: a player made at the new rate takes over, from the same
// place in the music. Its sounds are made on a worker meanwhile, as the
// first Play's are.
void AudioController::followDeviceRate() {
    const double rate = deviceReady() ? audio_->sampleRate() : 0.0;
    if (rate <= 0.0 || rate == player_->sampleRate() || !document_ || !loaded_ ||
        loaded_ != document_->sequence() || !document_->sequenceSong() ||
        (next_ && next_->sampleRate() == rate)) {
        return; // nothing to follow, or a player for that rate is on its way
    }
    next_ = std::make_unique<ghostnote::audio::Player>(rate);
    next_->setSoundBank(bank_);
    switching_.request(
        [prepare = next_->preparer(), song = document_->sequenceSong(), sequence = loaded_] {
            return std::make_shared<ghostnote::audio::PreparedSong>(prepare(*song, *sequence));
        },
        [this, sequence = loaded_,
         bank = bank_](const std::shared_ptr<ghostnote::audio::PreparedSong>& prepared) {
            std::unique_ptr<ghostnote::audio::Player> next = std::move(next_);
            if (!player_ || !next || !document_ || !document_->song()) {
                return;
            }
            dropNextPass(); // made for the old player's rate
            // The device, the song or its sound changed while it was
            // prepared: a player for what is current now, if any.
            if (!deviceReady() || audio_->sampleRate() != next->sampleRate() ||
                loaded_ != sequence || bank_ != bank) {
                followDeviceRate();
                return;
            }
            next->publish(std::move(*prepared));
            next->updateMix(*document_->song());
            next->takeOver(*player_);
            // The trainer goes on counting passes in the new player.
            trainerBase_ = next->loopPasses() - (player_->loopPasses() - trainerBase_);
            // Once the device plays the new player, the old one is no longer
            // called.
            audio_->setSource(next.get());
            player_ = std::move(next);
            // A song still being prepared for the old player is prepared
            // again for this one.
            if (preparing_.busy()) {
                preparing_.drop();
                loadSequence();
            }
        },
        [this](std::exception_ptr error) {
            // Until Play retries or the rate changes, keep next_ so the
            // transport timer does not retry the same preparation every tick.
            setErrorMessage(ghostnote::app::workerError(error));
        });
}

void AudioController::setCountIn(bool countIn) {
    if (countIn_ != countIn) {
        countIn_ = countIn;
        emit countInChanged();
    }
}

void AudioController::markLoop() {
    dropNextPass();
    switch (loop_) {
    case Loop::None:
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
        seek(loopFrom_);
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
    loopFrom_ = from;
    loopTo_ = to;
    applyLoop();
    emit loopChanged();
    seek(loopFrom_);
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

// ---- The speed trainer (ADR-0195) ---------------------------------------------

namespace {

int percentOf(const ghostnote::audio::Sequence& sequence) {
    return static_cast<int>(std::lround(sequence.speed() * 100.0));
}

} // namespace

// The song of the trainer's next pass, sequenced and prepared on a worker.
struct AudioController::PreparedPass {
    std::shared_ptr<const ghostnote::audio::Sequence> sequence;
    ghostnote::audio::PreparedSong song;
};

void AudioController::setTrainer(bool on) {
    if (on == training_) {
        return;
    }
    training_ = on;
    emit trainerChanged();
    if (!on) {
        dropNextPass();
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
    trainerBase_ = player_ ? player_->loopPasses() : 0;
    setTrainerPass(1);
    if (document_) {
        document_->setSpeed(ghostnote::audio::trainerSpeed(trainer_, 0));
    }
}

// On each tick of the transport: the pass under way, the next pass's song
// taken by the player as the loop went back to A, and the one after that
// handed over when it plays at another speed.
void AudioController::followTrainer() {
    if (!training_ || loop_ != Loop::Looping || !player_ || !loaded_ || !document_) {
        return;
    }
    if (nextPass_ && player_->atLoop() == ghostnote::audio::Player::AtLoop::Taken) {
        takeNextPass();
    }
    const std::uint64_t pass = player_->loopPasses() - trainerBase_;
    setTrainerPass(static_cast<int>(std::min<std::uint64_t>(pass, 1'000'000'000)) + 1);
    if (loaded_ != document_->sequence() || !document_->sequenceSong()) {
        return; // another sequence is on its way to the player
    }
    const int next = ghostnote::audio::trainerSpeed(trainer_, pass + 1);
    if (next == percentOf(*loaded_)) {
        dropNextPass(); // the next pass plays on in this song
        return;
    }
    if ((nextPass_ && nextPass_->speed == next) || preparingSpeed_ == next) {
        return;
    }
    prepareNextPass(next);
}

// The song of the next pass at `speed`, made on a worker and handed to the
// player with its loop at the same place in the music.
void AudioController::prepareNextPass(int speed) {
    preparingSpeed_ = speed;
    const std::shared_ptr<const ghostnote::core::Song> song = document_->sequenceSong();
    const ghostnote::audio::SequenceOptions options{.speed = speed / 100.0,
                                                    .metronome = loaded_->metronome()};
    nextPassLane_.request(
        [prepare = player_->preparer(), song, options] {
            auto sequence = std::make_shared<const ghostnote::audio::Sequence>(*song, options);
            ghostnote::audio::PreparedSong prepared = prepare(*song, *sequence);
            return std::make_shared<PreparedPass>(
                PreparedPass{.sequence = std::move(sequence), .song = std::move(prepared)});
        },
        [this, song, from = loaded_, speed](const std::shared_ptr<PreparedPass>& made) {
            preparingSpeed_ = 0;
            // The loop, the song or the speed playing changed meanwhile: the
            // next tick makes another.
            if (!training_ || loop_ != Loop::Looping || !player_ || loaded_ != from || !document_ ||
                document_->sequenceSong() != song) {
                return;
            }
            const double a = ghostnote::audio::carriedPosition(*from, loopFrom_, *made->sequence);
            const double b = ghostnote::audio::carriedPosition(*from, loopTo_, *made->sequence);
            if (player_->publishAtLoop(std::move(made->song), a, b)) {
                nextPass_ = NextPass{
                    .sequence = made->sequence, .song = song, .speed = speed, .from = a, .to = b};
            }
        },
        [this](std::exception_ptr error) {
            preparingSpeed_ = 0;
            setTrainer(false);
            setErrorMessage(ghostnote::app::workerError(error));
        });
}

// The player plays the next pass's song: so do the transport, the loop and
// the document, whose speed and sequence it now is.
void AudioController::takeNextPass() {
    NextPass pass = std::move(*nextPass_);
    nextPass_.reset();
    const double speed = positionSpeed();
    loaded_ = pass.sequence;
    placed_ = pass.sequence;
    if (positionSpeed() != speed) {
        emit positionChanged();
    }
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
    if (preparingSpeed_ != 0) {
        nextPassLane_.drop();
        preparingSpeed_ = 0;
    }
    if (!nextPass_) {
        return;
    }
    if (player_ && player_->dropAtLoop() == ghostnote::audio::Player::AtLoop::Taken) {
        takeNextPass();
    } else {
        nextPass_.reset();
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
        loop_ == Loop::Looping ? ghostnote::audio::carriedPosition(from, loopTo_, to) : 0.0;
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
    if (loop_ == Loop::Looping) {
        player_->setLoop(loopFrom_, loopTo_);
    } else {
        player_->setLoop(0.0, 0.0);
    }
}

namespace {

const QString kSoundFontKey = QStringLiteral("audio/soundFont");
const QString kGuitarSfzKey = QStringLiteral("audio/guitarSfz");
const QString kBassSfzKey = QStringLiteral("audio/bassSfz");
const QString kOutputTypeKey = QStringLiteral("audio/outputDeviceType");
const QString kOutputNameKey = QStringLiteral("audio/outputDeviceName");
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

void AudioController::setLoading(int change) {
    const bool before = loading_ > 0;
    loading_ += change;
    if ((loading_ > 0) != before) {
        emit loadingSoundFontChanged();
    }
}

void AudioController::setSoundFont(const QString& file) {
    const QString path = localPath(file);
    const int request = ++soundFont_.request;
    setLoading(1);
    // Reading the presets of a large font takes a moment: away from the
    // interface thread. The first font tried is the one a start restores,
    // stamped here, where it is ready, not when the interface hears of it.
    ghostnote::app::whenDone(
        QtConcurrent::run([path] {
            auto opened = ghostnote::audio::SoundFont::open(QFileInfo(path).filesystemFilePath());
            ghostnote::app::stampStart(ghostnote::app::StartPoint::SoundRestored);
            return opened;
        }),
        this,
        [this, path, request](const auto& opened) {
            setLoading(-1);
            if (request != soundFont_.request) {
                return; // another sound was asked for since
            }
            if (!opened) {
                setErrorMessage(tr("The SoundFont did not open: %1")
                                    .arg(QString::fromStdString(opened.error())));
                return;
            }
            setErrorMessage({});
            useSoundPart(soundFont_, *opened, path);
        },
        [this, request](const std::exception_ptr& failure) {
            setLoading(-1);
            if (request == soundFont_.request) {
                setErrorMessage(
                    tr("The SoundFont did not open: %1").arg(ghostnote::app::workerError(failure)));
            }
        });
}

AudioController::SoundPart* AudioController::sfzPart(const QString& tracks) {
    if (tracks == QStringLiteral("guitars")) {
        return &guitars_;
    }
    if (tracks == QStringLiteral("basses")) {
        return &basses_;
    }
    return nullptr;
}

void AudioController::setSfz(const QString& tracks, const QString& file) {
    SoundPart* part = sfzPart(tracks);
    if (part == nullptr) {
        return;
    }
    const QString path = localPath(file);
    const int request = ++part->request;
    setLoading(1);
    // The samples of an instrument are read into memory, on every core.
    ghostnote::app::whenDone(
        QtConcurrent::run([path] {
            return ghostnote::audio::SfzBank::open(QFileInfo(path).filesystemFilePath());
        }),
        this,
        [this, part, path, request](const auto& opened) {
            setLoading(-1);
            if (request != part->request) {
                return; // another instrument was asked for since
            }
            if (!opened) {
                setErrorMessage(tr("The SFZ instrument did not open: %1")
                                    .arg(QString::fromStdString(opened.error())));
                return;
            }
            const auto missing = static_cast<int>((*opened)->missingSamples().size());
            setErrorMessage(
                missing == 0
                    ? QString()
                    : tr("%n sample(s) of the SFZ instrument could not be read", "", missing));
            useSoundPart(*part, *opened, path);
        },
        [this, part, request](const std::exception_ptr& failure) {
            setLoading(-1);
            if (request == part->request) {
                setErrorMessage(tr("The SFZ instrument did not open: %1")
                                    .arg(ghostnote::app::workerError(failure)));
            }
        });
}

void AudioController::clearSfz(const QString& tracks) {
    if (SoundPart* part = sfzPart(tracks); part != nullptr) {
        ++part->request; // an instrument still opening is no longer wanted
        useSoundPart(*part, nullptr, {});
    }
}

void AudioController::useBuiltinSound() {
    for (SoundPart* part : {&soundFont_, &guitars_, &basses_}) {
        ++part->request; // a sound still opening is no longer wanted
        setSoundPart(*part, nullptr, {});
    }
    useSoundBank(); // once, for the three parts
}

void AudioController::setSoundBank(std::shared_ptr<const ghostnote::audio::SoundBank> bank) {
    ++soundFont_.request; // a SoundFont still opening is no longer wanted
    useSoundPart(soundFont_, std::move(bank), {});
}

void AudioController::restoreSound() {
    if (!rememberSound_) {
        return;
    }
    const QSettings settings;
    const auto saved = [&settings](const QString& key) {
        const QString file = settings.value(key).toString();
        return !file.isEmpty() && QFileInfo::exists(file) ? file : QString();
    };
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
    // Not looked for now: a device that is gone says so on the first play.
    setOutputDevice(settings.value(kOutputTypeKey).toString(),
                    settings.value(kOutputNameKey).toString());
    setAudioFormat(settings.value(kAudioFormatKey, audioFormat_).toString());
}

void AudioController::setOutputDevice(const QString& type, const QString& name) {
    ghostnote::audio::OutputDeviceChoice device{
        .type = name.isEmpty() ? std::string() : type.toStdString(), .name = name.toStdString()};
    if (device == outputDevice_) {
        return;
    }
    outputDevice_ = std::move(device);
    emit outputDeviceChanged();
    if (rememberSound_) {
        QSettings settings;
        settings.setValue(kOutputTypeKey, outputDeviceType());
        settings.setValue(kOutputNameKey, outputDeviceName());
    }
    if (deviceOpen_ || opening_) {
        openDevice(); // what plays moves to it
    }
}

QString AudioController::trackSound(int track) const {
    const auto song = document_ ? document_->song() : nullptr;
    if (!song || track < 0 || static_cast<std::size_t>(track) >= song->trackCount()) {
        return {};
    }
    const auto bank = bank_ ? bank_ : ghostnote::audio::builtinBank();
    return QString::fromStdString(
        bank->soundName(song->track(static_cast<std::size_t>(track)).instrument()));
}

void AudioController::exportAudio(const QUrl& file) {
    if (document_) {
        document_->exportAudio(file, bank_);
    }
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
    ghostnote::app::AudioExportChoice choice{.format = audioFormat_.toStdString()};
    const QUrl file =
        document_->exportFile(QString::fromLatin1(ghostnote::app::audioSuffix(choice.format)));
    document_->exportAudio(file, bank_, std::move(choice));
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
    ghostnote::app::AudioExportChoice choice{.format = audioFormat_.toStdString()};
    if (const QVariant quality = choices.value(QStringLiteral("quality"));
        quality.isValid() && !quality.isNull()) {
        choice.quality = std::clamp(quality.toDouble(), 0.0, 1.0);
    }
    const auto rate =
        static_cast<std::uint32_t>(number("sampleRate", ghostnote::audio::kDefaultSampleRate));
    if (std::ranges::contains(std::array{44100U, 48000U, 88200U, 96000U}, rate)) {
        choice.sampleRate = rate;
    }
    const QString range = text("range", "song");
    if (range == QStringLiteral("selection") && document_->hasSelection()) {
        choice.measures = std::pair{static_cast<std::size_t>(document_->selectionFirst()),
                                    static_cast<std::size_t>(document_->selectionLast())};
    } else if (range == QStringLiteral("loop") && looping()) {
        // In what plays, at the practice speed: carried to the song as
        // written by the export.
        choice.seconds = std::pair{loopFrom_, loopTo_};
        choice.playing = placed_ ? placed_ : document_->sequence();
    } else if (range == QStringLiteral("named")) {
        const std::string name = text("loop", "").toStdString();
        if (const auto song = document_->song()) {
            for (const ghostnote::core::NamedLoop& loop : song->loops()) {
                if (loop.name == name) {
                    choice.measures = std::pair{loop.first, loop.last};
                }
            }
        }
    }
    choice.stems = choices.value(QStringLiteral("stems"), false).toBool();
    choice.master = choices.value(QStringLiteral("master"), true).toBool();
    const QString normalise = text("normalise", "off");
    if (normalise == QStringLiteral("peak")) {
        choice.normalisation = {.kind = Normalisation::Kind::Peak,
                                .target = std::clamp(number("peak", -1.0), -70.0, 0.0)};
    } else if (normalise == QStringLiteral("loudness")) {
        choice.normalisation = {.kind = Normalisation::Kind::Loudness,
                                .target = std::clamp(number("loudness", -14.0), -70.0, 0.0)};
    }
    document_->exportAudio(file, bank_, std::move(choice));
}

// `part` plays through `bank`, from `file`, from now on.
void AudioController::useSoundPart(SoundPart& part,
                                   std::shared_ptr<const ghostnote::audio::SoundBank> bank,
                                   const QString& file) {
    setSoundPart(part, std::move(bank), file);
    useSoundBank();
}

// `part` is `bank`, from `file`, which is remembered when rememberSound is
// on; useSoundBank() makes the tracks play through it.
void AudioController::setSoundPart(SoundPart& part,
                                   std::shared_ptr<const ghostnote::audio::SoundBank> bank,
                                   const QString& file) {
    const bool font = &part == &soundFont_;
    part.bank = std::move(bank);
    if (part.file != file) {
        part.file = file;
        if (font) {
            emit soundFontChanged();
        } else {
            emit sfzChanged();
        }
    }
    if (rememberSound_) {
        QSettings().setValue(font                 ? kSoundFontKey
                             : &part == &guitars_ ? kGuitarSfzKey
                                                  : kBassSfzKey,
                             file);
    }
}

// The tracks play through the SoundFont, or the built-in synthesizer, and
// the guitars and basses through their SFZ instruments, from now on, playing
// or not, at the same place: the player makes again, as it loads the
// sequence, the sounds of the tracks whose part changed. The instruments
// share their samples with the banks they had.
void AudioController::useSoundBank() {
    using ghostnote::audio::SfzTracks;
    std::shared_ptr<const ghostnote::audio::SoundBank> bank = soundFont_.bank;
    const std::pair<const SoundPart*, SfzTracks> instruments[] = {{&basses_, SfzTracks::Basses},
                                                                  {&guitars_, SfzTracks::Guitars}};
    for (const auto& [part, tracks] : instruments) {
        if (const auto* sfz = dynamic_cast<const ghostnote::audio::SfzBank*>(part->bank.get())) {
            bank = sfz->with(bank ? bank : ghostnote::audio::builtinBank(), tracks);
        }
    }
    bank_ = std::move(bank);
    if (player_) {
        player_->setSoundBank(bank_);
        if (document_ && document_->song() && document_->sequence()) {
            loadSequence();
        }
    }
}

void AudioController::playTestTone(double frequencyHz, double seconds) {
    checkDevice();
    if (!deviceReady()) {
        toneWhenOpen_ = {frequencyHz, seconds}; // once the device opens
        openDevice();
        return;
    }
    setErrorMessage({});
    audio_->playTone(frequencyHz, seconds);
    setPlaying(true);
    pollTimer_.start();
}

void AudioController::pollPlayback() {
    checkDevice();
    if (audio_ && !audio_->isPlaying()) {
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
    if (!audio_ || deviceBusy_) {
        return {};
    }
    return audio_->blockTiming();
}
