// SPDX-License-Identifier: AGPL-3.0-or-later
// Integration and lifecycle tests for RecordingController: async attachFile()
// and loadSettings(), .gnpk sidecar cache reuse & SHA-256 invalidation,
// custom cache directory, file relocation via searchDirs, rapid superseding
// requests & destruction mid-job, missing/corrupt file error handling, and
// bidirectional RecordingLaneView synchronization.
#include <ghostnote/audio/audio_files.hpp>
#include <ghostnote/audio/recording_stream.hpp>
#include <ghostnote/audio/recording_sync.hpp>
#include <ghostnote/audio/wav_writer.hpp>

#include "../temporary_path.hpp"
#include "lower_panel.hpp"
#include "recording_controller.hpp"
#include "recording_lane.hpp"
#include "recording_lane_item.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QImage>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPointF>
#include <QQuickWindow>
#include <QSizeF>
#include <QString>
#include <QThreadPool>
#include <QUrl>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace {

using Catch::Approx;
using ghostnote::app::RecordingController;
using ghostnote::app::RecordingLaneView;
using ghostnote::app::ScoreDocument;
using ghostnote::app::TimeAxis;
using ghostnote::app::testing::SongToEdit;
using ghostnote::audio::AudioFileFormat;
using ghostnote::audio::AudioFileSettings;
using ghostnote::audio::createAudioFile;
using ghostnote::audio::Dither;
using ghostnote::audio::kMaxReferenceA4Hz;
using ghostnote::audio::kMinReferenceA4Hz;
using ghostnote::audio::PeakPair;
using ghostnote::audio::readRecordingPeaks;
using ghostnote::audio::recordingFileSha256;
using ghostnote::audio::RecordingPeaks;
using ghostnote::audio::RecordingSettings;
using ghostnote::audio::RecordingSyncPoint;
using ghostnote::audio::WavEncoding;
using ghostnote::audio::writeRecordingPeaks;

constexpr std::uint32_t kTestSampleRate = 48000;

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
};

QString pathToQString(const std::filesystem::path& path) {
    return QString::fromStdU16String(path.u16string());
}

std::string pathToUtf8(const std::filesystem::path& path) {
    return pathToQString(path).toUtf8().toStdString();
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

std::vector<float> makeTransientStereoSamples(std::uint32_t sampleRate, double seconds,
                                              std::span<const double> onsetTimes,
                                              double carrierHz = 330.0) {
    const auto frames = static_cast<std::size_t>(seconds * static_cast<double>(sampleRate));
    std::vector<float> samples(frames * 2U, 0.0f);
    const std::size_t burstFrames =
        static_cast<std::size_t>(0.08 * static_cast<double>(sampleRate));

    for (const double onsetSec : onsetTimes) {
        const auto startFrame =
            static_cast<std::size_t>(std::max(0.0, onsetSec) * static_cast<double>(sampleRate));
        for (std::size_t k = 0; k < burstFrames && (startFrame + k) < frames; ++k) {
            const double dt = static_cast<double>(k) / static_cast<double>(sampleRate);
            const double env = 0.85 * std::exp(-dt * 28.0);
            const double wave = std::sin(2.0 * std::numbers::pi * carrierHz * dt) +
                                (0.4 * std::sin(2.0 * std::numbers::pi * (carrierHz * 2.0) * dt));
            const float value = static_cast<float>(std::clamp(env * wave * 0.65, -0.98, 0.98));
            const std::size_t idx = (startFrame + k) * 2U;
            samples[idx] = std::clamp(samples[idx] + value, -0.98f, 0.98f);
            samples[idx + 1U] = std::clamp(samples[idx + 1U] + (value * 0.9f), -0.98f, 0.98f);
        }
    }
    return samples;
}

void writeTestAudioFile(const std::filesystem::path& path, AudioFileFormat format,
                        std::uint32_t sampleRate, std::span<const float> stereoSamples) {
    std::error_code ec;
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    const std::uint64_t frames = stereoSamples.size() / 2U;
    const AudioFileSettings settings{
        .format = format,
        .sampleRate = sampleRate,
        .channels = 2,
        .encoding = WavEncoding::Pcm16,
        .dither = Dither::Off,
    };
    auto sink = createAudioFile(path, settings, frames);
    REQUIRE(sink);
    constexpr std::size_t kChunkSamples = 4096U * 2U;
    for (std::size_t offset = 0; offset < stereoSamples.size(); offset += kChunkSamples) {
        const std::size_t count = std::min(kChunkSamples, stereoSamples.size() - offset);
        REQUIRE((*sink)->write(stereoSamples.subspan(offset, count)));
    }
    REQUIRE((*sink)->finish());
}

void writeRawBytes(const std::filesystem::path& path, const std::string& bytes) {
    std::error_code ec;
    if (!path.parent_path().empty()) {
        std::filesystem::create_directories(path.parent_path(), ec);
    }
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    REQUIRE(out.is_open());
    out.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    out.flush();
    REQUIRE(out.good());
}

std::string readRawBytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in.is_open());
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

std::uint32_t crc32Bytes(std::string_view data) {
    std::uint32_t crc = 0xFFFFFFFFu;
    for (const char raw : data) {
        const auto ch = static_cast<std::uint8_t>(raw);
        crc ^= ch;
        for (int bit = 0; bit < 8; ++bit) {
            const bool lsb = (crc & 1u) != 0u;
            crc >>= 1u;
            if (lsb) {
                crc ^= 0xEDB88320u;
            }
        }
    }
    return ~crc;
}

void appendLe16(std::string& out, std::uint16_t v) {
    out.push_back(static_cast<char>(v & 0xFFu));
    out.push_back(static_cast<char>((v >> 8u) & 0xFFu));
}

void appendLe32(std::string& out, std::uint32_t v) {
    out.push_back(static_cast<char>(v & 0xFFu));
    out.push_back(static_cast<char>((v >> 8u) & 0xFFu));
    out.push_back(static_cast<char>((v >> 16u) & 0xFFu));
    out.push_back(static_cast<char>((v >> 24u) & 0xFFu));
}

void writeStoredZipFile(const std::filesystem::path& path,
                        std::span<const std::pair<std::string, std::string>> entries) {
    std::string archive;
    std::string centralDir;
    for (const auto& [name, content] : entries) {
        const auto localOffset = static_cast<std::uint32_t>(archive.size());
        const std::uint32_t crc = crc32Bytes(content);
        const auto size32 = static_cast<std::uint32_t>(content.size());
        const auto nameLen = static_cast<std::uint16_t>(name.size());

        appendLe32(archive, 0x04034B50u);
        appendLe16(archive, 20);
        appendLe16(archive, 0);
        appendLe16(archive, 0);
        appendLe16(archive, 0);
        appendLe16(archive, 0);
        appendLe32(archive, crc);
        appendLe32(archive, size32);
        appendLe32(archive, size32);
        appendLe16(archive, nameLen);
        appendLe16(archive, 0);
        archive.append(name);
        archive.append(content);

        appendLe32(centralDir, 0x02014B50u);
        appendLe16(centralDir, 20);
        appendLe16(centralDir, 20);
        appendLe16(centralDir, 0);
        appendLe16(centralDir, 0);
        appendLe16(centralDir, 0);
        appendLe16(centralDir, 0);
        appendLe32(centralDir, crc);
        appendLe32(centralDir, size32);
        appendLe32(centralDir, size32);
        appendLe16(centralDir, nameLen);
        appendLe16(centralDir, 0);
        appendLe16(centralDir, 0);
        appendLe16(centralDir, 0);
        appendLe16(centralDir, 0);
        appendLe32(centralDir, 0);
        appendLe32(centralDir, localOffset);
        centralDir.append(name);
    }

    const auto cdOffset = static_cast<std::uint32_t>(archive.size());
    const auto cdSize = static_cast<std::uint32_t>(centralDir.size());
    const auto entryCount = static_cast<std::uint16_t>(entries.size());
    archive.append(centralDir);

    appendLe32(archive, 0x06054B50u);
    appendLe16(archive, 0);
    appendLe16(archive, 0);
    appendLe16(archive, entryCount);
    appendLe16(archive, entryCount);
    appendLe32(archive, cdSize);
    appendLe32(archive, cdOffset);
    appendLe16(archive, 0);

    writeRawBytes(path, archive);
}

bool sendMousePress(QQuickItem& item, const QPointF& pos, Qt::MouseButton button) {
    QMouseEvent event(QEvent::MouseButtonPress, pos, pos, button, button, Qt::NoModifier);
    return QCoreApplication::sendEvent(&item, &event);
}

bool sendMouseMove(QQuickItem& item, const QPointF& pos, Qt::MouseButton button) {
    QMouseEvent event(QEvent::MouseMove, pos, pos, Qt::NoButton, button, Qt::NoModifier);
    return QCoreApplication::sendEvent(&item, &event);
}

bool sendMouseRelease(QQuickItem& item, const QPointF& pos, Qt::MouseButton button) {
    QMouseEvent event(QEvent::MouseButtonRelease, pos, pos, button, Qt::NoButton, Qt::NoModifier);
    return QCoreApplication::sendEvent(&item, &event);
}

bool sendKeyPress(QQuickItem& item, Qt::Key key) {
    QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
    return QCoreApplication::sendEvent(&item, &event);
}

} // namespace

TEST_CASE("RecordingController: defaults, async attachFile(), sidecar .gnpk, and mix clamping",
          "[app][recording_controller]") {
    TempDir temp("ghostnote-rec-ctrl-attach");
    const std::filesystem::path wavPath = temp.root / "take-1.wav";
    const std::array<double, 3> onsets{0.35, 1.05, 1.75};
    const std::vector<float> samples =
        makeTransientStereoSamples(kTestSampleRate, 2.4, onsets, 330.0);
    writeTestAudioFile(wavPath, AudioFileFormat::Wav, kTestSampleRate, samples);

    const auto expectedSha = recordingFileSha256(wavPath);
    REQUIRE(expectedSha.has_value());

    RecordingController controller;
    CHECK_FALSE(controller.hasRecording());
    CHECK_FALSE(controller.loading());
    CHECK_FALSE(controller.relocated());
    CHECK(controller.error().isEmpty());
    CHECK(controller.recordingName().isEmpty());
    CHECK(controller.resolvedPath().isEmpty());
    CHECK(controller.savedPath().isEmpty());
    CHECK(controller.volume() == Approx(0.8));
    CHECK_FALSE(controller.muted());
    CHECK(controller.referenceA4Hz() == Approx(440.0));
    CHECK(controller.syncPointCount() == 0);
    CHECK(controller.attackCount() == 0);
    CHECK(controller.peakCount() == 0);
    CHECK(controller.peaks() == nullptr);
    CHECK(controller.attacks().empty());

    int loadedSignals = 0;
    int loadingSignals = 0;
    QObject::connect(&controller, &RecordingController::recordingLoaded, [&] { ++loadedSignals; });
    QObject::connect(&controller, &RecordingController::loadingChanged, [&] { ++loadingSignals; });

    controller.attachFile(pathToQString(wavPath));
    CHECK(controller.loading());
    CHECK(loadingSignals == 1);

    REQUIRE(settle([&] { return !controller.loading(); }));
    CHECK(loadedSignals == 1);
    CHECK(loadingSignals == 2);
    CHECK(controller.hasRecording());
    CHECK_FALSE(controller.relocated());
    CHECK(controller.error().isEmpty());
    CHECK(controller.recordingName() == QStringLiteral("take-1.wav"));
    CHECK(controller.resolvedPath() == pathToQString(wavPath));
    CHECK(controller.savedPath() == pathToQString(wavPath));
    REQUIRE(controller.peaks() != nullptr);
    CHECK(controller.peakCount() > 0);
    CHECK(controller.peakCount() == static_cast<int>(controller.peaks()->buckets.size()));
    CHECK(controller.peaks()->sampleRate == kTestSampleRate);
    CHECK(controller.peaks()->sha256 == *expectedSha);
    CHECK(controller.settings().hasSha256());
    CHECK(controller.settings().sha256 == *expectedSha);
    CHECK(controller.attackCount() >= 3);
    CHECK(std::ranges::is_sorted(controller.attacks()));

    const std::filesystem::path sidecar = RecordingController::peakCachePath(wavPath);
    CHECK(sidecar == std::filesystem::path(wavPath).concat(".gnpk"));
    REQUIRE(std::filesystem::is_regular_file(sidecar));
    const auto diskPeaks = readRecordingPeaks(sidecar);
    REQUIRE(diskPeaks.has_value());
    CHECK(*diskPeaks == *controller.peaks());

    // Mix and reference A4 clamping + non-finite rejection.
    controller.setVolume(-0.25);
    CHECK(controller.volume() == Approx(0.0));
    controller.setVolume(1.65);
    CHECK(controller.volume() == Approx(1.65));
    controller.setVolume(3.5);
    CHECK(controller.volume() == Approx(2.0));
    controller.setVolume(std::numeric_limits<double>::quiet_NaN());
    CHECK(controller.volume() == Approx(2.0));

    controller.setMuted(true);
    CHECK(controller.muted());

    controller.setReferenceA4Hz(400.0);
    CHECK(controller.referenceA4Hz() == Approx(kMinReferenceA4Hz));
    controller.setReferenceA4Hz(432.0);
    CHECK(controller.referenceA4Hz() == Approx(432.0));
    controller.setReferenceA4Hz(500.0);
    CHECK(controller.referenceA4Hz() == Approx(kMaxReferenceA4Hz));
    controller.setReferenceA4Hz(std::numeric_limits<double>::infinity());
    CHECK(controller.referenceA4Hz() == Approx(kMaxReferenceA4Hz));

    // Attaching a FLAC file via file:// URL with preserveMixOptions = true keeps mix/tuning
    // while resetting sync points.
    controller.setSyncPoint(0, 0.25);
    REQUIRE(controller.syncPointCount() == 1);

    const std::filesystem::path flacPath = temp.root / "take-2.flac";
    writeTestAudioFile(flacPath, AudioFileFormat::Flac, kTestSampleRate, samples);
    const QString flacUrl = QUrl::fromLocalFile(pathToQString(flacPath)).toString();
    controller.attachFile(flacUrl, {}, true);
    REQUIRE(settle([&] { return !controller.loading(); }));
    CHECK(loadedSignals == 2);
    CHECK(controller.hasRecording());
    CHECK(controller.error().isEmpty());
    CHECK(controller.recordingName() == QStringLiteral("take-2.flac"));
    CHECK(controller.volume() == Approx(2.0));
    CHECK(controller.muted());
    CHECK(controller.referenceA4Hz() == Approx(kMaxReferenceA4Hz));
    CHECK(controller.syncPointCount() == 0);
}

TEST_CASE("RecordingController: .gnpk sidecar cache reuse, SHA-256 invalidation, and cacheDir",
          "[app][recording_controller]") {
    TempDir temp("ghostnote-rec-ctrl-cache");
    const std::filesystem::path wavPath = temp.root / "cached.wav";
    const std::array<double, 2> onsets{0.40, 1.20};
    const std::vector<float> samples =
        makeTransientStereoSamples(kTestSampleRate, 2.0, onsets, 220.0);
    writeTestAudioFile(wavPath, AudioFileFormat::Wav, kTestSampleRate, samples);

    RecordingController first;
    first.attachFile(pathToQString(wavPath));
    REQUIRE(settle([&] { return !first.loading(); }));
    REQUIRE(first.hasRecording());
    REQUIRE(first.peaks() != nullptr);
    REQUIRE(!first.peaks()->buckets.empty());

    const std::filesystem::path sidecar = RecordingController::peakCachePath(wavPath);
    REQUIRE(std::filesystem::is_regular_file(sidecar));
    const PeakPair realFirstBucket = first.peaks()->buckets[0];
    const RecordingSettings savedSettings = first.settings();

    // 1. Write a valid .gnpk with matching SHA-256 and a sentinel first bucket to prove cache
    // reuse.
    const PeakPair sentinel{.low = -42, .high = 42};
    RecordingPeaks customCached = *first.peaks();
    customCached.buckets[0] = sentinel;
    REQUIRE(writeRecordingPeaks(sidecar, customCached));

    RecordingController reused;
    int reusedLoaded = 0;
    QObject::connect(&reused, &RecordingController::recordingLoaded, [&] { ++reusedLoaded; });
    reused.loadSettings(savedSettings);
    REQUIRE(settle([&] { return !reused.loading(); }));
    CHECK(reusedLoaded == 1);
    CHECK(reused.hasRecording());
    CHECK(reused.error().isEmpty());
    REQUIRE(reused.peaks() != nullptr);
    REQUIRE(!reused.peaks()->buckets.empty());
    CHECK(reused.peaks()->buckets[0] == sentinel);

    // 2. Write a .gnpk with mismatched SHA-256 -> must reject cache and recompute real peaks.
    RecordingPeaks wrongSha = customCached;
    wrongSha.sha256[0] ^= 0xFFU;
    REQUIRE(writeRecordingPeaks(sidecar, wrongSha));

    RecordingController recomputed;
    recomputed.loadSettings(savedSettings);
    REQUIRE(settle([&] { return !recomputed.loading(); }));
    CHECK(recomputed.hasRecording());
    CHECK(recomputed.error().isEmpty());
    REQUIRE(recomputed.peaks() != nullptr);
    CHECK(recomputed.peaks()->sha256 == savedSettings.sha256);
    CHECK(recomputed.peaks()->buckets[0] == realFirstBucket);

    // 3. Corrupt sidecar bytes -> must recover cleanly and rewrite valid .gnpk.
    writeRawBytes(sidecar, "GNPK-CORRUPT-HEADER");
    RecordingController repaired;
    repaired.loadSettings(savedSettings);
    REQUIRE(settle([&] { return !repaired.loading(); }));
    CHECK(repaired.hasRecording());
    CHECK(repaired.error().isEmpty());
    REQUIRE(repaired.peaks() != nullptr);
    CHECK(repaired.peaks()->buckets[0] == realFirstBucket);
    const auto repairedDisk = readRecordingPeaks(sidecar);
    REQUIRE(repairedDisk.has_value());
    CHECK(repairedDisk->sha256 == savedSettings.sha256);

    // 4. Custom cacheDirectory writes "<sha256_prefix>.gnpk" inside cacheDir without touching
    // the audio folder.
    const std::filesystem::path audioDir = temp.root / "audio_readonly_sim";
    const std::filesystem::path cacheDir = temp.root / "peak_cache";
    const std::filesystem::path isolatedWav = audioDir / "isolated.wav";
    writeTestAudioFile(isolatedWav, AudioFileFormat::Wav, kTestSampleRate, samples);

    RecordingController customCacheCtrl;
    customCacheCtrl.setCacheDirectory(cacheDir);
    customCacheCtrl.attachFile(pathToQString(isolatedWav));
    REQUIRE(settle([&] { return !customCacheCtrl.loading(); }));
    CHECK(customCacheCtrl.hasRecording());
    CHECK(customCacheCtrl.error().isEmpty());
    CHECK_FALSE(std::filesystem::exists(RecordingController::peakCachePath(isolatedWav)));
    const std::filesystem::path expectedCacheFile =
        RecordingController::peakCachePath(isolatedWav, cacheDir);
    CHECK(expectedCacheFile.parent_path() == cacheDir);
    CHECK(std::filesystem::is_regular_file(expectedCacheFile));
}

TEST_CASE("RecordingController: relocated and renamed files resolve via searchDirs",
          "[app][recording_controller]") {
    TempDir temp("ghostnote-rec-ctrl-relocate");
    const std::filesystem::path oldDir = temp.root / "old_location";
    const std::filesystem::path movedDir = temp.root / "moved_location";
    const std::filesystem::path oldPath = oldDir / "guitar-take.wav";
    const std::filesystem::path movedPath = movedDir / "guitar-take.wav";

    const std::array<double, 2> onsets{0.30, 1.10};
    const std::vector<float> samples =
        makeTransientStereoSamples(kTestSampleRate, 1.8, onsets, 293.66);
    writeTestAudioFile(oldPath, AudioFileFormat::Wav, kTestSampleRate, samples);

    const auto sha = recordingFileSha256(oldPath);
    REQUIRE(sha.has_value());

    std::error_code ec;
    std::filesystem::create_directories(movedDir, ec);
    std::filesystem::rename(oldPath, movedPath, ec);
    REQUIRE_FALSE(ec);
    REQUIRE_FALSE(std::filesystem::exists(oldPath));

    RecordingSettings saved;
    saved.path = pathToUtf8(oldPath);
    saved.sha256 = *sha;
    saved.volume = 1.25;
    saved.referenceA4Hz = 435.0;
    saved.syncPoints = {RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.20}};

    RecordingController relocated;
    relocated.loadSettings(saved, {movedDir});
    REQUIRE(settle([&] { return !relocated.loading(); }));
    CHECK(relocated.hasRecording());
    CHECK(relocated.relocated());
    CHECK(relocated.error().isEmpty());
    CHECK(relocated.savedPath() == pathToQString(oldPath));
    CHECK(relocated.resolvedPath() == pathToQString(movedPath));
    CHECK(relocated.recordingName() == QStringLiteral("guitar-take.wav"));
    CHECK(relocated.volume() == Approx(1.25));
    CHECK(relocated.referenceA4Hz() == Approx(435.0));
    CHECK(relocated.syncPointCount() == 1);

    // Renamed audio file (with a wrong-hash decoy still at oldPath) relocates via SHA-256 scan.
    const std::filesystem::path renamedDir = temp.root / "renamed_location";
    const std::filesystem::path renamedPath = renamedDir / "final-master.flac";
    const std::vector<float> decoySamples =
        makeTransientStereoSamples(kTestSampleRate, 1.2, onsets, 440.0);
    writeTestAudioFile(oldPath, AudioFileFormat::Wav, kTestSampleRate, decoySamples);
    writeTestAudioFile(renamedPath, AudioFileFormat::Flac, kTestSampleRate, samples);
    const auto flacSha = recordingFileSha256(renamedPath);
    REQUIRE(flacSha.has_value());

    RecordingSettings renamedSaved;
    renamedSaved.path = pathToUtf8(oldPath);
    renamedSaved.sha256 = *flacSha;

    RecordingController relocatedRenamed;
    relocatedRenamed.loadSettings(renamedSaved, {renamedDir});
    REQUIRE(settle([&] { return !relocatedRenamed.loading(); }));
    CHECK(relocatedRenamed.hasRecording());
    CHECK(relocatedRenamed.relocated());
    CHECK(relocatedRenamed.savedPath() == pathToQString(oldPath));
    CHECK(relocatedRenamed.resolvedPath() == pathToQString(renamedPath));
    CHECK(relocatedRenamed.recordingName() == QStringLiteral("final-master.flac"));
}

TEST_CASE("RecordingController: superseding rapid requests, clearRecording, and mid-job destroy",
          "[app][recording_controller]") {
    TempDir temp("ghostnote-rec-ctrl-supersede");
    const std::filesystem::path wav1 = temp.root / "first.wav";
    const std::filesystem::path wav2 = temp.root / "second.wav";
    const std::filesystem::path wav3 = temp.root / "third.wav";

    const std::array<double, 3> onsets1{0.25, 0.80, 1.40};
    const std::array<double, 4> onsets3{0.20, 0.70, 1.30, 1.90};
    writeTestAudioFile(wav1, AudioFileFormat::Wav, kTestSampleRate,
                       makeTransientStereoSamples(kTestSampleRate, 2.0, onsets1, 220.0));
    writeTestAudioFile(wav2, AudioFileFormat::Wav, kTestSampleRate,
                       makeTransientStereoSamples(kTestSampleRate, 2.2, onsets1, 330.0));
    writeTestAudioFile(wav3, AudioFileFormat::Wav, kTestSampleRate,
                       makeTransientStereoSamples(kTestSampleRate, 2.5, onsets3, 440.0));
    const auto sha3 = recordingFileSha256(wav3);
    REQUIRE(sha3.has_value());

    // 1. Rapid consecutive attachFile calls: only latest request wins.
    {
        RecordingController controller;
        int loadedCount = 0;
        QObject::connect(&controller, &RecordingController::recordingLoaded,
                         [&] { ++loadedCount; });

        controller.attachFile(pathToQString(wav1));
        controller.attachFile(pathToQString(wav2));
        controller.attachFile(pathToQString(wav3));
        CHECK(controller.loading());

        REQUIRE(settle([&] { return !controller.loading(); }));
        CHECK(loadedCount == 1);
        CHECK(controller.hasRecording());
        CHECK(controller.error().isEmpty());
        CHECK(controller.resolvedPath() == pathToQString(wav3));
        CHECK(controller.recordingName() == QStringLiteral("third.wav"));
        REQUIRE(controller.peaks() != nullptr);
        CHECK(controller.peaks()->sha256 == *sha3);
    }

    // 2. attachFile followed immediately by clearRecording settles empty with zero loaded signals.
    {
        RecordingController controller;
        int loadedCount = 0;
        QObject::connect(&controller, &RecordingController::recordingLoaded,
                         [&] { ++loadedCount; });

        controller.attachFile(pathToQString(wav1));
        controller.clearRecording();
        REQUIRE(settle([&] { return !controller.loading(); }));
        CHECK(loadedCount == 0);
        CHECK_FALSE(controller.hasRecording());
        CHECK(controller.peaks() == nullptr);
        CHECK(controller.attacks().empty());
        CHECK(controller.peakCount() == 0);
        CHECK(controller.attackCount() == 0);
        CHECK(controller.resolvedPath().isEmpty());
        CHECK(controller.savedPath().isEmpty());
        CHECK(controller.error().isEmpty());
    }

    // 3. Destroy RecordingController mid-job: zero crashes or use-after-free.
    {
        auto controller = std::make_unique<RecordingController>();
        controller->attachFile(pathToQString(wav3));
        controller->attachFile(pathToQString(wav2));
        controller.reset();
        pump(30);
        REQUIRE(QThreadPool::globalInstance()->waitForDone(5000));
        pump(30);
    }
}

TEST_CASE("RecordingController: missing, empty, and corrupt files settle cleanly with error",
          "[app][recording_controller]") {
    TempDir temp("ghostnote-rec-ctrl-errors");
    const std::filesystem::path validWav = temp.root / "valid.wav";
    const std::filesystem::path missingWav = temp.root / "does-not-exist.wav";
    const std::filesystem::path corruptWav = temp.root / "corrupt.wav";

    const std::array<double, 2> onsets{0.30, 0.90};
    writeTestAudioFile(validWav, AudioFileFormat::Wav, kTestSampleRate,
                       makeTransientStereoSamples(kTestSampleRate, 1.5, onsets, 261.63));
    writeRawBytes(corruptWav, "RIFF-not-really-valid-audio-data");

    RecordingController controller;
    RecordingLaneView view;
    controller.bindLaneView(&view);

    // Empty path fails cleanly without launching worker.
    controller.attachFile(QString());
    CHECK_FALSE(controller.loading());
    CHECK_FALSE(controller.hasRecording());
    CHECK_FALSE(controller.error().isEmpty());

    // Missing file fails cleanly.
    controller.attachFile(pathToQString(missingWav));
    REQUIRE(settle([&] { return !controller.loading(); }));
    CHECK_FALSE(controller.hasRecording());
    CHECK_FALSE(controller.error().isEmpty());
    CHECK(controller.peaks() == nullptr);
    CHECK(controller.attacks().empty());

    // Corrupt audio file fails cleanly without throwing.
    controller.attachFile(pathToQString(corruptWav));
    REQUIRE(settle([&] { return !controller.loading(); }));
    CHECK_FALSE(controller.hasRecording());
    CHECK_FALSE(controller.error().isEmpty());

    // Loading valid file populates both controller and view, then subsequent missing load clears
    // both.
    controller.attachFile(pathToQString(validWav));
    REQUIRE(settle([&] { return !controller.loading(); }));
    REQUIRE(controller.hasRecording());
    REQUIRE(controller.error().isEmpty());
    REQUIRE(view.hasRecording());

    controller.attachFile(pathToQString(missingWav));
    REQUIRE(settle([&] { return !controller.loading(); }));
    CHECK_FALSE(controller.hasRecording());
    CHECK_FALSE(controller.error().isEmpty());
    CHECK_FALSE(view.hasRecording());
}

TEST_CASE("RecordingController: sync mutations and bidirectional RecordingLaneView binding",
          "[app][recording_controller]") {
    TempDir temp("ghostnote-rec-ctrl-view");
    const std::filesystem::path wavPath = temp.root / "band-take.wav";
    const std::array<double, 3> onsets{0.40, 2.40, 4.40};
    writeTestAudioFile(wavPath, AudioFileFormat::Wav, kTestSampleRate,
                       makeTransientStereoSamples(kTestSampleRate, 5.0, onsets, 220.0));

    SongToEdit loaded("new");
    ScoreDocument& doc = loaded.score;
    doc.setMeasureCount(4); // 4/4 at 120 BPM -> 2.0 s per measure
    REQUIRE(loaded.laidOut());

    QQuickWindow window;
    window.resize(900, 120);

    TimeAxis axis;
    axis.setSequence(doc.sequence(), doc.sequenceSong());
    QObject::connect(&doc, &ScoreDocument::sequenceChanged, &axis,
                     [&] { axis.setSequence(doc.sequence(), doc.sequenceSong()); });
    axis.setWidth(900.0);
    axis.scrollTo(0.0);
    axis.zoomAround(100.0 / axis.pixelsPerSecond(), 0.0);
    REQUIRE(axis.pixelsPerSecond() == Approx(100.0));

    RecordingLaneView view(window.contentItem());
    view.setSize(QSizeF(900.0, 96.0));
    view.setAxis(&axis);
    view.setDocument(&doc);
    view.setSnapToAttacks(false);

    RecordingController controller;
    int settingsSignals = 0;
    int syncSignals = 0;
    QObject::connect(&controller, &RecordingController::settingsChanged,
                     [&] { ++settingsSignals; });
    QObject::connect(&controller, &RecordingController::syncPointsChanged, [&] { ++syncSignals; });

    controller.bindLaneView(&view);
    CHECK(controller.laneView() == &view);

    controller.attachFile(pathToQString(wavPath));
    REQUIRE(settle([&] { return !controller.loading(); }));
    REQUIRE(controller.hasRecording());
    CHECK(view.hasRecording());
    CHECK(view.recordingName() == QStringLiteral("band-take.wav"));
    CHECK(view.peaks() == controller.peaks());
    CHECK(view.attackSeconds() == controller.attacks());

    // Controller sync point mutations push cleanly to RecordingLaneView.
    controller.setFirstDownbeat(0.25);
    controller.setSyncPoint(2, 4.25);
    REQUIRE(controller.syncPointCount() == 2);
    REQUIRE(view.syncPointCount() == 2);
    CHECK(controller.settings().syncPoints ==
          std::vector<RecordingSyncPoint>{{.measure = 0, .recordingSeconds = 0.25},
                                          {.measure = 2, .recordingSeconds = 4.25}});
    CHECK(view.syncPoints() == controller.settings().syncPoints);

    // Reference tuning propagates to bound lane view.
    controller.setReferenceA4Hz(432.0);
    CHECK(view.referenceA4Hz() == Approx(432.0));

    // Paint view so marker geometry is built, then drag inferred marker 1 via mouse events.
    QImage frame(900, 96, QImage::Format_ARGB32_Premultiplied);
    frame.fill(Qt::white);
    {
        QPainter painter(&frame);
        view.paint(&painter);
    }
    REQUIRE(view.geometry().markers.size() >= 3);
    REQUIRE_FALSE(view.geometry().markers[1].pinned);
    const double m1X = view.geometry().markers[1].x;

    const int syncBeforeDrag = syncSignals;
    const int settingsBeforeDrag = settingsSignals;
    REQUIRE(sendMousePress(view, QPointF(m1X, 20.0), Qt::LeftButton));
    REQUIRE(sendMouseMove(view, QPointF(m1X + 20.0, 20.0), Qt::LeftButton));
    REQUIRE(sendMouseRelease(view, QPointF(m1X + 20.0, 20.0), Qt::LeftButton));

    CHECK(syncSignals == syncBeforeDrag + 1);
    CHECK(settingsSignals == settingsBeforeDrag + 1);
    REQUIRE(controller.syncPointCount() == 3);
    CHECK(controller.settings().syncPoints[1].measure == 1);
    CHECK(controller.settings().syncPoints[1].recordingSeconds == Approx(2.45));
    CHECK(view.syncPoints() == controller.settings().syncPoints);

    // Repaint with pinned marker 1 focused, then press Delete -> removes measure 1 on controller.
    {
        QPainter painter(&frame);
        view.paint(&painter);
    }
    REQUIRE(view.geometry().markers[1].pinned);
    REQUIRE(sendKeyPress(view, Qt::Key_Delete));
    CHECK(controller.syncPointCount() == 2);
    CHECK(controller.settings().syncPoints ==
          std::vector<RecordingSyncPoint>{{.measure = 0, .recordingSeconds = 0.25},
                                          {.measure = 2, .recordingSeconds = 4.25}});
    CHECK(view.syncPoints() == controller.settings().syncPoints);

    // Direct signals (syncPointPinned & firstDownbeatRequested) also update controller.
    emit view.syncPointPinned(3, 6.50);
    CHECK(controller.syncPointCount() == 3);
    CHECK(controller.settings().syncPoints.back() ==
          RecordingSyncPoint{.measure = 3, .recordingSeconds = 6.50});

    emit view.firstDownbeatRequested(0.50);
    CHECK(controller.settings().syncPoints.front() ==
          RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.50});

    // Clear resets controller and bound view.
    controller.clearRecording();
    CHECK_FALSE(controller.hasRecording());
    CHECK(controller.syncPointCount() == 0);
    CHECK_FALSE(view.hasRecording());
    CHECK(view.syncPointCount() == 0);

    // Binding after load immediately populates the newly bound view; bindLaneView(nullptr) unbinds.
    controller.attachFile(pathToQString(wavPath));
    REQUIRE(settle([&] { return !controller.loading(); }));
    controller.setSyncPoint(0, 0.15);

    RecordingLaneView lateView;
    controller.bindLaneView(&lateView);
    CHECK(lateView.hasRecording());
    CHECK(lateView.peaks() == controller.peaks());
    CHECK(lateView.syncPoints() == controller.settings().syncPoints);

    controller.bindLaneView(nullptr);
    CHECK(controller.laneView() == nullptr);
    emit lateView.syncPointPinned(1, 2.50);
    CHECK(controller.syncPointCount() == 1); // disconnected cleanly
}

TEST_CASE("ScoreDocument persists recording attachment through undo, redo, .ghost save, and "
          "hash relocation",
          "[app][recording_controller]") {
    TempDir temp("score_doc_recording_roundtrip");
    const std::filesystem::path originalWav = temp.root / "original" / "session-take.wav";
    const std::filesystem::path songPath = temp.root / "song.ghost";
    const std::array onsets{0.2, 0.7};
    const auto samples = makeTransientStereoSamples(kTestSampleRate, 1.5, onsets);
    writeTestAudioFile(originalWav, AudioFileFormat::Wav, kTestSampleRate, samples);
    const auto sha = recordingFileSha256(originalWav);
    REQUIRE(sha.has_value());

    ScoreDocument doc;
    doc.newSong(QStringLiteral("acoustic-guitar"));
    REQUIRE(settle([&] { return !doc.busy(); }));
    CHECK_FALSE(doc.songRecording().has_value());
    CHECK_FALSE(doc.canUndo());

    int attachmentSignals = 0;
    QObject::connect(&doc, &ScoreDocument::recordingAttachmentChanged,
                     [&] { ++attachmentSignals; });

    RecordingSettings initial;
    initial.path = pathToUtf8(originalWav);
    initial.sha256 = *sha;
    initial.volume = 0.65;
    initial.muted = true;
    initial.referenceA4Hz = 435.0;
    initial.syncPoints = {{.measure = 0, .recordingSeconds = 0.25},
                          {.measure = 2, .recordingSeconds = 3.75}};
    doc.setSongRecording(initial, QStringLiteral("Attach recording"));
    CHECK(attachmentSignals == 1);
    REQUIRE(doc.canUndo());
    CHECK(doc.undoName() == QStringLiteral("Attach recording"));
    REQUIRE(doc.songRecording().has_value());
    CHECK(*doc.songRecording() == initial);

    RecordingSettings updated = initial;
    updated.volume = 1.1;
    updated.muted = false;
    doc.setSongRecording(updated, QStringLiteral("Change recording volume"));
    CHECK(attachmentSignals == 2);
    CHECK(doc.undoName() == QStringLiteral("Change recording volume"));

    doc.undo();
    CHECK(attachmentSignals == 3);
    REQUIRE(doc.songRecording().has_value());
    CHECK(doc.songRecording()->volume == Approx(0.65));
    CHECK(doc.songRecording()->muted);

    doc.redo();
    CHECK(attachmentSignals == 4);
    REQUIRE(doc.songRecording().has_value());
    CHECK(doc.songRecording()->volume == Approx(1.1));
    CHECK_FALSE(doc.songRecording()->muted);

    bool saveDone = false;
    bool saveOk = false;
    QObject::connect(&doc, &ScoreDocument::saveFinished, [&](const QUrl&, bool ok) {
        saveDone = true;
        saveOk = ok;
    });
    doc.save(QUrl::fromLocalFile(pathToQString(songPath)));
    REQUIRE(settle([&] { return saveDone; }));
    REQUIRE(saveOk);

    // Move and rename the audio file next to the .ghost file so relocation must match SHA-256.
    const std::filesystem::path movedWav = temp.root / "renamed-take.wav";
    std::filesystem::rename(originalWav, movedWav);
    std::error_code ec;
    std::filesystem::remove_all(temp.root / "original", ec);

    ScoreDocument reopened;
    RecordingController controller;
    controller.setDocument(&reopened);

    reopened.open(QUrl::fromLocalFile(pathToQString(songPath)));
    REQUIRE(settle([&] { return !reopened.busy(); }));
    REQUIRE(settle([&] { return !controller.loading(); }));

    CHECK_FALSE(reopened.modified());
    CHECK_FALSE(reopened.canUndo());
    REQUIRE(controller.hasRecording());
    CHECK(controller.relocated());
    CHECK(std::filesystem::equivalent(
        std::filesystem::path(controller.resolvedPath().toStdU16String()), movedWav));
    CHECK(controller.volume() == Approx(1.1));
    CHECK_FALSE(controller.muted());
    CHECK(controller.referenceA4Hz() == Approx(435.0));
    CHECK(controller.settings().syncPoints == initial.syncPoints);
}

TEST_CASE("A recording that follows the play order keeps and edits the pins of each repeat",
          "[app][recording_controller]") {
    TempDir temp("recording_play_order_pins");
    const std::filesystem::path wavPath = temp.root / "band.wav";
    const std::array onsets{0.2, 0.7};
    writeTestAudioFile(wavPath, AudioFileFormat::Wav, kTestSampleRate,
                       makeTransientStereoSamples(kTestSampleRate, 1.5, onsets));
    const auto sha = recordingFileSha256(wavPath);
    REQUIRE(sha.has_value());

    ScoreDocument doc;
    doc.newSong(QStringLiteral("acoustic-guitar"));
    REQUIRE(settle([&] { return !doc.busy(); }));

    RecordingSettings settings;
    settings.path = pathToUtf8(wavPath);
    settings.sha256 = *sha;
    settings.syncPoints = {{.measure = 0, .recordingSeconds = 0.25},
                           {.measure = 0, .recordingSeconds = 1.0, .position = 0.5},
                           {.measure = 0, .recordingSeconds = 5.0, .occurrence = 1}};
    settings.followsPlayOrder = true;
    doc.setSongRecording(settings, QStringLiteral("Attach recording"));
    REQUIRE(doc.songRecording().has_value());
    CHECK(*doc.songRecording() == settings);

    RecordingController controller;
    controller.setDocument(&doc);
    REQUIRE(settle([&] { return !controller.loading(); }));
    REQUIRE(controller.hasRecording());

    controller.setSyncPoint(0, 4.5, 1);
    std::vector<RecordingSyncPoint> expected = settings.syncPoints;
    expected.back().recordingSeconds = 4.5;
    CHECK(controller.settings().syncPoints == expected);
    CHECK(doc.songRecording()->syncPoints == expected);
    CHECK(doc.songRecording()->followsPlayOrder);

    controller.removeSyncPoint(0);
    CHECK(
        controller.settings().syncPoints ==
        std::vector<RecordingSyncPoint>{{.measure = 0, .recordingSeconds = 4.5, .occurrence = 1}});
    doc.undo();
    CHECK(controller.settings().syncPoints == expected);
}

TEST_CASE("RecordingController and ScoreDocument synchronize edits, undo/redo, previewVolume, and "
          "newSong cleanly",
          "[app][recording_controller]") {
    TempDir temp("recording_doc_sync");
    const std::filesystem::path wavPath = temp.root / "band.wav";
    const std::array onsets{0.2, 0.65};
    const auto samples = makeTransientStereoSamples(kTestSampleRate, 1.5, onsets);
    writeTestAudioFile(wavPath, AudioFileFormat::Wav, kTestSampleRate, samples);

    ScoreDocument doc;
    doc.newSong(QStringLiteral("acoustic-guitar"));
    REQUIRE(settle([&] { return !doc.busy(); }));

    RecordingController controller;
    controller.setDocument(&doc);
    CHECK(controller.document() == &doc);

    // Attaching a missing file sets an error without creating a spurious undo step.
    controller.attachFile(pathToQString(temp.root / "missing.wav"));
    REQUIRE(settle([&] { return !controller.loading(); }));
    CHECK_FALSE(controller.hasRecording());
    CHECK_FALSE(controller.error().isEmpty());
    CHECK_FALSE(doc.canUndo());

    // Attaching a valid file creates one undo step with verified path and SHA-256.
    controller.attachFile(pathToQString(wavPath));
    REQUIRE(settle([&] { return !controller.loading(); }));
    REQUIRE(controller.hasRecording());
    REQUIRE(doc.canUndo());
    CHECK(doc.undoName() == QStringLiteral("Attach recording"));
    REQUIRE(doc.songRecording().has_value());
    CHECK(doc.songRecording()->hasSha256());

    controller.setFirstDownbeat(0.2);
    CHECK(doc.undoName() == QStringLiteral("Set first downbeat"));

    controller.setSyncPoint(2, 4.0);
    CHECK(doc.undoName() == QStringLiteral("Move recording sync point"));

    // previewVolume updates live audio state without adding an undo step; setVolume commits once.
    int historySignals = 0;
    QObject::connect(&doc, &ScoreDocument::historyChanged, [&] { ++historySignals; });
    controller.previewVolume(0.35);
    CHECK(controller.volume() == Approx(0.35));
    CHECK(historySignals == 0);
    CHECK(doc.undoName() == QStringLiteral("Move recording sync point"));
    CHECK(doc.songRecording()->volume == Approx(0.8));

    controller.setVolume(0.35);
    CHECK(historySignals == 1);
    CHECK(doc.undoName() == QStringLiteral("Change recording volume"));
    CHECK(doc.songRecording()->volume == Approx(0.35));

    controller.setMuted(true);
    CHECK(historySignals == 2);
    CHECK(doc.undoName() == QStringLiteral("Mute recording"));

    controller.setReferenceA4Hz(432.0);
    CHECK(historySignals == 3);
    CHECK(doc.undoName() == QStringLiteral("Change recording tuning"));

    // Undoing mix/sync edits updates RecordingController in-place without dropping loaded peaks.
    doc.undo();
    CHECK_FALSE(controller.loading());
    CHECK(controller.hasRecording());
    CHECK(controller.referenceA4Hz() == Approx(440.0));

    doc.undo();
    CHECK_FALSE(controller.muted());

    doc.undo();
    CHECK(controller.volume() == Approx(0.8));

    doc.undo();
    CHECK(controller.syncPointCount() == 1);

    doc.undo();
    CHECK(controller.syncPointCount() == 0);

    // Undoing the initial attach removes the recording.
    doc.undo();
    CHECK_FALSE(controller.hasRecording());
    CHECK_FALSE(doc.canUndo());

    // Redoing re-attaches and reloads the recording cleanly.
    doc.redo();
    REQUIRE(settle([&] { return !controller.loading(); }));
    CHECK(controller.hasRecording());
    CHECK(controller.resolvedPath() == pathToQString(wavPath));

    // Starting a new song clears the controller cleanly.
    doc.newSong(QStringLiteral("acoustic-guitar"));
    REQUIRE(settle([&] { return !doc.busy(); }));
    CHECK_FALSE(controller.hasRecording());
    CHECK(controller.error().isEmpty());
}

namespace {

void writeEmbeddedRecordingGp(const std::filesystem::path& path, const std::string& wavBytes) {
    const std::string embeddedGpif = R"(<?xml version="1.0" encoding="utf-8"?>
<GPIF>
  <Score><Title><![CDATA[Embedded GP]]></Title></Score>
  <BackingTrack>
    <Name><![CDATA[Backing]]></Name>
    <AssetId>0</AssetId>
    <Enabled>true</Enabled>
    <PlaybackState>Default</PlaybackState>
    <ChannelStrip><Parameters>0 0 0 0 0 0 0 0 0 0 0 0 0.6</Parameters></ChannelStrip>
  </BackingTrack>
  <Assets>
    <Asset id="0">
      <EmbeddedFilePath><![CDATA[Assets/backing.wav]]></EmbeddedFilePath>
      <EmbeddedFileStoredPath><![CDATA[Content/Assets/backing.wav]]></EmbeddedFileStoredPath>
    </Asset>
  </Assets>
  <MasterTrack>
    <Tracks>0</Tracks>
    <Automations>
      <Automation><Type>Tempo</Type><Bar>0</Bar><Position>0</Position><Value>120 2</Value></Automation>
      <Automation><Type>SyncPoint</Type><Bar>0</Bar><Position>0</Position><Value><SyncPointValue><Seconds>0.0</Seconds></SyncPointValue></Value></Automation>
      <Automation><Type>SyncPoint</Type><Bar>1</Bar><Position>0</Position><Value><SyncPointValue><Seconds>1.0</Seconds></SyncPointValue></Value></Automation>
    </Automations>
  </MasterTrack>
  <Tracks>
    <Track id="0">
      <Name><![CDATA[Piano]]></Name>
      <Sounds><Sound><MIDI><Program>0</Program></MIDI></Sound></Sounds>
      <Staves><Staff><Properties></Properties></Staff></Staves>
    </Track>
  </Tracks>
  <MasterBars>
    <MasterBar><Time>4/4</Time><Bars>0</Bars></MasterBar>
    <MasterBar><Time>4/4</Time><Bars>1</Bars></MasterBar>
  </MasterBars>
  <Bars>
    <Bar id="0"><Clef>G2</Clef><Voices>0 -1 -1 -1</Voices></Bar>
    <Bar id="1"><Clef>G2</Clef><Voices>1 -1 -1 -1</Voices></Bar>
  </Bars>
  <Voices>
    <Voice id="0"><Beats>0</Beats></Voice>
    <Voice id="1"><Beats>1</Beats></Voice>
  </Voices>
  <Beats>
    <Beat id="0"><Rhythm ref="0"/></Beat>
    <Beat id="1"><Rhythm ref="0"/></Beat>
  </Beats>
  <Rhythms><Rhythm id="0"><NoteValue>Whole</NoteValue></Rhythm></Rhythms>
</GPIF>)";

    const std::array<std::pair<std::string, std::string>, 2> embeddedEntries = {{
        {"Content/score.gpif", embeddedGpif},
        {"Content/Assets/backing.wav", wavBytes},
    }};
    writeStoredZipFile(path, embeddedEntries);
}

void saveScore(ScoreDocument& doc, const std::filesystem::path& path) {
    std::optional<bool> result;
    const auto connection = QObject::connect(&doc, &ScoreDocument::saveFinished,
                                             [&result](const QUrl&, bool ok) { result = ok; });
    doc.save(QUrl::fromLocalFile(pathToQString(path)));
    const bool finished = settle([&] { return result.has_value(); });
    QObject::disconnect(connection);
    REQUIRE(finished);
    REQUIRE(*result);
}

void openScore(ScoreDocument& doc, RecordingController& controller,
               const std::filesystem::path& path) {
    controller.setDocument(&doc);
    const QUrl url = QUrl::fromLocalFile(pathToQString(path));
    doc.open(url);
    REQUIRE(settle([&] { return !doc.busy(); }));
    REQUIRE(doc.source() == url);
    REQUIRE(settle([&] { return !controller.loading(); }));
}

} // namespace

TEST_CASE("Saving a Guitar Pro score preserves its embedded recording after reopening",
          "[app][recording_controller]") {
    TempDir temp("save_embedded_recording");
    const auto wav = temp.root / "source.wav";
    const std::array onsets{0.2, 0.8};
    writeTestAudioFile(wav, AudioFileFormat::Wav, kTestSampleRate,
                       makeTransientStereoSamples(kTestSampleRate, 1.5, onsets));
    const auto gp = temp.root / "source.gp";
    writeEmbeddedRecordingGp(gp, readRawBytes(wav));
    REQUIRE(std::filesystem::remove(wav));
    const auto saved = temp.root / "saved.ghost";
    {
        ScoreDocument doc;
        RecordingController controller;
        openScore(doc, controller, gp);
        REQUIRE(controller.hasRecording());
        controller.setVolume(0.35);
        saveScore(doc, saved);
    }
    ScoreDocument doc;
    RecordingController controller;
    openScore(doc, controller, saved);
    INFO(controller.error().toStdString());
    REQUIRE(controller.hasRecording());
    CHECK(controller.volume() == Approx(0.35));
    CHECK(controller.syncPointCount() == 2);
}

TEST_CASE("Save As preserves a recording found at its relocated path",
          "[app][recording_controller]") {
    TempDir temp("save_as_relocated_recording");
    const auto original = temp.root / "original";
    const auto copy = temp.root / "copy";
    const auto audio = temp.root / "old.wav";
    const auto moved = original / "moved.wav";
    const auto score = original / "source.ghost";
    const auto saved = copy / "copy.ghost";
    REQUIRE(std::filesystem::create_directory(original));
    REQUIRE(std::filesystem::create_directory(copy));
    const std::array onsets{0.2, 0.8};
    writeTestAudioFile(audio, AudioFileFormat::Wav, kTestSampleRate,
                       makeTransientStereoSamples(kTestSampleRate, 1.5, onsets));
    {
        ScoreDocument doc;
        RecordingController controller;
        controller.setDocument(&doc);
        doc.newSong(QStringLiteral("acoustic-guitar"));
        REQUIRE(settle([&] { return !doc.busy(); }));
        controller.attachFile(pathToQString(audio));
        REQUIRE(settle([&] { return !controller.loading(); }));
        REQUIRE(controller.hasRecording());
        saveScore(doc, score);
    }
    std::filesystem::rename(audio, moved);
    {
        ScoreDocument doc;
        RecordingController controller;
        openScore(doc, controller, score);
        REQUIRE(controller.hasRecording());
        REQUIRE(controller.relocated());
        REQUIRE(std::filesystem::equivalent(
            std::filesystem::path(controller.resolvedPath().toStdU16String()), moved));
        CHECK_FALSE(doc.modified());
        CHECK_FALSE(doc.canUndo());
        saveScore(doc, saved);
        controller.setDocument(nullptr);
        controller.setDocument(&doc);
        REQUIRE(settle([&] { return !controller.loading(); }));
        CHECK(controller.hasRecording());
    }
    ScoreDocument doc;
    RecordingController controller;
    openScore(doc, controller, saved);
    INFO(controller.error().toStdString());
    REQUIRE(controller.hasRecording());
    CHECK(std::filesystem::equivalent(
        std::filesystem::path(controller.resolvedPath().toStdU16String()), moved));
}

TEST_CASE("An invalid replacement leaves the document's recording available",
          "[app][recording_controller]") {
    TempDir temp("rejected_recording_replacement");
    const auto audio = temp.root / "good.wav";
    const auto corrupt = temp.root / "bad.wav";
    const std::array onsets{0.2, 0.8};
    writeTestAudioFile(audio, AudioFileFormat::Wav, kTestSampleRate,
                       makeTransientStereoSamples(kTestSampleRate, 1.5, onsets));
    writeRawBytes(corrupt, "not a WAV");

    ScoreDocument doc;
    RecordingController controller;
    controller.setDocument(&doc);
    doc.newSong(QStringLiteral("acoustic-guitar"));
    REQUIRE(settle([&] { return !doc.busy(); }));
    controller.attachFile(pathToQString(audio));
    REQUIRE(settle([&] { return !controller.loading(); }));
    REQUIRE(controller.hasRecording());
    controller.setVolume(0.35);
    const auto previous = doc.songRecording();
    REQUIRE(previous.has_value());

    controller.attachFile(pathToQString(corrupt));
    CHECK(controller.hasRecording());
    REQUIRE(settle([&] { return !controller.loading(); }));
    CHECK_FALSE(controller.error().isEmpty());
    CHECK(controller.hasRecording());
    CHECK(controller.resolvedPath() == pathToQString(audio));
    CHECK(controller.volume() == Approx(0.35));
    CHECK(doc.songRecording() == previous);
}

TEST_CASE("Removing a Guitar Pro recording is one undoable edit", "[app][recording_controller]") {
    TempDir temp("undo_imported_recording_removal");
    const auto wav = temp.root / "source.wav";
    const std::array onsets{0.2, 0.8};
    writeTestAudioFile(wav, AudioFileFormat::Wav, kTestSampleRate,
                       makeTransientStereoSamples(kTestSampleRate, 1.5, onsets));
    const auto gp = temp.root / "source.gp";
    writeEmbeddedRecordingGp(gp, readRawBytes(wav));

    ScoreDocument doc;
    RecordingController controller;
    openScore(doc, controller, gp);
    REQUIRE(controller.hasRecording());
    REQUIRE_FALSE(doc.modified());
    REQUIRE_FALSE(doc.canUndo());

    controller.clearRecording();
    CHECK_FALSE(controller.hasRecording());
    CHECK(doc.modified());
    REQUIRE(doc.canUndo());

    doc.undo();
    REQUIRE(settle([&] { return !controller.loading(); }));
    CHECK(controller.hasRecording());
    CHECK(controller.volume() == Approx(0.6));
    CHECK_FALSE(doc.modified());

    doc.redo();
    CHECK_FALSE(controller.hasRecording());
    CHECK(doc.modified());
}

TEST_CASE("RecordingController loads embedded and linked Guitar Pro recordings asynchronously",
          "[app][recording_controller]") {
    TempDir temp("gp_recording_controller");
    const std::filesystem::path wavPath = temp.root / "linked-take.wav";
    const std::array onsets{0.2, 0.8};
    const auto samples = makeTransientStereoSamples(kTestSampleRate, 1.5, onsets);
    writeTestAudioFile(wavPath, AudioFileFormat::Wav, kTestSampleRate, samples);
    const std::string wavBytes = readRawBytes(wavPath);

    const std::filesystem::path embeddedGp = temp.root / "embedded.gp";
    writeEmbeddedRecordingGp(embeddedGp, wavBytes);

    // 1. Opening a .gp with embedded audio auto-loads it into temp dir without dirtying the doc.
    ScoreDocument doc;
    RecordingController controller;
    controller.setDocument(&doc);
    doc.open(QUrl::fromLocalFile(pathToQString(embeddedGp)));
    REQUIRE(settle([&] { return !doc.busy(); }));
    REQUIRE(settle([&] { return !controller.loading(); }));

    CHECK_FALSE(doc.modified());
    CHECK_FALSE(doc.canUndo());
    REQUIRE(controller.hasRecording());
    CHECK(controller.error().isEmpty());
    CHECK(controller.volume() == Approx(0.6));
    CHECK(controller.syncPointCount() == 2);
    CHECK(controller.settings().syncPoints ==
          std::vector<RecordingSyncPoint>{{.measure = 0, .recordingSeconds = 0.0},
                                          {.measure = 1, .recordingSeconds = 1.0}});
    const std::filesystem::path extractedTempDir =
        std::filesystem::path(controller.resolvedPath().toStdU16String()).parent_path();
    CHECK(std::filesystem::exists(extractedTempDir));

    // Starting a new song clears the controller and cleans up the extracted temp directory.
    doc.newSong(QStringLiteral("acoustic-guitar"));
    REQUIRE(settle([&] { return !doc.busy(); }));
    CHECK_FALSE(controller.hasRecording());
    CHECK_FALSE(std::filesystem::exists(extractedTempDir));

    // 2. Linked Windows-style path resolves cleanly against the .gp folder on every platform.
    const std::string linkedGpif = R"(<?xml version="1.0" encoding="utf-8"?>
<GPIF>
  <Score><Title><![CDATA[Linked GP]]></Title></Score>
  <BackingTrack>
    <Name><![CDATA[Linked]]></Name>
    <OriginalFilePath><![CDATA[C:\Users\Artist\Audio\linked-take.wav]]></OriginalFilePath>
    <Enabled>true</Enabled>
    <PlaybackState>Default</PlaybackState>
  </BackingTrack>
  <MasterTrack><Tracks>0</Tracks></MasterTrack>
  <Tracks>
    <Track id="0">
      <Name><![CDATA[Piano]]></Name>
      <Sounds><Sound><MIDI><Program>0</Program></MIDI></Sound></Sounds>
      <Staves><Staff><Properties></Properties></Staff></Staves>
    </Track>
  </Tracks>
  <MasterBars><MasterBar><Time>4/4</Time><Bars>0</Bars></MasterBar></MasterBars>
  <Bars><Bar id="0"><Clef>G2</Clef><Voices>0 -1 -1 -1</Voices></Bar></Bars>
  <Voices><Voice id="0"><Beats>0</Beats></Voice></Voices>
  <Beats><Beat id="0"><Rhythm ref="0"/></Beat></Beats>
  <Rhythms><Rhythm id="0"><NoteValue>Whole</NoteValue></Rhythm></Rhythms>
</GPIF>)";
    const std::filesystem::path linkedGp = temp.root / "linked.gp";
    const std::array<std::pair<std::string, std::string>, 1> linkedEntries = {{
        {"Content/score.gpif", linkedGpif},
    }};
    writeStoredZipFile(linkedGp, linkedEntries);

    controller.loadFromGuitarPro(pathToQString(linkedGp));
    REQUIRE(settle([&] { return !controller.loading(); }));
    REQUIRE(controller.hasRecording());
    CHECK(controller.error().isEmpty());
    CHECK(controller.resolvedPath() == pathToQString(wavPath));

    // 3. Plain .gp without a backing track clears cleanly with no error.
    const std::string plainGpif = R"(<?xml version="1.0" encoding="utf-8"?>
<GPIF>
  <Score><Title><![CDATA[Plain GP]]></Title></Score>
  <MasterTrack><Tracks>0</Tracks></MasterTrack>
  <Tracks>
    <Track id="0">
      <Name><![CDATA[Piano]]></Name>
      <Sounds><Sound><MIDI><Program>0</Program></MIDI></Sound></Sounds>
      <Staves><Staff><Properties></Properties></Staff></Staves>
    </Track>
  </Tracks>
  <MasterBars><MasterBar><Time>4/4</Time><Bars>0</Bars></MasterBar></MasterBars>
  <Bars><Bar id="0"><Clef>G2</Clef><Voices>0 -1 -1 -1</Voices></Bar></Bars>
  <Voices><Voice id="0"><Beats>0</Beats></Voice></Voices>
  <Beats><Beat id="0"><Rhythm ref="0"/></Beat></Beats>
  <Rhythms><Rhythm id="0"><NoteValue>Whole</NoteValue></Rhythm></Rhythms>
</GPIF>)";
    const std::filesystem::path plainGp = temp.root / "plain.gp";
    const std::array<std::pair<std::string, std::string>, 1> plainEntries = {{
        {"Content/score.gpif", plainGpif},
    }};
    writeStoredZipFile(plainGp, plainEntries);

    controller.loadFromGuitarPro(pathToQString(plainGp));
    REQUIRE(settle([&] { return !controller.loading(); }));
    CHECK_FALSE(controller.hasRecording());
    CHECK(controller.error().isEmpty());
}

TEST_CASE("RecordingController preserves intra-measure GP sync points and honors Windows drive / "
          "explicit-folder relocation rules",
          "[app][recording_controller]") {
    TempDir temp("gp_sync_and_paths");
    const std::filesystem::path wavPath = temp.root / "linked-take.wav";
    const std::array onsets{0.2, 0.8};
    const auto samples = makeTransientStereoSamples(kTestSampleRate, 1.5, onsets);
    writeTestAudioFile(wavPath, AudioFileFormat::Wav, kTestSampleRate, samples);
    const std::string wavBytes = readRawBytes(wavPath);

    // 1. Embedded GP score with 2 bars: intra-measure sync point at bar 0 position 0.5,
    //    downbeat at bar 1, end-of-song boundary at bar 2 position 0, and out-of-range
    //    intra-measure point at bar 2 position 0.5 (which must be dropped).
    const std::string intraMeasureGpif = R"(<?xml version="1.0" encoding="utf-8"?>
<GPIF>
  <Score><Title><![CDATA[Intra GP]]></Title></Score>
  <BackingTrack>
    <Name><![CDATA[Backing]]></Name>
    <AssetId>0</AssetId>
    <Enabled>true</Enabled>
    <PlaybackState>Default</PlaybackState>
  </BackingTrack>
  <Assets>
    <Asset id="0">
      <EmbeddedFilePath><![CDATA[Assets/backing.wav]]></EmbeddedFilePath>
      <EmbeddedFileStoredPath><![CDATA[Content/Assets/backing.wav]]></EmbeddedFileStoredPath>
    </Asset>
  </Assets>
  <MasterTrack>
    <Tracks>0</Tracks>
    <Automations>
      <Automation><Type>Tempo</Type><Bar>0</Bar><Position>0</Position><Value>120 2</Value></Automation>
      <Automation><Type>SyncPoint</Type><Bar>0</Bar><Position>0.5</Position><Value><SyncPointValue><Seconds>0.4</Seconds></SyncPointValue></Value></Automation>
      <Automation><Type>SyncPoint</Type><Bar>1</Bar><Position>0</Position><Value><SyncPointValue><Seconds>1.0</Seconds></SyncPointValue></Value></Automation>
      <Automation><Type>SyncPoint</Type><Bar>2</Bar><Position>0</Position><Value><SyncPointValue><Seconds>2.0</Seconds></SyncPointValue></Value></Automation>
      <Automation><Type>SyncPoint</Type><Bar>2</Bar><Position>0.5</Position><Value><SyncPointValue><Seconds>2.5</Seconds></SyncPointValue></Value></Automation>
    </Automations>
  </MasterTrack>
  <Tracks>
    <Track id="0">
      <Name><![CDATA[Piano]]></Name>
      <Sounds><Sound><MIDI><Program>0</Program></MIDI></Sound></Sounds>
      <Staves><Staff><Properties></Properties></Staff></Staves>
    </Track>
  </Tracks>
  <MasterBars>
    <MasterBar><Time>4/4</Time><Bars>0</Bars></MasterBar>
    <MasterBar><Time>4/4</Time><Bars>1</Bars></MasterBar>
  </MasterBars>
  <Bars>
    <Bar id="0"><Clef>G2</Clef><Voices>0 -1 -1 -1</Voices></Bar>
    <Bar id="1"><Clef>G2</Clef><Voices>1 -1 -1 -1</Voices></Bar>
  </Bars>
  <Voices>
    <Voice id="0"><Beats>0</Beats></Voice>
    <Voice id="1"><Beats>1</Beats></Voice>
  </Voices>
  <Beats>
    <Beat id="0"><Rhythm ref="0"/></Beat>
    <Beat id="1"><Rhythm ref="0"/></Beat>
  </Beats>
  <Rhythms><Rhythm id="0"><NoteValue>Whole</NoteValue></Rhythm></Rhythms>
</GPIF>)";
    const std::filesystem::path intraGp = temp.root / "intra.gp";
    const std::array<std::pair<std::string, std::string>, 2> intraEntries = {{
        {"Content/score.gpif", intraMeasureGpif},
        {"Content/Assets/backing.wav", wavBytes},
    }};
    writeStoredZipFile(intraGp, intraEntries);

    ScoreDocument doc;
    RecordingController controller;
    openScore(doc, controller, intraGp);
    controller.loadFromGuitarPro(pathToQString(intraGp));
    REQUIRE(settle([&] { return !controller.loading(); }));
    REQUIRE(controller.hasRecording());
    CHECK(controller.error().isEmpty());
    CHECK(controller.settings().syncPoints ==
          std::vector<RecordingSyncPoint>{
              {.measure = 0, .recordingSeconds = 0.4, .position = 0.5},
              {.measure = 1, .recordingSeconds = 1.0, .position = 0.0},
              {.measure = 2, .recordingSeconds = 2.0, .position = 0.0},
          });
    CHECK(controller.settings().followsPlayOrder);

    // 2. Drive-relative Windows path ("C:linked-take.wav") relocates to linked-take.wav
    //    beside the .gp score on every platform.
    const std::string driveRelGpif = R"(<?xml version="1.0" encoding="utf-8"?>
<GPIF>
  <Score><Title><![CDATA[Drive Rel GP]]></Title></Score>
  <BackingTrack>
    <Name><![CDATA[Linked]]></Name>
    <OriginalFilePath><![CDATA[C:linked-take.wav]]></OriginalFilePath>
    <Enabled>true</Enabled>
    <PlaybackState>Default</PlaybackState>
  </BackingTrack>
  <MasterTrack><Tracks>0</Tracks></MasterTrack>
  <Tracks>
    <Track id="0">
      <Name><![CDATA[Piano]]></Name>
      <Sounds><Sound><MIDI><Program>0</Program></MIDI></Sound></Sounds>
      <Staves><Staff><Properties></Properties></Staff></Staves>
    </Track>
  </Tracks>
  <MasterBars><MasterBar><Time>4/4</Time><Bars>0</Bars></MasterBar></MasterBars>
  <Bars><Bar id="0"><Clef>G2</Clef><Voices>0 -1 -1 -1</Voices></Bar></Bars>
  <Voices><Voice id="0"><Beats>0</Beats></Voice></Voices>
  <Beats><Beat id="0"><Rhythm ref="0"/></Beat></Beats>
  <Rhythms><Rhythm id="0"><NoteValue>Whole</NoteValue></Rhythm></Rhythms>
</GPIF>)";
    const std::filesystem::path driveRelGp = temp.root / "drive-rel.gp";
    writeStoredZipFile(driveRelGp, std::array<std::pair<std::string, std::string>, 1>{
                                       {{"Content/score.gpif", driveRelGpif}}});

    controller.loadFromGuitarPro(pathToQString(driveRelGp));
    REQUIRE(settle([&] { return !controller.loading(); }));
    REQUIRE(controller.hasRecording());
    CHECK(controller.error().isEmpty());
    CHECK(std::filesystem::equivalent(
        std::filesystem::path(controller.resolvedPath().toStdU16String()), wavPath));

    // 3. Relative path with an explicit folder ("missing_sub\linked-take.wav") does not
    //    silently relocate to linked-take.wav beside the .gp score when the folder is missing.
    const std::string explicitFolderGpif = R"(<?xml version="1.0" encoding="utf-8"?>
<GPIF>
  <Score><Title><![CDATA[Explicit Folder GP]]></Title></Score>
  <BackingTrack>
    <Name><![CDATA[Linked]]></Name>
    <OriginalFilePath><![CDATA[missing_sub\linked-take.wav]]></OriginalFilePath>
    <Enabled>true</Enabled>
    <PlaybackState>Default</PlaybackState>
  </BackingTrack>
  <MasterTrack><Tracks>0</Tracks></MasterTrack>
  <Tracks>
    <Track id="0">
      <Name><![CDATA[Piano]]></Name>
      <Sounds><Sound><MIDI><Program>0</Program></MIDI></Sound></Sounds>
      <Staves><Staff><Properties></Properties></Staff></Staves>
    </Track>
  </Tracks>
  <MasterBars><MasterBar><Time>4/4</Time><Bars>0</Bars></MasterBar></MasterBars>
  <Bars><Bar id="0"><Clef>G2</Clef><Voices>0 -1 -1 -1</Voices></Bar></Bars>
  <Voices><Voice id="0"><Beats>0</Beats></Voice></Voices>
  <Beats><Beat id="0"><Rhythm ref="0"/></Beat></Beats>
  <Rhythms><Rhythm id="0"><NoteValue>Whole</NoteValue></Rhythm></Rhythms>
</GPIF>)";
    const std::filesystem::path explicitFolderGp = temp.root / "explicit-folder.gp";
    writeStoredZipFile(explicitFolderGp, std::array<std::pair<std::string, std::string>, 1>{
                                             {{"Content/score.gpif", explicitFolderGpif}}});

    controller.loadFromGuitarPro(pathToQString(explicitFolderGp));
    REQUIRE(settle([&] { return !controller.loading(); }));
    CHECK_FALSE(controller.hasRecording());
    CHECK_FALSE(controller.error().isEmpty());
}
