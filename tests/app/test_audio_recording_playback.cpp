// SPDX-License-Identifier: AGPL-3.0-or-later
// Integration tests wiring RecordingController into AudioController playback
// and AudioFileExport (Milestone 6).
#include <ghostnote/audio/audio_files.hpp>
#include <ghostnote/audio/audio_source.hpp>
#include <ghostnote/audio/block_timer.hpp>
#include <ghostnote/audio/export_request.hpp>
#include <ghostnote/audio/output_device.hpp>
#include <ghostnote/audio/pitch_detector.hpp>
#include <ghostnote/audio/recording_sync.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/core/song.hpp>

#include "../temporary_path.hpp"
#include "audio_controller.hpp"
#include "recording_controller.hpp"
#include "recording_lane_item.hpp"
#include "score_document.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QString>
#include <QThreadPool>
#include <QUrl>
#include <QVariantMap>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <mutex>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <thread>
#include <utility>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::RecordingController;
using ghostnote::app::ScoreDocument;
using ghostnote::audio::AudioFileFormat;
using ghostnote::audio::AudioFileSettings;
using ghostnote::audio::AudioSource;
using ghostnote::audio::createAudioFile;
using ghostnote::audio::Dither;
using ghostnote::audio::Normalisation;
using ghostnote::audio::OutputDevice;
using ghostnote::audio::OutputDeviceChoice;
using ghostnote::audio::OutputDeviceInfo;
using ghostnote::audio::PitchDetector;
using ghostnote::audio::readRecording;
using ghostnote::audio::RecordingSyncPoint;
using ghostnote::audio::WavEncoding;

constexpr std::uint32_t kDefaultRate = 48000;

struct TempDir {
    std::filesystem::path root;

    explicit TempDir(const char* label) : root(ghostnote::testing::temporaryPath(label)) {
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
        std::filesystem::create_directories(root, ec);
    }

    ~TempDir() {
        QThreadPool::globalInstance()->waitForDone(5000);
        QCoreApplication::processEvents();
        std::error_code ec;
        std::filesystem::remove_all(root, ec);
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;
    TempDir(TempDir&&) = delete;
    TempDir& operator=(TempDir&&) = delete;
};

QString pathToQString(const std::filesystem::path& path) {
    return QString::fromStdU16String(path.u16string());
}

template <typename Done>
bool settle(Done done, int timeoutMs = 15000) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < timeoutMs) {
        QCoreApplication::processEvents();
    }
    return done();
}

void pump(int ms) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < ms) {
        QCoreApplication::processEvents();
    }
}

std::vector<float> makeStereoSine(std::uint32_t sampleRate, double seconds, double frequencyHz,
                                  float amplitude = 0.4f) {
    const auto frames =
        static_cast<std::size_t>(std::llround(seconds * static_cast<double>(sampleRate)));
    std::vector<float> samples(frames * 2U, 0.0f);
    const double step = 2.0 * std::numbers::pi * frequencyHz / static_cast<double>(sampleRate);
    for (std::size_t i = 0; i < frames; ++i) {
        const auto value = static_cast<float>(static_cast<double>(amplitude) *
                                              std::sin(step * static_cast<double>(i)));
        samples[2U * i] = value;
        samples[(2U * i) + 1U] = value;
    }
    return samples;
}

std::vector<float> makeTwoToneStereo(std::uint32_t sampleRate, double firstSeconds, double firstHz,
                                     double secondSeconds, double secondHz,
                                     float amplitude = 0.4f) {
    std::vector<float> out = makeStereoSine(sampleRate, firstSeconds, firstHz, amplitude);
    const std::vector<float> second =
        makeStereoSine(sampleRate, secondSeconds, secondHz, amplitude);
    out.insert(out.end(), second.begin(), second.end());
    return out;
}

void writeWavFile(const std::filesystem::path& path, std::uint32_t sampleRate,
                  std::span<const float> stereoSamples) {
    std::error_code ec;
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    const std::uint64_t frames = stereoSamples.size() / 2U;
    const AudioFileSettings settings{
        .format = AudioFileFormat::Wav,
        .sampleRate = sampleRate,
        .channels = 2,
        .encoding = WavEncoding::Pcm16,
        .dither = Dither::Off,
    };
    auto sink = createAudioFile(path, settings, frames);
    REQUIRE(sink);
    REQUIRE((*sink)->write(stereoSamples));
    REQUIRE((*sink)->finish());
}

double rmsLevel(std::span<const float> samples) {
    if (samples.empty()) {
        return 0.0;
    }
    double sumSq = 0.0;
    for (const float s : samples) {
        const double d = static_cast<double>(s);
        sumSq += d * d;
    }
    return std::sqrt(sumSq / static_cast<double>(samples.size()));
}

float peakLevel(std::span<const float> samples) {
    float peak = 0.0f;
    for (const float s : samples) {
        peak = std::max(peak, std::abs(s));
    }
    return peak;
}

double medianDetectedFrequency(std::span<const float> signal, double sampleRate) {
    PitchDetector detector(sampleRate);
    const std::size_t frameSize = detector.frameSize();
    const std::size_t hop = frameSize / 2U;
    std::vector<double> estimates;
    for (std::size_t offset = 0; offset + frameSize <= signal.size(); offset += hop) {
        if (const auto est = detector.detect(signal.subspan(offset, frameSize)); est.has_value()) {
            estimates.push_back(est->frequency);
        }
    }
    REQUIRE_FALSE(estimates.empty());
    std::ranges::sort(estimates);
    return estimates[estimates.size() / 2U];
}

std::vector<float> extractLeftChannel(std::span<const float> interleaved) {
    std::vector<float> left(interleaved.size() / 2U);
    for (std::size_t i = 0; i < left.size(); ++i) {
        left[i] = interleaved[2U * i];
    }
    return left;
}

class FakeDevice final : public OutputDevice {
public:
    std::vector<std::pair<std::string, double>> rates;

    void restartAt(double rate) { rate_.store(rate); }
    [[nodiscard]] const AudioSource* source() const { return source_; }

    std::vector<float> play(double seconds) {
        if (source_ == nullptr) {
            return {};
        }
        auto frames = static_cast<std::size_t>(std::llround(seconds * rate_.load()));
        std::vector<float> captured;
        captured.reserve(frames);
        std::vector<float> left(256);
        std::vector<float> right(256);
        while (frames > 0) {
            const std::size_t count = std::min(frames, left.size());
            source_->render(std::span(left.data(), count), std::span(right.data(), count));
            captured.insert(captured.end(), left.begin(),
                            left.begin() + static_cast<std::ptrdiff_t>(count));
            frames -= count;
        }
        return captured;
    }

    std::expected<void, std::string> open(const OutputDeviceChoice& device) override {
        {
            const std::scoped_lock lock(mutex_);
            opened_.push_back(device);
        }
        double rate = static_cast<double>(kDefaultRate);
        for (const auto& [name, at] : rates) {
            if (name == device.name) {
                rate = at;
            }
        }
        rate_.store(rate);
        name_ = device.isDefault() ? std::string("Default") : device.name;
        open_ = true;
        return {};
    }

    std::vector<OutputDeviceInfo> outputDevices() override { return {}; }
    [[nodiscard]] std::string deviceDescription() const override {
        return open_ ? "Fake / " + name_ : std::string();
    }
    [[nodiscard]] double sampleRate() const override { return open_ ? rate_.load() : 0.0; }
    void setSource(AudioSource* source) override { source_ = source; }
    void playTone(double /*frequencyHz*/, double /*seconds*/) noexcept override {}
    void stop() noexcept override {}
    [[nodiscard]] bool isPlaying() const noexcept override { return false; }
    [[nodiscard]] ghostnote::audio::BlockTiming blockTiming() const override { return {}; }
    void resetBlockTiming() noexcept override {}

private:
    mutable std::mutex mutex_;
    std::vector<OutputDeviceChoice> opened_;
    std::atomic<double> rate_{static_cast<double>(kDefaultRate)};
    std::string name_;
    bool open_ = false;
    AudioSource* source_ = nullptr;
};

struct PlaybackRig {
    std::unique_ptr<FakeDevice> made = std::make_unique<FakeDevice>();
    FakeDevice& device = *made;
    ScoreDocument score;
    AudioController audio;

    PlaybackRig() : audio([this] { return std::move(made); }) {
        score.newSong(QStringLiteral("electric-guitar"));
        REQUIRE(settle([this] { return !score.busy() && score.sequence() != nullptr; }));
        audio.setDocument(&score);
    }

    bool muteScoreTrack() {
        const auto before = score.sequence();
        score.setTrackMix(0, 1.0, 0.0, true, false);
        return settle([this, &before] {
            return !score.busy() && score.sequence() != nullptr &&
                   (score.sequence() != before || score.song()->track(0).mix().mute);
        });
    }

    bool startPlayback() {
        audio.togglePlayback();
        return settle([this] { return !audio.openingDevice() && audio.playingSong(); });
    }

    bool switchedFrom(const AudioSource* before) {
        return settle([this, before] { return device.source() != before; });
    }

    std::vector<float> playAlong(double seconds) {
        std::vector<float> captured;
        for (double left = seconds; left > 1e-9; left -= 0.05) {
            const double step = std::min(left, 0.05);
            const std::vector<float> chunk = device.play(step);
            captured.insert(captured.end(), chunk.begin(), chunk.end());
            pump(20);
        }
        return captured;
    }
};

} // namespace

TEST_CASE("AudioController streams RecordingController audio, tracks mix/tuning/sync, and clears",
          "[app][audio_recording_playback]") {
    TempDir tmp("gn-app-rec-live");
    const std::filesystem::path recPath = tmp.root / "two_tone.wav";
    // 2.5 s at 330 Hz followed by 3.5 s at 660 Hz.
    writeWavFile(recPath, kDefaultRate, makeTwoToneStereo(kDefaultRate, 2.5, 330.0, 3.5, 660.0));

    PlaybackRig rig;
    REQUIRE(rig.muteScoreTrack());

    auto rec = std::make_unique<RecordingController>();
    int controllerChangedCount = 0;
    QObject::connect(&rig.audio, &AudioController::recordingControllerChanged,
                     [&] { ++controllerChangedCount; });
    rig.audio.setRecordingController(rec.get());
    CHECK(controllerChangedCount == 1);
    CHECK(rig.audio.recordingController() == rec.get());

    rec->attachFile(pathToQString(recPath));
    REQUIRE(settle([&] {
        return rec->hasRecording() && !rec->loading() && rig.audio.hasActiveRecording() &&
               !rig.audio.openingRecording();
    }));

    // Attaching before device/player exists still renders once playback begins.
    REQUIRE(rig.startPlayback());
    const std::vector<float> initial = rig.playAlong(0.6);
    const std::span<const float> initialTail =
        std::span<const float>(initial).subspan(initial.size() / 2U);
    CHECK(rmsLevel(initialTail) > 0.05);
    CHECK(medianDetectedFrequency(initialTail, kDefaultRate) == Approx(330.0).margin(8.0));

    // Volume control scales rendered amplitude without recreating the stream.
    rec->setVolume(0.25);
    pump(10);
    const std::vector<float> quiet = rig.playAlong(0.25);
    rec->setVolume(1.25);
    pump(10);
    const std::vector<float> loud = rig.playAlong(0.25);
    CHECK(rmsLevel(std::span<const float>(loud).subspan(loud.size() / 2U)) >
          rmsLevel(std::span<const float>(quiet).subspan(quiet.size() / 2U)) * 2.5);

    // Mute/unmute smoothly silences and restores recording output.
    rec->setMuted(true);
    pump(10);
    (void)rig.playAlong(0.05); // step past the 5 ms declick ramp
    const std::vector<float> muted = rig.playAlong(0.2);
    CHECK(peakLevel(muted) < 1e-4f);

    rec->setMuted(false);
    rec->setVolume(0.8);
    pump(10);
    const std::vector<float> unmuted = rig.playAlong(0.25);
    CHECK(rmsLevel(std::span<const float>(unmuted).subspan(unmuted.size() / 2U)) > 0.05);

    // Fine tuning (A4 reference) shifts playback pitch up/down without restarting.
    rec->setReferenceA4Hz(466.0);
    pump(10);
    const std::vector<float> sharp = rig.playAlong(0.5);
    const std::span<const float> sharpTail =
        std::span<const float>(sharp).subspan(sharp.size() / 2U);
    CHECK(medianDetectedFrequency(sharpTail, kDefaultRate) ==
          Approx(330.0 * (466.0 / 440.0)).margin(6.0));
    rec->setReferenceA4Hz(415.0);
    pump(10);
    const std::vector<float> flat = rig.playAlong(0.5);
    const std::span<const float> flatTail = std::span<const float>(flat).subspan(flat.size() / 2U);
    CHECK(medianDetectedFrequency(flatTail, kDefaultRate) ==
          Approx(330.0 * (415.0 / 440.0)).margin(6.0));
    rec->setReferenceA4Hz(440.0);
    pump(10);

    // Updating sync points remaps the played region immediately to the 660 Hz section.
    rec->setFirstDownbeat(2.8);
    pump(20);
    const std::vector<float> shifted = rig.playAlong(0.6);
    const std::span<const float> shiftedTail =
        std::span<const float>(shifted).subspan(shifted.size() / 2U);
    CHECK(rmsLevel(shiftedTail) > 0.05);
    CHECK(medianDetectedFrequency(shiftedTail, kDefaultRate) == Approx(660.0).margin(15.0));

    // Clearing the recording detaches it and silences playback.
    rec->clearRecording();
    REQUIRE(
        settle([&] { return !rig.audio.hasActiveRecording() && !rig.audio.openingRecording(); }));
    (void)rig.playAlong(0.05); // flush declick ramp
    const std::vector<float> cleared = rig.playAlong(0.2);
    CHECK(peakLevel(cleared) == 0.0f);

    // Destroying the bound RecordingController safely clears AudioController state.
    rec->attachFile(pathToQString(recPath));
    REQUIRE(
        settle([&] { return rig.audio.hasActiveRecording() && !rig.audio.openingRecording(); }));
    rec.reset();
    CHECK(rig.audio.recordingController() == nullptr);
    CHECK_FALSE(rig.audio.hasActiveRecording());
    CHECK(controllerChangedCount == 2);
}

TEST_CASE("AudioController seek and A-B loop reach the recording, its stream serving the seeks",
          "[app][audio_recording_playback]") {
    TempDir tmp("gn-app-rec-seek");
    const std::filesystem::path recPath = tmp.root / "seek_tones.wav";
    // [0, 2.0) s = 330 Hz; [2.0, 6.0) s = 660 Hz.
    writeWavFile(recPath, kDefaultRate, makeTwoToneStereo(kDefaultRate, 2.0, 330.0, 4.0, 660.0));

    PlaybackRig rig;
    REQUIRE(rig.muteScoreTrack());
    RecordingController rec;
    rig.audio.setRecordingController(&rec);
    rec.attachFile(pathToQString(recPath));
    REQUIRE(
        settle([&] { return rig.audio.hasActiveRecording() && !rig.audio.openingRecording(); }));

    REQUIRE(rig.startPlayback());
    const std::vector<float> startChunk = rig.playAlong(0.5);
    CHECK(
        medianDetectedFrequency(std::span<const float>(startChunk).subspan(startChunk.size() / 2U),
                                kDefaultRate) == Approx(330.0).margin(8.0));

    // Seek forward into the 660 Hz half; the recording stream serves the seek playback asks for.
    rig.audio.seek(2.5);
    const std::vector<float> soughtChunk = rig.playAlong(0.6);
    const std::span<const float> soughtTail =
        std::span<const float>(soughtChunk).subspan(soughtChunk.size() / 2U);
    CHECK(rmsLevel(soughtTail) > 0.05);
    CHECK(medianDetectedFrequency(soughtTail, kDefaultRate) == Approx(660.0).margin(15.0));

    // Loop [0.2, 0.8] in the 330 Hz half and run across multiple loop wraps.
    rig.audio.setLoop(0.2, 0.8);
    REQUIRE(rig.audio.looping());
    const std::vector<float> loopedChunk = rig.playAlong(1.5);
    const std::span<const float> loopTail =
        std::span<const float>(loopedChunk).subspan((loopedChunk.size() * 2U) / 3U);
    CHECK(rmsLevel(loopTail) > 0.05);
    CHECK(medianDetectedFrequency(loopTail, kDefaultRate) == Approx(330.0).margin(12.0));
}

TEST_CASE("AudioController preserves attached recording across sample-rate device switches",
          "[app][audio_recording_playback]") {
    TempDir tmp("gn-app-rec-rate");
    const std::filesystem::path recPath = tmp.root / "rate_tone.wav";
    writeWavFile(recPath, kDefaultRate, makeStereoSine(kDefaultRate, 5.0, 440.0));

    PlaybackRig rig;
    rig.device.rates = {{"Phones", 44100.0}};
    REQUIRE(rig.muteScoreTrack());

    RecordingController rec;
    rig.audio.setRecordingController(&rec);
    rec.attachFile(pathToQString(recPath));
    REQUIRE(
        settle([&] { return rig.audio.hasActiveRecording() && !rig.audio.openingRecording(); }));

    REQUIRE(rig.startPlayback());
    const std::vector<float> at48k = rig.playAlong(0.5);
    CHECK(rmsLevel(std::span<const float>(at48k).subspan(at48k.size() / 2U)) > 0.05);

    // Device restarts at 96 kHz: followDeviceRate() builds a new Player and hands over the stream.
    const AudioSource* before = rig.device.source();
    rig.device.restartAt(96000.0);
    REQUIRE(rig.switchedFrom(before));
    CHECK(rig.audio.playingSong());
    CHECK(rig.audio.hasActiveRecording());

    const std::vector<float> at96k = rig.playAlong(0.6);
    const std::span<const float> tail96k = std::span<const float>(at96k).subspan(at96k.size() / 2U);
    CHECK(rmsLevel(tail96k) > 0.05);
    CHECK(medianDetectedFrequency(tail96k, 96000.0) == Approx(440.0).margin(12.0));

    // Explicit output device switch to 44.1 kHz also preserves recording playback.
    const AudioSource* beforePhones = rig.device.source();
    rig.audio.setOutputDevice(QStringLiteral("Fake"), QStringLiteral("Phones"));
    REQUIRE(rig.switchedFrom(beforePhones));
    const std::vector<float> at44k = rig.playAlong(0.6);
    const std::span<const float> tail44k = std::span<const float>(at44k).subspan(at44k.size() / 2U);
    CHECK(rmsLevel(tail44k) > 0.05);
    CHECK(medianDetectedFrequency(tail44k, 44100.0) == Approx(440.0).margin(12.0));
}

TEST_CASE("AudioFileExport and AudioController export mix recording and exclude stems",
          "[app][audio_recording_playback]") {
    TempDir tmp("gn-app-rec-export");
    const std::filesystem::path recPath = tmp.root / "export_tones.wav";
    // [0, 2.0) s = 330 Hz; [2.0, 5.0) s = 660 Hz.
    writeWavFile(recPath, kDefaultRate, makeTwoToneStereo(kDefaultRate, 2.0, 330.0, 3.0, 660.0));

    ScoreDocument score;
    score.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&] { return !score.busy() && score.sequence() != nullptr; }));

    SECTION("runExport renders recording mix, respects volume/mute/A4/syncPoints, skips stems") {
        const auto runExport = [&](const std::filesystem::path& outPath,
                                   ghostnote::audio::ExportRequest request) {
            request.out = outPath;
            ghostnote::audio::ExportProgress progress;
            auto written = ghostnote::audio::runExport(*score.song(), request, progress);
            REQUIRE(written);
            REQUIRE(written->report.whole);
            return std::move(*written);
        };

        const std::filesystem::path mixPath = tmp.root / "direct_mix.wav";
        runExport(mixPath, ghostnote::audio::ExportRequest{
                               .recording =
                                   ghostnote::audio::ExportRecording{
                                       .path = recPath,
                                       .volume = 0.8,
                                       .muted = false,
                                       .referenceA4Hz = 440.0,
                                   },
                           });
        const auto mixAudio = readRecording(mixPath);
        REQUIRE(mixAudio);
        const std::vector<float> mixLeft = extractLeftChannel(mixAudio->samples);
        const auto firstSec =
            std::span<const float>(mixLeft).subspan(kDefaultRate / 4U, kDefaultRate);
        CHECK(rmsLevel(firstSec) > 0.05);
        CHECK(medianDetectedFrequency(firstSec, kDefaultRate) == Approx(330.0).margin(8.0));

        // Muted recording contributes zero signal.
        const std::filesystem::path mutedPath = tmp.root / "direct_muted.wav";
        runExport(mutedPath, ghostnote::audio::ExportRequest{
                                 .recording =
                                     ghostnote::audio::ExportRecording{
                                         .path = recPath,
                                         .volume = 0.8,
                                         .muted = true,
                                     },
                             });
        const auto mutedAudio = readRecording(mutedPath);
        REQUIRE(mutedAudio);
        CHECK(peakLevel(mutedAudio->samples) < 1e-4f);

        // Volume scaling scales exported level.
        const std::filesystem::path lowVolPath = tmp.root / "direct_low.wav";
        runExport(lowVolPath, ghostnote::audio::ExportRequest{
                                  .recording =
                                      ghostnote::audio::ExportRecording{
                                          .path = recPath,
                                          .volume = 0.2,
                                      },
                              });
        const auto lowAudio = readRecording(lowVolPath);
        REQUIRE(lowAudio);
        const std::vector<float> lowLeft = extractLeftChannel(lowAudio->samples);
        CHECK(rmsLevel(firstSec) >
              rmsLevel(std::span<const float>(lowLeft).subspan(kDefaultRate / 4U, kDefaultRate)) *
                  2.5);

        // Reference A4 tuning shifts pitch in exported mix.
        const std::filesystem::path tunedPath = tmp.root / "direct_tuned.wav";
        runExport(tunedPath, ghostnote::audio::ExportRequest{
                                 .recording =
                                     ghostnote::audio::ExportRecording{
                                         .path = recPath,
                                         .volume = 0.8,
                                         .referenceA4Hz = 466.0,
                                     },
                             });
        const auto tunedAudio = readRecording(tunedPath);
        REQUIRE(tunedAudio);
        const std::vector<float> tunedLeft = extractLeftChannel(tunedAudio->samples);
        const auto tunedSec =
            std::span<const float>(tunedLeft).subspan(kDefaultRate / 4U, kDefaultRate);
        CHECK(medianDetectedFrequency(tunedSec, kDefaultRate) ==
              Approx(330.0 * (466.0 / 440.0)).margin(6.0));

        // Sync points shift measure 0 into the 660 Hz section.
        const std::filesystem::path syncedPath = tmp.root / "direct_synced.wav";
        runExport(syncedPath, ghostnote::audio::ExportRequest{
                                  .recording =
                                      ghostnote::audio::ExportRecording{
                                          .path = recPath,
                                          .syncPoints = {RecordingSyncPoint{
                                              .measure = 0,
                                              .recordingSeconds = 2.5,
                                          }},
                                          .volume = 0.8,
                                      },
                              });
        const auto syncedAudio = readRecording(syncedPath);
        REQUIRE(syncedAudio);
        const std::vector<float> syncedLeft = extractLeftChannel(syncedAudio->samples);
        const auto syncedSec =
            std::span<const float>(syncedLeft).subspan(kDefaultRate / 4U, kDefaultRate);
        CHECK(medianDetectedFrequency(syncedSec, kDefaultRate) == Approx(660.0).margin(12.0));

        // Stems exclude the external recording even when normalised.
        const std::filesystem::path stemsBase = tmp.root / "direct_stems.wav";
        const auto stemWritten = runExport(
            stemsBase,
            ghostnote::audio::ExportRequest{
                .stems = true,
                .normalisation = {.kind = Normalisation::Kind::Peak, .target = -1.0},
                .recording = ghostnote::audio::ExportRecording{.path = recPath, .volume = 0.8},
            });
        REQUIRE_FALSE(stemWritten.files.empty());
        for (const ghostnote::audio::ExportFile& stemFile : stemWritten.files) {
            const auto stemAudio = readRecording(stemFile.path);
            REQUIRE(stemAudio);
            CHECK(peakLevel(stemAudio->samples) < 1e-4f);
        }
    }

    SECTION("AudioController exportAudioNow, exportAudio, and exportAudioAs attach "
            "RecordingController") {
        // Use a Unicode filename to verify Windows path round-trip through QString ->
        // std::filesystem::path.
        const std::filesystem::path unicodeRecPath =
            tmp.root / std::filesystem::path(u"grabaci\u00f3n-t\u00e9st.wav");
        writeWavFile(unicodeRecPath, kDefaultRate, makeStereoSine(kDefaultRate, 4.0, 440.0));

        const std::filesystem::path scorePath = tmp.root / "session.ghost";
        {
            std::optional<bool> saved;
            const auto conn =
                QObject::connect(&score, &ScoreDocument::saveFinished,
                                 [&saved](const QUrl& /*file*/, bool ok) { saved = ok; });
            score.save(QUrl::fromLocalFile(pathToQString(scorePath)));
            REQUIRE(settle([&saved] { return saved.has_value(); }));
            QObject::disconnect(conn);
            REQUIRE(saved == true);
        }

        AudioController audio([] { return std::make_unique<FakeDevice>(); });
        audio.setDocument(&score);
        RecordingController rec;
        audio.setRecordingController(&rec);
        rec.attachFile(pathToQString(unicodeRecPath));
        REQUIRE(settle([&] {
            return rec.hasRecording() && !rec.loading() && audio.hasActiveRecording() &&
                   !audio.openingRecording();
        }));

        const auto waitExport = [&score](const std::function<void()>& run) {
            std::optional<bool> done;
            const auto conn =
                QObject::connect(&score, &ScoreDocument::exportFinished,
                                 [&done](const QUrl& /*file*/, bool ok) { done = ok; });
            run();
            REQUIRE(settle([&done] { return done.has_value(); }, 10000));
            QObject::disconnect(conn);
            return done.value_or(false);
        };

        // 1. exportAudioNow() exports beside the saved score with the recording mixed in.
        REQUIRE(waitExport([&audio] { audio.exportAudioNow(); }));
        const std::filesystem::path nowOut = tmp.root / "session.wav";
        const auto nowAudio = readRecording(nowOut);
        REQUIRE(nowAudio);
        const std::vector<float> nowLeft = extractLeftChannel(nowAudio->samples);
        const auto nowFirstSec =
            std::span<const float>(nowLeft).subspan(kDefaultRate / 4U, kDefaultRate);
        CHECK(rmsLevel(nowFirstSec) > 0.05);
        CHECK(medianDetectedFrequency(nowFirstSec, kDefaultRate) == Approx(440.0).margin(8.0));

        // 2. exportAudio() also mixes the attached recording.
        const std::filesystem::path directOut = tmp.root / "controller_direct.wav";
        REQUIRE(
            waitExport([&] { audio.exportAudio(QUrl::fromLocalFile(pathToQString(directOut))); }));
        const auto directAudio = readRecording(directOut);
        REQUIRE(directAudio);
        const std::vector<float> directLeft = extractLeftChannel(directAudio->samples);
        CHECK(
            rmsLevel(std::span<const float>(directLeft).subspan(kDefaultRate / 4U, kDefaultRate)) >
            0.05);

        // 3. exportAudioAs() with stems=true excludes the recording.
        const std::filesystem::path stemsBase = tmp.root / "controller_stems.wav";
        REQUIRE(waitExport([&] {
            audio.exportAudioAs(QUrl::fromLocalFile(pathToQString(stemsBase)),
                                QVariantMap{{QStringLiteral("stems"), true}});
        }));
        bool checkedStem = false;
        for (const auto& entry : std::filesystem::directory_iterator(tmp.root)) {
            if (entry.path().filename().u16string().starts_with(u"controller_stems")) {
                const auto stemAudio = readRecording(entry.path());
                REQUIRE(stemAudio);
                CHECK(peakLevel(stemAudio->samples) < 1e-4f);
                checkedStem = true;
            }
        }
        CHECK(checkedStem);
    }
}
