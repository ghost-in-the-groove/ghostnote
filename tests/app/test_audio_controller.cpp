// SPDX-License-Identifier: AGPL-3.0-or-later
// The transport (ADR-0019, ADR-0122) through a device of the tests' own: it
// opens on a worker when told to, fails when told to, changes its rate, and
// plays the source as the audio thread would, a number of seconds at a time.
// Paused on a song to edit, it keeps its place in the music, and the A-B
// loop's, through practice (ADR-0024) and edits.
#include <ghostnote/audio/audio_files.hpp>
#include <ghostnote/audio/audio_source.hpp>
#include <ghostnote/audio/block_timer.hpp>
#include <ghostnote/audio/input_level.hpp>
#include <ghostnote/audio/loudness.hpp>
#include <ghostnote/audio/offline_renderer.hpp>
#include <ghostnote/audio/output_device.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/builtin_cabinets.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include "audio_controller.hpp"
#include "effect_chain_editor.hpp"
#include "rig_costs.hpp"
#include "rig_editor.hpp"
#include "rig_load.hpp"
#include "rig_timings.hpp"
#include "score_document.hpp"
#include "settle.hpp"
#include "songs_to_edit.hpp"
#include "start_times.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QSettings>
#include <QStringList>
#include <QTemporaryDir>
#include <QThread>
#include <QThreadPool>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <QtConcurrent/QtConcurrentRun>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <catch2/generators/catch_generators_range.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace {

using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::kSongsToEdit;
using ghostnote::app::testing::settle;
using ghostnote::app::testing::SongToEdit;
using ghostnote::audio::OutputDeviceChoice;
using ghostnote::audio::OutputDeviceInfo;

// Long enough for an export while every other core runs a test too.
// Lets the interface thread run for `ms` milliseconds.
void pump(int ms) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < ms) {
        QCoreApplication::processEvents();
    }
}

class FakeDevice final : public ghostnote::audio::OutputDevice {
public:
    // ---- What the test sets -------------------------------------------------
    /// open() waits while this is true, as a device that is slow to wake up.
    std::atomic<bool> holdOpen{false};
    /// open() fails with this error when it is not empty.
    std::string failWith;
    /// The rate each device opens at, by name; 48 kHz for any other.
    std::vector<std::pair<std::string, double>> rates;
    std::vector<OutputDeviceInfo> outputs;

    // ---- What the test reads ------------------------------------------------
    std::vector<OutputDeviceChoice> opened() const {
        const std::scoped_lock lock(mutex_);
        return opened_;
    }
    [[nodiscard]] int tones() const { return tones_.load(); }
    [[nodiscard]] double lastToneHz() const { return lastToneHz_.load(); }
    [[nodiscard]] double lastToneSeconds() const { return lastToneSeconds_.load(); }
    [[nodiscard]] int listings() const { return listings_.load(); }
    [[nodiscard]] bool hasSource() const { return source_ != nullptr; }
    [[nodiscard]] const ghostnote::audio::AudioSource* source() const { return source_; }

    /// The device restarts at another rate, as when headphones are plugged in.
    void restartAt(double rate) { rate_.store(rate); }

    /// Plays `seconds` of the source, in blocks, as the audio thread would,
    /// and returns the loudest sample of its left channel.
    float play(double seconds) {
        if (source_ == nullptr) {
            return 0.0f;
        }
        auto frames = static_cast<std::size_t>(std::lround(seconds * rate_.load()));
        std::vector<float> left(256);
        std::vector<float> right(256);
        float peak = 0.0f;
        while (frames > 0) {
            const std::size_t count = std::min(frames, left.size());
            const auto started = std::chrono::steady_clock::now();
            source_->render(std::span(left.data(), count), std::span(right.data(), count));
            if (source_->wasActive()) {
                const auto elapsed = std::chrono::steady_clock::now() - started;
                timing_.record(std::chrono::duration_cast<std::chrono::nanoseconds>(elapsed),
                               rate_.load(), count);
            }
            for (const float sample : std::span(left).first(count)) {
                peak = std::max(peak, std::abs(sample));
            }
            frames -= count;
        }
        return peak;
    }

    // ---- OutputDevice -------------------------------------------------------
    std::expected<void, std::string> open(const OutputDeviceChoice& device) override {
        while (holdOpen.load()) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        {
            const std::scoped_lock lock(mutex_);
            opened_.push_back(device);
        }
        if (!failWith.empty()) {
            open_ = false;
            return std::unexpected(failWith);
        }
        double rate = 48000.0;
        for (const auto& [name, at] : rates) {
            if (name == device.name) {
                rate = at;
            }
        }
        rate_.store(rate);
        timing_.setFormat(rate, 256);
        name_ = device.isDefault() ? std::string("Default") : device.name;
        open_ = true;
        return {};
    }
    std::vector<OutputDeviceInfo> outputDevices() override {
        ++listings_;
        return outputs;
    }
    [[nodiscard]] std::string deviceDescription() const override {
        return open_ ? "Fake / " + name_ : std::string();
    }
    [[nodiscard]] double sampleRate() const override { return open_ ? rate_.load() : 0.0; }
    void setSource(ghostnote::audio::AudioSource* source) override { source_ = source; }
    void playTone(double frequencyHz, double seconds) noexcept override {
        lastToneHz_.store(frequencyHz);
        lastToneSeconds_.store(seconds);
        ++tones_;
    }
    void stop() noexcept override {}
    [[nodiscard]] bool isPlaying() const noexcept override { return false; }
    [[nodiscard]] ghostnote::audio::BlockTiming blockTiming() const override {
        return timing_.snapshot();
    }
    void resetBlockTiming() noexcept override {
        timing_.reset();
        if (open_) {
            timing_.setFormat(rate_.load(), 256);
        }
    }

private:
    mutable std::mutex mutex_;
    std::vector<OutputDeviceChoice> opened_;
    std::atomic<double> rate_{48000.0};
    std::atomic<int> tones_{0};
    std::atomic<double> lastToneHz_{0.0};
    std::atomic<double> lastToneSeconds_{0.0};
    std::atomic<int> listings_{0};
    std::string name_;
    bool open_ = false;
    ghostnote::audio::AudioSource* source_ = nullptr;
    ghostnote::audio::BlockTimer timing_;
};

// The sounds a bank makes for a track: the one that plays, then one that is
// measured and let go (ADR-0506).
constexpr int kMadeForATrack = 2;

// The built-in synthesizer, made to wait while `hold` is true (up to a few
// seconds), as a large SoundFont's sounds wait while their samples are read.
// It says whether a sound was ever made on the interface thread.
class SlowBank final : public ghostnote::audio::SoundBank {
public:
    std::atomic<bool> hold{false};

    [[nodiscard]] int made() const { return made_.load(); }
    [[nodiscard]] bool madeOnInterfaceThread() const { return onInterfaceThread_.load(); }

    [[nodiscard]] std::unique_ptr<ghostnote::audio::TrackSound>
    make(const ghostnote::core::Instrument& instrument, double sampleRate,
         bool driven) const override {
        if (QThread::currentThread() == QCoreApplication::instance()->thread()) {
            onInterfaceThread_ = true;
        }
        QElapsedTimer clock;
        clock.start();
        while (hold.load() && clock.elapsed() < 3000) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        ++made_;
        return ghostnote::audio::builtinBank()->make(instrument, sampleRate, driven);
    }
    [[nodiscard]] ghostnote::audio::SoundChoice
    choose(const ghostnote::core::Instrument& instrument) const override {
        return {.name = ghostnote::audio::builtinBank()->choose(instrument).name,
                .sources = {this}};
    }

private:
    mutable std::atomic<int> made_{0};
    mutable std::atomic<bool> onInterfaceThread_{false};
};

// A new song of rests, and a transport playing it through `device`.
struct Rig {
    std::unique_ptr<FakeDevice> made = std::make_unique<FakeDevice>();
    FakeDevice& device = *made;
    ghostnote::app::ScoreDocument score;
    AudioController audio;

    // The transport makes its device once, the first time it needs one.
    Rig() : audio([this] { return std::move(made); }) {
        // Only the tests about it have the song made ready before its first Play.
        audio.setAheadDelay(std::chrono::hours(1));
        score.newSong(QStringLiteral("electric-guitar"));
        audio.setDocument(&score);
    }

    bool deviceSettled() {
        return settle([this] { return !audio.openingDevice(); });
    }
    // Types a fret at the caret of the song laid out last and waits for the
    // edit to be sequenced. A track with nothing to play has no sound to make,
    // so a song of rests gets a note where a test is about making its sounds.
    bool typeANote() {
        if (!settle([this] { return !score.busy() && score.sequence() != nullptr; })) {
            return false;
        }
        const auto before = score.sequence();
        score.typeDigit(5);
        return settle([this, &before] {
            return !score.busy() && score.sequence() != before &&
                   !score.sequence()->trackEvents(0).empty();
        });
    }
    // The device is open and the song's sounds are made: the song plays.
    bool startsPlaying() {
        return deviceSettled() && settle([this] { return audio.playingSong(); });
    }
    // A player made at the device's new rate has taken over from `before`.
    bool switchedFrom(const ghostnote::audio::AudioSource* before) {
        return settle([this, before] { return device.source() != before; });
    }
    bool reaches(double seconds) {
        return settle([this, seconds] { return std::abs(audio.position() - seconds) < 0.02; });
    }
    // Plays `seconds` a twentieth of a second at a time, the transport
    // following between blocks as it does in real time.
    void playAlong(double seconds) {
        for (double left = seconds; left > 1e-9; left -= 0.05) {
            device.play(std::min(left, 0.05));
            pump(15);
        }
    }
};

// A song to edit and a transport on it, paused: its device stays closed.
struct Paused {
    SongToEdit song;
    AudioController audio;

    explicit Paused(const char* source)
        : song(source), audio([] { return std::make_unique<FakeDevice>(); }) {
        audio.setDocument(&song.score);
    }

    // Waits for playback to be given a sequence other than `before`, built
    // without a relayout.
    [[nodiscard]] bool
    sequencedAfter(const std::shared_ptr<const ghostnote::audio::Sequence>& before) {
        const std::uint64_t layouts = song.score.layoutWork().asked;
        return settle([this, &before] {
                   return song.score.sequence() != before && !song.score.busy();
               }) &&
               song.score.layoutWork().asked == layouts;
    }
};

// A rig of one utility block whose gain is `gain` dB: -48 closes the sound,
// 0 lets it through. Its identifier is the track's first rig's.
ghostnote::core::Rig gainRig(const char* name, double gain) {
    namespace core = ghostnote::core;
    core::Rig rig;
    rig.name = name;
    core::RigBlock block;
    block.id = 1;
    block.effect = core::Effect::of(core::EffectKind::Utility);
    block.effect.values[core::UtilityParameter::kGain] = gain;
    rig.blocks.push_back(std::move(block));
    rig.nextBlock = 2;
    return rig;
}

// The one thread of the global pool is busy: a job asked of a lane waits to
// start, as when a worker is slow, until let() (or the end of the scope).
class PoolHeld {
public:
    PoolHeld() : pool_(QThreadPool::globalInstance()), was_(pool_->maxThreadCount()) {
        pool_->setMaxThreadCount(1);
        job_ = QtConcurrent::run(pool_, [this] {
            running_ = true;
            while (!release_.load()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        });
        QElapsedTimer clock;
        clock.start();
        while (!running_.load() && clock.elapsed() < 5000) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    PoolHeld(const PoolHeld&) = delete;
    PoolHeld& operator=(const PoolHeld&) = delete;
    ~PoolHeld() { let(); }
    void let() {
        release_ = true;
        job_.waitForFinished();
        pool_->setMaxThreadCount(was_);
    }

private:
    QThreadPool* pool_;
    int was_;
    std::atomic<bool> running_{false};
    std::atomic<bool> release_{false};
    QFuture<void> job_;
};

bool samePlace(double a, double b) {
    return std::abs(a - b) < 1e-6;
}

} // namespace

TEST_CASE("transport: Play opens the device on a worker and starts once it is open") {
    Rig rig;
    rig.device.holdOpen = true;
    rig.audio.togglePlayback();
    CHECK(rig.audio.openingDevice());
    CHECK_FALSE(rig.audio.playingSong());

    rig.device.holdOpen = false;
    REQUIRE(rig.startsPlaying());
    CHECK(rig.device.hasSource());
    CHECK(rig.audio.deviceDescription() == QStringLiteral("Fake / Default"));
    CHECK(rig.device.opened() == std::vector<OutputDeviceChoice>{{}});

    rig.device.play(1.0);
    CHECK(rig.reaches(1.0));
}

TEST_CASE("transport: the first Play makes the song's sounds on a worker, then plays") {
    Rig rig;
    REQUIRE(rig.typeANote());
    const auto bank = std::make_shared<SlowBank>();
    rig.audio.setSoundBank(bank);
    bank->hold = true;
    rig.audio.togglePlayback();
    REQUIRE(rig.deviceSettled());
    // The device is open and the sounds are still being made: the interface
    // goes on meanwhile, and the transport waits for them.
    CHECK_FALSE(rig.audio.playingSong());
    rig.audio.seek(1.0);
    CHECK(rig.audio.position() == Catch::Approx(1.0));

    bank->hold = false;
    REQUIRE(settle([&rig] { return rig.audio.playingSong(); }));
    CHECK(bank->made() == kMadeForATrack);
    CHECK_FALSE(bank->madeOnInterfaceThread());
    CHECK(rig.device.hasSource());
    // From where the transport was moved meanwhile.
    rig.device.play(0.5);
    CHECK(rig.reaches(1.5));
}

// The song's sounds are made before anything asks for them.
bool preparedAhead(const std::shared_ptr<SlowBank>& bank) {
    return settle([&bank] { return bank->made() == kMadeForATrack; });
}

TEST_CASE("transport: a song shown is made ready for its first Play, its device closed") {
    Rig rig;
    REQUIRE(rig.typeANote());
    const auto bank = std::make_shared<SlowBank>();
    rig.audio.setSoundBank(bank);
    rig.audio.setAheadDelay(std::chrono::milliseconds(0));
    REQUIRE(preparedAhead(bank));
    CHECK_FALSE(bank->madeOnInterfaceThread());
    REQUIRE(settle([&rig] { return rig.audio.preparationWork().run == 1; }));
    pump(50);
    // The interface goes on as before, with the player waiting.
    rig.audio.seek(1.0);
    CHECK(rig.audio.position() == Catch::Approx(1.0));

    SECTION("Play makes nothing more and starts from where the transport was put") {
        rig.audio.togglePlayback();
        REQUIRE(rig.startsPlaying());
        CHECK(rig.audio.preparationWork().run == 1);
        CHECK(rig.device.opened().size() == 1);
        rig.device.play(0.5);
        CHECK(rig.reaches(1.5));
        rig.audio.seek(0.0);
        CHECK(rig.device.play(0.1) > 0.01f);
    }
    SECTION("a second Play while the device opens takes the first back") {
        rig.device.holdOpen = true;
        rig.audio.togglePlayback();
        rig.audio.togglePlayback();
        rig.device.holdOpen = false;
        REQUIRE(rig.deviceSettled());
        CHECK_FALSE(rig.audio.playingSong());
    }
    SECTION("a device at another rate gets a player of its own, at the same place") {
        rig.device.rates = {{"", 44100.0}};
        rig.audio.togglePlayback();
        REQUIRE(rig.startsPlaying());
        CHECK(bank->made() > kMadeForATrack);
        rig.device.play(0.5);
        CHECK(rig.reaches(1.5));
    }
    SECTION("an edit is made ready too, with the sounds there are") {
        rig.score.typeDigit(7);
        REQUIRE(settle([&rig] { return rig.audio.preparationWork().run == 2; }, 5000));
        rig.audio.togglePlayback();
        REQUIRE(rig.startsPlaying());
        CHECK(bank->made() == kMadeForATrack);
    }
    CHECK_FALSE(bank->madeOnInterfaceThread());
}

// The settings of the application, kept in a folder of the test's own.
struct OwnSettings {
    QTemporaryDir dir;

    OwnSettings() {
        QCoreApplication::setOrganizationName(QStringLiteral("Ghostnote test"));
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, dir.path());
    }
    OwnSettings(const OwnSettings&) = delete;
    OwnSettings& operator=(const OwnSettings&) = delete;
    ~OwnSettings() {
        QSettings::setDefaultFormat(QSettings::NativeFormat);
        QCoreApplication::setOrganizationName({});
    }
};

TEST_CASE("transport: the next start makes the song ready at the rate of the last device") {
    const OwnSettings own;
    REQUIRE(own.dir.isValid());
    {
        Rig rig;
        rig.audio.setProperty("rememberSound", true);
        rig.device.rates = {{"", 44100.0}};
        rig.audio.togglePlayback();
        REQUIRE(rig.startsPlaying());
    }
    Rig rig;
    rig.audio.setProperty("rememberSound", true);
    rig.audio.restoreSound();
    REQUIRE(rig.typeANote());
    const auto bank = std::make_shared<SlowBank>();
    rig.audio.setSoundBank(bank);
    rig.audio.setAheadDelay(std::chrono::milliseconds(0));
    REQUIRE(preparedAhead(bank));
    rig.device.rates = {{"", 44100.0}};
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    CHECK(bank->made() == kMadeForATrack);
}

TEST_CASE("transport: a track with nothing to play gets its sound with its first note") {
    // A new song is all rests: its track has no sound to make, so Play starts
    // at once, silent. The first note typed makes the track's sound, on a
    // worker, and is heard.
    Rig rig;
    const auto bank = std::make_shared<SlowBank>();
    rig.audio.setSoundBank(bank);
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    CHECK(rig.device.play(0.1) == 0.0f);
    CHECK(bank->made() == 0);

    rig.score.typeDigit(5);
    REQUIRE(settle([&rig] {
        rig.audio.seek(0.0);
        return rig.device.play(0.1) > 0.01f;
    }));
    CHECK(bank->made() == kMadeForATrack);
    CHECK_FALSE(bank->madeOnInterfaceThread());
}

TEST_CASE("transport: an audio export plays the tracks through the sound chosen, on a worker") {
    // The SoundFont or SFZ instruments the tracks play with now: the export
    // makes the sounds of its own, on the export queue's worker.
    Rig rig;
    REQUIRE(rig.typeANote());
    const auto bank = std::make_shared<SlowBank>();
    rig.audio.setSoundBank(bank);
    pump(100);
    const int before = bank->made();
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    std::optional<bool> written;
    const auto onFinished =
        QObject::connect(&rig.score, &ScoreDocument::exportFinished,
                         [&written](const QUrl& /*file*/, bool ok) { written = ok; });
    rig.audio.exportAudio(QUrl::fromLocalFile(folder.filePath(QStringLiteral("song.wav"))));
    CHECK(rig.score.audioExporting());
    REQUIRE(settle([&written] { return written.has_value(); }));
    QObject::disconnect(onFinished);
    CHECK(*written);
    // The song's one track.
    CHECK(bank->made() == before + kMadeForATrack);
    CHECK_FALSE(bank->madeOnInterfaceThread());
    CHECK(QFile::exists(folder.filePath(QStringLiteral("song.wav"))));
}

// ADR-0401: the export dialog's named loop is looked up by the audio module,
// which refuses a name the song has none of, as the command line does, and does
// not write the whole song instead.
TEST_CASE("transport: an export of a loop the song has not is refused, not written whole") {
    Rig rig;
    REQUIRE(rig.typeANote());
    rig.score.saveLoop(QStringLiteral("Riff"), 0, 0);
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    QStringList failures;
    std::optional<bool> written;
    const auto onFailed =
        QObject::connect(&rig.score, &ScoreDocument::editFailed,
                         [&failures](const QString& message) { failures.append(message); });
    const auto onFinished =
        QObject::connect(&rig.score, &ScoreDocument::exportFinished,
                         [&written](const QUrl& /*file*/, bool ok) { written = ok; });
    const auto exportLoop = [&](const char* name, const char* file) {
        written.reset();
        rig.audio.exportAudioAs(QUrl::fromLocalFile(folder.filePath(QString::fromLatin1(file))),
                                {{QStringLiteral("range"), QStringLiteral("named")},
                                 {QStringLiteral("loop"), QString::fromLatin1(name)},
                                 {QStringLiteral("format"), QStringLiteral("wav16")}});
        return settle([&written] { return written.has_value(); });
    };
    REQUIRE(exportLoop("Coda", "coda.wav"));
    CHECK_FALSE(*written);
    CHECK_FALSE(QFile::exists(folder.filePath(QStringLiteral("coda.wav"))));
    REQUIRE(failures.size() == 1);
    CHECK(failures.front().contains(QStringLiteral("The song has no loop named \"Coda\"")));

    // A loop it has is written.
    REQUIRE(exportLoop("Riff", "riff.wav"));
    CHECK(*written);
    CHECK(QFile::exists(folder.filePath(QStringLiteral("riff.wav"))));
    CHECK(failures.size() == 1);
    QObject::disconnect(onFailed);
    QObject::disconnect(onFinished);
}

// ADR-0252: simple first. One click writes the whole song beside its file as
// the mixer has it, in the format the export in depth chose last.
TEST_CASE("transport: one click exports the whole song beside it, in the format chosen last") {
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    const QString riff = folder.filePath(QStringLiteral("riff.gp"));
    REQUIRE(QFile::copy(QStringLiteral(GHOSTNOTE_CORPUS_DIR "/gp/band.gp"), riff));
    ScoreDocument score;
    score.open(QUrl::fromLocalFile(riff));
    REQUIRE(settle([&score] {
        return score.status() == ScoreDocument::Status::Ready && !score.busy() &&
               score.sequence() != nullptr;
    }));
    AudioController audio([] { return std::make_unique<FakeDevice>(); });
    audio.setDocument(&score);
    const auto written = [&score](const std::function<void()>& start) {
        std::optional<bool> done;
        const auto onFinished =
            QObject::connect(&score, &ScoreDocument::exportFinished,
                             [&done](const QUrl& /*file*/, bool ok) { done = ok; });
        start();
        settle([&done] { return done.has_value(); });
        QObject::disconnect(onFinished);
        return done.value_or(false);
    };
    const auto rateOf = [&folder](const QString& name) {
        const auto decoded = ghostnote::audio::readRecording(
            std::filesystem::path(folder.filePath(name).toStdU16String()));
        return decoded ? decoded->format.sampleRate : 0U;
    };

    // WAV until another format is chosen.
    CHECK(audio.audioFormat() == QStringLiteral("wav16"));
    REQUIRE(written([&audio] { audio.exportAudioNow(); }));
    CHECK(rateOf(QStringLiteral("riff.wav")) == 48000);

    // The export in depth chooses MP3, at 44.1 kHz; one click then writes
    // MP3 again, at the mixer's 48 kHz.
    REQUIRE(written([&] {
        audio.exportAudioAs(QUrl::fromLocalFile(folder.filePath(QStringLiteral("part"))),
                            {{QStringLiteral("format"), QStringLiteral("mp3")},
                             {QStringLiteral("sampleRate"), 44100}});
    }));
    CHECK(rateOf(QStringLiteral("part.mp3")) == 44100);
    CHECK(audio.audioFormat() == QStringLiteral("mp3"));
    REQUIRE(written([&audio] { audio.exportAudioNow(); }));
    CHECK(rateOf(QStringLiteral("riff.mp3")) == 48000);

    // A format it does not know leaves the one chosen.
    audio.setAudioFormat(QStringLiteral("aiff"));
    CHECK(audio.audioFormat() == QStringLiteral("mp3"));
    CHECK_FALSE(score.modified());
}

// The A-B loop is marked in what plays, at the practice speed; it is exported
// where it is in the music, at the song's own tempo, as a saved loop is.
TEST_CASE("transport: the A-B loop and a saved loop export where they are in the music") {
    namespace audio = ghostnote::audio;
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    Paused paused("band.gp");
    ScoreDocument& score = paused.song.score;
    const auto before = score.sequence();
    score.setSpeed(50);
    REQUIRE(paused.sequencedAfter(before));
    // The band's second measure.
    const QVariantList span = score.loopSpan(1, 1);
    REQUIRE(span.size() == 2);
    paused.audio.setLoop(span[0].toDouble(), span[1].toDouble());
    REQUIRE(paused.audio.looping());

    const audio::Sequence asWritten(*score.song());
    audio::OfflineRenderer renderer(*score.song(), asWritten,
                                    {.sampleRate = 44100.0, .range = asWritten.passage(1, 1)});
    const auto exportedAs = [&](const QString& name, const QVariantMap& choices) {
        std::optional<bool> done;
        const auto onFinished =
            QObject::connect(&score, &ScoreDocument::exportFinished,
                             [&done](const QUrl& /*file*/, bool ok) { done = ok; });
        paused.audio.exportAudioAs(QUrl::fromLocalFile(folder.filePath(name)), choices);
        settle([&done] { return done.has_value(); });
        QObject::disconnect(onFinished);
        REQUIRE(done == true);
        auto decoded =
            audio::readRecording(std::filesystem::path(folder.filePath(name).toStdU16String()));
        REQUIRE(decoded);
        CHECK(decoded->format.sampleRate == 44100);
        // The same frames, but for a hair of rounding carrying the loop over.
        CHECK(std::abs(static_cast<std::int64_t>(decoded->frames()) - renderer.length()) <= 1);
        return std::move(*decoded);
    };

    // Brought to -23 LUFS (EBU R128), measured as the file reads back.
    const audio::WavAudio loop = exportedAs(
        QStringLiteral("loop.wav"), {{QStringLiteral("format"), QStringLiteral("wav24")},
                                     {QStringLiteral("range"), QStringLiteral("loop")},
                                     {QStringLiteral("sampleRate"), 44100},
                                     {QStringLiteral("normalise"), QStringLiteral("loudness")},
                                     {QStringLiteral("loudness"), -23.0}});
    audio::LoudnessMeter meter(44100.0);
    meter.add(loop.samples);
    CHECK(std::abs(meter.integrated() - -23.0) < 0.05);

    // The same measures saved as a loop, by its name.
    score.saveLoop(QStringLiteral("Bridge"), 1, 1);
    exportedAs(QStringLiteral("bridge.wav"), {{QStringLiteral("range"), QStringLiteral("named")},
                                              {QStringLiteral("loop"), QStringLiteral("Bridge")},
                                              {QStringLiteral("sampleRate"), 44100}});
    score.undo();
}

TEST_CASE("transport: a second Play while the song's sounds are made takes the first back") {
    Rig rig;
    REQUIRE(rig.typeANote());
    const auto bank = std::make_shared<SlowBank>();
    rig.audio.setSoundBank(bank);
    bank->hold = true;
    rig.audio.togglePlayback();
    REQUIRE(rig.deviceSettled());
    rig.audio.togglePlayback();
    bank->hold = false;
    REQUIRE(settle([&bank] { return bank->made() == kMadeForATrack; }));
    pump(200); // the made song reaches the transport
    CHECK_FALSE(rig.audio.playingSong());

    // The song is ready now: Play starts at once.
    rig.audio.togglePlayback();
    CHECK(rig.audio.playingSong());
}

TEST_CASE("transport: Play after another song opens waits for that song's sounds") {
    Rig rig;
    REQUIRE(rig.typeANote());
    const auto bank = std::make_shared<SlowBank>();
    rig.audio.setSoundBank(bank);
    rig.audio.togglePlayback();
    REQUIRE(rig.deviceSettled());
    REQUIRE(settle([&rig] { return rig.audio.playingSong(); }));
    rig.audio.stopPlayback();

    // A file opened: its nylon guitar needs a sound of its own, and the song
    // that was open does not play meanwhile.
    bank->hold = true;
    const auto before = rig.score.sequence();
    rig.score.open(QUrl::fromLocalFile(QStringLiteral(GHOSTNOTE_CORPUS_DIR "/gp/melody.gp3")));
    REQUIRE(settle([&rig, &before] {
        return !rig.score.busy() && rig.score.sequence() != nullptr &&
               rig.score.sequence() != before;
    }));
    rig.audio.togglePlayback();
    CHECK_FALSE(rig.audio.playingSong());
    bank->hold = false;
    REQUIRE(settle([&rig] { return rig.audio.playingSong(); }));
    CHECK(bank->made() == 2 * kMadeForATrack);
    CHECK_FALSE(bank->madeOnInterfaceThread());
}

TEST_CASE("transport: a second Play while the device opens takes the first back") {
    Rig rig;
    rig.device.holdOpen = true;
    rig.audio.togglePlayback();
    rig.audio.togglePlayback();
    rig.device.holdOpen = false;
    REQUIRE(rig.deviceSettled());
    CHECK_FALSE(rig.audio.playingSong());
    CHECK(rig.device.opened().size() == 1);

    // The device is open now: Play starts once the song's sounds are made.
    rig.audio.togglePlayback();
    CHECK(rig.startsPlaying());
    CHECK(rig.device.opened().size() == 1);
}

TEST_CASE("transport: Play asked for while the device opens is not another song's") {
    SongToEdit other("new");
    Rig rig;
    rig.device.holdOpen = true;
    rig.audio.togglePlayback();
    REQUIRE(rig.audio.openingDevice());
    rig.audio.setDocument(&other.score);
    rig.device.holdOpen = false;
    REQUIRE(rig.deviceSettled());
    CHECK_FALSE(rig.audio.playingSong());

    // Nothing waits for its sounds either: a press starts it, and takes nothing back.
    rig.audio.togglePlayback();
    CHECK(rig.startsPlaying());
}

TEST_CASE("transport: a device that does not open says why and plays nothing") {
    Rig rig;
    rig.device.failWith = "no output device \"Fake / Gone\"";
    rig.audio.togglePlayback();
    rig.audio.playTestTone();
    REQUIRE(rig.deviceSettled());
    CHECK_FALSE(rig.audio.playingSong());
    CHECK(rig.device.tones() == 0);
    CHECK(rig.audio.errorMessage().contains(QStringLiteral("no output device \"Fake / Gone\"")));
    CHECK(rig.audio.deviceDescription().isEmpty());

    // Play asks again, and plays once the device opens.
    rig.device.failWith.clear();
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    CHECK(rig.audio.errorMessage().isEmpty());
}

TEST_CASE("transport: the test tone waits for the device") {
    Rig rig;
    rig.device.holdOpen = true;
    rig.audio.playTestTone(440.0, 0.5);
    CHECK(rig.device.tones() == 0);
    rig.device.holdOpen = false;
    REQUIRE(rig.deviceSettled());
    CHECK(rig.device.tones() == 1);
}

TEST_CASE("transport: a named output refuses a fallback route") {
    const OutputDeviceChoice phones{"Fake", "Phones"};
    CHECK(phones.accepts("Fake", "Phones"));
    CHECK_FALSE(phones.accepts("Fake", "Speakers"));
    CHECK_FALSE(phones.accepts("Other driver", "Phones"));
    CHECK(OutputDeviceChoice{}.accepts("Fake", "Speakers"));
}

TEST_CASE("transport: losing an output pauses and Play retries the chosen device") {
    Rig rig;
    REQUIRE(rig.typeANote());
    rig.audio.setOutputDevice(QStringLiteral("Fake"), QStringLiteral("Phones"));
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    rig.playAlong(0.1);
    REQUIRE(rig.reaches(0.1));
    const double position = rig.audio.position();

    rig.device.restartAt(0.0);
    REQUIRE(settle([&] { return !rig.audio.playingSong(); }));
    CHECK_FALSE(rig.audio.errorMessage().isEmpty());
    CHECK(rig.audio.position() == Catch::Approx(position));
    CHECK(rig.device.opened().size() == 1);

    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    CHECK(rig.device.opened() ==
          std::vector<OutputDeviceChoice>{{"Fake", "Phones"}, {"Fake", "Phones"}});
    CHECK(rig.audio.errorMessage().isEmpty());
}

TEST_CASE("transport: a device chosen while another opens is opened next, and Play waits for it") {
    Rig rig;
    rig.device.holdOpen = true;
    rig.audio.togglePlayback();
    rig.audio.setOutputDevice(QStringLiteral("Fake"), QStringLiteral("Phones"));
    CHECK(rig.audio.outputDeviceName() == QStringLiteral("Phones"));
    rig.device.holdOpen = false;
    REQUIRE(settle([&rig] { return rig.audio.playingSong(); }));
    CHECK(rig.device.opened() ==
          std::vector<OutputDeviceChoice>{{}, {.type = "Fake", .name = "Phones"}});
    CHECK(rig.audio.deviceDescription() == QStringLiteral("Fake / Phones"));
}

TEST_CASE("transport: a device chosen while playing takes over at the same place, at its rate") {
    Rig rig;
    rig.device.rates = {{"Phones", 44100.0}};
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    rig.device.play(1.0);
    REQUIRE(rig.reaches(1.0));

    const auto* before = rig.device.source();
    rig.audio.setOutputDevice(QStringLiteral("Fake"), QStringLiteral("Phones"));
    REQUIRE(rig.deviceSettled());
    CHECK(rig.audio.playingSong());
    CHECK(rig.device.sampleRate() == 44100.0);
    REQUIRE(rig.switchedFrom(before));
    // A player made at the new rate plays the music at its speed: half a
    // second of the device is half a second of the song.
    rig.device.play(0.5);
    CHECK(rig.reaches(1.5));

    // Back to the default, which the choice of none stands for.
    rig.audio.setOutputDevice(QStringLiteral("Fake"), QString());
    REQUIRE(rig.deviceSettled());
    CHECK(rig.audio.outputDeviceType().isEmpty());
    CHECK(rig.device.opened().back() == OutputDeviceChoice{});
}

TEST_CASE("transport: a device that restarts at another rate keeps the place in the music") {
    Rig rig;
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    rig.device.play(1.0);
    REQUIRE(rig.reaches(1.0));

    const auto* before = rig.device.source();
    rig.device.restartAt(96000.0);
    rig.device.play(0.5); // still the old player, at the old rate: one second of music
    REQUIRE(rig.reaches(2.0));
    REQUIRE(rig.switchedFrom(before)); // a player made at 96 kHz, on a worker
    CHECK(rig.audio.playingSong());
    rig.device.play(0.5);
    CHECK(rig.reaches(2.5));
}

TEST_CASE("transport: the player for a device's new rate makes its sounds on a worker") {
    Rig rig;
    REQUIRE(rig.typeANote());
    const auto bank = std::make_shared<SlowBank>();
    rig.audio.setSoundBank(bank);
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    rig.device.play(1.0);
    REQUIRE(rig.reaches(1.0));

    const auto* before = rig.device.source();
    bank->hold = true;
    rig.device.restartAt(96000.0);
    pump(100); // the transport sees the new rate
    // The old player plays on meanwhile, at the old rate.
    CHECK(rig.device.source() == before);
    rig.device.play(0.5);
    REQUIRE(rig.reaches(2.0));

    bank->hold = false;
    REQUIRE(rig.switchedFrom(before));
    CHECK_FALSE(bank->madeOnInterfaceThread());
    rig.device.play(0.5);
    CHECK(rig.reaches(2.5));
}

TEST_CASE("transport: another speed plays on from the same place in the music, loop and all") {
    Rig rig;
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    rig.device.play(1.0);
    REQUIRE(rig.reaches(1.0));
    rig.audio.markLoop();
    rig.device.play(1.0);
    REQUIRE(rig.reaches(2.0));
    rig.audio.markLoop();
    REQUIRE(rig.audio.looping());
    CHECK(rig.audio.loopFrom() == Catch::Approx(1.0).margin(0.02));
    CHECK(rig.audio.loopTo() == Catch::Approx(2.0).margin(0.02));
    const double before = rig.audio.position();

    // At half the speed every place in the music comes twice as late.
    rig.score.setSpeed(50);
    REQUIRE(settle([&rig] { return std::abs(rig.audio.loopFrom() - 2.0) < 0.02; }));
    CHECK(rig.audio.loopTo() == Catch::Approx(4.0).margin(0.02));
    CHECK(rig.reaches(2.0 * before));
    CHECK(rig.audio.playingSong());
}

TEST_CASE("transport: Play loops what is selected, with no A-B loop made") {
    Rig rig;
    AudioController& audio = rig.audio;
    audio.setPassage({1.0, 2.0});
    CHECK(audio.position() == 0.0); // nothing moves until Play
    audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    CHECK(rig.reaches(1.0));
    rig.device.play(1.5);
    CHECK(rig.reaches(1.5));
    CHECK_FALSE(audio.looping());
    CHECK_FALSE(audio.loopMarked());

    // It goes on from where it is paused, and to what is selected meanwhile.
    audio.togglePlayback();
    audio.togglePlayback();
    REQUIRE(audio.playingSong());
    rig.device.play(1.0);
    CHECK(rig.reaches(1.5));
    audio.setPassage({4.0, 5.0});
    rig.device.play(1.25);
    CHECK(rig.reaches(4.25));

    // The same music at half the speed, told in its seconds before it plays so.
    QObject::connect(&rig.score, &ScoreDocument::sequenceChanged, &audio,
                     [&audio] { audio.setPassage({8.0, 10.0}); });
    rig.score.setSpeed(50);
    REQUIRE(rig.reaches(8.5));
    pump(200); // the player has it too
    rig.device.play(2.0);
    CHECK(rig.reaches(8.5));

    // With nothing selected it plays on.
    audio.setPassage({});
    rig.device.play(2.0);
    CHECK(rig.reaches(10.5));
}

TEST_CASE("transport: a selection does not hold playback put elsewhere, nor an A-B loop") {
    Rig rig;
    AudioController& audio = rig.audio;
    audio.setPassage({1.0, 2.0});
    audio.seek(0.5);
    audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    rig.device.play(2.0);
    CHECK(rig.reaches(2.5));
    audio.togglePlayback();

    audio.setLoop(3.0, 4.0);
    audio.setPassage({1.0, 1.5});
    audio.togglePlayback();
    rig.device.play(1.25);
    CHECK(rig.reaches(3.25));
    CHECK(audio.looping());
}

TEST_CASE("transport: a jump and a loop asked while another speed is prepared land in the music") {
    const bool looped = GENERATE(false, true);
    Rig rig;
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    rig.device.play(1.0);
    REQUIRE(rig.reaches(1.0));
    const double before = rig.audio.position();

    // The document has the speed now; the player is given it by a later event.
    bool asked = false;
    QObject::connect(&rig.score, &ScoreDocument::sequenceChanged, &rig.audio, [&] {
        asked = true;
        CHECK(rig.audio.positionSpeed() == 0.5);
        CHECK(samePlace(rig.audio.position(), 2.0 * before)); // the arrows step from there
        if (looped) {
            rig.audio.setLoop(rig.score.measureStart(1), rig.score.measureStart(2));
        } else {
            rig.audio.seek(rig.score.measureStart(1));
        }
        CHECK(samePlace(rig.audio.position(), rig.score.measureStart(1)));
        // What loops already is known for what is selected, in the document's time too.
        rig.audio.setPassage({rig.score.measureStart(1), rig.score.measureStart(2)});
        CHECK(rig.audio.loopsSelection() != looped);
    });
    rig.score.setSpeed(50);
    REQUIRE(settle([&asked] { return asked; }));
    pump(200); // the player has it too
    const double start = rig.score.measureStart(1);
    CHECK(samePlace(rig.audio.position(), start));
    CHECK(rig.audio.looping() == looped);
    if (looped) {
        CHECK(samePlace(rig.audio.loopFrom(), start));
        CHECK(samePlace(rig.audio.loopTo(), rig.score.measureStart(2)));
    }
    rig.device.play(0.5);
    CHECK(rig.reaches(start + 0.5));
}

TEST_CASE("transport: another song starts from the beginning, without the loop") {
    Rig rig;
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    rig.device.play(1.0);
    REQUIRE(rig.reaches(1.0));
    rig.audio.markLoop();
    REQUIRE(rig.audio.loopMarked());

    rig.score.newSong(QStringLiteral("electric-guitar"));
    CHECK(rig.reaches(0.0));
    CHECK_FALSE(rig.audio.loopMarked());
    // The device stays open: no second open for the new song.
    CHECK(rig.device.opened().size() == 1);
}

TEST_CASE("transport: the outputs are looked for on a worker") {
    Rig rig;
    rig.device.outputs = {{.type = "Fake", .name = "Speakers", .isDefault = true},
                          {.type = "Fake", .name = "Phones", .isDefault = false}};
    rig.audio.listOutputDevices();
    CHECK(rig.audio.listingOutputDevices());
    REQUIRE(settle([&rig] { return !rig.audio.listingOutputDevices(); }));
    const QVariantList outputs = rig.audio.outputDevices();
    REQUIRE(outputs.size() == 2);
    const QVariantMap phones = outputs[1].toMap();
    CHECK(phones[QStringLiteral("type")] == QStringLiteral("Fake"));
    CHECK(phones[QStringLiteral("name")] == QStringLiteral("Phones"));
    CHECK(phones[QStringLiteral("isDefault")] == false);
    // Looking for the outputs opens no device.
    CHECK(rig.device.opened().empty());
}

TEST_CASE("transport: a listing requested during the opening signal waits for the open") {
    auto made = std::make_unique<FakeDevice>();
    const FakeDevice& device = *made;
    AudioController audio([&made] { return std::move(made); });
    QObject::connect(&audio, &AudioController::openingDeviceChanged, &audio, [&] {
        if (audio.openingDevice()) {
            audio.listOutputDevices();
            // The open job has yet to be submitted. Let any job already
            // submitted finish while still inside the opening signal.
            CHECK(QThreadPool::globalInstance()->waitForDone(5000));
            CHECK(device.listings() == 0);
        }
    });

    audio.playTestTone(440.0, 0.1);
    REQUIRE(settle([&] { return !audio.openingDevice() && !audio.listingOutputDevices(); }));
    CHECK(device.opened().size() == 1);
    CHECK(device.listings() == 1);
}

TEST_CASE("transport: practice at half speed with the metronome keeps the place in the music") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    Paused paused(source);
    ScoreDocument& score = paused.song.score;
    AudioController& audio = paused.audio;
    audio.seek(score.duration() / 2.0);
    const double before = audio.position();
    REQUIRE(before > 0.0);

    // Practice (ADR-0024): a sequence of its own, without a relayout, in
    // which every place in the music comes twice as late.
    auto sequence = score.sequence();
    score.setSpeed(50);
    score.setMetronome(true);
    REQUIRE(paused.sequencedAfter(sequence));
    sequence = score.sequence();
    CHECK(score.speed() == 50);
    CHECK(score.metronome());
    CHECK(sequence->speed() == 0.5);
    CHECK(sequence->metronome());
    CHECK(samePlace(audio.position(), 2.0 * before));

    // Back at full speed playback plays the song as written, from where it was.
    score.setSpeed(100);
    score.setMetronome(false);
    REQUIRE(paused.sequencedAfter(sequence));
    CHECK(*score.sequence() == ghostnote::audio::Sequence(*score.song()));
    CHECK(samePlace(audio.position(), before));
    CHECK(paused.song.unchanged());

    audio.setCountIn(true);
    CHECK(audio.countIn());
    audio.setCountIn(false);
    CHECK_FALSE(audio.countIn());

    // As many clicks as beats has the measure played there; past the end it
    // starts over.
    const int beats = score.sequence()->countInAt(0.0).perMeasure;
    CHECK(beats > 0);
    CHECK(audio.countInClicksAt(0.0) == beats);
    CHECK(audio.countInClicksAt(score.duration() + 1.0) == beats);
    CHECK(AudioController().countInClicksAt(0.0) == 0);

    // Off and on again, it counts what was chosen last.
    audio.setCountInMeasures(2);
    CHECK(audio.countIn());
    audio.setCountIn(false);
    CHECK(audio.countInMeasures() == 0);
    audio.setCountIn(true);
    CHECK(audio.countInMeasures() == 2);
    audio.setCountInMeasures(99);
    CHECK(audio.countInMeasures() == AudioController::kMostCountIn);

    audio.setClickVolume(130);
    CHECK(audio.clickVolume() == 100);
    audio.setClickVolume(-1);
    CHECK(audio.clickVolume() == 0);
}

TEST_CASE("transport: the position comes with the speed of the sequence it counts in") {
    Paused paused("band.gp");
    ScoreDocument& score = paused.song.score;
    AudioController& audio = paused.audio;
    audio.seek(score.duration() / 2.0);
    REQUIRE(audio.position() > 0.0);
    CHECK(audio.positionSpeed() == 1.0);
    const double written = audio.position() * audio.positionSpeed();
    int told = 0;
    QObject::connect(&audio, &AudioController::positionChanged, [&told] { ++told; });

    // Half speed is the document's at once, but the position counts in the
    // full-speed sequence until the one at half speed is made (ADR-0265). The
    // lower panel's cursor, at the position times its speed, keeps its place
    // in the music; at the position times the speed asked for, it would
    // stand at half of it.
    auto sequence = score.sequence();
    score.setSpeed(50);
    REQUIRE(score.sequence() == sequence);
    CHECK(audio.positionSpeed() == 1.0);
    CHECK(samePlace(audio.position() * audio.positionSpeed(), written));
    CHECK_FALSE(samePlace(audio.position() * score.speed() / 100.0, written));

    // Once it is made the position counts in it, told with its speed.
    REQUIRE(paused.sequencedAfter(sequence));
    CHECK(audio.positionSpeed() == 0.5);
    CHECK(samePlace(audio.position(), 2.0 * written));
    CHECK(samePlace(audio.position() * audio.positionSpeed(), written));
    CHECK(told > 0);
}

TEST_CASE(
    "transport: the A-B loop is marked A then B, follows the speed, and a third mark ends it") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    Paused paused(source);
    ScoreDocument& score = paused.song.score;
    AudioController& audio = paused.audio;
    const double quarter = score.duration() / 4.0;

    // Marked where playback is, A then B.
    audio.seek(quarter);
    audio.markLoop();
    CHECK(audio.loopMarked());
    CHECK_FALSE(audio.looping());
    CHECK(samePlace(audio.loopFrom(), quarter));
    audio.seek(2.0 * quarter);
    audio.markLoop();
    REQUIRE(audio.looping());
    CHECK(samePlace(audio.loopFrom(), quarter));
    CHECK(samePlace(audio.loopTo(), 2.0 * quarter));

    // It keeps its place in the music: at half speed it comes twice as late.
    auto sequence = score.sequence();
    score.setSpeed(50);
    REQUIRE(paused.sequencedAfter(sequence));
    CHECK(audio.looping());
    CHECK(samePlace(audio.loopFrom(), 2.0 * quarter));
    CHECK(samePlace(audio.loopTo(), 4.0 * quarter));
    sequence = score.sequence();
    score.setSpeed(100);
    REQUIRE(paused.sequencedAfter(sequence));
    CHECK(audio.looping());
    CHECK(samePlace(audio.loopFrom(), quarter));
    CHECK(samePlace(audio.loopTo(), 2.0 * quarter));

    audio.markLoop();
    CHECK_FALSE(audio.looping());
    CHECK_FALSE(audio.loopMarked());

    // B before A marks A again.
    audio.seek(2.0 * quarter);
    audio.markLoop();
    audio.seek(quarter);
    audio.markLoop();
    CHECK(audio.loopMarked());
    CHECK_FALSE(audio.looping());
    CHECK(samePlace(audio.loopFrom(), quarter));
    audio.seek(2.0 * quarter);
    audio.markLoop();
    CHECK(audio.looping());
}

// ADR-0197: a named loop chosen in the window loops at once, from its A.
TEST_CASE("transport: the loop command loops what is selected before it marks anything") {
    Paused paused("new");
    AudioController& audio = paused.audio;
    const double measure = paused.song.score.duration() / paused.song.score.measureCount();
    int told = 0;
    QObject::connect(&audio, &AudioController::loopChanged, &audio, [&told] { ++told; });
    CHECK_FALSE(audio.loopsSelection());

    // The end of measure 2 and the start of measure 3, playback elsewhere.
    audio.seek(5.0 * measure);
    audio.setPassage({1.5 * measure, 2.25 * measure});
    CHECK(audio.loopsSelection());
    CHECK(told == 1);
    audio.markLoop();
    REQUIRE(audio.looping());
    CHECK(samePlace(audio.loopFrom(), 1.5 * measure));
    CHECK(samePlace(audio.loopTo(), 2.25 * measure));
    CHECK_FALSE(audio.loopsSelection()); // it does already

    // Something else selected takes the loop there, and again ends it.
    audio.setPassage({4.0 * measure, 6.0 * measure});
    CHECK(audio.loopsSelection());
    audio.markLoop();
    CHECK(audio.looping());
    CHECK(samePlace(audio.loopFrom(), 4.0 * measure));
    audio.markLoop();
    CHECK_FALSE(audio.looping());

    // With nothing selected it marks A where playback is; a selection then wins.
    audio.setPassage({});
    CHECK_FALSE(audio.loopsSelection());
    audio.seek(3.0 * measure);
    audio.markLoop();
    CHECK(audio.loopMarked());
    CHECK(samePlace(audio.loopFrom(), 3.0 * measure));
    audio.setPassage({0.0, measure});
    audio.markLoop();
    CHECK(audio.looping());
    CHECK(samePlace(audio.loopTo(), measure));
}

TEST_CASE("transport: a loop set at once plays from its A, and one not forward is ignored") {
    Paused paused("new");
    ScoreDocument& score = paused.song.score;
    AudioController& audio = paused.audio;
    const double measure = score.duration() / score.measureCount();
    audio.seek(5.0 * measure);

    const QVariantList span = score.loopSpan(1, 2);
    REQUIRE(span.size() == 2);
    audio.setLoop(span[0].toDouble(), span[1].toDouble());
    REQUIRE(audio.looping());
    CHECK(samePlace(audio.loopFrom(), measure));
    CHECK(samePlace(audio.loopTo(), 3.0 * measure));
    CHECK(samePlace(audio.position(), measure));

    // B not after A leaves the loop as it was.
    audio.setLoop(4.0 * measure, 4.0 * measure);
    CHECK(audio.looping());
    CHECK(samePlace(audio.loopFrom(), measure));
    CHECK(samePlace(audio.loopTo(), 3.0 * measure));

    // Another one, chosen while looping, takes over; a mark then ends it.
    audio.setLoop(4.0 * measure, 6.0 * measure);
    CHECK(samePlace(audio.loopFrom(), 4.0 * measure));
    CHECK(samePlace(audio.position(), 4.0 * measure));
    audio.markLoop();
    CHECK_FALSE(audio.looping());
}

TEST_CASE("transport: an edit keeps playback's place and the loop, and a new song starts afresh") {
    const char* source = GENERATE(from_range(kSongsToEdit));
    INFO(source);
    Paused paused(source);
    ScoreDocument& score = paused.song.score;
    AudioController& audio = paused.audio;
    const double quarter = score.duration() / 4.0;
    audio.seek(quarter);
    audio.markLoop();
    audio.seek(2.0 * quarter);
    audio.markLoop();
    REQUIRE(audio.looping());
    audio.seek(1.5 * quarter);
    const double before = audio.position();

    // A track added, then undone, each give playback a new sequence.
    score.addTrack(QStringLiteral("electric-bass"));
    REQUIRE(paused.song.laidOut());
    CHECK(audio.position() == before);
    CHECK(audio.looping());
    score.undo();
    REQUIRE(paused.song.laidOut());
    CHECK(audio.position() == before);
    CHECK(audio.looping());
    CHECK(paused.song.unchanged());

    // Made while an edit's sequence is still being built, the new song is
    // what playback plays once everything settles (SongToEdit::laidOut()),
    // from its beginning, without the loop or the warnings of the file
    // opened before it.
    score.addTrack(QStringLiteral("electric-bass"));
    score.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(paused.song.laidOut());
    CHECK(score.song()->trackCount() == 1);
    CHECK(score.importWarnings().isEmpty());
    CHECK(audio.position() == 0.0);
    CHECK_FALSE(audio.looping());
    CHECK_FALSE(audio.loopMarked());
}

TEST_CASE("transport: a loop ends when its measures go from the end of the song") {
    Paused paused("new");
    ScoreDocument& score = paused.song.score;
    AudioController& audio = paused.audio;
    const int count = score.measureCount();
    REQUIRE(count >= 3);
    const double measure = score.duration() / count;

    // One of its two measures goes: the other one loops.
    audio.setLoop((count - 2) * measure, count * measure);
    REQUIRE(audio.looping());
    score.setMeasureCount(count - 1);
    REQUIRE(paused.song.laidOut());
    REQUIRE(score.measureCount() == count - 1);
    REQUIRE(audio.looping());
    CHECK(samePlace(audio.loopFrom(), (count - 2) * measure));
    CHECK(samePlace(audio.loopTo(), (count - 1) * measure));

    score.setMeasureCount(count - 2);
    REQUIRE(paused.song.laidOut());
    CHECK_FALSE(audio.looping());
    score.undo();
    REQUIRE(paused.song.laidOut());
    CHECK_FALSE(audio.looping());
}

TEST_CASE("transport: stopped in a measure an undo takes away, it waits at the last one") {
    Paused paused("new");
    ScoreDocument& score = paused.song.score;
    AudioController& audio = paused.audio;
    const auto measures = [&score] {
        return score.sequence()->measures();
    };
    const double end = score.duration();
    score.insertMeasure(true);
    REQUIRE(paused.song.laidOut());
    REQUIRE(score.duration() > end);
    audio.seek(measures().back().start);
    REQUIRE(audio.position() == Catch::Approx(end));
    score.undo();
    REQUIRE(paused.song.laidOut());
    CHECK(audio.position() == Catch::Approx(measures().back().start));

    // Left at the end, it stays there.
    audio.seek(score.duration());
    score.addTrack(QStringLiteral("electric-bass"));
    REQUIRE(paused.song.laidOut());
    CHECK(audio.position() == Catch::Approx(score.duration()));
}

// ADR-0160: while playback is stopped the caret marks where it starts, also in
// a song shown again after another.
TEST_CASE("transport: a song shown again plays from its caret") {
    Rig rig;
    ScoreDocument other;
    other.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&] {
        return !rig.score.busy() && !other.busy() && rig.score.sequence() != nullptr &&
               other.sequence() != nullptr;
    }));
    rig.score.caretToNote(0, 0, 4, 0, 0, 1);
    const double start = rig.score.measureStart(4);
    REQUIRE(start > 0.0);

    // Before the device opens.
    rig.audio.setDocument(&other);
    CHECK(rig.audio.position() == 0.0);
    rig.audio.setDocument(&rig.score);
    CHECK(rig.audio.position() == start);

    // And once the player has had a song.
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    CHECK(rig.audio.position() >= start);
    rig.audio.togglePlayback();
    CHECK_FALSE(rig.audio.playingSong());
    rig.audio.setDocument(&other);
    CHECK(rig.audio.position() == 0.0);
    rig.audio.setDocument(&rig.score);
    CHECK(rig.audio.position() == start);
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    CHECK(rig.audio.position() >= start);
}

// ADR-0195: the speed trainer. Each pass starts at its speed, in the song the
// player was handed while the pass before played; the transport, the loop and
// the document follow without loading the song again.
TEST_CASE("transport: the speed trainer plays each pass of the loop at its speed") {
    Rig rig;
    rig.audio.setTrainerFrom(50);
    rig.audio.setTrainerTo(100);
    rig.audio.setTrainerStep(25);
    rig.audio.setTrainerEvery(1);
    CHECK(rig.audio.trainerPasses() == 3);
    rig.audio.setTrainer(true);
    CHECK(rig.audio.trainerPass() == 0); // no loop yet
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    rig.device.play(1.0);
    REQUIRE(rig.reaches(1.0));
    rig.audio.markLoop();
    rig.device.play(1.0);
    REQUIRE(rig.reaches(2.0));
    // B goes back to A, and the first pass plays at the first speed: the
    // loop from 1 to 2 s at full speed is from 2 to 4 s at half.
    rig.audio.markLoop();
    REQUIRE(rig.audio.looping());
    CHECK(rig.audio.trainerPass() == 1);
    CHECK(rig.score.speed() == 50);
    REQUIRE(settle([&rig] { return std::abs(rig.audio.loopFrom() - 2.0) < 0.02; }));
    CHECK(rig.audio.loopTo() == Catch::Approx(4.0).margin(0.02));
    CHECK(rig.reaches(2.0));

    // The second pass's song waits in the player, and takes over at B.
    REQUIRE(settle([&rig] { return rig.audio.nextPassWaiting(); }));
    rig.playAlong(2.1);
    REQUIRE(settle([&rig] { return rig.score.speed() == 75; }));
    CHECK(rig.audio.trainerPass() == 2);
    CHECK(rig.score.sequence()->speed() == 0.75);
    CHECK(rig.audio.loopFrom() == Catch::Approx(1.0 / 0.75).margin(0.02));
    CHECK(rig.audio.loopTo() == Catch::Approx(2.0 / 0.75).margin(0.02));
    CHECK(rig.reaches((1.0 / 0.75) + 0.1)); // from the new A on, no seek

    // The third at full speed, and the trainer stays there.
    REQUIRE(settle([&rig] { return rig.audio.nextPassWaiting(); }));
    rig.playAlong(1.3);
    REQUIRE(settle([&rig] { return rig.score.speed() == 100; }));
    CHECK(rig.audio.trainerPass() == 3);
    CHECK(rig.audio.loopFrom() == Catch::Approx(1.0).margin(0.02));
    CHECK(rig.audio.loopTo() == Catch::Approx(2.0).margin(0.02));
    // B at 2/0.75 s came 1.3 - (2/0.75 - (1/0.75 + 0.1)) s before the end.
    CHECK(rig.reaches(1.0 + 1.3 - ((2.0 / 0.75) - ((1.0 / 0.75) + 0.1))));
    pump(50);
    CHECK_FALSE(rig.audio.nextPassWaiting());
    rig.playAlong(1.0);
    REQUIRE(settle([&rig] { return rig.audio.trainerPass() == 4; }));
    CHECK(rig.score.speed() == 100);
    CHECK(rig.audio.playingSong());

    // Off, it leaves the speed where it is.
    rig.audio.setTrainer(false);
    CHECK(rig.audio.trainerPass() == 0);
    CHECK(rig.score.speed() == 100);
    CHECK(rig.audio.looping());
}

TEST_CASE("transport: the speed trainer slows down, and starts over when it changes") {
    Rig rig;
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    rig.device.play(1.0);
    REQUIRE(rig.reaches(1.0));
    rig.audio.markLoop();
    rig.device.play(1.0);
    REQUIRE(rig.reaches(2.0));
    rig.audio.markLoop();
    REQUIRE(rig.reaches(1.0));

    // On while the loop plays: this pass is the first.
    rig.audio.setTrainerFrom(100);
    rig.audio.setTrainerTo(80);
    rig.audio.setTrainerStep(20);
    rig.audio.setTrainer(true);
    CHECK(rig.audio.trainerPass() == 1);
    REQUIRE(settle([&rig] { return rig.audio.nextPassWaiting(); }));
    rig.playAlong(1.1);
    REQUIRE(settle([&rig] { return rig.score.speed() == 80; }));
    CHECK(rig.audio.trainerPass() == 2);
    CHECK(rig.audio.loopFrom() == Catch::Approx(1.25).margin(0.02));
    CHECK(rig.audio.loopTo() == Catch::Approx(2.5).margin(0.02));

    // Changed while it plays: it starts over at its first speed.
    rig.audio.setTrainerFrom(90);
    CHECK(rig.audio.trainerPass() == 1);
    REQUIRE(settle([&rig] { return rig.score.speed() == 90; }));
    CHECK(rig.audio.trainerPasses() == 2);

    // An edit while the next pass waits: that song gives way, and the next
    // one is made from the edited song.
    REQUIRE(settle([&rig] { return rig.audio.nextPassWaiting(); }));
    const auto before = rig.score.sequence();
    rig.score.addTrack(QStringLiteral("electric-bass"));
    REQUIRE(settle([&rig, &before] { return rig.score.sequence() != before; }));
    rig.playAlong(2.0);
    REQUIRE(settle([&rig] { return rig.score.speed() == 80; }));
    CHECK(rig.score.song()->trackCount() == 2);
    CHECK(rig.score.sequenceSong() == rig.score.song());

    // The loop ended: no pass waits, and the speed stays.
    rig.audio.clearLoop();
    CHECK(rig.audio.trainerPass() == 0);
    CHECK_FALSE(rig.audio.nextPassWaiting());
    CHECK(rig.score.speed() == 80);
}

TEST_CASE("The sound a start restores is stamped once its worker has opened it",
          "[app][measuring]") {
    // A font that is not there is tried on the worker all the same.
    AudioController audio([] { return std::make_unique<FakeDevice>(); });
    audio.setSoundFont(QStringLiteral("no such font.sf2"));
    REQUIRE(audio.loadingSoundFont());
    REQUIRE(settle([&audio] { return !audio.loadingSoundFont(); }));
    CHECK_FALSE(ghostnote::app::stampStart(ghostnote::app::StartPoint::SoundRestored));
}

TEST_CASE("transport: block timings measure active playback blocks against their budget",
          "[app][measuring]") {
    Rig rig;
    CHECK(rig.audio.blockTiming().count == 0);
    REQUIRE(rig.typeANote());

    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    rig.device.play(0.256); // 48 exact 256-frame blocks at 48 kHz

    const ghostnote::audio::BlockTiming played = rig.audio.blockTiming();
    CHECK(played.count == 48);
    CHECK(played.sampleRate == 48000.0);
    CHECK(played.blockSize == 256);
    CHECK(played.budgetUs == Catch::Approx((256.0 / 48000.0) * 1'000'000.0).margin(0.01));
    CHECK(played.medianUs >= 0.0);
    CHECK(played.p99Us >= played.medianUs);
    CHECK(played.worstUs >= played.p99Us);

    // Pausing and waiting out decay stops recording idle silence blocks.
    rig.audio.togglePlayback();
    REQUIRE(settle([&rig] { return !rig.audio.playingSong(); }));
    rig.device.play(1.0);
    const std::uint64_t afterRingOut = rig.audio.blockTiming().count;
    rig.device.play(0.5);
    CHECK(rig.audio.blockTiming().count == afterRingOut);
}

TEST_CASE("A mix point edited during playback updates audio without stopping", "[app]") {
    Rig rig;
    REQUIRE(rig.typeANote());
    rig.score.caretToMeasure(1);
    REQUIRE(rig.typeANote());

    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    REQUIRE(rig.score.sequence()->measures().size() >= 2);
    const double measure1Start = rig.score.sequence()->measures()[1].start;
    const float firstMeasurePeak = rig.device.play(0.15);
    CHECK(firstMeasurePeak > 0.0f);

    // Silence track 0 from measure 1 onward while playback stays running.
    const auto beforeSeq = rig.score.sequence();
    const std::uint64_t layouts = rig.score.layoutWork().asked;
    rig.score.setMixPoint(0, QStringLiteral("volume"), 1, 0, 1, 0.0, false);
    REQUIRE(settle(
        [&rig, &beforeSeq] { return !rig.score.busy() && rig.score.sequence() != beforeSeq; }));
    CHECK(rig.score.layoutWork().asked == layouts);
    CHECK(rig.audio.playingSong());

    // Measure 1 as the player sounds it now. The new sequence reaches the
    // player a little after the document has it, so each check waits for the
    // sound itself rather than for a fixed time.
    const auto measure1Peak = [&rig, measure1Start] {
        rig.audio.seek(measure1Start);
        return rig.device.play(0.2);
    };

    // Advance into measure 1 without stopping playback: the published mix point silences it.
    CHECK(settle([&measure1Peak] { return measure1Peak() < 1e-4f; }));
    CHECK(rig.audio.playingSong());

    // Undo in one step restores measure 1 volume while still playing.
    const auto seqMuted = rig.score.sequence();
    rig.score.undo();
    REQUIRE(settle(
        [&rig, &seqMuted] { return !rig.score.busy() && rig.score.sequence() != seqMuted; }));
    CHECK(settle([&measure1Peak] { return measure1Peak() > 0.01f; }));
    CHECK(rig.audio.playingSong());
}

TEST_CASE("A chain of effects edited during playback is heard without stopping", "[app][effects]") {
    // A utility added to the track, its gain lowered, turned off and on, and
    // each undone: the player hears each edit, the song playing on. Only the
    // effect added loads the song again; the others are handed to the player
    // as they are (ADR-0413).
    Rig rig;
    REQUIRE(rig.typeANote());
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    const auto peak = [&rig] {
        rig.audio.seek(0.0);
        return rig.device.play(0.15);
    };
    const float open = peak();
    REQUIRE(open > 0.01f);
    const auto quiet = [&peak, open] {
        return peak() < open * 0.05f;
    };
    const auto loud = [&peak, open] {
        return peak() > open * 0.5f;
    };

    ghostnote::app::EffectChainEditor chain;
    chain.setDocument(&rig.score);
    REQUIRE(chain.add(QStringLiteral("utility")));
    chain.setValue(0, QStringLiteral("gain"), -48.0);
    REQUIRE(settle(quiet));
    CHECK(rig.audio.playingSong());

    // Turned off and on: the sound goes past it, then through it again.
    chain.setBypassed(0, true);
    REQUIRE(settle(loud));
    chain.setBypassed(0, false);
    REQUIRE(settle(quiet));

    // Undone: on, off, the gain as it was, no utility at all.
    rig.score.undo();
    REQUIRE(settle(loud));
    rig.score.undo();
    REQUIRE(settle(quiet));
    rig.score.undo();
    REQUIRE(settle(loud));
    rig.score.undo();
    REQUIRE(settle([&rig] { return !rig.score.busy(); }));
    CHECK(chain.count() == 0);
    CHECK(loud());
    CHECK(rig.audio.playingSong());
}

TEST_CASE("The song is heard without its effects while the player asks for it", "[app][effects]") {
    // A utility at -48 dB silences the track: without effects it sounds, and
    // neither the song nor its undo steps change.
    Rig rig;
    REQUIRE(rig.typeANote());
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    const auto peak = [&rig] {
        rig.audio.seek(0.0);
        return rig.device.play(0.15);
    };
    const float open = peak();
    REQUIRE(open > 0.01f);
    const auto quiet = [&peak, open] {
        return peak() < open * 0.05f;
    };
    const auto loud = [&peak, open] {
        return peak() > open * 0.5f;
    };
    ghostnote::app::EffectChainEditor chain;
    chain.setDocument(&rig.score);
    REQUIRE(chain.add(QStringLiteral("utility")));
    chain.setValue(0, QStringLiteral("gain"), -48.0);
    REQUIRE(settle(quiet));

    const auto written = rig.score.song();
    rig.audio.setDry(true);
    CHECK(rig.audio.dry());
    REQUIRE(settle(loud));
    CHECK(rig.score.song() == written);

    // An edit meanwhile is heard without effects too.
    chain.setValue(0, QStringLiteral("gain"), -40.0);
    REQUIRE(chain.add(QStringLiteral("utility")));
    REQUIRE(settle([&rig] { return !rig.score.busy(); }));
    CHECK(loud());

    rig.audio.setDry(false);
    REQUIRE(settle(quiet));
    CHECK(rig.audio.playingSong());

    // One effect alone, the other way while its button is held: no edit either.
    const auto before = rig.score.song();
    const QString step = rig.score.undoName();
    rig.audio.compare(0, static_cast<int>(rig.score.song()->track(0).effects().at(0).id));
    REQUIRE(settle(loud));
    CHECK(rig.score.song() == before);
    CHECK(rig.score.undoName() == step);
    rig.audio.compare(0, 0);
    REQUIRE(settle(quiet));
}

TEST_CASE("transport: a pass of the speed trainer is made with the effect being compared",
          "[app][effects]") {
    // A utility at -48 dB, heard the other way while its button is held: making
    // the next pass, at another speed, does not put it back, nor does playing it.
    Rig rig;
    REQUIRE(rig.typeANote());
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    // Past the first moments, over which an effect's values glide.
    const auto peak = [&rig] {
        rig.audio.seek(0.0);
        rig.device.play(0.05);
        return rig.device.play(0.15);
    };
    const float open = peak();
    REQUIRE(open > 0.01f);
    const auto quiet = [&peak, open] {
        return peak() < open * 0.05f;
    };
    const auto loud = [&peak, open] {
        return peak() > open * 0.5f;
    };
    ghostnote::app::EffectChainEditor chain;
    chain.setDocument(&rig.score);
    REQUIRE(chain.add(QStringLiteral("utility")));
    chain.setValue(0, QStringLiteral("gain"), -48.0);
    REQUIRE(settle(quiet));

    rig.audio.compare(0, static_cast<int>(rig.score.song()->track(0).effects().at(0).id));
    REQUIRE(settle(loud));
    rig.audio.setTrainerFrom(100);
    rig.audio.setTrainerTo(80);
    rig.audio.setTrainerStep(20);
    rig.audio.setTrainerEvery(1);
    rig.audio.setLoop(0.0, 1.0);
    rig.audio.setTrainer(true);
    REQUIRE(settle([&rig] { return rig.audio.nextPassWaiting(); }));
    CHECK(loud());
    rig.playAlong(1.1);
    REQUIRE(settle([&rig] { return rig.score.speed() == 80; }));
    CHECK(loud());

    rig.audio.compare(0, 0);
    REQUIRE(settle(quiet));
}

TEST_CASE("A track's rig edited during playback is heard without stopping", "[app][rig]") {
    // A rig of one utility block on the track: its value, its switch, a snapshot
    // a rig change plays and a macro are heard as they are edited, the song
    // playing on, each undone and redone. Only the shape of the rig (a block
    // added) loads the song again, keeping its place (ADR-0441).
    namespace core = ghostnote::core;
    Rig rig;
    REQUIRE(rig.typeANote());
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    const auto peak = [&rig] {
        rig.audio.seek(0.0);
        return rig.device.play(0.15);
    };
    const float open = peak();
    REQUIRE(open > 0.01f);
    const auto quiet = [&peak, open] {
        return peak() < open * 0.05f;
    };
    const auto loud = [&peak, open] {
        return peak() > open * 0.1f;
    };
    const auto edit = [&rig](std::unique_ptr<core::Command> command) {
        REQUIRE(command != nullptr);
        REQUIRE(rig.score.executeEdit(std::move(command)));
    };
    const auto song = [&rig]() -> const core::Song& {
        return *rig.score.song();
    };
    const auto current = [&song]() -> const core::Rig& {
        return song().track(0).rigs().front();
    };
    constexpr std::size_t kGain = core::UtilityParameter::kGain;

    // The shape: a rig and a block made, the song loaded again at the same place.
    edit(core::addRig(song(), 0, "Test"));
    edit(core::addRigBlock(song(), 0, current().id, core::EffectKind::Utility));
    const core::RigId rigId = current().id;
    const core::RigBlockId block = current().blocks.front().id;
    rig.audio.seek(0.1);
    edit(core::setRigBlockParameter(song(), 0, rigId, block, kGain, -1.0));
    REQUIRE(settle([&rig] { return !rig.score.busy(); }));
    CHECK(rig.audio.position() == Catch::Approx(0.1).margin(0.02));
    REQUIRE(settle(loud));
    CHECK(rig.audio.playingSong());

    // A value: heard, undone and redone.
    edit(core::setRigBlockParameter(song(), 0, rigId, block, kGain, -48.0));
    REQUIRE(settle(quiet));
    rig.score.undo();
    REQUIRE(settle(loud));
    rig.score.redo();
    REQUIRE(settle(quiet));

    // A switch, turned off and on.
    edit(core::bypassRigBlock(song(), 0, rigId, block, true));
    REQUIRE(settle(loud));
    edit(core::bypassRigBlock(song(), 0, rigId, block, false));
    REQUIRE(settle(quiet));
    edit(core::setRigBlockParameter(song(), 0, rigId, block, kGain, 0.0));
    REQUIRE(settle(loud));

    // A snapshot of a quiet block, played by a change of the rig at the start.
    edit(core::storeRigSnapshot(song(), 0, rigId, 0, "Soft"));
    edit(core::setRigSnapshotValue(song(), 0, rigId, 0, block, kGain, -48.0));
    edit(core::changeRig(song(), 0, 0, core::Fraction{}, rigId, std::uint8_t{0}));
    REQUIRE(settle(quiet));
    rig.score.undo();
    REQUIRE(settle(loud));
    rig.score.redo();
    REQUIRE(settle(quiet));
    edit(core::changeRig(song(), 0, 0, core::Fraction{}, std::nullopt));
    REQUIRE(settle(loud));

    // A macro that closes the gain, moved up and down: the snapshot's own
    // value of it goes first, as the macro drives it alone.
    edit(core::clearRigSnapshot(song(), 0, rigId, 0));
    REQUIRE(settle(loud));
    edit(core::setRigMacro(song(), 0, rigId, 0, "Level", 0.0));
    edit(core::assignRigMacro(song(), 0, rigId, 0, block, kGain, 0.0, -48.0));
    REQUIRE(settle(loud));
    edit(core::setRigMacro(song(), 0, rigId, 0, "Level", 1.0));
    REQUIRE(settle(quiet));
    rig.score.undo();
    REQUIRE(settle(loud));
    rig.score.redo();
    REQUIRE(settle(quiet));
    CHECK(rig.audio.playingSong());
}

TEST_CASE("A missing file found during playback is heard, and undone", "[app][rig][missing]") {
    // A cabinet turned down whose file is missing lets the sound by; found, its
    // hash is the one it had, and it is heard all the same (ADR-0447).
    namespace core = ghostnote::core;
    Rig rig;
    REQUIRE(rig.typeANote());
    const std::shared_ptr<const core::Asset> file = core::builtinCabinetAsset(0);
    core::Rig held{.id = 1, .name = "Cabinet"};
    held.blocks.push_back(
        core::RigBlock{.id = 1, .effect = core::Effect::of(core::EffectKind::Cabinet)});
    held.blocks[0].effect.values[core::CabinetParameter::kLevel] = -24.0;
    held.blocks[0].files = {core::Asset::withoutBytes(file->hash(), file->about())};
    held.nextBlock = 2;
    REQUIRE(rig.score.executeEdit(core::loadRig(*rig.score.song(), 0, held)));
    REQUIRE(settle([&rig] { return !rig.score.busy(); }));
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    const auto peak = [&rig] {
        rig.audio.seek(0.0);
        return rig.device.play(0.15);
    };
    peak(); // the first block of a song just started is not yet at its level
    const float open = peak();
    REQUIRE(open > 0.01f);

    REQUIRE(rig.score.executeEdit(core::findRigFile(*rig.score.song(), *file)));
    REQUIRE(settle([&] { return peak() < open * 0.4f; }));
    CHECK(rig.audio.playingSong());
    rig.score.undo();
    REQUIRE(settle([&] { return peak() > open * 0.8f; }));
    rig.score.redo();
    REQUIRE(settle([&] { return peak() < open * 0.4f; }));
}

TEST_CASE("A rig's knob dragged during playback is heard over its snapshot, with no undo step",
          "[app][rig]") {
    // ADR-0441, section 10: the document hands the knob over, playback holds
    // it whatever the song says, and gives it back or keeps the edit.
    namespace core = ghostnote::core;
    using ghostnote::audio::RigKnob;
    Rig rig;
    REQUIRE(rig.typeANote());
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    const auto peak = [&rig] {
        rig.audio.seek(0.0);
        return rig.device.play(0.15);
    };
    const float open = peak();
    REQUIRE(open > 0.01f);
    const auto quiet = [&peak, open] {
        return peak() < open * 0.05f;
    };
    const auto loud = [&peak, open] {
        return peak() > open * 0.1f;
    };
    const auto edit = [&rig](std::unique_ptr<core::Command> command) {
        REQUIRE(command != nullptr);
        REQUIRE(rig.score.executeEdit(std::move(command)));
    };
    const auto song = [&rig]() -> const core::Song& {
        return *rig.score.song();
    };
    const auto idle = [&rig] {
        return !rig.score.busy();
    };
    constexpr std::size_t kGain = core::UtilityParameter::kGain;
    edit(core::addRig(song(), 0, "Test"));
    const core::RigId rigId = song().track(0).rigs().front().id;
    edit(core::addRigBlock(song(), 0, rigId, core::EffectKind::Utility));
    const core::RigBlockId block = song().track(0).rigs().front().blocks.front().id;
    // A snapshot that closes the gain, played from the start: a lane.
    edit(core::storeRigSnapshot(song(), 0, rigId, 0, "Soft"));
    edit(core::setRigSnapshotValue(song(), 0, rigId, 0, block, kGain, -48.0));
    edit(core::changeRig(song(), 0, 0, core::Fraction{}, rigId, std::uint8_t{0}));
    REQUIRE(settle(quiet));
    REQUIRE(settle(idle));

    const RigKnob knob = RigKnob::ofBlock(0, rigId, block, kGain);
    const auto before = rig.score.song();
    int told = 0;
    QObject::connect(&rig.score, &ghostnote::app::ScoreDocument::rigPreviewed, [&told] { ++told; });
    rig.score.previewRig({.knob = knob, .value = 0.0});
    CHECK(loud()); // at once, over the snapshot
    rig.score.previewRig({.knob = knob, .value = -48.0});
    CHECK(settle(quiet));
    rig.score.previewRig({.knob = knob, .value = 0.0});
    CHECK(loud());
    // Given up: the snapshot's value, the song untouched.
    rig.score.previewRig({.knob = knob});
    CHECK(settle(quiet));
    CHECK(told == 4);
    CHECK(rig.score.song() == before);

    // An edit elsewhere loads the song again under the hand.
    rig.score.previewRig({.knob = knob, .value = 0.0});
    edit(core::setRigSnapshotValue(song(), 0, rigId, 0, block, kGain, -40.0));
    for (int times = 0; times < 5; ++times) {
        CHECK(loud());
        QCoreApplication::processEvents();
    }
    REQUIRE(settle(idle));
    CHECK(loud());
    // Let go after its own edit: heard all along, while the song is prepared
    // and after.
    edit(core::setRigSnapshotValue(song(), 0, rigId, 0, block, kGain, -1.0));
    rig.score.previewRig({.knob = knob});
    for (int times = 0; times < 5; ++times) {
        CHECK(loud());
        QCoreApplication::processEvents();
    }
    REQUIRE(settle(idle));
    CHECK(loud());
    // Let go indeed: the undo is heard.
    rig.score.undo();
    REQUIRE(settle(quiet));
    CHECK(rig.audio.playingSong());
}

// ---- A rig heard before it is chosen (ADR-0441, section 4) ------------------

namespace {

// A song with a note, playing through `rig`, with what the audition tests
// measure: the sound of the track with nothing in the way, and how loud it is
// through whatever plays now (`peak()`, which goes back to the start).
struct Auditioning {
    Rig rig;
    float open = 0.0f;

    Auditioning() {
        REQUIRE(rig.typeANote());
        rig.audio.togglePlayback();
        REQUIRE(rig.startsPlaying());
        peak(); // the first block of a song just started is not yet at its level
        open = peak();
        REQUIRE(open > 0.01f);
    }
    float peak() {
        rig.audio.seek(0.0);
        return rig.device.play(0.15);
    }
    [[nodiscard]] bool quiet() { return peak() < open * 0.05f; }
    [[nodiscard]] bool loud() { return peak() > open * 0.8f; }
    // A rig brings the track's sound to the level an amp expects, so through
    // a rig that lets it by it is louder than through none: `rigged` is that
    // level, measureRigged() reads it.
    float rigged = 0.0f;
    void measureRigged() {
        rig.audio.auditionRig(0, gainRig("Open", 0.0));
        REQUIRE(settle([this] { return heard(); }));
        peak();
        rigged = peak();
        REQUIRE(rigged > open);
        rig.audio.endAudition();
        REQUIRE(settle([this] { return about(open) && !heard(); })); // plain again
    }
    // The level `peak()` reads is `expected`, give or take a fifth.
    [[nodiscard]] bool about(float expected) {
        return std::abs(peak() - expected) < 0.2f * expected;
    }
    // Louder than the track through no rig can be: one that lets it by is on.
    [[nodiscard]] bool throughARig() { return peak() > open * 1.4f; }
    [[nodiscard]] bool heard() const { return rig.audio.auditionHeard(); }
    [[nodiscard]] bool idle() const { return !rig.score.busy(); }
    [[nodiscard]] std::uint64_t asked() const { return rig.audio.preparationWork().asked; }
    void edit(std::unique_ptr<ghostnote::core::Command> command) {
        REQUIRE(command != nullptr);
        REQUIRE(rig.score.executeEdit(std::move(command)));
    }
};

} // namespace

TEST_CASE("An audition plays a rig on the track while the song plays, and leaves the song alone",
          "[app][rig][audition]") {
    Auditioning a;
    REQUIRE(settle([&a] { return a.idle(); }));
    const auto before = a.rig.score.song();
    const bool modified = a.rig.score.modified();
    const bool undoable = a.rig.score.canUndo();
    int told = 0;
    QObject::connect(&a.rig.score, &ScoreDocument::songChanged, [&told] { ++told; });
    QObject::connect(&a.rig.score, &ScoreDocument::historyChanged, [&told] { ++told; });

    a.rig.audio.seek(0.1);
    a.rig.audio.auditionRig(0, gainRig("Closed", -48.0));
    CHECK(a.rig.audio.auditioning());
    CHECK(a.rig.audio.auditionTrack() == 0);
    // It waits for a newer request: nothing prepared, the song as it was.
    CHECK_FALSE(a.heard());
    CHECK(a.loud());
    a.rig.audio.seek(0.1);
    REQUIRE(settle([&a] { return a.heard(); }));
    // Playback kept its place, playing.
    CHECK(a.rig.audio.position() == Catch::Approx(0.1).margin(0.02));
    CHECK(a.rig.audio.playingSong());
    REQUIRE(settle([&a] { return a.quiet(); }));

    // Nothing in the document: the song itself, no step, no mark of change.
    CHECK(a.rig.score.song() == before);
    CHECK(a.rig.score.modified() == modified);
    CHECK(a.rig.score.canUndo() == undoable);
    CHECK(told == 0);

    a.rig.audio.endAudition();
    CHECK_FALSE(a.rig.audio.auditioning());
    CHECK_FALSE(a.heard());
    REQUIRE(settle([&a] { return a.loud(); }));
    CHECK(a.rig.audio.playingSong());
    CHECK(a.rig.score.song() == before);
    CHECK(told == 0);
}

TEST_CASE("An audition replaces the track's own rigs, and ends when the song's rig goes",
          "[app][rig][audition]") {
    Auditioning a;
    a.measureRigged();
    a.edit(ghostnote::core::addRig(*a.rig.score.song(), 0, "Test"));
    const ghostnote::core::RigId id = a.rig.score.song()->track(0).rigs().front().id;
    a.edit(ghostnote::core::addRigBlock(*a.rig.score.song(), 0, id,
                                        ghostnote::core::EffectKind::Utility));
    const ghostnote::core::RigBlockId block =
        a.rig.score.song()->track(0).rigs().front().blocks.front().id;
    a.edit(ghostnote::core::setRigBlockParameter(*a.rig.score.song(), 0, id, block,
                                                 ghostnote::core::UtilityParameter::kGain, -48.0));
    REQUIRE(settle([&a] { return a.quiet(); }));

    // The song's rig closes the sound; the one heard in its place lets it by.
    a.rig.audio.auditionRig(0, gainRig("Open", 0.0));
    // The track's rig and this one have the same identifier and the same
    // blocks: the worker that prepares the song writes the values of the rig
    // the player keeps (as it does for an edit), so they are heard a moment
    // before the song is published.
    REQUIRE(settle([&a] { return a.throughARig(); }));
    REQUIRE(settle([&a] { return a.heard(); }));
    // The song's rig taken out meanwhile: the audition goes on.
    a.edit(ghostnote::core::removeRig(*a.rig.score.song(), 0, id));
    REQUIRE(settle([&a] { return a.idle(); }));
    pump(100);
    CHECK(a.throughARig());
    CHECK(a.rig.audio.auditioning());
    // Ended: the track has no rig now, and plays as it comes.
    a.rig.audio.endAudition();
    REQUIRE(settle([&a] { return a.about(a.open); }));
}

TEST_CASE("An audition asked for many times prepares only the last", "[app][rig][audition]") {
    Auditioning a;
    const std::uint64_t before = a.asked();
    for (int rig = 0; rig < 8; ++rig) {
        a.rig.audio.auditionRig(0, gainRig("Down the list", -6.0 * (rig + 1)));
        pump(10);
    }
    // The last one is -48 dB: closed. Not before the wait is over.
    CHECK(a.asked() == before);
    CHECK_FALSE(a.heard());
    REQUIRE(settle([&a] { return a.heard(); }));
    CHECK(a.asked() == before + 1);
    CHECK(a.quiet());
    // The one that plays again is no news.
    a.rig.audio.auditionRig(0, gainRig("Down the list", -48.0));
    pump(200);
    CHECK(a.asked() == before + 1);
    // A request back to the one that plays, before another is applied, cancels it.
    a.rig.audio.auditionRig(0, gainRig("Another", -6.0));
    a.rig.audio.auditionRig(0, gainRig("Down the list", -48.0));
    pump(250);
    CHECK(a.asked() == before + 1);
    CHECK(a.quiet());
}

TEST_CASE("A second audition asked for while the first is prepared is the one heard",
          "[app][rig][audition]") {
    Auditioning a;
    REQUIRE(settle([&a] { return a.idle(); }));
    const std::uint64_t before = a.asked();
    const std::uint64_t stale = a.rig.audio.preparationWork().stale;
    {
        PoolHeld pool; // the worker is slow
        a.rig.audio.auditionRig(0, gainRig("Open", 0.0));
        REQUIRE(settle([&a, before] { return a.asked() > before; })); // prepared: waiting its turn
        CHECK_FALSE(a.heard());
        a.rig.audio.auditionRig(0, gainRig("Closed", -48.0));
        REQUIRE(settle([&a, before] { return a.asked() > before + 1; }));
        CHECK(a.loud()); // the song as written plays meanwhile
        pool.let();
    }
    // The older result never replaces the newer one, not even for a moment.
    bool older = false;
    REQUIRE(settle([&a, &older] {
        older = older || a.throughARig();
        return a.quiet();
    }));
    CHECK_FALSE(older);
    CHECK(a.heard());
    CHECK(a.rig.audio.preparationWork().stale > stale);
    pump(100);
    CHECK(a.quiet());
}

TEST_CASE("An edit made while an audition is prepared is heard in it", "[app][rig][audition]") {
    namespace core = ghostnote::core;
    Auditioning a;
    a.measureRigged();
    REQUIRE(settle([&a] { return a.idle(); }));
    ghostnote::app::EffectChainEditor chain;
    chain.setDocument(&a.rig.score);
    const std::uint64_t before = a.asked();
    {
        PoolHeld pool;
        a.rig.audio.auditionRig(0, gainRig("Half", -6.0));
        REQUIRE(settle([&a, before] { return a.asked() > before; }));
        // The edit asks for the song again: it is what the audition is heard with.
        REQUIRE(chain.add(QStringLiteral("utility")));
        chain.setValue(0, QStringLiteral("gain"), -6.0);
        pool.let();
    }
    REQUIRE(settle([&a] { return a.idle() && a.heard(); }));
    // The track's rig and the utility, one after the other: a quarter.
    REQUIRE(settle([&a] { return a.about(a.rigged * 0.25f); }));
    // The audition ends: the edit stays, as the song's, a rig no longer.
    a.rig.audio.endAudition();
    REQUIRE(settle([&a] { return a.about(a.open * 0.5f); }));
    chain.setValue(0, QStringLiteral("gain"), 0.0);
    REQUIRE(settle([&a] { return a.about(a.open); }));
}

TEST_CASE("An audition ended before its song is ready never plays", "[app][rig][audition]") {
    Auditioning a;
    REQUIRE(settle([&a] { return a.idle(); }));
    const std::uint64_t before = a.asked();
    const std::uint64_t stale = a.rig.audio.preparationWork().stale;
    {
        PoolHeld pool;
        a.rig.audio.auditionRig(0, gainRig("Closed", -48.0));
        REQUIRE(settle([&a, before] { return a.asked() > before; }));
        a.rig.audio.endAudition(); // the song is asked for again, as written
        CHECK_FALSE(a.rig.audio.auditioning());
        pool.let();
    }
    bool closed = false;
    REQUIRE(settle([&a, &closed] {
        closed = closed || a.quiet();
        return a.rig.audio.preparationWork().stale > 0 && a.loud();
    }));
    pump(150);
    CHECK_FALSE(closed);
    CHECK(a.loud());
    CHECK_FALSE(a.heard());
    CHECK(a.rig.audio.preparationWork().stale > stale);

    // One that waited still for a newer request is simply not asked.
    const std::uint64_t asked = a.asked();
    a.rig.audio.auditionRig(0, gainRig("Closed", -48.0));
    a.rig.audio.endAudition();
    pump(250);
    CHECK(a.asked() == asked);
    CHECK(a.loud());
}

TEST_CASE("Another song opened ends the audition", "[app][rig][audition]") {
    Auditioning a;
    a.rig.audio.auditionRig(0, gainRig("Closed", -48.0));
    REQUIRE(settle([&a] { return a.heard(); }));
    REQUIRE(settle([&a] { return a.quiet(); }));
    a.rig.score.newSong(QStringLiteral("electric-guitar"));
    CHECK_FALSE(a.rig.audio.auditioning());
    CHECK_FALSE(a.heard());
    REQUIRE(a.rig.typeANote());
    a.rig.audio.togglePlayback();
    REQUIRE(a.rig.startsPlaying());
    REQUIRE(settle([&a] { return a.loud(); }));

    // A request that waited when the song went is not heard in the new one.
    a.rig.audio.auditionRig(0, gainRig("Closed", -48.0));
    a.rig.score.newSong(QStringLiteral("electric-guitar"));
    pump(250);
    CHECK_FALSE(a.rig.audio.auditioning());
}

TEST_CASE("An audition ends when its track goes, and says why", "[app][rig][audition]") {
    Auditioning a;
    a.rig.score.addTrack(QStringLiteral("electric-bass"));
    REQUIRE(settle([&a] { return a.idle() && a.rig.score.song()->trackCount() == 2; }));
    QStringList lost;
    QObject::connect(&a.rig.audio, &AudioController::auditionLost,
                     [&lost](const QString& why) { lost.append(why); });
    a.rig.audio.auditionRig(1, gainRig("Closed", -48.0));
    REQUIRE(settle([&a] { return a.heard(); }));
    a.rig.score.removeTrack(1);
    REQUIRE(settle([&a] { return !a.rig.audio.auditioning(); }));
    CHECK(lost.size() == 1);
    REQUIRE(settle([&a] { return a.idle(); }));
    CHECK(a.loud());
    CHECK(a.rig.audio.playingSong());

    // A track the song does not have is no audition, and nothing to lose.
    a.rig.audio.auditionRig(5, gainRig("Closed", -48.0));
    CHECK_FALSE(a.rig.audio.auditioning());
    CHECK(lost.size() == 1);
    // A rig a track cannot hold ends it when it is to be heard, the song as it was.
    ghostnote::core::Rig broken = gainRig("Broken", -48.0);
    broken.blocks.front().id = 0;
    a.rig.audio.auditionRig(0, broken);
    CHECK(a.rig.audio.auditioning());
    REQUIRE(settle([&lost] { return lost.size() == 2; }));
    CHECK_FALSE(a.rig.audio.auditioning());
    CHECK(a.loud());
}

TEST_CASE("A knob held while an audition starts is let go, and the rig sounds as written",
          "[app][rig][audition]") {
    // The rig heard has the identifiers of the song's rig and its block: a
    // hand on the song's knob must not close the audition's.
    namespace core = ghostnote::core;
    using ghostnote::audio::RigKnob;
    Auditioning a;
    a.edit(core::addRig(*a.rig.score.song(), 0, "Test"));
    const core::RigId id = a.rig.score.song()->track(0).rigs().front().id;
    a.edit(core::addRigBlock(*a.rig.score.song(), 0, id, core::EffectKind::Utility));
    const core::RigBlockId block = a.rig.score.song()->track(0).rigs().front().blocks.front().id;
    REQUIRE(block == 1);
    // The player has the rig once the sound it makes is heard.
    a.edit(core::setRigBlockParameter(*a.rig.score.song(), 0, id, block,
                                      core::UtilityParameter::kGain, -48.0));
    REQUIRE(settle([&a] { return a.quiet(); }));
    a.edit(core::setRigBlockParameter(*a.rig.score.song(), 0, id, block,
                                      core::UtilityParameter::kGain, 0.0));
    REQUIRE(settle([&a] { return a.idle() && a.loud(); }));
    const RigKnob knob = RigKnob::ofBlock(0, id, block, core::UtilityParameter::kGain);

    a.rig.score.previewRig({.knob = knob, .value = -48.0});
    CHECK(settle([&a] { return a.quiet(); }));
    a.rig.audio.auditionRig(0, gainRig("Open", 0.0));
    REQUIRE(settle([&a] { return a.heard(); }));
    CHECK(a.throughARig());
    // The hand goes on, or lets go: the audition is as written.
    a.rig.score.previewRig({.knob = knob, .value = -48.0});
    pump(50);
    CHECK(a.throughARig());
    a.rig.score.previewRig({.knob = knob});
    pump(50);
    CHECK(a.throughARig());
    // The knobs of the song's rig close the sound again once it is back.
    a.rig.audio.endAudition();
    REQUIRE(settle([&a] { return a.loud() && a.idle(); }));
    a.rig.score.previewRig({.knob = knob, .value = -48.0});
    CHECK(settle([&a] { return a.quiet(); }));
    a.rig.score.previewRig({.knob = knob});
    CHECK(settle([&a] { return a.loud(); }));
}

namespace {

// The song's first rig on track 0 with the gain of its one block at `gain`: the
// rig an audition of the song's own rig is asked with after a knob is turned.
ghostnote::core::Rig regained(const ghostnote::core::Song& song, double gain) {
    ghostnote::core::Rig rig = song.track(0).rigs().front();
    rig.blocks.front().effect.values[ghostnote::core::UtilityParameter::kGain] = gain;
    return rig;
}

// The track `a` plays has a rig of one utility block whose gain is 0 dB: the
// sound goes through, and the knob that moves it.
struct GainRigSong {
    ghostnote::core::RigId id = 0;
    ghostnote::core::RigBlockId block = 0;
    ghostnote::audio::RigKnob knob{};

    explicit GainRigSong(Auditioning& a) {
        namespace core = ghostnote::core;
        a.edit(core::addRig(*a.rig.score.song(), 0, "Test"));
        id = a.rig.score.song()->track(0).rigs().front().id;
        a.edit(core::addRigBlock(*a.rig.score.song(), 0, id, core::EffectKind::Utility));
        block = a.rig.score.song()->track(0).rigs().front().blocks.front().id;
        REQUIRE(settle([&a] { return a.idle() && a.loud(); }));
        knob = ghostnote::audio::RigKnob::ofBlock(0, id, block, core::UtilityParameter::kGain);
    }
};

} // namespace

TEST_CASE("A knob turned while its rig is auditioned is heard at once and never steps back",
          "[app][rig][audition]") {
    // ADR-0441, section 4: the Rig tab asks for the audition again with each
    // value, which is heard when the hand pauses; the hand's value is heard
    // meanwhile, kept while the audition asked again is prepared, and given
    // up once the player has it.
    Auditioning a;
    const GainRigSong song(a);
    const auto rigOf = [&a] {
        return *a.rig.score.song();
    };
    a.rig.audio.auditionRig(0, regained(rigOf(), -48.0));
    REQUIRE(settle([&a] { return a.heard(); }));
    REQUIRE(settle([&a] { return a.quiet(); }));
    const std::uint64_t loads = a.asked();

    // At once, with no song prepared for it.
    a.rig.score.previewRig({.knob = song.knob, .value = 0.0});
    CHECK(a.loud());
    CHECK(a.asked() == loads);
    a.rig.audio.auditionRig(0, regained(rigOf(), 0.0));
    // The audition asked again is applied and heard: loud all along.
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < 5000 && !(a.heard() && a.asked() > loads && a.idle())) {
        CHECK(a.loud());
        QCoreApplication::processEvents();
    }
    REQUIRE(a.heard());
    REQUIRE(a.asked() == loads + 1);
    CHECK(a.loud());
    // The hand goes on: heard again at its next value, and let go with the
    // rig asked for as it stands: nothing is prepared, and no step back.
    a.rig.score.previewRig({.knob = song.knob, .value = -48.0});
    CHECK(settle([&a] { return a.quiet(); }));
    a.rig.score.previewRig({.knob = song.knob, .value = 0.0});
    CHECK(a.loud());
    a.rig.score.previewRig({.knob = song.knob});
    a.rig.audio.auditionRig(0, regained(rigOf(), 0.0));
    CHECK(a.loud());
    pump(200);
    CHECK(a.asked() == loads + 1);
    CHECK(a.loud());
    // Let go indeed: another value asked is the one heard once it loads.
    a.rig.audio.auditionRig(0, regained(rigOf(), -48.0));
    REQUIRE(settle([&a, loads] { return a.asked() == loads + 2 && a.heard() && a.idle(); }));
    CHECK(settle([&a] { return a.quiet(); }));
}

TEST_CASE("A knob turned while its rig is auditioned is let go when the audition is asked again "
          "for another rig, or ends",
          "[app][rig][audition]") {
    Auditioning a;
    const GainRigSong song(a);
    const auto middling = [&a] {
        const float level = a.peak();
        return level > a.open * 0.1f && level < a.open * 0.6f;
    };
    a.rig.audio.auditionRig(0, regained(*a.rig.score.song(), -48.0));
    REQUIRE(settle([&a] { return a.heard() && a.quiet(); }));
    std::uint64_t loads = a.asked();

    // Another rig takes the track: the hand's value goes, and a hand on the
    // song's knob is not heard in a rig that is not the song's.
    a.rig.score.previewRig({.knob = song.knob, .value = 0.0});
    CHECK(a.loud());
    a.rig.audio.auditionRig(0, gainRig("Open", -48.0));
    REQUIRE(settle([&a, loads] { return a.asked() == loads + 1 && a.heard() && a.idle(); }));
    CHECK(settle([&a] { return a.quiet(); }));
    a.rig.score.previewRig({.knob = song.knob, .value = 0.0});
    pump(50);
    CHECK(settle([&a] { return a.quiet(); }));
    a.rig.score.previewRig({.knob = song.knob});

    // The audition ends: the hand's value does not outlast it.
    a.rig.audio.auditionRig(0, regained(*a.rig.score.song(), -48.0));
    loads = a.asked();
    REQUIRE(settle([&a, loads] { return a.asked() == loads + 1 && a.heard() && a.idle(); }));
    a.rig.score.previewRig({.knob = song.knob, .value = -20.0});
    CHECK(middling());
    a.rig.audio.endAudition();
    REQUIRE(settle([&a] { return !a.heard() && a.idle() && a.loud(); }));
    CHECK(a.loud());
    // The song's own knob is held again, as before.
    a.rig.score.previewRig({.knob = song.knob, .value = -20.0});
    CHECK(settle(middling));
    a.rig.score.previewRig({.knob = song.knob});
    CHECK(settle([&a] { return a.loud(); }));
}

TEST_CASE("A device that restarts at another rate keeps the audition", "[app][rig][audition]") {
    Auditioning a;
    a.rig.audio.auditionRig(0, gainRig("Closed", -48.0));
    REQUIRE(settle([&a] { return a.heard(); }));
    const auto* before = a.rig.device.source();
    a.rig.device.restartAt(96000.0);
    a.rig.device.play(0.1);
    REQUIRE(a.rig.switchedFrom(before)); // a player made at 96 kHz, with the audition's song
    CHECK(a.heard());
    CHECK(a.rig.audio.playingSong());
    REQUIRE(settle([&a] { return a.quiet(); }));
    // And the song as written when it ends, in the new player.
    a.rig.audio.endAudition();
    REQUIRE(settle([&a] { return a.loud(); }));
}

TEST_CASE("Listen counts a note its player strikes before the bar line in its own measure",
          "[app][rig][audition]") {
    Rig rig;
    REQUIRE(settle([&rig] { return !rig.score.busy() && rig.score.sequence() != nullptr; }));
    rig.score.setHumanTouch(0, true);
    int early = 0;
    for (int measure = 4; measure < 8; ++measure) {
        CAPTURE(measure);
        rig.score.caretToMeasure(measure);
        REQUIRE(rig.typeANote());
        const auto& note = rig.score.sequence()->notes().front();
        const double bar = rig.score.sequence()->measures()[note.pass].start;
        early += note.start < bar ? 1 : 0;
        CHECK(rig.audio.listenProblem(0).isEmpty());
        rig.score.caretToMeasure(measure - 4);
        CHECK_FALSE(rig.audio.listenProblem(0).isEmpty());
        rig.score.undo();
        REQUIRE(settle(
            [&rig] { return !rig.score.busy() && rig.score.sequence()->trackEvents(0).empty(); }));
    }
    CHECK(early > 0);
}

TEST_CASE("Listen plays the caret's measure and the three after it through the audition",
          "[app][rig][audition]") {
    Rig rig;
    REQUIRE(settle([&rig] { return !rig.score.busy() && rig.score.sequence() != nullptr; }));
    // A song of rests has nothing to hear, and says so.
    CHECK_FALSE(rig.audio.listenProblem(0).isEmpty());
    CHECK(rig.audio.listenProblem(0).contains(QStringLiteral("no note")));
    CHECK_FALSE(rig.audio.listenProblem(4).isEmpty());
    rig.audio.auditionRig(0, gainRig("Closed", -48.0));
    CHECK_FALSE(rig.audio.listenToAudition());
    rig.audio.endAudition();

    REQUIRE(rig.typeANote());
    CHECK(rig.audio.listenProblem(0).isEmpty());
    // How loud the track is, through no rig.
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    rig.device.play(0.15);
    rig.audio.seek(0.0);
    const float open = rig.device.play(0.15);
    REQUIRE(open > 0.01f);
    rig.audio.togglePlayback(); // paused
    REQUIRE(settle([&rig] { return !rig.audio.playingSong(); }));
    CHECK_FALSE(rig.audio.listenToAudition()); // no audition asked for
    rig.audio.seek(0.0);

    rig.audio.auditionRig(0, gainRig("Closed", -48.0));
    REQUIRE(rig.audio.listenToAudition());
    CHECK(rig.audio.listening());
    CHECK_FALSE(rig.audio.listenToAudition()); // one at a time
    REQUIRE(settle([&rig] { return rig.audio.playingSong(); }));
    CHECK(rig.audio.auditionHeard()); // it plays only once the audition's song does
    CHECK(rig.device.play(0.15) < open * 0.05f);
    // It stops by itself at the end of the passage, the transport where it was.
    for (int steps = 0; steps < 200 && rig.audio.listening(); ++steps) {
        rig.device.play(0.25);
        pump(20);
    }
    CHECK_FALSE(rig.audio.listening());
    REQUIRE(settle([&rig] { return !rig.audio.playingSong(); }));
    CHECK(rig.audio.position() == Catch::Approx(0.0).margin(0.02));
    // The audition goes on for the next Listen, and the song plays as written
    // once it is ended.
    CHECK(rig.audio.auditioning());
    rig.audio.endAudition();
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    REQUIRE(settle([&rig, open] {
        rig.audio.seek(0.0);
        return rig.device.play(0.15) > open * 0.8f;
    }));
}

TEST_CASE("Listen stops when the audition ends or the transport is touched",
          "[app][rig][audition]") {
    Rig rig;
    REQUIRE(rig.typeANote());
    rig.audio.auditionRig(0, gainRig("Closed", -48.0));
    REQUIRE(rig.audio.listenToAudition());
    REQUIRE(settle([&rig] { return rig.audio.playingSong(); }));
    rig.audio.endAudition();
    CHECK_FALSE(rig.audio.listening());
    CHECK_FALSE(rig.audio.playingSong());

    rig.audio.auditionRig(0, gainRig("Closed", -48.0));
    REQUIRE(rig.audio.listenToAudition());
    REQUIRE(settle([&rig] { return rig.audio.playingSong(); }));
    rig.audio.stopPlayback();
    CHECK_FALSE(rig.audio.listening());
    CHECK(rig.audio.auditioning());
}

TEST_CASE("Listen plays its passage once and stops with a loop marked before its end",
          "[app][rig][audition]") {
    Rig rig;
    REQUIRE(rig.typeANote());
    rig.audio.setLoop(0.0, 1.0);
    rig.audio.auditionRig(0, gainRig("Closed", -48.0));
    REQUIRE(rig.audio.listenToAudition());
    REQUIRE(settle([&rig] { return rig.audio.playingSong(); }));
    double furthest = 0.0;
    for (int steps = 0; steps < 200 && rig.audio.listening(); ++steps) {
        rig.device.play(0.25);
        pump(20);
        furthest = std::max(furthest, rig.audio.position());
    }
    CHECK_FALSE(rig.audio.listening());
    CHECK(furthest > 2.0);
    REQUIRE(settle([&rig] { return !rig.audio.playingSong(); }));

    // The loop is as it was, and playback keeps to it again.
    CHECK(rig.audio.looping());
    rig.audio.endAudition();
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    for (int steps = 0; steps < 10; ++steps) {
        rig.device.play(0.25);
        pump(20);
        CHECK(rig.audio.position() < 1.05);
    }
}

TEST_CASE("AudioController::auditionMidi plays short tone when stopped without altering playing "
          "state",
          "[app]") {
    Rig rig;
    // Out-of-range MIDI values are ignored.
    rig.audio.auditionMidi(-1);
    rig.audio.auditionMidi(128);
    CHECK(rig.device.tones() == 0);
    CHECK_FALSE(rig.audio.playing());

    // Valid MIDI on unopened device opens asynchronously and plays without setting playing().
    rig.device.holdOpen = true;
    rig.audio.auditionMidi(69); // A4 = 440 Hz
    CHECK(rig.device.tones() == 0);
    rig.device.holdOpen = false;
    REQUIRE(rig.deviceSettled());
    CHECK(rig.device.tones() == 1);
    CHECK(rig.device.lastToneHz() == Catch::Approx(440.0));
    CHECK(rig.device.lastToneSeconds() == Catch::Approx(0.18));
    CHECK_FALSE(rig.audio.playing());

    // Immediate audition once open also keeps playing() false.
    rig.audio.auditionMidi(60);
    CHECK(rig.device.tones() == 2);
    CHECK(rig.device.lastToneHz() == Catch::Approx(261.625565).margin(0.01));
    CHECK_FALSE(rig.audio.playing());

    // Ignored while score playback is active.
    REQUIRE(rig.typeANote());
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    rig.audio.auditionMidi(64);
    CHECK(rig.device.tones() == 2);
}

// ---- The timings of the rigs' blocks (ADR-0441, sections 8 and 10) ----------------

TEST_CASE("The song's rigs are timed while nothing plays, and Play gives a block up",
          "[app][rig][timings]") {
    namespace core = ghostnote::core;
    using ghostnote::app::RigTimings;
    using ghostnote::app::RigTimingsEnvironment;
    Rig rig;
    REQUIRE(rig.typeANote());
    constexpr auto kQuiet = std::chrono::milliseconds(30000);
    std::atomic<long long> now{0};
    std::atomic<int> started{0};
    std::atomic<int> probed{0};
    std::atomic<bool> hold{false};
    std::atomic<bool> gaveUp{false};
    const QTemporaryDir folder;
    RigTimingsEnvironment env;
    env.enabled = true;
    env.clock = [&now] {
        return std::chrono::steady_clock::time_point(std::chrono::milliseconds(now.load()));
    };
    env.probe = [&](const core::RigBlock&, double rate, ghostnote::audio::CaptureSize,
                    const std::atomic<bool>& stop) -> std::optional<double> {
        ++started;
        if (rate != 48000.0) {
            return std::nullopt;
        }
        if (hold) {
            while (!stop.load()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            gaveUp = true;
            return std::nullopt;
        }
        ++probed;
        return 0.004;
    };
    env.machine = "Test processor";
    env.settingsFile = folder.filePath("settings.ini");
    env.quiet = kQuiet;
    env.poll = std::chrono::milliseconds(2);
    env.watchInput = false;
    rig.audio.setRigTimings(std::make_unique<RigTimings>(env));
    RigTimings& timings = *rig.audio.rigTimings();

    // A song with no rig times nothing, whatever the device.
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    rig.audio.togglePlayback();
    REQUIRE(settle([&rig] { return !rig.audio.playingSong(); }));
    now += kQuiet.count() * 2;
    pump(60);
    CHECK(started == 0);
    CHECK_FALSE(timings.pending());

    // A rig of an amp and a reverb: two blocks to time, the song stopped, the
    // quiet long passed: the first is timed as soon as the song has the rig,
    // and the probe does not answer until it is told to stop.
    hold = true;
    const auto edit = [&rig](std::unique_ptr<core::Command> command) {
        REQUIRE(command != nullptr);
        REQUIRE(rig.score.executeEdit(std::move(command)));
    };
    edit(core::addRig(*rig.score.song(), 0, "Test"));
    const core::RigId id = rig.score.song()->track(0).rigs().front().id;
    edit(core::addRigBlock(*rig.score.song(), 0, id, core::EffectKind::Amp));
    edit(core::addRigBlock(*rig.score.song(), 0, id, core::EffectKind::Reverb));
    REQUIRE(settle([&rig] { return !rig.score.busy(); }));
    CHECK(timings.pending());
    CHECK(timings.sampleRate() == 48000.0);
    REQUIRE(settle([&] { return started == 1; }));
    CHECK(timings.measuring());
    // Play: the block is given up at once, and nothing of it is kept.
    rig.audio.togglePlayback();
    REQUIRE(settle([&] { return gaveUp.load() && !timings.measuring(); }));
    CHECK(timings.known() == 0);
    // While it plays, nothing starts.
    hold = false;
    now += kQuiet.count() * 3;
    pump(60);
    CHECK(started == 1);
    // Paused, and quiet again: both blocks are timed and handed over.
    rig.audio.togglePlayback();
    REQUIRE(settle([&rig] { return !rig.audio.playingSong(); }));
    now += kQuiet.count();
    REQUIRE(settle([&timings] { return !timings.pending(); }));
    CHECK(probed == 2);
    CHECK(timings.known() == 2);
    const core::Rig& timed = rig.score.song()->track(0).rigs().front();
    CHECK_FALSE(timings.predictedCost(timed).untimed);
    CHECK(timings.predictedCost(timed).share == Catch::Approx(0.008));
}

// ---- A rig's costs, clips and level, in view (ADR-0441, section 8) ---------------------

namespace {

namespace gcore = ghostnote::core;
using ghostnote::app::RigCosts;
using ghostnote::app::RigEditor;
using ghostnote::app::RigLoad;

// A song with a note whose track plays `held`, an editor showing it, and the
// transport open: playing, once plays() is called. The editor asks for nothing
// until costs().setWanted(true), as the Rig tab does when it is shown.
struct Costed {
    Rig rig;
    RigEditor editor;

    explicit Costed(gcore::Rig held) {
        REQUIRE(rig.typeANote());
        editor.setDocument(&rig.score);
        editor.setAudio(&rig.audio);
        REQUIRE(editor.chooseRig(std::move(held)).has_value());
        REQUIRE(editor.hasRig());
        REQUIRE(settle([this] { return !rig.score.busy(); }));
    }
    bool plays() {
        rig.audio.togglePlayback();
        return rig.startsPlaying();
    }
    // A third of a second of the song from its start, then the interface thread
    // runs for as long as a reading takes.
    void listen(int readMs = 600) {
        rig.audio.seek(0.0);
        rig.device.play(0.3);
        pump(readMs);
    }
    [[nodiscard]] RigCosts& costs() { return *editor.costs(); }
    [[nodiscard]] int blockId() const { return static_cast<int>(editor.boardRig()->blocks[0].id); }
    [[nodiscard]] gcore::RigId rigId() const { return static_cast<gcore::RigId>(editor.rigId()); }
    // What the player says this rig clipped.
    [[nodiscard]] ghostnote::audio::RigClips clips() const {
        for (const ghostnote::audio::RigClips& found : rig.audio.rigClips()) {
            if (found.track == 0 && found.rig == rigId()) {
                return found;
            }
        }
        return {};
    }
};

// A rig of one cabinet with a file of its own: a block whose cost is timed.
gcore::Rig cabinetRig() {
    const std::shared_ptr<const gcore::Asset> file = gcore::builtinCabinetAsset(0);
    gcore::Rig held{.id = 1, .name = "Cabinet"};
    held.blocks.push_back(
        gcore::RigBlock{.id = 1, .effect = gcore::Effect::of(gcore::EffectKind::Cabinet)});
    held.blocks[0].files = {file};
    held.nextBlock = 2;
    return held;
}

} // namespace

TEST_CASE("The controller passes on a rig's clips and levels, and a reset clears them",
          "[app][rig][clips]") {
    // +24 dB into a rig: the block gives more than full scale.
    Costed c(gainRig("Hot", 24.0));
    REQUIRE(c.plays());
    c.rig.audio.seek(0.0);
    c.rig.device.play(0.3);
    const ghostnote::audio::RigClips clipped = c.clips();
    REQUIRE(clipped.blocks.size() == 1);
    CHECK(clipped.blocks[0].over > 0);
    CHECK(clipped.over() > 0);
    // The level the probe set for the track's instrument, and the rig's trim.
    bool found = false;
    for (const ghostnote::audio::RigLevel& level : c.rig.audio.rigLevels()) {
        if (level.track == 0 && level.rig == c.rigId()) {
            found = true;
            CHECK(level.probe.gain > 0.0);
            CHECK(level.trimDb == Catch::Approx(0.0));
        }
    }
    CHECK(found);
    // Another block's reset leaves it; its own, and then all, clears it.
    c.rig.audio.resetRigClips(0, c.rigId(), gcore::RigBlockId{9});
    CHECK(c.clips().over() > 0);
    c.rig.audio.resetRigClips(0, c.rigId(), static_cast<gcore::RigBlockId>(c.blockId()));
    CHECK(c.clips().over() == 0);
    c.rig.audio.seek(0.0);
    c.rig.device.play(0.2);
    CHECK(c.clips().over() > 0);
    c.rig.audio.resetRigClips(0, c.rigId());
    CHECK(c.clips().over() == 0);
    // No rig of that identifier: nothing happens, nothing is asked of the player.
    c.rig.audio.resetRigClips(0, 99);
    c.rig.audio.resetRigClips(7, c.rigId());
}

TEST_CASE("A rig's costs are read only while the tab asks", "[app][rig][costs]") {
    Costed c(gainRig("Open", 0.0));
    REQUIRE(c.plays());
    // Hidden: the song plays and nothing is read, timed, predicted or ticking.
    c.listen();
    RigCosts& costs = c.costs();
    CHECK_FALSE(costs.wanted());
    CHECK(costs.costReads() == 0);
    CHECK(costs.clipReads() == 0);
    CHECK(costs.predictions() == 0);
    CHECK_FALSE(costs.measuring());
    CHECK_FALSE(costs.ticking());
    CHECK(costs.source() == RigCosts::Source::None);
    CHECK(costs.textOf(c.blockId()).isEmpty());
    CHECK(c.rig.audio.rigCosts(0, c.rigId()).frames == 0);

    // Shown while it plays: the player times the rig, and its reading comes
    // through the interface thread, four times a second.
    costs.setWanted(true);
    CHECK(costs.measuring());
    CHECK(costs.ticking());
    c.listen();
    REQUIRE(settle([&] {
        c.listen(300);
        return costs.source() == RigCosts::Source::Measured;
    }));
    CHECK(costs.costReads() > 0);
    // A block that costs nothing reads "light", and measured does not say "about".
    CHECK(costs.textOf(c.blockId()) == QStringLiteral("light"));
    CHECK_FALSE(costs.rigText().isEmpty());
    CHECK_FALSE(costs.rigText().contains(QStringLiteral("about")));
    const std::size_t reads = costs.costReads();
    // Hidden again: the player stops timing, nothing more is read.
    costs.setWanted(false);
    CHECK_FALSE(costs.measuring());
    CHECK_FALSE(costs.ticking());
    CHECK(costs.source() == RigCosts::Source::None);
    c.listen(700);
    CHECK(costs.costReads() == reads);
    CHECK(c.rig.audio.rigCosts(0, c.rigId()).frames == 0);
}

TEST_CASE("While the song is stopped the cost is predicted, told apart, never a zero when unknown",
          "[app][rig][costs]") {
    Costed c(cabinetRig());
    RigCosts& costs = c.costs();
    // Stopped and shown: predicted from the timings, nothing timed on the
    // audio thread. This machine has timed no cabinet here, so it says so.
    costs.setWanted(true);
    CHECK(costs.source() == RigCosts::Source::Predicted);
    CHECK(costs.predictions() > 0);
    CHECK_FALSE(costs.measuring());
    CHECK_FALSE(costs.ticking());
    CHECK(costs.shareOf(static_cast<gcore::RigBlockId>(c.blockId())) == std::nullopt);
    CHECK(costs.textOf(c.blockId()) == QStringLiteral("Not timed yet"));
    CHECK(costs.tipOf(c.blockId()).contains(QStringLiteral("not been timed")));
    costs.setWanted(false);
    CHECK(costs.textOf(c.blockId()).isEmpty());

    // A block that costs nothing is light, and a rig with none says "light"
    // with "about" only for figures.
    Costed light(gainRig("Open", 0.0));
    light.costs().setWanted(true);
    CHECK(light.costs().textOf(light.blockId()) == QStringLiteral("light"));
    CHECK(light.costs().rigText() == QStringLiteral("light"));
}

TEST_CASE("A clip is latched until clicked, and the level says why it is greyed",
          "[app][rig][clips]") {
    Costed c(gainRig("Hot", 24.0));
    RigCosts& costs = c.costs();
    costs.setWanted(true);
    REQUIRE(c.plays());
    REQUIRE(settle([&] {
        c.listen(300);
        return costs.clippedOf(c.blockId());
    }));
    CHECK(costs.anyClipped());
    CHECK(costs.clipTipOf(c.blockId()).contains(QStringLiteral("full scale")));
    // It stays lit when the song stops, and when the tab hides and shows again
    // (the player holds the count).
    c.rig.audio.togglePlayback();
    pump(100);
    CHECK(costs.clippedOf(c.blockId()));
    costs.setWanted(false);
    CHECK_FALSE(costs.clippedOf(c.blockId()));
    costs.setWanted(true);
    CHECK(costs.clippedOf(c.blockId()));
    // A click clears it; the input's light is not the block's.
    CHECK_FALSE(costs.inputClipped());
    costs.clearClip(c.blockId());
    CHECK_FALSE(costs.clippedOf(c.blockId()));
    CHECK(c.clips().over() == 0);
    REQUIRE(c.plays());
    REQUIRE(settle([&] {
        c.listen(300);
        return c.clips().over() > 0;
    }));
    costs.setWanted(false);
    costs.setWanted(true);
    CHECK(costs.anyClipped());
    // The level the probe set shows once the tab reads again while the song plays.
    REQUIRE(settle([&] {
        c.listen(300);
        costs.setWanted(false);
        costs.setWanted(true);
        return costs.levelText().startsWith(QStringLiteral("Level in"));
    }));
    costs.clearClips();
    CHECK_FALSE(costs.anyClipped());
}

TEST_CASE("The song's share in the status bar is read only while a song with a rig plays",
          "[app][rig][costs]") {
    Rig rig;
    REQUIRE(rig.typeANote());
    RigLoad load;
    load.setAudio(&rig.audio);
    load.setDocument(&rig.score);
    // A song with no rig: nothing to say, nothing read.
    CHECK_FALSE(load.present());
    CHECK(load.text().isEmpty());
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    pump(700);
    CHECK(load.reads() == 0);
    CHECK_FALSE(load.ticking());
    rig.audio.togglePlayback();

    // With one: it says so, and reads only while the song plays.
    RigEditor editor;
    editor.setDocument(&rig.score);
    editor.setAudio(&rig.audio);
    REQUIRE(editor.chooseRig(gainRig("Open", 0.0)).has_value());
    REQUIRE(settle([&] { return load.present(); }));
    CHECK_FALSE(load.ticking());
    CHECK(load.text().contains(QStringLiteral("play to measure")));
    rig.audio.togglePlayback();
    REQUIRE(rig.startsPlaying());
    CHECK(load.ticking());
    for (int block = 0; block < 12; ++block) {
        rig.device.play(0.1);
    }
    pump(700);
    CHECK(load.reads() > 0);
    CHECK(load.text().startsWith(QStringLiteral("Rig ")));
    rig.audio.togglePlayback();
    CHECK_FALSE(load.ticking());
}

namespace {

constexpr std::size_t kTakeFrames = 4800;
constexpr std::size_t kTakeBytes = kTakeFrames * sizeof(std::int16_t);

// A guitar whose every key has a take of its own beside the plain one that all
// share: what is in memory tells which keys were played.
QString guitarOfTakes(const QTemporaryDir& folder) {
    const std::filesystem::path at = std::filesystem::path(folder.path().toStdU16String());
    const auto take = [&](const std::string& name) {
        const std::vector<float> frames(kTakeFrames, 0.25f);
        REQUIRE(
            ghostnote::audio::writeWavPcm16(at / name, frames, {.sampleRate = 48000}).has_value());
    };
    take("plain.wav");
    std::ofstream sfz(at / "guitar.sfz", std::ios::binary);
    for (int key = 40; key <= 88; ++key) {
        const std::string own = std::to_string(key) + ".wav";
        take(own);
        sfz << "<region> key=" << key << " seq_length=2 seq_position=1 sample=plain.wav\n"
            << "<region> key=" << key << " seq_length=2 seq_position=2 sample=" << own << "\n";
    }
    return folder.filePath(QStringLiteral("guitar.sfz"));
}

} // namespace

TEST_CASE("transport: the samples only a closed song played are let go", "[app][sfz][purge]") {
    const QTemporaryDir folder;
    const QString guitar = guitarOfTakes(folder);
    auto made = std::make_unique<FakeDevice>();
    FakeDevice& device = *made;
    AudioController audio([&made] { return std::move(made); });
    const auto newSong = [](int digit) {
        auto score = std::make_unique<ScoreDocument>();
        score->newSong(QStringLiteral("electric-guitar"));
        REQUIRE(settle([&score] { return !score->busy() && score->sequence() != nullptr; }));
        const auto before = score->sequence();
        score->typeDigit(digit);
        REQUIRE(settle([&score, &before] {
            return !score->busy() && score->sequence() != before &&
                   !score->sequence()->trackEvents(0).empty();
        }));
        return score;
    };
    auto a = newSong(5);
    auto b = newSong(7);
    // The audio thread takes each song it is given.
    const auto holds = [&](std::size_t takes) {
        return settle([&] {
            device.play(0.01);
            return audio.sampleBytes() == takes * kTakeBytes;
        });
    };

    audio.setSfz(QStringLiteral("guitars"), guitar);
    REQUIRE(settle([&audio] { return !audio.loadingSoundFont(); }));
    CHECK(audio.sampleBytes() == kTakeBytes); // the plain one
    audio.setDocument(a.get());
    audio.togglePlayback();
    REQUIRE(settle([&audio] { return audio.playingSong(); }));
    audio.togglePlayback();
    // With those the instrument's level is measured by (ADR-0506).
    const std::size_t one = audio.sampleBytes() / kTakeBytes;
    REQUIRE(one > 1);
    audio.setDocument(b.get());
    CHECK(holds(one + 1));
    audio.setDocument(a.get());
    pump(700);
    CHECK(holds(one + 1)); // both are open

    SECTION("the song closed was not the one shown") {
        b.reset();
        CHECK(holds(one));
        CHECK(audio.errorMessage().isEmpty());
        CHECK(audio.guitarSfz() == guitar);
        // And a song that plays what went reads it again.
        b = newSong(7);
        audio.setDocument(b.get());
        CHECK(holds(one + 1));
    }
    SECTION("while a song plays, once it stops") {
        audio.togglePlayback();
        REQUIRE(settle([&audio] { return audio.playingSong(); }));
        b.reset();
        pump(700);
        device.play(0.01);
        CHECK(audio.sampleBytes() == (one + 1) * kTakeBytes);
        audio.togglePlayback();
        CHECK(holds(one));
    }
    SECTION("no song is left") {
        ScoreDocument empty;
        audio.setDocument(&empty);
        a.reset();
        b.reset();
        CHECK(holds(1));
        audio.setDocument(nullptr);
    }
}

TEST_CASE("transport: a sound that takes long to open is told, and one that does not is not",
          "[app][sfz][loading]") {
    const QTemporaryDir folder;
    const QString guitar = guitarOfTakes(folder);
    Rig rig;
    REQUIRE(settle([&rig] { return !rig.score.busy(); }));
    QStringList told;
    QObject::connect(&rig.audio, &AudioController::loadingProgressChanged,
                     [&] { told.append(rig.audio.loadingText()); });
    {
        PoolHeld held; // the worker that would read it is slow to start
        rig.audio.setSfz(QStringLiteral("guitars"), guitar);
        CHECK(rig.audio.loadingText().isEmpty()); // not yet
        REQUIRE(settle([&rig] { return !rig.audio.loadingText().isEmpty(); }));
        CHECK(rig.audio.loadingText().contains(QStringLiteral("guitar")));
        CHECK(rig.audio.loadingProgress() == -1.0); // nothing read, nothing known
        // The song is written meanwhile: nothing waits for the sound.
        rig.score.typeDigit(5);
        CHECK(rig.score.canUndo());
    }
    REQUIRE(settle([&rig] { return rig.audio.loadingText().isEmpty(); }));
    CHECK(told.size() >= 2);
    told.clear();
    rig.audio.setSfz(QStringLiteral("guitars"), guitar); // read at once
    pump(500);
    CHECK_FALSE(rig.audio.loadingSoundFont());
    CHECK(told.isEmpty());
}
