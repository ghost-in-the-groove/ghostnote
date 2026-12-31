// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/audio/input_level.hpp>
#include <ghostnote/audio/meters.hpp>
#include <ghostnote/audio/output_device.hpp>
#include <ghostnote/audio/rig.hpp>
#include <ghostnote/audio/speed_trainer.hpp>
#include <ghostnote/audio/trainer_session.hpp>
#include <ghostnote/core/effect_address.hpp>
#include <ghostnote/core/rig.hpp>

#include "output_device_session.hpp"
#include "phrase.hpp"
#include "rig_timings.hpp"
#include "score_document.hpp"
#include "stoppable_lane.hpp"
#include "track_draft.hpp"
#include <QElapsedTimer>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace ghostnote::audio {
class BankLoader;
struct GpResolution;
class Player;
class PreparedSong;
class RecordingStream;
class RecordingSyncMap;
struct ExportRequest;
class SfzBank;
class SoundBank;
class Sequence;
} // namespace ghostnote::audio

namespace ghostnote::app {
class RecordingController;

/// What a sound file gives: the bank to play through, and the sampled
/// instrument in it; none for a SoundFont.
template <typename Bank>
struct OpenedSound {
    std::shared_ptr<const Bank> bank{};
    std::weak_ptr<const ghostnote::audio::SfzBank> sampled{};
};
} // namespace ghostnote::app

/// QML bridge to the system audio device: the transport that plays the open
/// score (ADR-0019) and a test tone. The device is opened lazily, on the first
/// play or test tone, so the UI (and the offscreen smoke test) start without
/// touching audio hardware.
class AudioController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_MOC_INCLUDE("recording_lane_item.hpp")
    Q_MOC_INCLUDE("recording_controller.hpp")
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    Q_PROPERTY(ghostnote::app::RecordingController* recordingController READ recordingController
                   WRITE setRecordingController NOTIFY recordingControllerChanged)
    Q_PROPERTY(bool playingSong READ playingSong NOTIFY playingSongChanged)
    // A rig heard on a track before it is chosen (ADR-0441, section 4).
    Q_PROPERTY(bool auditioning READ auditioning NOTIFY auditionChanged)
    Q_PROPERTY(bool auditionHeard READ auditionHeard NOTIFY auditionChanged)
    // The song without its tracks' effects and sends, to compare (ADR-0484);
    // the song itself stays as it is, and so does what is exported.
    Q_PROPERTY(bool dry READ dry WRITE setDry NOTIFY dryChanged)
    Q_PROPERTY(
        bool instrumentAuditioning READ instrumentAuditioning NOTIFY instrumentAuditionChanged)
    Q_PROPERTY(bool instrumentSounding READ instrumentSounding NOTIFY instrumentAuditionChanged)
    Q_PROPERTY(bool listening READ listening NOTIFY listeningChanged)
    Q_PROPERTY(double position READ position NOTIFY positionChanged)
    Q_PROPERTY(double positionSpeed READ positionSpeed NOTIFY positionChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY playingChanged)
    Q_PROPERTY(QString deviceDescription READ deviceDescription NOTIFY deviceDescriptionChanged)
    // The output device (ADR-0122): chosen among outputDevices, empty for the
    // system's default; it opens on a worker.
    Q_PROPERTY(QString outputDeviceType READ outputDeviceType NOTIFY outputDeviceChanged)
    Q_PROPERTY(QString outputDeviceName READ outputDeviceName NOTIFY outputDeviceChanged)
    Q_PROPERTY(QVariantList outputDevices READ outputDevices NOTIFY outputDevicesChanged)
    Q_PROPERTY(bool listingOutputDevices READ listingOutputDevices NOTIFY outputDevicesChanged)
    Q_PROPERTY(bool openingDevice READ openingDevice NOTIFY openingDeviceChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY errorMessageChanged)
    // Practice (ADR-0024): a measure of clicks before playing, and the A-B loop.
    Q_PROPERTY(bool countIn READ countIn WRITE setCountIn NOTIFY countInChanged)
    // The measures of clicks before playback, 0 for none; countIn turns the
    // ones chosen last on and off.
    Q_PROPERTY(
        int countInMeasures READ countInMeasures WRITE setCountInMeasures NOTIFY countInChanged)
    // How loud the clicks are, 0 to 100, kClickVolume as they were made.
    Q_PROPERTY(int clickVolume READ clickVolume WRITE setClickVolume NOTIFY clickVolumeChanged)
    // The samples asked of the device at a time, 0 for its own size.
    Q_PROPERTY(int bufferFrames READ bufferFrames WRITE setBufferFrames NOTIFY outputDeviceChanged)
    // Whether a note sounds as it is written in the score.
    Q_PROPERTY(bool hearEntries MEMBER hearEntries_ NOTIFY hearEntriesChanged)
    Q_PROPERTY(bool countingIn READ countingIn NOTIFY countingInChanged)
    Q_PROPERTY(bool loopMarked READ loopMarked NOTIFY loopChanged)
    Q_PROPERTY(bool looping READ looping NOTIFY loopChanged)
    // Whether markLoop() would loop what is selected: something is, and the
    // loop is not already that.
    Q_PROPERTY(bool loopsSelection READ loopsSelection NOTIFY loopChanged)
    Q_PROPERTY(double loopFrom READ loopFrom NOTIFY loopChanged)
    Q_PROPERTY(double loopTo READ loopTo NOTIFY loopChanged)
    // What is selected (ScoreGestures::passage), which Play loops while there
    // is no A-B loop: it goes to its start, unless playback was put elsewhere
    // since, and playing from outside it loops nothing. Selecting something
    // else as it loops takes the loop there, and nothing ends it. None of this
    // is looping(): the selection alone shows it.
    Q_PROPERTY(QVariantList passage READ passage WRITE setPassage NOTIFY passageChanged)
    // The speed trainer (ADR-0195): while the loop plays, each pass at the
    // speed the trainer gives it.
    Q_PROPERTY(bool trainer READ trainer WRITE setTrainer NOTIFY trainerChanged)
    Q_PROPERTY(int trainerFrom READ trainerFrom WRITE setTrainerFrom NOTIFY trainerChanged)
    Q_PROPERTY(int trainerTo READ trainerTo WRITE setTrainerTo NOTIFY trainerChanged)
    Q_PROPERTY(int trainerStep READ trainerStep WRITE setTrainerStep NOTIFY trainerChanged)
    Q_PROPERTY(int trainerEvery READ trainerEvery WRITE setTrainerEvery NOTIFY trainerChanged)
    Q_PROPERTY(int trainerPasses READ trainerPasses NOTIFY trainerChanged)
    Q_PROPERTY(int trainerPass READ trainerPass NOTIFY trainerPassChanged)
    // The sound of the tracks (ADR-0043): a SoundFont, or the built-in
    // synthesizer, and SFZ instruments for the guitars, the basses (ADR-0066)
    // and the drums (ADR-0507).
    Q_PROPERTY(bool autoGp READ autoGp WRITE setAutoGp NOTIFY autoGpChanged)
    Q_PROPERTY(QString gpReport READ gpReport NOTIFY autoGpChanged)
    Q_PROPERTY(QString soundFont READ soundFont NOTIFY soundFontChanged)
    Q_PROPERTY(QString soundFontName READ soundFontName NOTIFY soundFontChanged)
    Q_PROPERTY(QString guitarSfz READ guitarSfz NOTIFY sfzChanged)
    Q_PROPERTY(QString guitarSfzName READ guitarSfzName NOTIFY sfzChanged)
    Q_PROPERTY(QString bassSfz READ bassSfz NOTIFY sfzChanged)
    Q_PROPERTY(QString bassSfzName READ bassSfzName NOTIFY sfzChanged)
    Q_PROPERTY(QString drumSfz READ drumSfz NOTIFY sfzChanged)
    Q_PROPERTY(QString drumSfzName READ drumSfzName NOTIFY sfzChanged)
    /// The keys of the sampled kit the drums play, each a map of its "key", the
    /// "stroke" it is a take of (0 for none known) and the "name" the kit gives
    /// it besides; empty when they play no sampled kit (ADR-0507).
    Q_PROPERTY(QVariantList drumKeys READ drumKeys NOTIFY drumKeysChanged)
    /// The groups of microphones that kit was recorded with (ADR-0515), each a map
    /// of its "controller", the "level" the kit has it at, 0 to 127, its gain
    /// "full" and its "name".
    Q_PROPERTY(QVariantList drumMicrophones READ drumMicrophones NOTIFY drumMicrophonesChanged)
    Q_PROPERTY(bool loadingSoundFont READ loadingSoundFont NOTIFY loadingSoundFontChanged)
    /// What is being read, once it takes long enough to be waited for, and how
    /// much of it is read, from 0 to 1, or -1 while that is not known. Empty
    /// while nothing is.
    Q_PROPERTY(QString loadingText READ loadingText NOTIFY loadingProgressChanged)
    Q_PROPERTY(double loadingProgress READ loadingProgress NOTIFY loadingProgressChanged)
    Q_PROPERTY(bool rememberSound MEMBER rememberSound_ NOTIFY rememberSoundChanged)
    // The format an audio export in one click writes (ADR-0252).
    Q_PROPERTY(QString audioFormat READ audioFormat WRITE setAudioFormat NOTIFY audioFormatChanged)
    // The SoundFont that comes with Ghostnote, empty for none (ADR-0069).
    Q_PROPERTY(QString includedSoundFont READ includedSoundFont CONSTANT)
    // The guitar SFZ instrument that comes with Ghostnote, empty for none
    // (ADR-0072).
    Q_PROPERTY(QString includedGuitarSfz READ includedGuitarSfz CONSTANT)
    // Master playback output volume [0.0, 1.0], 1.0 at unity.
    Q_PROPERTY(
        double masterVolume READ masterVolume WRITE setMasterVolume NOTIFY masterVolumeChanged)

public:
    /// Makes the output device, on the thread the controller lives on, when
    /// playback or the test tone first needs one (ADR-0122).
    using DeviceFactory = std::function<std::unique_ptr<ghostnote::audio::OutputDevice>()>;

    /// Plays through the system's sound card (ghostnote::audio::SystemAudio).
    explicit AudioController(QObject* parent = nullptr);
    /// Plays through the devices `makeDevice` makes.
    explicit AudioController(DeviceFactory makeDevice, QObject* parent = nullptr);
    ~AudioController() override;
    AudioController(const AudioController&) = delete;
    AudioController& operator=(const AudioController&) = delete;
    AudioController(AudioController&&) = delete;
    AudioController& operator=(AudioController&&) = delete;

    /// The score the transport plays.
    [[nodiscard]] ghostnote::app::ScoreDocument* document() const { return document_; }
    void setDocument(ghostnote::app::ScoreDocument* document);

    /// The recording controller whose attached recording plays and exports in
    /// sync with the score.
    [[nodiscard]] ghostnote::app::RecordingController* recordingController() const noexcept;
    void setRecordingController(ghostnote::app::RecordingController* controller);
    /// True while an attached recording stream is opening on a worker.
    [[nodiscard]] bool openingRecording() const noexcept { return recordingLane_.busy(); }
    /// True once an external recording stream is open for playback.
    [[nodiscard]] bool hasActiveRecording() const noexcept {
        return activeRecordingStream_ != nullptr;
    }

    /// True while the score plays.
    [[nodiscard]] bool playingSong() const { return playingSong_; }
    /// Seconds into the score, in the document's sequence, as every time asked
    /// for or told here: what plays may still be the one before (ADR-0286).
    [[nodiscard]] double position() const { return toDocument(position_); }
    /// The speed of the sequence `position` counts in: the position times it
    /// is seconds at the written tempo. Another speed asked for is the
    /// document's at once but counts once its sequence is made (ADR-0265).
    [[nodiscard]] double positionSpeed() const;

    /// True while the test tone sounds.
    [[nodiscard]] bool playing() const { return playing_; }
    [[nodiscard]] QString deviceDescription() const { return device_.description(); }
    [[nodiscard]] QString errorMessage() const { return errorMessage_; }
    /// Block timings recorded by the output device since playback started, or
    /// empty (`count == 0`) while no device has rendered active blocks.
    [[nodiscard]] ghostnote::audio::BlockTiming blockTiming() const;

    /// The timings of the kinds of block the song's rigs use on this machine
    /// (ADR-0441, sections 8 and 10): measured while nothing plays and the
    /// window is idle, kept with the settings, handed to the players for the
    /// size of their automatic captures, and asked for a rig's predicted cost
    /// (`RigTimings::predictedCost()`) with `RigTimings::changed()` when they
    /// change. Never null.
    [[nodiscard]] ghostnote::app::RigTimings* rigTimings() const noexcept { return timings_.get(); }
    /// Puts other timings in place of its own, which a test makes with the
    /// clock and the probe of its own.
    void setRigTimings(std::unique_ptr<ghostnote::app::RigTimings> timings);

    /// The output device chosen: its driver type and name, empty for the
    /// system's default.
    [[nodiscard]] QString outputDeviceType() const;
    [[nodiscard]] QString outputDeviceName() const;
    /// The output devices found by the last listOutputDevices(), each a map of
    /// "type", "name" and "isDefault" (the system's default of its type).
    [[nodiscard]] QVariantList outputDevices() const { return device_.outputs(); }
    /// True while they are being looked for.
    [[nodiscard]] bool listingOutputDevices() const { return device_.isListing(); }
    /// True while the device opens, which happens on a worker: playback and the
    /// test tone asked for meanwhile start once it has.
    [[nodiscard]] bool openingDevice() const { return device_.isOpening(); }
    /// Makes what plays, so that the first sound does not wait for it, and
    /// opens no device. False if it was made already.
    Q_INVOKABLE bool prepareOutput() { return device_.prepare(); }
    /// Looks for the output devices on a worker; outputDevices changes once
    /// they are found.
    Q_INVOKABLE void listOutputDevices();
    /// Plays through the output device `name` of the driver type `type`, or
    /// through the system's default when `name` is empty, from now on: at once
    /// when the device is already open, playing or paused as before. Kept for
    /// the next start when rememberSound is on.
    Q_INVOKABLE void setOutputDevice(const QString& type, const QString& name);

    [[nodiscard]] int bufferFrames() const { return device_.choice().bufferFrames; }
    /// Asks the device for `frames` samples at a time, from now on, as
    /// setOutputDevice() does with the device.
    void setBufferFrames(int frames);

    /// The memory the samples of the instruments take, played or kept for the
    /// songs open in other tabs.
    [[nodiscard]] std::size_t sampleBytes() const;

    /// Plays the score, or pauses it. The first time, the device opens first,
    /// on a worker, and playback starts once it has. The song's sounds are
    /// made on a worker too, the first time and for another song: playback
    /// starts once they are, and a second press meanwhile takes it back.
    Q_INVOKABLE void togglePlayback();
    /// Stops and goes back to the start.
    Q_INVOKABLE void stopPlayback();
    /// Moves the transport to `seconds` into the score.
    Q_INVOKABLE void seek(double seconds);

    /// Master playback output volume [0.0, 1.0], 1.0 at unity.
    [[nodiscard]] double masterVolume() const noexcept { return masterVolume_; }
    Q_INVOKABLE void setMasterVolume(double volume);

    /// True when playing starts with a measure of clicks.
    [[nodiscard]] bool countIn() const { return countInMeasures_ > 0; }
    void setCountIn(bool countIn);
    static constexpr int kMostCountIn = 2;
    [[nodiscard]] int countInMeasures() const { return countInMeasures_; }
    void setCountInMeasures(int measures);
    /// The clicks that count in one measure when playback starts `seconds`
    /// into the song; from its end it starts over. 0 without a measure.
    Q_INVOKABLE [[nodiscard]] int countInClicksAt(double seconds) const;
    /// The volume at which the clicks sound as ADR-0024 made them.
    static constexpr int kClickVolume = 70;
    [[nodiscard]] int clickVolume() const { return clickVolume_; }
    void setClickVolume(int volume);
    /// A measure of clicks as loud as they are now, while no song plays.
    Q_INVOKABLE void auditionClicks();
    /// True while those clicks sound.
    [[nodiscard]] bool countingIn() const { return countingIn_; }

    /// True once A is marked and B is not yet.
    [[nodiscard]] bool loopMarked() const { return loop_ == Loop::Marked; }
    /// True while playback loops from loopFrom() to loopTo().
    [[nodiscard]] bool looping() const { return loop_ == Loop::Looping; }
    [[nodiscard]] bool loopsSelection() const;
    /// Seconds of A, when it is marked.
    [[nodiscard]] double loopFrom() const { return toDocument(loopFrom_); }
    /// Seconds of B, while looping.
    [[nodiscard]] double loopTo() const { return toDocument(loopTo_); }
    /// Loops what is selected (`passage`), unless that is the loop already.
    /// With nothing selected it marks A at the playback position, then B (A
    /// again when the position is not after A), playback going back to A as when
    /// it reaches B. Once it loops, another time ends the loop. The loop keeps its place in the
    /// music when the speed or a tempo changes; another song ends it.
    Q_INVOKABLE void markLoop();
    /// Loops from `from` to `to` seconds at once, playback going to A, as a
    /// named loop chosen does (ADR-0197); nothing when `to` is not after
    /// `from`.
    Q_INVOKABLE void setLoop(double from, double to);
    Q_INVOKABLE void clearLoop();
    [[nodiscard]] QVariantList passage() const { return passage_; }
    void setPassage(const QVariantList& passage);

    /// The speed trainer (ADR-0195): while it is on and the loop plays, the
    /// speed of each pass steps from trainerFrom() towards trainerTo() by
    /// trainerStep() every trainerEvery() passes. The next pass's song is
    /// handed to the player while the pass before plays, so that it starts
    /// at its speed. Turning it on while the loop plays, or marking B while it
    /// is on, starts it at trainerFrom(); so does changing it while it plays.
    /// Turning it off, or ending the loop, leaves the speed where it is.
    [[nodiscard]] bool trainer() const { return training_; }
    void setTrainer(bool on);
    /// Speeds in percent (25 to 200), a step of 1 to 175, 1 to 100 passes at
    /// each speed.
    [[nodiscard]] int trainerFrom() const { return trainer_.from; }
    [[nodiscard]] int trainerTo() const { return trainer_.to; }
    [[nodiscard]] int trainerStep() const { return trainer_.step; }
    [[nodiscard]] int trainerEvery() const { return trainer_.every; }
    void setTrainerFrom(int percent);
    void setTrainerTo(int percent);
    void setTrainerStep(int percent);
    void setTrainerEvery(int passes);
    /// The pass that first plays at trainerTo(), counting from 1.
    [[nodiscard]] int trainerPasses() const;
    /// The pass under way while the trainer plays the loop, from 1; 0 while
    /// it is off or there is no loop.
    [[nodiscard]] int trainerPass() const { return trainerPass_; }
    /// Whether the song of the trainer's next pass waits in the player, to
    /// take over as playback goes back to A.
    [[nodiscard]] bool nextPassWaiting() const { return session_ && session_->waiting(); }
    /// The SoundFont the tracks play through; empty for the built-in synthesizer.
    [[nodiscard]] QString soundFont() const { return soundFont_.file; }
    /// Its file name without the extension.
    [[nodiscard]] QString soundFontName() const;
    /// The SFZ instruments the guitars, the basses and the drums play; empty
    /// for none.
    [[nodiscard]] QString guitarSfz() const { return guitars_.file; }
    [[nodiscard]] QString bassSfz() const { return basses_.file; }
    [[nodiscard]] QString drumSfz() const { return drums_.file; }
    /// Their file names without the extension.
    [[nodiscard]] QString guitarSfzName() const;
    [[nodiscard]] QString bassSfzName() const;
    [[nodiscard]] QString drumSfzName() const;
    [[nodiscard]] QVariantList drumKeys() const { return drumKeys_; }
    [[nodiscard]] QVariantList drumMicrophones() const { return drumMicrophones_; }
    /// The SoundFont that comes with Ghostnote's packages, which the tracks play
    /// through until another sound is chosen; empty when there is none.
    [[nodiscard]] QString includedSoundFont() const { return includedSoundFont_; }
    /// The guitar SFZ instrument that comes with Ghostnote's packages, which the
    /// guitars play through once chosen; empty when there is none.
    [[nodiscard]] QString includedGuitarSfz() const { return includedGuitarSfz_; }
    /// True while a SoundFont or an SFZ instrument opens.
    [[nodiscard]] bool loadingSoundFont() const { return loading_; }
    [[nodiscard]] QString loadingText() const { return loadingText_; }
    [[nodiscard]] double loadingProgress() const { return loadingProgress_; }
    /// Opens the SoundFont at `file` (a path or a file URL) on a worker; once
    /// it has, the tracks play through it. A file that does not open leaves
    /// the sound as it was and says why in errorMessage().
    [[nodiscard]] bool autoGp() const { return autoGp_; }
    [[nodiscard]] QString gpReport() const { return gpReport_; }
    void setAutoGp(bool enabled);
    Q_INVOKABLE void refreshGpSounds();
    /// Looks for the automatic sounds in `folders` alone, not in the system's
    /// and the player's, with `memory` bytes for all sampled instruments in
    /// place of audio::kSampleMemory: for banks a test makes, before any opens.
    void setGpLibrary(std::vector<std::filesystem::path> folders, std::size_t memory);
    Q_INVOKABLE void setSoundFont(const QString& file);
    /// Opens the SFZ instrument at `file` (a path or a file URL) and its
    /// samples on a worker for the tracks of `tracks`, "guitars", "basses" or
    /// "percussion"; once it has, those tracks play through it and the others
    /// as before. A file that does not open leaves the sound as it was and says
    /// why.
    Q_INVOKABLE void setSfz(const QString& tracks, const QString& file);
    /// The guitars, the basses or the drums play as the other tracks again.
    Q_INVOKABLE void clearSfz(const QString& tracks);
    /// Plays every track through the built-in synthesizer again.
    Q_INVOKABLE void useBuiltinSound();
    /// The General sound alone is the built-in synthesizer again.
    Q_INVOKABLE void clearSoundFont() { setSoundBank(nullptr); }
    /// The tracks play through `bank` from now on, as through a SoundFont
    /// opened from no file: for a bank made in code, as the tests' are.
    void setSoundBank(std::shared_ptr<const ghostnote::audio::SoundBank> bank);
    /// Opens the SoundFont and the SFZ instruments chosen last time, when
    /// rememberSound is on: the included SoundFont when no sound was ever
    /// chosen or the file chosen is gone. The output device chosen last time
    /// is chosen again; it opens on the first play.
    Q_INVOKABLE void restoreSound();
    /// The bank the tracks play through, never null: which sound plays an
    /// instrument, and why, is its to answer (SoundBank::choose()).
    [[nodiscard]] std::shared_ptr<const ghostnote::audio::SoundBank> soundBank() const;
    /// The sound track `track` of the open song plays with: the timbre's
    /// name, the SoundFont preset's or the SFZ instrument's, with its drive's
    /// but on a track with a rig.
    Q_INVOKABLE [[nodiscard]] QString trackSound(int track) const;
    /// Exports the open song as audio into `file` through the sound its
    /// tracks play with now (ScoreDocument::exportAudio()): the SoundFont or
    /// the SFZ instruments chosen, the automatic sounds, or the built-in
    /// synthesizer. While the automatic ones are being read, the export waits
    /// for them, under way already.
    Q_INVOKABLE void exportAudio(const QUrl& file);
    /// The format an audio export in one click writes, as the CLI names it:
    /// wav16, wav24, wav32f, flac16, flac24, mp3 or ogg; the one
    /// exportAudioAs() chose last, wav16 at first. Remembered with the sound
    /// when rememberSound is on.
    [[nodiscard]] QString audioFormat() const { return audioFormat_; }
    /// Chooses `format`; one it does not know leaves the one chosen.
    void setAudioFormat(const QString& format);
    /// Simple first (ADR-0252): exports the whole song as the mixer has it,
    /// through the master's chain, at 48 kHz, in audioFormat(), beside its
    /// file (ScoreDocument::exportFile()), over the one written there before.
    Q_INVOKABLE void exportAudioNow();
    /// In depth (ADR-0252): exports the song into `file` as `choices` say,
    /// each of them left out taking what exportAudioNow() does: "format" (as
    /// audioFormat(), which it chooses), "quality" (0 to 1, MP3 and Ogg),
    /// "range" ("song", "selection", "loop" for the A-B loop, where it is in
    /// the music, or "named" for the saved loop called "loop"), "sampleRate"
    /// (44100, 48000, 88200 or 96000), "stems" (a file a track heard),
    /// "master" (through the master's chain) and "normalise" ("off", "peak"
    /// to "peak" dBFS, or "loudness" to "loudness" LUFS).
    Q_INVOKABLE void exportAudioAs(const QUrl& file, const QVariantMap& choices);

    /// A meter of `point` of the player's mix (ADR-0386), for MeterHub;
    /// none until the device has opened, or when 16 meters read already. It
    /// reads nothing more once playerChanged() says another player plays.
    [[nodiscard]] std::optional<ghostnote::audio::Meter> meter(ghostnote::audio::MeterPoint point);
    /// The identifiers of the effects of the chain at `place` in the
    /// player's song, in order (Player::effectIds()); 0 without a player.
    std::size_t effectIds(const ghostnote::core::ChainPlace& place,
                          std::span<ghostnote::core::EffectId> ids) const noexcept;

    // ---- What the player says of a rig (ADR-0441, section 8) -----------------------
    /// What each rig the song loaded last plays has clipped, at its input and
    /// block by block (Player::rigClips()); empty without a player. Allocates.
    [[nodiscard]] std::vector<ghostnote::audio::RigClips> rigClips() const;
    /// Rig `rig` of `track` counts its clips from 0 again: those of the block
    /// whose identifier is `only` (0 for the rig's input), or all of them with
    /// none (Player::resetRigClips()). Nothing without a player.
    void resetRigClips(std::size_t track, ghostnote::core::RigId rig,
                       std::optional<ghostnote::core::RigBlockId> only = std::nullopt);
    /// The level into each rig, as the probe set it (Player::rigLevels());
    /// empty without a player. Allocates.
    [[nodiscard]] std::vector<ghostnote::audio::RigLevel> rigLevels() const;
    /// Rig `rig` of `track` is timed block by block on the audio thread while
    /// the song plays, or no longer (Player::measureRig()). A new player
    /// (playerChanged()) times nothing until it is asked again.
    void measureRig(std::size_t track, ghostnote::core::RigId rig, bool on);
    /// What each block of that rig took since the last call
    /// (Player::rigCosts()); no frames when it is not timed or not played.
    [[nodiscard]] ghostnote::audio::MeasuredRig rigCosts(std::size_t track,
                                                         ghostnote::core::RigId rig);

    /// A rig heard on a track before it is chosen (ADR-0441, section 4): from
    /// the request on, every song the transport hands the player is the
    /// document's with `rig` on track `track` throughout (core::songWithRig(),
    /// from snapshot slot `snapshot` when it names one), so an edit made
    /// meanwhile is heard in it too. The document knows nothing of it: no
    /// undo step, no mark of change, the song as it was. The request waits
    /// kAuditionDelay for another, which replaces it, so running down a list
    /// of rigs prepares one; the song is then prepared on the worker that
    /// loads songs and published as an edit's is, keeping the place in the
    /// music and what plays (ADR-0112). `rig.id` is the identifier it has on
    /// the track, 0 for the one of the track's first rig. The track is
    /// named by its place: one the song no longer has ends the audition, as
    /// does another song opened, a rig that cannot be put on the track and a
    /// song that cannot be prepared with it (auditionLost()). Knobs of the
    /// track's rigs held by a hand (ScoreDocument::previewRig()) are let go
    /// when it starts, is replaced by another rig or ends, and not held while
    /// it lasts: it sounds as written, except where it is the song's own rig
    /// with other values (a snapshot heard in place, or a knob turned in it):
    /// a knob of that rig is held in the rig the player has, heard at once,
    /// and kept when the audition is asked again with that rig and other
    /// values, until it is let go once the player has the audition asked last.
    /// The speed trainer does not step its passes meanwhile.
    /// A rig of the identifier and the blocks the player keeps for the track is
    /// kept, as for an edit, and given its values while the song is prepared:
    /// they are heard a moment before it is published.
    void auditionRig(int track, ghostnote::core::Rig rig,
                     std::optional<std::uint8_t> snapshot = std::nullopt);
    /// Gives the song's rigs back: at once for a request waiting, else as an
    /// edit is heard. Does nothing when no audition is asked for.
    Q_INVOKABLE void endAudition();
    /// How long a request waits for a newer one.
    static constexpr std::chrono::milliseconds kAuditionDelay{120};
    /// True from a request to its end, including while it waits and while it
    /// is prepared.
    [[nodiscard]] bool auditioning() const { return pendingAudition_ || audition_; }
    /// True once the player plays the audition asked for last.
    [[nodiscard]] bool auditionHeard() const { return audition_ && audition_ == auditionLoaded_; }
    [[nodiscard]] bool dry() const { return dry_; }
    void setDry(bool dry);
    /// Effect `effect` of a channel as the console numbers them (a track from 0,
    /// -1 and -2 the returns, -3 the master) is heard the other way, on or
    /// bypassed, while a hand holds its button; 0 ends it. The song stays as it is.
    Q_INVOKABLE void compare(int channel, int effect);
    /// The track being auditioned, or -1.
    [[nodiscard]] int auditionTrack() const;
    /// What auditionRig() was asked for last and not given up: the track, the
    /// rig and the snapshot slot, while it waits, is prepared or is heard.
    struct AuditionAsked {
        int track = -1;
        ghostnote::core::Rig rig;
        std::optional<std::uint8_t> snapshot;
    };
    [[nodiscard]] std::optional<AuditionAsked> auditionAsked() const;
    /// Why track `track` cannot be listened to at the caret (listenToAudition()),
    /// empty when it can: it plays no note in the caret's measure and the
    /// three after it, or there is no song or caret.
    Q_INVOKABLE [[nodiscard]] QString listenProblem(int track) const;
    /// The Listen of ADR-0441: with the song stopped, plays the caret's
    /// measure and the three after it through the audition, then stops and
    /// puts the transport back where it was. False, doing nothing, while the
    /// song plays, with no audition or when listenProblem() says why not.
    Q_INVOKABLE bool listenToAudition();
    /// True while that plays.
    [[nodiscard]] bool listening() const { return listen_.has_value(); }
    /// How long a song is shown before it is made ready for its first Play
    /// (ADR-0520), for tests that do not wait or do without it.
    void setAheadDelay(std::chrono::milliseconds delay) { aheadTimer_.setInterval(delay); }
    /// What the song's preparation lane did, for tests and measures.
    [[nodiscard]] ghostnote::app::LaneWork preparationWork() const { return preparing_.work(); }

    Q_INVOKABLE void playTestTone(double frequencyHz = 440.0, double seconds = 1.5);
    /// Plays a brief audition tone for `midiKey` (`0..127`) when stopped
    /// without altering the test-tone `playing` state or timer.
    Q_INVOKABLE void auditionMidi(int midiKey);
    /// Plays a drum of the caret's track, when stopped: the stroke `id`, or that
    /// key of its kit with `ofKit`.
    Q_INVOKABLE void auditionDrum(int id, bool ofKit = false);
    /// A fader of the microphones of the caret's kit moves: playback hears it at
    /// once. The song keeps it with PercussionEditor::mixMicrophone().
    Q_INVOKABLE void previewMicrophone(int controller, int level);
    /// Plays one note as the caret's track sounds (notePhrase()), at half its
    /// strength when `soft`, unless the song plays.
    Q_INVOKABLE void auditionNote(int midi, int string, int fret, bool rings, bool soft);
    /// Whether a track being set up is about to be heard, or is.
    [[nodiscard]] bool instrumentAuditioning() const noexcept { return instrumentAuditioning_; }
    /// Whether it sounds already.
    [[nodiscard]] bool instrumentSounding() const noexcept { return instrumentSounding_; }
    /// Plays the sample of `draft` (trackPhrase()) with the sounds in use, from
    /// the start each time, while the song is stopped (ADR-0485).
    Q_INVOKABLE void auditionTrack(ghostnote::app::TrackDraft* draft);
    /// The same for track `track` of the song, in its playing style and tuning.
    Q_INVOKABLE void auditionSongTrack(int track);
    /// Ends it, or what it waits for.
    Q_INVOKABLE void stopInstrumentAudition();
    /// Reports whether the active sound banks have a dedicated sound for
    /// (`kind`, `midiProgram`) or fall back / miss samples, without blocking.
    /// "takes" is whether a sampled instrument plays it, which can vary the
    /// takes of a repeated note (ADR-0495).
    Q_INVOKABLE [[nodiscard]] QVariantMap instrumentSoundStatus(const QString& kind,
                                                                int midiProgram) const;
    /// Whether track `track` of the song has two sides to hear, by its sound or
    /// by its rig (audio::soundsInStereo()); false while the sounds load.
    Q_INVOKABLE [[nodiscard]] bool trackInStereo(int track) const;
    /// Plays `phrase` once with the sound bank in use, while the song is
    /// stopped (ADR-0478): rendered on a worker, then handed to the player. One
    /// asked for meanwhile takes its place. Opens the device when it is not.
    void playPhrase(ghostnote::app::Phrase phrase);

signals:
    void documentChanged();
    void recordingControllerChanged();
    void playingSongChanged();
    void positionChanged();
    /// An audition was asked for, took effect, was heard or ended.
    void auditionChanged();
    void dryChanged();
    /// The audition ended by itself, and `why`.
    void auditionLost(const QString& why);
    void instrumentAuditionChanged();
    void listeningChanged();
    void playingChanged();
    void deviceDescriptionChanged();
    void outputDeviceChanged();
    void outputDevicesChanged();
    void openingDeviceChanged();
    void errorMessageChanged();
    void countInChanged();
    void clickVolumeChanged();
    void hearEntriesChanged();
    void countingInChanged();
    void loopChanged();
    void passageChanged();
    void trainerChanged();
    void trainerPassChanged();
    void autoGpChanged();
    void soundFontChanged();
    void sfzChanged();
    void drumKeysChanged();
    void drumMicrophonesChanged();
    void loadingSoundFontChanged();
    void loadingProgressChanged();
    void masterVolumeChanged();
    void rememberSoundChanged();
    void audioFormatChanged();
    /// Another player plays (the first, or one made at the device's new
    /// rate): meters of the one before read nothing more.
    void playerChanged();

private:
    /// A rig on a track: what an audition is asked for.
    struct Audition {
        std::size_t track = 0;
        ghostnote::core::Rig rig;
        std::optional<std::uint8_t> snapshot;
    };
    void deviceOpened(const QString& error);
    void deviceDisconnected();
    void makePlayer();
    void prepareAhead();
    void loadSong();
    void loadSequence();
    void publishSequence(const std::shared_ptr<const ghostnote::audio::Sequence>& sequence,
                         ghostnote::audio::PreparedSong prepared,
                         const std::shared_ptr<const Audition>& audition);
    void playLoaded();
    void songEdited();
    /// Seconds of the document's sequence as seconds of what plays, and back:
    /// position_ and the loop count in what plays.
    [[nodiscard]] double toPlaying(double seconds) const;
    [[nodiscard]] double toDocument(double seconds) const;
    void goTo(double seconds); ///< seek(), in seconds of what plays
    [[nodiscard]] bool takeEffects(ghostnote::audio::Player& player, bool always);
    void previewMix();
    void previewEffect();
    void previewRig();
    /// Tells the timings what they need of the transport: the song, the
    /// device's rate and whether something plays or is about to.
    void followTimings();
    /// Gives the players the timings as they are now.
    void handTimings();
    /// What the player is to play for `song`: `song` itself, or its audition's
    /// song (core::songWithRig()), without its effects while `dry_`
    /// (core::songWithoutEffects()) or with one the other way while `compared_`;
    /// both kept for the last two songs asked about. Null, ending the audition,
    /// when it cannot be had.
    [[nodiscard]] std::shared_ptr<const ghostnote::core::Song>
    heardSong(const std::shared_ptr<const ghostnote::core::Song>& song,
              const std::shared_ptr<const Audition>& audition);
    [[nodiscard]] std::shared_ptr<const ghostnote::core::Song>
    auditionedSong(const std::shared_ptr<const ghostnote::core::Song>& song,
                   const std::shared_ptr<const Audition>& audition);
    void applyAudition();
    /// The song a knob of the audited track is held in, where the player's rig
    /// for it is the audition's: null unless the audition is loaded, `knob`
    /// is a knob of its rig, and that rig is the song's own with other values.
    [[nodiscard]] std::shared_ptr<const ghostnote::core::Song>
    auditionHoldSong(const ghostnote::audio::RigKnob& knob);
    /// Ends the audition and the one waiting; `why` is told when it is not
    /// the caller's doing. Plays the songs again as written, with `reload`.
    void dropAudition(const QString& why = {}, bool reload = true);
    void releaseKnobsOf(std::size_t track);
    /// Whether a Listen waits for the audition's song to be played.
    [[nodiscard]] bool waitingForAudition() const {
        return listen_ && !listen_->started && audition_ != auditionLoaded_;
    }
    void endListening(bool restore);
    /// Lets go of the rigs' knobs in lettingGo_, once playback has the song
    /// as edited, or at once with `now`.
    void letRigsGo(bool now = false);
    void soloEffect();
    void setPlaying(bool playing);
    void setErrorMessage(const QString& message);
    void pollPlayback();
    void pollInstrumentAudition();
    /// playPhrase()'s work. Whether it will be heard, unless something fails.
    bool startPhrase(ghostnote::app::Phrase phrase);
    /// Plays the sample of `track`, which stopInstrumentAudition() ends.
    void auditionPhrase(const ghostnote::core::Track& track);
    void pollTransport();
    void tidyRetired();
    void followDeviceRate();
    void carryLoop(const ghostnote::audio::Sequence& from, const ghostnote::audio::Sequence& to);
    void applyLoop();
    void loopPassage();
    void changeTrainer(ghostnote::audio::SpeedTrainer trainer);
    void startTraining();
    void followTrainer();
    void makeTrainerSession();
    [[nodiscard]] ghostnote::audio::TrainerSession::Source trainerSource() const;
    void followPass(const ghostnote::audio::TrainerSession::Pass& pass);
    void dropNextPass();
    void setTrainerPass(int pass);

    enum class Loop : std::uint8_t { None, Marked, Looping, Passage };

    // A sound the tracks can play through: the SoundFont, or an SFZ
    // instrument, with the file it came from.
    template <typename Bank>
    struct SoundPart {
        using Opened = std::expected<ghostnote::app::OpenedSound<Bank>, std::string>;

        std::shared_ptr<const Bank> bank{};                       // null for none
        std::weak_ptr<const ghostnote::audio::SfzBank> sampled{}; // OpenedSound::sampled
        std::size_t unread = 0; ///< samples of an SFZ instrument told that cannot be read
        QString file{};
        QString asked{};                               ///< the file being opened
        ghostnote::app::StoppableLane<Opened> opening; // the last file asked for wins

        explicit SoundPart(AudioController* owner)
            : opening(owner, [owner] { owner->tellLoading(); }) {}
    };
    using SfzPart = SoundPart<ghostnote::audio::SfzBank>;
    SfzPart* sfzPart(const QString& tracks);
    void tellLoading();
    [[nodiscard]] QString beingLoaded() const;
    void followLoading();
    void purgeSamples();
    template <typename Bank>
    void openSoundPart(SoundPart<Bank>& part, const QString& file);
    template <typename Bank>
    void useSoundPart(SoundPart<Bank>& part, std::type_identity_t<std::shared_ptr<const Bank>> bank,
                      const QString& file);
    template <typename Bank>
    bool setSoundPart(SoundPart<Bank>& part, std::type_identity_t<std::shared_ptr<const Bank>> bank,
                      const QString& file);
    [[nodiscard]] std::shared_ptr<const ghostnote::audio::SoundBank> chosenBank() const;
    using GpResolver = std::function<ghostnote::audio::GpResolution(
        const ghostnote::core::Song&, const std::shared_ptr<const std::atomic<bool>>&)>;
    [[nodiscard]] GpResolver gpResolver() const;
    void keepGpSounds(const ghostnote::audio::GpResolution& result);
    void retryGpSounds();
    void useSoundBank();
    void recordingAttachmentChanged();
    void recordingSyncPointsChanged();
    void recordingSettingsChanged();
    void clearActiveRecording();
    void attachRecordingToPlayer(ghostnote::audio::Player* target);
    [[nodiscard]] ghostnote::audio::RecordingSyncMap buildRecordingSyncMap() const;
    void applyRecordingExportChoice(ghostnote::audio::ExportRequest& request) const;
    void startExport(const QUrl& file, ghostnote::audio::ExportRequest request);

    QPointer<ghostnote::app::ScoreDocument> document_;
    QPointer<ghostnote::app::RecordingController> recordingController_;
    ghostnote::app::OutputDeviceSession device_;
    std::unique_ptr<ghostnote::app::RigTimings> timings_;
    bool playWhenOpen_ = false; // start playback once the device opens
    std::unique_ptr<ghostnote::audio::Player> player_;
    QTimer aheadTimer_;           // until the song shown is prepared for its first Play
    bool ahead_ = false;          // player_ was made before the device opened, and waits for it
    double likelyRate_ = 48000.0; // the last device's, in Hz
    /// Songs prepared for player_ on a worker: only the newest is published
    /// (ADR-0112).
    ghostnote::app::JobLane<std::shared_ptr<ghostnote::audio::PreparedSong>> preparing_{
        this, [this] { tellLoading(); }};
    bool playWhenLoaded_ = false; // start playback once player_ has the document's song
    /// A player made at the device's new rate, its song prepared on a worker
    /// before it takes over from player_.
    std::unique_ptr<ghostnote::audio::Player> next_;
    ghostnote::app::JobLane<std::shared_ptr<ghostnote::audio::PreparedSong>> switching_{this};
    std::shared_ptr<const ghostnote::audio::Sequence> loaded_; // what player_ plays
    /// The song whose chains, rigs and sends were last handed to player_
    /// (takeEffects()), to hand them again only when the song now hears
    /// otherwise (core::sameHeard()). Shared with the document, whose song
    /// it is, and replaced by each song found alike.
    std::shared_ptr<const ghostnote::core::Song> handedEffects_;
    /// The knobs of rigs let go (ScoreDocument::previewRig()) that playback
    /// still holds until it has the edit they ended in.
    std::vector<ghostnote::audio::RigKnob> lettingGo_;
    /// The knobs of rigs a hand holds (ScoreDocument::previewRig()), so that an
    /// audition can let go of its track's.
    std::vector<ghostnote::audio::RigKnob> heldKnobs_;
    /// A rig heard on a track (auditionRig()): what was asked for last, while
    /// it waits for a newer request; what is asked of the songs now; and what
    /// the song the player plays was made with. The last two change only in
    /// applyAudition() and dropAudition(), which ask for the song again, so
    /// that the lane that prepares songs, which publishes only the newest,
    /// orders every load: audition, edit, other song or device alike.
    std::shared_ptr<const Audition> pendingAudition_;
    std::shared_ptr<const Audition> audition_;
    std::shared_ptr<const Audition> auditionLoaded_;
    QTimer auditionTimer_;
    /// The songs with an audition's rig, for the last two songs asked about.
    struct Auditioned {
        std::shared_ptr<const ghostnote::core::Song> from;
        std::shared_ptr<const Audition> by;
        std::shared_ptr<const ghostnote::core::Song> song;
    };
    std::array<Auditioned, 2> auditioned_;
    std::size_t auditionedNext_ = 0;
    /// `song` as `dry_` and `compared_` have it heard.
    [[nodiscard]] ghostnote::core::Song comparedSong(const ghostnote::core::Song& song) const;
    /// What is heard of the same song is another: `sends`, its sends too.
    void hearAgain(bool sends);
    bool dry_ = false;
    std::optional<ghostnote::core::ChainEffectAddress> compared_;
    /// The songs so compared, for the last two songs asked about.
    struct Dried {
        std::shared_ptr<const ghostnote::core::Song> from;
        std::shared_ptr<const ghostnote::core::Song> song;
    };
    std::array<Dried, 2> dried_;
    std::size_t driedNext_ = 0;
    /// The song a knob held while the audition plays is looked up in
    /// (auditionHoldSong()): for the song and the audition loaded, with
    /// whether the audition's rig is the song's with other values.
    struct HoldSong {
        std::shared_ptr<const ghostnote::core::Song> from;
        std::shared_ptr<const Audition> by;
        std::shared_ptr<const ghostnote::core::Song> song;
        bool values = false;
    };
    HoldSong holdSong_;
    /// Plays the caret's beat, just written, when hearEntries is on.
    void hearEntry();
    void applyClickVolume(ghostnote::audio::Player& player) const;

    /// The Listen under way: the seconds it plays from and to, where the
    /// transport was before it, and whether it plays yet.
    struct Listen {
        double from = 0.0;
        double to = 0.0;
        double before = 0.0;
        bool started = false;
    };
    std::optional<Listen> listen_;
    std::shared_ptr<const ghostnote::audio::Sequence> placed_; // what position_ counts in
    QTimer pollTimer_;
    QTimer transportTimer_;
    QTimer tidyTimer_;
    bool mayHaveRetired_ = false;
    bool playing_ = false;
    bool pendingTestTone_ = false;
    int pendingDrum_ = -1;
    QVariantList drumKeys_;
    QVariantList drumMicrophones_;
    bool instrumentAuditioning_ = false;
    bool instrumentSounding_ = false;
    QTimer instrumentAuditionTimer_;
    std::optional<ghostnote::app::Phrase> pendingPhrase_; // until the device opens
    ghostnote::app::JobLane<std::shared_ptr<std::vector<float>>> phrases_{this};
    bool playingSong_ = false;
    double position_ = 0.0;
    int countInMeasures_ = 0;
    int countInChosen_ = 1; // what countIn turns on
    int clickVolume_ = kClickVolume;
    bool hearEntries_ = false;
    bool countingIn_ = false;
    double masterVolume_ = 1.0;
    Loop loop_ = Loop::None;
    double loopFrom_ = 0.0;
    double loopTo_ = 0.0;
    QVariantList passage_;    ///< in the document's sequence, not in loaded_
    bool passageNew_ = false; ///< playback has not been moved since it was selected
    ghostnote::audio::SpeedTrainer trainer_{.from = 60, .to = 100, .step = 5, .every = 1};
    bool training_ = false;
    int trainerPass_ = 0;
    /// The trainer's schedule and handover on the player (ADR-0404): the
    /// next pass's song is made on a worker, handed to the player for when
    /// playback goes back to A, and followed once the player takes it.
    std::optional<ghostnote::audio::TrainerSession> session_;
    ghostnote::app::JobLane<std::shared_ptr<ghostnote::audio::TrainerSession::MadePass>>
        nextPassLane_{this};
    /// What the tracks play through, every sound as loud (ADR-0506); never null.
    std::shared_ptr<const ghostnote::audio::SoundBank> bank_;
    /// Reads the instruments of the parts and of the Guitar Pro sounds, one
    /// that several play once (ADR-0481).
    std::shared_ptr<ghostnote::audio::BankLoader> loader_;
    SoundPart<ghostnote::audio::SoundBank> soundFont_{this};
    SfzPart guitars_{this};
    SfzPart basses_{this};
    SfzPart drums_{this};
    QString includedSoundFont_;
    QString includedGuitarSfz_;
    bool loading_ = false; // a sound of the parts, or of Guitar Pro, opening
    QTimer loadingTimer_;  // while something is read
    QElapsedTimer loadingSince_;
    QString loadingText_;
    double loadingProgress_ = -1.0;
    /// The instruments opened anew without the samples of a song closed.
    ghostnote::app::StoppableLane<std::vector<std::shared_ptr<const ghostnote::audio::SfzBank>>>
        purging_{this};
    QTimer purgeTimer_;
    bool purgeDue_ = false; // once playback stops
    bool autoGp_ = false;
    ghostnote::app::StoppableLane<std::shared_ptr<const ghostnote::audio::GpResolution>> gpLane_{
        this, [this] { tellLoading(); }};
    QString gpReport_;
    std::shared_ptr<const ghostnote::audio::SoundBank> gpBank_;
    /// What was in memory when one of the song's sounds did not fit beside it
    /// (GpResolution::crowdedBy): the song before's, still played or being let
    /// go. They are read again once any of it is gone.
    std::vector<std::weak_ptr<const void>> gpCrowdedBy_;
    std::optional<std::vector<std::filesystem::path>> gpFolders_; // setGpLibrary()'s
    /// The songs open whose Guitar Pro sounds the loader keeps, so that going
    /// back to one decodes nothing. Theirs go when the song is closed, which
    /// `gpKeeper_` hears of whichever song plays.
    std::vector<const QObject*> gpKeptFor_;
    QObject gpKeeper_;
    bool rememberSound_ = false;
    QString audioFormat_ = QStringLiteral("wav16");
    QString errorMessage_;
    std::shared_ptr<ghostnote::audio::RecordingStream> activeRecordingStream_;
    QString activeRecordingPath_;
    std::shared_ptr<std::atomic<std::uint64_t>> recordingGenerationToken_;
    std::uint64_t recordingGeneration_ = 0;
    bool recordingErrorReported_ = false;
    struct RecordingOpenResult;
    ghostnote::app::JobLane<std::shared_ptr<RecordingOpenResult>> recordingLane_{this};
};
