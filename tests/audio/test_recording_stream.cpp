// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/audio_files.hpp>
#include <ghostnote/audio/recording_stream.hpp>
#include <ghostnote/audio/wav_writer.hpp>

#include "../temporary_path.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <memory>
#include <numbers>
#include <span>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#if defined(__has_feature)
#if __has_feature(realtime_sanitizer)
#define GHOSTNOTE_HAS_RTSAN 1
#else
#define GHOSTNOTE_HAS_RTSAN 0
#endif
#else
#define GHOSTNOTE_HAS_RTSAN 0
#endif

#if GHOSTNOTE_HAS_RTSAN
#include <sanitizer/rtsan_interface.h>
#define GHOSTNOTE_NONBLOCKING [[clang::nonblocking]]
#else
#define GHOSTNOTE_NONBLOCKING
#endif

namespace {

using ghostnote::audio::AttackDetectOptions;
using ghostnote::audio::AudioFileFormat;
using ghostnote::audio::AudioFileSettings;
using ghostnote::audio::computeRecordingPeaks;
using ghostnote::audio::createAudioFile;
using ghostnote::audio::detectRecordingAttacks;
using ghostnote::audio::Dither;
using ghostnote::audio::openRecordingStream;
using ghostnote::audio::PeakPair;
using ghostnote::audio::readRecording;
using ghostnote::audio::readRecordingPeaks;
using ghostnote::audio::recordingFileSha256;
using ghostnote::audio::RecordingInfo;
using ghostnote::audio::RecordingPeaks;
using ghostnote::audio::RecordingReader;
using ghostnote::audio::RecordingStream;
using ghostnote::audio::WavAudio;
using ghostnote::audio::WavEncoding;
using ghostnote::audio::writeRecordingPeaks;
using ghostnote::audio::writeWavPcm16;

constexpr std::uint32_t kRate = 48000;

std::filesystem::path scratch(const std::string& name) {
    static const std::filesystem::path folder =
        ghostnote::testing::temporaryPath("ghostnote-recording-stream");
    static const ghostnote::testing::RemovedAfter cleanup(folder);
    std::filesystem::create_directories(folder);
    auto path = folder / name;
    std::filesystem::remove(path);
    return path;
}

std::vector<float> makeStereoMusic(std::uint32_t rate, double seconds) {
    const auto frames = static_cast<std::size_t>(seconds * static_cast<double>(rate));
    std::vector<float> samples(frames * 2U);
    for (std::size_t i = 0; i < frames; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(rate);
        const double env = 0.4 + (0.4 * std::sin(std::numbers::pi * t / seconds));
        const double left = std::sin(2.0 * std::numbers::pi * 220.0 * t) +
                            (0.5 * std::sin(2.0 * std::numbers::pi * 440.0 * t));
        const double right = std::sin(2.0 * std::numbers::pi * 330.0 * t) +
                             (0.5 * std::sin(2.0 * std::numbers::pi * 554.37 * t));
        samples[i * 2U] = static_cast<float>(0.35 * env * left);
        samples[(i * 2U) + 1U] = static_cast<float>(0.35 * env * right);
    }
    return samples;
}

void writeEncodedAudio(const std::filesystem::path& path, const AudioFileSettings& settings,
                       std::span<const float> samples) {
    const std::size_t frames = samples.size() / settings.channels;
    auto sink = createAudioFile(path, settings, frames);
    REQUIRE(sink);
    for (std::size_t at = 0; at < samples.size(); at += 4096U * settings.channels) {
        const std::size_t count =
            std::min<std::size_t>(4096U * settings.channels, samples.size() - at);
        REQUIRE((*sink)->write(samples.subspan(at, count)));
    }
    REQUIRE((*sink)->finish());
}

class MemoryRecordingReader final : public RecordingReader {
public:
    MemoryRecordingReader(RecordingInfo info, std::vector<float> samples)
        : info_(info), samples_(std::move(samples)) {}

    [[nodiscard]] RecordingInfo info() const noexcept override { return info_; }

    [[nodiscard]] std::expected<void, std::string> seek(std::uint64_t frame) override {
        if (failNextSeek_) {
            failNextSeek_ = false;
            return std::unexpected(std::string("simulated seek error"));
        }
        if (frame > info_.frames) {
            return std::unexpected(std::string("seek past end"));
        }
        cursor_ = static_cast<std::size_t>(frame);
        return {};
    }

    [[nodiscard]] std::expected<std::size_t, std::string>
    readFrames(std::span<float> dstInterleaved, std::size_t maxFrames) override {
        if (failAfterFrames_ && cursor_ >= *failAfterFrames_) {
            return std::unexpected(std::string("simulated read error"));
        }
        const std::size_t ch = info_.channels;
        if (ch == 0 || maxFrames > dstInterleaved.size() / ch) {
            return std::unexpected(std::string("buffer too small"));
        }
        const std::size_t remaining =
            cursor_ < info_.frames ? static_cast<std::size_t>(info_.frames) - cursor_ : 0;
        const std::size_t n = std::min(maxFrames, remaining);
        if (n > 0) {
            std::copy_n(samples_.begin() + static_cast<std::ptrdiff_t>(cursor_ * ch), n * ch,
                        dstInterleaved.begin());
            cursor_ += n;
        }
        return n;
    }

    void setFailNextSeek(bool fail) noexcept { failNextSeek_ = fail; }
    void setFailAfterFrames(std::size_t frame) noexcept { failAfterFrames_ = frame; }

private:
    RecordingInfo info_{};
    std::vector<float> samples_;
    std::size_t cursor_ = 0;
    bool failNextSeek_ = false;
    std::optional<std::size_t> failAfterFrames_{};
};

// A reader the test holds inside its next seek or read, on the stream's
// worker, so that the audio thread posts seeks while the worker still serves
// an earlier one.
class HeldReader final : public RecordingReader {
public:
    enum class Hold : std::uint8_t { None, Seek, Read };

    HeldReader(RecordingInfo info, std::vector<float> samples) : inner_(info, std::move(samples)) {}

    [[nodiscard]] RecordingInfo info() const noexcept override { return inner_.info(); }

    [[nodiscard]] std::expected<void, std::string> seek(std::uint64_t frame) override {
        seeks_.fetch_add(1, std::memory_order_acq_rel);
        waitWhileHeld(Hold::Seek);
        return inner_.seek(frame);
    }

    [[nodiscard]] std::expected<std::size_t, std::string>
    readFrames(std::span<float> dstInterleaved, std::size_t maxFrames) override {
        waitWhileHeld(Hold::Read);
        return inner_.readFrames(dstInterleaved, maxFrames);
    }

    void hold(Hold where) noexcept { hold_.store(where, std::memory_order_release); }
    void letGo() noexcept { hold_.store(Hold::None, std::memory_order_release); }
    [[nodiscard]] int seeks() const noexcept { return seeks_.load(std::memory_order_acquire); }

    // Until the worker waits where it is held.
    void waitUntilHeld() const {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!held_.load(std::memory_order_acquire)) {
            REQUIRE(std::chrono::steady_clock::now() < deadline);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }

private:
    void waitWhileHeld(Hold where) noexcept {
        if (hold_.load(std::memory_order_acquire) != where) {
            return;
        }
        held_.store(true, std::memory_order_release);
        while (hold_.load(std::memory_order_acquire) == where) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        held_.store(false, std::memory_order_release);
    }

    MemoryRecordingReader inner_;
    std::atomic<Hold> hold_{Hold::None};
    std::atomic<bool> held_{false};
    std::atomic<int> seeks_{0};
};

// Lets the worker go however the test ends, so the stream's destructor can
// join it.
class LetGoAtEnd {
public:
    explicit LetGoAtEnd(HeldReader& reader) noexcept : reader_(reader) {}
    LetGoAtEnd(const LetGoAtEnd&) = delete;
    LetGoAtEnd& operator=(const LetGoAtEnd&) = delete;
    LetGoAtEnd(LetGoAtEnd&&) = delete;
    LetGoAtEnd& operator=(LetGoAtEnd&&) = delete;
    ~LetGoAtEnd() { reader_.letGo(); }

private:
    HeldReader& reader_;
};

void waitUntilReady(const RecordingStream& stream) {
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!stream.ready()) {
        REQUIRE(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

std::pair<std::vector<float>, std::vector<float>> drainStream(RecordingStream& stream,
                                                              std::size_t blockSize) {
    waitUntilReady(stream);
    std::vector<float> allLeft;
    std::vector<float> allRight;
    std::vector<float> left(blockSize);
    std::vector<float> right(blockSize);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (!stream.endOfStream()) {
        REQUIRE(std::chrono::steady_clock::now() < deadline);
        const std::size_t got = stream.readStereo(left, right);
        if (got == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            continue;
        }
        allLeft.insert(allLeft.end(), left.begin(),
                       left.begin() + static_cast<std::ptrdiff_t>(got));
        allRight.insert(allRight.end(), right.begin(),
                        right.begin() + static_cast<std::ptrdiff_t>(got));
    }
    return {allLeft, allRight};
}

double signalToNoise(std::span<const float> reference, std::span<const float> actual) {
    const std::size_t n = std::min(reference.size(), actual.size());
    double signal = 0.0;
    double noise = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        const double r = static_cast<double>(reference[i]);
        const double diff = static_cast<double>(actual[i]) - r;
        signal += r * r;
        noise += diff * diff;
    }
    return 10.0 * std::log10(signal / std::max(noise, 1e-30));
}

struct RealtimeSnapshot {
    std::size_t framesRead = 0;
    std::uint64_t position = 0;
    bool eof = false;
    bool isReady = false;
    std::size_t availableFrames = 0;
    std::uint64_t underrunCount = 0;
    bool errorFlag = false;
};

RealtimeSnapshot
callStreamAudioMethodsRealtime(RecordingStream& stream, std::span<float> left,
                               std::span<float> right) noexcept GHOSTNOTE_NONBLOCKING {
    RealtimeSnapshot snap;
    snap.isReady = stream.ready();
    snap.availableFrames = stream.available();
    snap.framesRead = stream.readStereo(left, right);
    snap.position = stream.framePosition();
    snap.eof = stream.endOfStream();
    snap.underrunCount = stream.underruns();
    snap.errorFlag = stream.hasError();
    return snap;
}

// The audio thread's side of a seek: it posts the request and reads on; the
// stream's worker serves it (ADR-0409).
void postSeekRealtime(RecordingStream& stream, std::uint64_t frame) noexcept GHOSTNOTE_NONBLOCKING {
    stream.seek(frame);
}

std::string toHex(std::span<const std::uint8_t, 32> digest) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.reserve(64);
    for (const std::uint8_t byte : digest) {
        out.push_back(kHex[byte >> 4U]);
        out.push_back(kHex[byte & 0x0FU]);
    }
    return out;
}

} // namespace

TEST_CASE("RecordingReader: streams and seeks WAV, FLAC, MP3, and Ogg Vorbis",
          "[audio][recording]") {
    const AudioFileFormat format = GENERATE(AudioFileFormat::Wav, AudioFileFormat::Flac,
                                            AudioFileFormat::Mp3, AudioFileFormat::OggVorbis);
    const std::string ext(ghostnote::audio::extensionOf(format));
    const std::filesystem::path path = scratch("stream-test" + ext);
    const std::vector<float> source = makeStereoMusic(kRate, 1.5);
    writeEncodedAudio(path,
                      {.format = format, .sampleRate = kRate, .channels = 2, .dither = Dither::Off},
                      source);

    const auto full = readRecording(path);
    REQUIRE(full);
    {
        auto reader = openRecordingStream(path);
        REQUIRE(reader);
        const RecordingInfo info = (*reader)->info();
        CHECK(info.sampleRate == kRate);
        CHECK(info.channels == 2);
        CHECK(info.frames == full->frames());
        CHECK(info.durationSeconds() > 1.49);

        // Stream sequentially in uneven chunks and compare with readRecording().
        std::vector<float> streamed;
        std::vector<float> chunk(333U * 2U);
        while (true) {
            const auto got = (*reader)->readFrames(chunk, 333U);
            REQUIRE(got);
            if (*got == 0) {
                break;
            }
            streamed.insert(streamed.end(), chunk.begin(),
                            chunk.begin() + static_cast<std::ptrdiff_t>(*got * 2U));
        }
        // Second EOF read stays 0.
        const auto afterEof = (*reader)->readFrames(chunk, 333U);
        REQUIRE(afterEof);
        CHECK(*afterEof == 0);

        REQUIRE(streamed.size() == full->samples.size());
        const bool lossless = (format == AudioFileFormat::Wav || format == AudioFileFormat::Flac);
        if (lossless) {
            CHECK(streamed == full->samples);
        } else {
            CHECK(signalToNoise(full->samples, streamed) > 40.0);
        }

        // Mid-file seek after reaching EOF.
        const std::uint64_t seekFrame = info.frames / 2U;
        REQUIRE((*reader)->seek(seekFrame));
        std::vector<float> tail;
        while (true) {
            const auto got = (*reader)->readFrames(chunk, 257U);
            REQUIRE(got);
            if (*got == 0) {
                break;
            }
            tail.insert(tail.end(), chunk.begin(),
                        chunk.begin() + static_cast<std::ptrdiff_t>(*got * 2U));
        }
        const auto expectedTail =
            std::span<const float>(full->samples).subspan(static_cast<std::size_t>(seekFrame) * 2U);
        if (lossless) {
            REQUIRE(tail.size() == expectedTail.size());
            CHECK(std::equal(tail.begin(), tail.end(), expectedTail.begin()));
        } else {
            // Lossy codecs seek by frame/granule with MDCT overlap state; check high alignment.
            CHECK(tail.size() <= expectedTail.size() + 4096U);
            CHECK(tail.size() + 4096U >= expectedTail.size());
            const std::size_t warmup =
                std::min<std::size_t>(2048U, std::min(tail.size(), expectedTail.size()));
            const double tailSnr = signalToNoise(expectedTail.subspan(warmup),
                                                 std::span<const float>(tail).subspan(warmup));
            INFO("seek tail SNR after warmup: " << tailSnr << " dB, tail size=" << tail.size()
                                                << " expected=" << expectedTail.size());
            CHECK(tailSnr > 20.0);
        }

        // Seeking to exact end yields 0 frames; seeking past end fails.
        REQUIRE((*reader)->seek(info.frames));
        const auto atEnd = (*reader)->readFrames(chunk, 128U);
        REQUIRE(atEnd);
        CHECK(*atEnd == 0);
        CHECK_FALSE((*reader)->seek(info.frames + 1U));
    }
    std::filesystem::remove(path);
}

TEST_CASE("RecordingReader: rejects missing, directory, and invalid files", "[audio][recording]") {
    CHECK_FALSE(openRecordingStream(scratch("does-not-exist.wav")));

    const std::filesystem::path dir = scratch("folder-not-file");
    std::filesystem::create_directories(dir);
    CHECK_FALSE(openRecordingStream(dir));
    std::filesystem::remove_all(dir);

    const std::filesystem::path bad = scratch("corrupt.flac");
    {
        std::ofstream out(bad, std::ios::binary);
        out << "not audio data";
    }
    CHECK_FALSE(openRecordingStream(bad));
    std::filesystem::remove(bad);
}

TEST_CASE("RecordingStream: streams mono, stereo, and multi-channel audio with mid-playback seek",
          "[audio][recording]") {
    SECTION("mono expands equally to left and right") {
        constexpr std::size_t kFrames = 20000;
        std::vector<float> mono(kFrames);
        for (std::size_t i = 0; i < kFrames; ++i) {
            mono[i] = static_cast<float>(std::sin(0.05 * static_cast<double>(i)));
        }
        auto reader = std::make_unique<MemoryRecordingReader>(
            RecordingInfo{.sampleRate = kRate, .channels = 1, .frames = kFrames}, mono);
        RecordingStream stream(std::move(reader), 4096U);

        const auto [left, right] = drainStream(stream, 256U);
        REQUIRE(left.size() == kFrames);
        REQUIRE(right.size() == kFrames);
        CHECK(left == mono);
        CHECK(right == mono);
        CHECK(stream.framePosition() == kFrames);
        CHECK(stream.endOfStream());
        CHECK_FALSE(stream.hasError());
    }

    SECTION("4-channel downmix preserves stereo and bounds amplitude") {
        constexpr std::size_t kFrames = 5000;
        std::vector<float> quad(kFrames * 4U);
        for (std::size_t i = 0; i < kFrames; ++i) {
            quad[(i * 4U) + 0U] = 0.8f;  // FL
            quad[(i * 4U) + 1U] = -0.4f; // FR
            quad[(i * 4U) + 2U] = 0.2f;  // RL -> split L/R
            quad[(i * 4U) + 3U] = 0.2f;  // RR -> split L/R
        }
        auto reader = std::make_unique<MemoryRecordingReader>(
            RecordingInfo{.sampleRate = kRate, .channels = 4, .frames = kFrames}, quad);
        RecordingStream stream(std::move(reader), 4096U);

        const auto [left, right] = drainStream(stream, 512U);
        REQUIRE(left.size() == kFrames);
        CHECK(std::abs(left[0] - 0.5f) < 1e-5f);
        CHECK(std::abs(right[0] - (-0.1f)) < 1e-5f);
    }

    SECTION("seek resets end-of-stream and delivers exact post-seek stereo frames") {
        constexpr std::size_t kFrames = 40000;
        std::vector<float> stereo(kFrames * 2U);
        for (std::size_t i = 0; i < kFrames; ++i) {
            stereo[i * 2U] = static_cast<float>(i) / static_cast<float>(kFrames);
            stereo[(i * 2U) + 1U] = -stereo[i * 2U];
        }
        auto reader = std::make_unique<MemoryRecordingReader>(
            RecordingInfo{.sampleRate = kRate, .channels = 2, .frames = kFrames}, stereo);
        RecordingStream stream(std::move(reader), 8192U);

        // Read partial prefix then seek to frame 25000.
        waitUntilReady(stream);
        std::vector<float> l(1024);
        std::vector<float> r(1024);
        REQUIRE(stream.readStereo(l, r) == 1024U);
        CHECK(stream.framePosition() == 1024U);

        constexpr std::uint64_t kSeekTarget = 25000U;
        stream.seek(kSeekTarget);
        CHECK(stream.framePosition() == kSeekTarget);
        const auto [tailL, tailR] = drainStream(stream, 500U);
        REQUIRE(tailL.size() == kFrames - kSeekTarget);
        for (std::size_t i = 0; i < tailL.size(); ++i) {
            CHECK(tailL[i] == stereo[(kSeekTarget + i) * 2U]);
            CHECK(tailR[i] == stereo[((kSeekTarget + i) * 2U) + 1U]);
        }
        CHECK(stream.endOfStream());
        CHECK(stream.framePosition() == kFrames);

        // Seek again after EOF to verify replayability.
        stream.seek(1000U);
        CHECK_FALSE(stream.endOfStream());
        const auto [replayL, replayR] = drainStream(stream, 512U);
        REQUIRE(replayL.size() == kFrames - 1000U);
        CHECK(replayL[0] == stereo[2000U]);
        CHECK(replayR[0] == stereo[2001U]);
    }
}

TEST_CASE("RecordingStream: concurrent seek and audio-thread stress is race-free",
          "[audio][recording]") {
    constexpr std::size_t kFrames = 96000;
    std::vector<float> stereo(kFrames * 2U);
    for (std::size_t i = 0; i < kFrames; ++i) {
        const float v = static_cast<float>(i % 997U) / 997.0f;
        stereo[i * 2U] = v;
        stereo[(i * 2U) + 1U] = -v;
    }
    auto reader = std::make_unique<MemoryRecordingReader>(
        RecordingInfo{.sampleRate = kRate, .channels = 2, .frames = kFrames}, stereo);
    RecordingStream stream(std::move(reader), 8192U);

    std::atomic<bool> stopConsumer{false};
    std::atomic<bool> corruptedPair{false};
    std::thread audioThread([&] {
        std::vector<float> left(256);
        std::vector<float> right(256);
        while (!stopConsumer.load(std::memory_order_acquire)) {
            static_cast<void>(stream.ready());
            static_cast<void>(stream.available());
            const std::size_t got = stream.readStereo(left, right);
            static_cast<void>(stream.framePosition());
            static_cast<void>(stream.endOfStream());
            static_cast<void>(stream.hasError());
            for (std::size_t i = 0; i < got; ++i) {
                if (std::abs(left[i] + right[i]) > 1e-6f) {
                    corruptedPair.store(true, std::memory_order_release);
                    stopConsumer.store(true, std::memory_order_release);
                    break;
                }
            }
            std::this_thread::yield();
        }
    });

    for (std::uint64_t step = 0; step < 80; ++step) {
        const std::uint64_t target = (step * 7919U) % (kFrames + 500U);
        stream.seek(target);
        if (step % 5U == 0) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    }
    stopConsumer.store(true, std::memory_order_release);
    audioThread.join();
    CHECK_FALSE(corruptedPair.load(std::memory_order_acquire));

    // Final deterministic seek verifies clean recovery after seek storms.
    constexpr std::uint64_t kFinalTarget = 48000U;
    stream.seek(kFinalTarget);
    const auto [tailL, tailR] = drainStream(stream, 512U);
    REQUIRE(tailL.size() == kFrames - kFinalTarget);
    CHECK(tailL.front() == stereo[kFinalTarget * 2U]);
    CHECK(tailR.front() == stereo[(kFinalTarget * 2U) + 1U]);
    CHECK_FALSE(stream.hasError());
}

TEST_CASE("RecordingStream realtime: readStereo runs without allocations or locks",
          "[audio][realtime][recording]") {
    constexpr std::size_t kFrames = 32768;
    std::vector<float> stereo(kFrames * 2U, 0.25f);
    auto reader = std::make_unique<MemoryRecordingReader>(
        RecordingInfo{.sampleRate = kRate, .channels = 2, .frames = kFrames}, std::move(stereo));
    RecordingStream stream(std::move(reader), 16384U);
    waitUntilReady(stream);

    std::vector<float> left(256, 0.0f);
    std::vector<float> right(256, 0.0f);

    const RealtimeSnapshot first = callStreamAudioMethodsRealtime(stream, left, right);
    CHECK(first.isReady);
    CHECK(first.framesRead == 256U);
    CHECK(first.position == 256U);
    CHECK_FALSE(first.eof);
    CHECK_FALSE(first.errorFlag);
    CHECK(left[0] == 0.25f);
    CHECK(right[0] == 0.25f);

    // Exercise RTSan even during an unready post-seek transition. Until the
    // reader thread publishes the seek, this call reads the old ring and the
    // position stays at the seek point; if the thread has published it, the
    // call reads the first block after the seek point and moves the position on.
    stream.seek(16384U);
    const RealtimeSnapshot midSeek = callStreamAudioMethodsRealtime(stream, left, right);
    CHECK_FALSE(midSeek.errorFlag);
    CHECK((midSeek.position == 16384U || midSeek.position == 16640U));

    waitUntilReady(stream);
    const RealtimeSnapshot afterSeek = callStreamAudioMethodsRealtime(stream, left, right);
    CHECK(afterSeek.isReady);
    CHECK(afterSeek.framesRead == 256U);
    CHECK(afterSeek.position == midSeek.position + 256U);
    CHECK_FALSE(afterSeek.errorFlag);
}

TEST_CASE("RecordingStream realtime: seeks the audio thread posts are served by the worker, the "
          "latest winning",
          "[audio][realtime][recording]") {
    constexpr std::size_t kFrames = 200000;
    std::vector<float> ramp(kFrames);
    for (std::size_t i = 0; i < kFrames; ++i) {
        ramp[i] = static_cast<float>(i); // each sample names its frame
    }
    auto owned = std::make_unique<HeldReader>(
        RecordingInfo{.sampleRate = kRate, .channels = 1, .frames = kFrames}, ramp);
    HeldReader& reader = *owned;
    RecordingStream stream(std::move(owned), 8192U);
    const LetGoAtEnd letGo(reader);
    waitUntilReady(stream);
    const int seeksBefore = reader.seeks(); // the stream's first, to frame 0

    std::vector<float> left(256, 0.0f);
    std::vector<float> right(256, 0.0f);
    // The audio thread reads 256 frames, the first at `frame`.
    const auto readsFrom = [&](std::uint64_t frame) {
        const RealtimeSnapshot snap = callStreamAudioMethodsRealtime(stream, left, right);
        REQUIRE(snap.framesRead == 256U);
        CHECK(left.front() == static_cast<float>(frame));
        CHECK(left.back() == static_cast<float>(frame + 255U));
        CHECK(snap.position == frame + 256U);
    };

    SECTION("a seek the audio thread posts is served with no one else calling") {
        postSeekRealtime(stream, 120000U);
        CHECK(stream.framePosition() == 120000U);
        waitUntilReady(stream);
        readsFrom(120000U);
        CHECK(reader.seeks() == seeksBefore + 1);
    }

    SECTION("seeks posted while the worker serves another coalesce to the latest") {
        reader.hold(HeldReader::Hold::Seek);
        postSeekRealtime(stream, 1000U);
        reader.waitUntilHeld();
        for (std::uint64_t step = 1; step <= 100; ++step) {
            postSeekRealtime(stream, (step * 1499U) % kFrames);
        }
        constexpr std::uint64_t kLatest = 150000U;
        postSeekRealtime(stream, kLatest);
        CHECK_FALSE(stream.ready());
        CHECK(stream.framePosition() == kLatest);
        reader.letGo();
        waitUntilReady(stream);
        readsFrom(kLatest);
        // The held seek and the latest: none of the hundred between was served.
        CHECK(reader.seeks() == seeksBefore + 2);
    }

    SECTION("a seek posted while the worker fills a slot for an earlier one") {
        // The worker idles once the ring is full, so the next read it makes
        // is the one filling the slot of the seek posted below.
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (stream.available() < stream.capacityFrames()) {
            REQUIRE(std::chrono::steady_clock::now() < deadline);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        reader.hold(HeldReader::Hold::Read);
        postSeekRealtime(stream, 50000U);
        reader.waitUntilHeld();
        postSeekRealtime(stream, 90000U);
        CHECK_FALSE(stream.ready());
        CHECK(stream.framePosition() == 90000U);
        reader.letGo();
        waitUntilReady(stream);
        // The slot half filled for 50000 was dropped, never handed over.
        readsFrom(90000U);
        CHECK(reader.seeks() == seeksBefore + 2);
    }

    SECTION("the audio thread reads the slot handed over until its newer seek is served") {
        readsFrom(0U);
        reader.hold(HeldReader::Hold::Seek);
        postSeekRealtime(stream, 70000U);
        reader.waitUntilHeld();
        // The handed-over slot still plays on from where it was, but the
        // stream reports the seek it waits for, not that slot's position.
        const RealtimeSnapshot stale = callStreamAudioMethodsRealtime(stream, left, right);
        CHECK(stale.framesRead == 256U);
        CHECK(left.front() == 256.0f);
        CHECK_FALSE(stale.isReady);
        CHECK(stale.position == 70000U);
        reader.letGo();
        waitUntilReady(stream);
        readsFrom(70000U);
    }

    SECTION("a seek posted after the end of the recording") {
        postSeekRealtime(stream, kFrames - 300U);
        waitUntilReady(stream);
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (!stream.endOfStream()) {
            REQUIRE(std::chrono::steady_clock::now() < deadline);
            if (callStreamAudioMethodsRealtime(stream, left, right).framesRead == 0) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
        }
        // The worker, idle at the end, still serves a seek no one wakes it for.
        postSeekRealtime(stream, 4000U);
        CHECK_FALSE(stream.endOfStream());
        waitUntilReady(stream);
        readsFrom(4000U);
    }
}

TEST_CASE("RecordingStream: surfaces reader errors and handles null reader safely",
          "[audio][recording]") {
    RecordingStream nullStream(nullptr);
    CHECK(nullStream.ready());
    CHECK(nullStream.endOfStream());
    CHECK(nullStream.hasError());
    REQUIRE(nullStream.error().has_value());
    std::vector<float> l(64, 1.0f);
    std::vector<float> r(64, 1.0f);
    CHECK(nullStream.readStereo(l, r) == 0U);
    CHECK(std::all_of(l.begin(), l.end(), [](float v) { return v == 0.0f; }));

    auto reader = std::make_unique<MemoryRecordingReader>(
        RecordingInfo{.sampleRate = kRate, .channels = 2, .frames = 20000},
        std::vector<float>(40000, 0.5f));
    reader->setFailAfterFrames(5000U);
    RecordingStream stream(std::move(reader), 4096U);
    const auto [outL, outR] = drainStream(stream, 512U);
    CHECK(stream.hasError());
    REQUIRE(stream.error().has_value());
    CHECK(outL.size() >= 4096U);
    CHECK(outL.size() == outR.size());
}

TEST_CASE("RecordingPeaks: SHA-256 vectors, sidecar round-trip, and corrupt-file rejection",
          "[audio][recording]") {
    SECTION("SHA-256 matches FIPS 180-4 vectors and stays identical across file moves") {
        const std::filesystem::path emptyFile = scratch("empty.bin");
        {
            std::ofstream out(emptyFile, std::ios::binary);
        }
        const auto emptyDigest = recordingFileSha256(emptyFile);
        REQUIRE(emptyDigest);
        CHECK(toHex(*emptyDigest) ==
              "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");

        const std::filesystem::path abcFile = scratch("abc.bin");
        {
            std::ofstream out(abcFile, std::ios::binary);
            out.write("abc", 3);
        }
        const auto abcDigest = recordingFileSha256(abcFile);
        REQUIRE(abcDigest);
        CHECK(toHex(*abcDigest) ==
              "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

        // Multi-chunk (> 64 KiB) WAV copied to another name produces the exact same SHA-256.
        const std::filesystem::path wavA = scratch("relocate-a.wav");
        const std::filesystem::path wavB = scratch("relocate-b.wav");
        writeEncodedAudio(wavA,
                          {.format = AudioFileFormat::Wav, .sampleRate = kRate, .channels = 2},
                          makeStereoMusic(kRate, 1.0));
        std::filesystem::copy_file(wavA, wavB, std::filesystem::copy_options::overwrite_existing);

        const auto hashA = recordingFileSha256(wavA);
        const auto hashB = recordingFileSha256(wavB);
        REQUIRE(hashA);
        REQUIRE(hashB);
        CHECK(*hashA == *hashB);

        std::filesystem::remove(emptyFile);
        std::filesystem::remove(abcFile);
        std::filesystem::remove(wavA);
        std::filesystem::remove(wavB);
    }

    SECTION("computeRecordingPeaks quantizes buckets and round-trips through GNPK0001 sidecar") {
        // 300 frames -> 1 full bucket of 256 frames + 1 partial bucket of 44 frames.
        std::vector<float> samples(300U * 2U, 0.0f);
        samples[0] = 1.0f;   // bucket 0 high -> +127
        samples[1] = -1.0f;  // bucket 0 low  -> -127
        samples[512] = 0.5f; // bucket 1 high -> +64
        samples[513] = -0.5f;

        MemoryRecordingReader reader(
            RecordingInfo{.sampleRate = kRate, .channels = 2, .frames = 300U}, samples);
        std::array<std::uint8_t, 32> digest{};
        digest.fill(0x5AU);

        const auto peaks = computeRecordingPeaks(reader, digest, 256U);
        REQUIRE(peaks);
        CHECK(peaks->sampleRate == kRate);
        CHECK(peaks->framesPerBucket == 256U);
        CHECK(peaks->totalFrames == 300U);
        CHECK(peaks->sha256 == digest);
        REQUIRE(peaks->buckets.size() == 2U);
        CHECK(peaks->buckets[0] == PeakPair{.low = -127, .high = 127});
        CHECK(peaks->buckets[1] == PeakPair{.low = -64, .high = 64});

        const std::filesystem::path sidecar = scratch("test.peaks");
        REQUIRE(writeRecordingPeaks(sidecar, *peaks));
        CHECK(std::filesystem::file_size(sidecar) == 68U + (2U * peaks->buckets.size()));

        const auto loaded = readRecordingPeaks(sidecar);
        REQUIRE(loaded);
        CHECK(*loaded == *peaks);
        std::filesystem::remove(sidecar);
    }

    SECTION("readRecordingPeaks rejects truncated, corrupt, and oversized headers") {
        const std::filesystem::path sidecar = scratch("bad.peaks");

        // Truncated header.
        {
            std::ofstream out(sidecar, std::ios::binary);
            out.write("GNPK0001", 8);
        }
        CHECK_FALSE(readRecordingPeaks(sidecar));

        // Valid magic, bad version.
        RecordingPeaks valid{
            .sampleRate = kRate,
            .framesPerBucket = 256U,
            .totalFrames = 256U,
            .sha256 = {},
            .buckets = {PeakPair{.low = -10, .high = 10}},
        };
        REQUIRE(writeRecordingPeaks(sidecar, valid));
        {
            std::fstream edit(sidecar, std::ios::in | std::ios::out | std::ios::binary);
            edit.seekp(8);
            const char badVer[4]{2, 0, 0, 0};
            edit.write(badVer, 4);
        }
        CHECK_FALSE(readRecordingPeaks(sidecar));

        // Oversized bucket count header (OOM guard).
        REQUIRE(writeRecordingPeaks(sidecar, valid));
        {
            std::fstream edit(sidecar, std::ios::in | std::ios::out | std::ios::binary);
            edit.seekp(60);
            const char hugeCount[8]{0, 0, 0, 0, 1, 0, 0, 0}; // 2^32 buckets
            edit.write(hugeCount, 8);
        }
        CHECK_FALSE(readRecordingPeaks(sidecar));

        // Truncated payload (missing last byte).
        REQUIRE(writeRecordingPeaks(sidecar, valid));
        std::filesystem::resize_file(sidecar, 69U);
        CHECK_FALSE(readRecordingPeaks(sidecar));

        std::filesystem::remove(sidecar);
    }
}

TEST_CASE(
    "detectRecordingAttacks: detects 120 BPM clicks accurately and ignores silence/steady tones",
    "[audio][recording]") {
    const std::filesystem::path wavPath = scratch("clicks-120bpm.wav");
    constexpr double kSeconds = 2.0;
    const auto totalFrames = static_cast<std::size_t>(kSeconds * static_cast<double>(kRate));
    std::vector<float> clicks(totalFrames, 0.0f);

    // Generate 4 beats at 0.0, 0.5, 1.0, 1.5 s (120 BPM) with crisp 25 ms decaying tone bursts.
    const std::array<double, 4> expectedTimes{0.0, 0.5, 1.0, 1.5};
    const auto burstFrames = static_cast<std::size_t>(0.025 * static_cast<double>(kRate));
    for (const double beatTime : expectedTimes) {
        const auto startFrame =
            static_cast<std::size_t>(std::llround(beatTime * static_cast<double>(kRate)));
        for (std::size_t j = 0; j < burstFrames && (startFrame + j) < totalFrames; ++j) {
            const double env =
                std::exp(-6.0 * static_cast<double>(j) / static_cast<double>(burstFrames));
            const double phase = 2.0 * std::numbers::pi * 1000.0 * static_cast<double>(j) /
                                 static_cast<double>(kRate);
            clicks[startFrame + j] = static_cast<float>(0.8 * env * std::sin(phase));
        }
    }
    REQUIRE(writeWavPcm16(wavPath, clicks, {.sampleRate = kRate, .channels = 1}));

    {
        auto reader = openRecordingStream(wavPath);
        REQUIRE(reader);
        const auto attacks = detectRecordingAttacks(**reader);
        REQUIRE(attacks);
        REQUIRE(attacks->size() == expectedTimes.size());
        for (std::size_t i = 0; i < expectedTimes.size(); ++i) {
            INFO("beat " << i << ": detected=" << (*attacks)[i]
                         << " expected=" << expectedTimes[i]);
            CHECK(std::abs((*attacks)[i] - expectedTimes[i]) < 0.02);
            if (i > 0) {
                CHECK((*attacks)[i] > (*attacks)[i - 1U]);
            }
        }
    }
    std::filesystem::remove(wavPath);

    // Silence produces no attacks.
    MemoryRecordingReader silentReader(
        RecordingInfo{.sampleRate = kRate, .channels = 2, .frames = kRate},
        std::vector<float>(kRate * 2U, 0.0f));
    const auto silentAttacks = detectRecordingAttacks(silentReader);
    REQUIRE(silentAttacks);
    CHECK(silentAttacks->empty());

    // Steady constant tone has at most its initial onset, no false triggers during sustain.
    std::vector<float> steady(kRate);
    for (std::size_t i = 0; i < kRate; ++i) {
        steady[i] =
            static_cast<float>(0.5 * std::sin(2.0 * std::numbers::pi * 440.0 *
                                              static_cast<double>(i) / static_cast<double>(kRate)));
    }
    MemoryRecordingReader steadyReader(
        RecordingInfo{.sampleRate = kRate, .channels = 1, .frames = kRate}, std::move(steady));
    const auto steadyAttacks = detectRecordingAttacks(steadyReader);
    REQUIRE(steadyAttacks);
    CHECK(steadyAttacks->size() <= 1U);

    // Invalid options are rejected.
    CHECK_FALSE(detectRecordingAttacks(silentReader, {.minGapSeconds = -0.1}));
    CHECK_FALSE(detectRecordingAttacks(silentReader, {.sensitivity = 0.0}));

    // minGapSeconds suppresses rapid double-hits inside the gap window.
    std::vector<float> rapid(kRate, 0.0f);
    for (const double hit : {0.10, 0.15, 0.60}) {
        const auto start = static_cast<std::size_t>(std::llround(hit * static_cast<double>(kRate)));
        for (std::size_t j = 0; j < 480; ++j) {
            rapid[start + j] = static_cast<float>(
                0.7 * std::sin(2.0 * std::numbers::pi * 1000.0 * static_cast<double>(j) /
                               static_cast<double>(kRate)));
        }
    }
    MemoryRecordingReader rapidReader(
        RecordingInfo{.sampleRate = kRate, .channels = 1, .frames = kRate}, std::move(rapid));
    const auto gapped = detectRecordingAttacks(rapidReader, {.minGapSeconds = 0.25});
    REQUIRE(gapped);
    CHECK(gapped->size() == 2U);
}
