// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/pitch_detector.hpp>
#include <ghostnote/audio/recording_playback.hpp>
#include <ghostnote/audio/recording_stream.hpp>
#include <ghostnote/audio/recording_sync.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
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

using Catch::Matchers::WithinAbs;
using ghostnote::audio::kMaxReferenceA4Hz;
using ghostnote::audio::kMinReferenceA4Hz;
using ghostnote::audio::PitchDetector;
using ghostnote::audio::RecordingInfo;
using ghostnote::audio::RecordingPlayback;
using ghostnote::audio::RecordingPlaybackConfig;
using ghostnote::audio::RecordingReader;
using ghostnote::audio::RecordingStream;
using ghostnote::audio::RecordingSyncMap;
using ghostnote::audio::RecordingSyncPoint;
using ghostnote::audio::Sequence;
using ghostnote::audio::SequenceOptions;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Tempo;
using ghostnote::core::Track;

constexpr double kOutRate = 48000.0;
constexpr std::size_t kBlockFrames = 512;

class MemoryRecordingReader final : public RecordingReader {
public:
    MemoryRecordingReader(RecordingInfo info, std::vector<float> samples)
        : info_(info), samples_(std::move(samples)) {}

    [[nodiscard]] RecordingInfo info() const noexcept override { return info_; }

    [[nodiscard]] std::expected<void, std::string> seek(std::uint64_t frame) override {
        if (failSeek_) {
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
        if (failRead_) {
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

    void setFailSeek(bool fail) noexcept { failSeek_ = fail; }
    void setFailRead(bool fail) noexcept { failRead_ = fail; }

private:
    RecordingInfo info_{};
    std::vector<float> samples_;
    std::size_t cursor_ = 0;
    bool failSeek_ = false;
    bool failRead_ = false;
};

Song simpleSong(std::size_t measures, double bpm = 120.0) {
    Song song;
    song.setStartTempo(Tempo(bpm));
    song.addTrack(
        Track("Guitar", Instrument{.name = "Guitar", .kind = InstrumentKind::Keyboard}, {Staff{}}));
    song.appendMeasures(measures);
    return song;
}

std::vector<float> makeMonoSine(double frequencyHz, double sampleRate, double seconds,
                                float amplitude = 0.5f) {
    const auto frames = static_cast<std::size_t>(std::llround(seconds * sampleRate));
    std::vector<float> out(frames, 0.0f);
    const double step = 2.0 * std::numbers::pi * frequencyHz / sampleRate;
    for (std::size_t i = 0; i < frames; ++i) {
        out[i] = static_cast<float>(static_cast<double>(amplitude) *
                                    std::sin(step * static_cast<double>(i)));
    }
    return out;
}

std::vector<float> makeStereoSine(double leftHz, double rightHz, double sampleRate, double seconds,
                                  float amplitude = 0.5f) {
    const auto frames = static_cast<std::size_t>(std::llround(seconds * sampleRate));
    std::vector<float> out(frames * 2U, 0.0f);
    const double stepL = 2.0 * std::numbers::pi * leftHz / sampleRate;
    const double stepR = 2.0 * std::numbers::pi * rightHz / sampleRate;
    for (std::size_t i = 0; i < frames; ++i) {
        const auto idx = static_cast<double>(i);
        out[i * 2U] = static_cast<float>(static_cast<double>(amplitude) * std::sin(stepL * idx));
        out[(i * 2U) + 1U] =
            static_cast<float>(static_cast<double>(amplitude) * std::sin(stepR * idx));
    }
    return out;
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

double peakAbs(std::span<const float> samples) {
    double peak = 0.0;
    for (const float s : samples) {
        peak = std::max(peak, std::abs(static_cast<double>(s)));
    }
    return peak;
}

double maxStepDiff(std::span<const float> samples) {
    if (samples.size() < 2) {
        return 0.0;
    }
    double maxDiff = 0.0;
    for (std::size_t i = 1; i < samples.size(); ++i) {
        maxDiff = std::max(maxDiff, std::abs(static_cast<double>(samples[i] - samples[i - 1])));
    }
    return maxDiff;
}

bool allFinite(std::span<const float> samples) {
    return std::ranges::all_of(samples, [](float s) { return std::isfinite(s); });
}

double medianDetectedFrequency(std::span<const float> signal, double sampleRate) {
    PitchDetector detector(sampleRate);
    const std::size_t frameSize = detector.frameSize();
    const std::size_t hop = frameSize / 2;
    std::vector<double> estimates;
    for (std::size_t offset = 0; offset + frameSize <= signal.size(); offset += hop) {
        if (const auto est = detector.detect(signal.subspan(offset, frameSize)); est.has_value()) {
            estimates.push_back(est->frequency);
        }
    }
    REQUIRE_FALSE(estimates.empty());
    std::ranges::sort(estimates);
    return estimates[estimates.size() / 2];
}

void waitUntilReady(const RecordingStream& stream, std::size_t minAvailable = 0) {
    const std::size_t targetAvailable = std::min(minAvailable, stream.capacityFrames() / 2U);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (!stream.ready() ||
           (targetAvailable > 0 && !stream.endOfStream() && stream.available() < targetAvailable)) {
        REQUIRE(std::chrono::steady_clock::now() < deadline);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}

struct RenderedStereo {
    std::vector<float> left;
    std::vector<float> right;
};

// Renders `durationSeconds` of output from `startSeconds` of the song at its
// written tempo, as the player does: the song advances at `playbackSpeed`.
RenderedStereo renderOfflineRange(RecordingPlayback& playback, RecordingReader& reader,
                                  double startSeconds, double durationSeconds,
                                  double outputSampleRate = kOutRate, double playbackSpeed = 1.0,
                                  std::size_t blockFrames = kBlockFrames) {
    const auto totalFrames =
        static_cast<std::size_t>(std::llround(durationSeconds * outputSampleRate));
    RenderedStereo out;
    out.left.resize(totalFrames, 0.0f);
    out.right.resize(totalFrames, 0.0f);
    for (std::size_t done = 0; done < totalFrames; done += blockFrames) {
        const std::size_t n = std::min(blockFrames, totalFrames - done);
        const double seqSec =
            startSeconds + ((static_cast<double>(done) / outputSampleRate) * playbackSpeed);
        const auto res = playback.renderOfflineBlock(reader, seqSec, playbackSpeed,
                                                     std::span<float>(out.left).subspan(done, n),
                                                     std::span<float>(out.right).subspan(done, n));
        REQUIRE(res.has_value());
    }
    return out;
}

void runRealtimeBlock(RecordingPlayback& playback, RecordingStream& stream, double seqSeconds,
                      double playbackSpeed, std::span<float> outLeft,
                      std::span<float> outRight) noexcept GHOSTNOTE_NONBLOCKING {
    playback.renderLiveBlock(stream, seqSeconds, playbackSpeed, outLeft, outRight);
}

void exerciseRealtimeControls(RecordingPlayback& playback, RecordingStream& stream,
                              double startSeqSeconds, std::span<float> outLeft,
                              std::span<float> outRight) noexcept GHOSTNOTE_NONBLOCKING {
    playback.setVolume(0.75);
    playback.setMuted(true);
    playback.renderLiveBlock(stream, startSeqSeconds, 1.0, outLeft, outRight);
    playback.setMuted(false);
    playback.setReferenceA4Hz(432.0);
    playback.renderLiveBlock(stream,
                             startSeqSeconds + (static_cast<double>(outLeft.size()) / kOutRate),
                             1.0, outLeft, outRight);
    playback.setReferenceA4Hz(440.0);
    static_cast<void>(playback.volume());
    static_cast<void>(playback.muted());
    static_cast<void>(playback.referenceA4Hz());
    static_cast<void>(playback.isActive());
}

void resetRealtimePlayback(RecordingPlayback& playback) noexcept GHOSTNOTE_NONBLOCKING {
    playback.reset();
}

} // namespace

TEST_CASE("RecordingPlayback: pre-downbeat count-in silence and EOF fade-out",
          "[audio][recording_playback]") {
    const Song song = simpleSong(4, 120.0); // 4 measures x 2.0 s = 8.0 s

    // Anchor measure 1 (score t = 2.0 s) at recording t = 0.5 s -> measure 0 starts at -1.5 s.
    const std::vector<RecordingSyncPoint> anchors{{.measure = 1, .recordingSeconds = 0.5}};
    const RecordingSyncMap syncMap(song, anchors);

    constexpr double kRecSeconds = 1.5;
    const auto mono = makeMonoSine(440.0, kOutRate, kRecSeconds, 0.6f);
    MemoryRecordingReader reader(RecordingInfo{.sampleRate = static_cast<std::uint32_t>(kOutRate),
                                               .channels = 1,
                                               .frames = static_cast<std::uint64_t>(mono.size())},
                                 mono);

    RecordingPlayback playback({.outputSampleRate = kOutRate,
                                .sourceSampleRate = kOutRate,
                                .sourceChannels = 1,
                                .sourceFrames = static_cast<std::uint64_t>(mono.size()),
                                .volume = 1.0});
    playback.setSyncMap(syncMap);

    // 1. Negative sequence time (count-in) and pre-anchor sequence time [0.0..1.5 s) -> silence.
    const auto countIn = renderOfflineRange(playback, reader, -1.0, 2.5);
    CHECK(peakAbs(countIn.left) == 0.0);
    CHECK(peakAbs(countIn.right) == 0.0);

    // 2. Active region starts at seq t = 1.5 s (rec t = 0.0 s) and ends at seq t = 3.0 s (rec t
    // = 1.5 s).
    const auto activeAndTail = renderOfflineRange(playback, reader, 1.5, 2.5);
    REQUIRE(allFinite(activeAndTail.left));
    REQUIRE(allFinite(activeAndTail.right));

    // Active audio body [0.25 s .. 1.35 s] into the active window is strong and at 440 Hz.
    const auto bodyStart = static_cast<std::size_t>(0.25 * kOutRate);
    const auto bodyLen = static_cast<std::size_t>(1.10 * kOutRate);
    const std::span<const float> body(activeAndTail.left.data() + bodyStart, bodyLen);
    CHECK(rmsLevel(body) > 0.25);
    CHECK(std::abs(medianDetectedFrequency(body, kOutRate) - 440.0) < 4.0);

    // Past EOF (seq t >= 3.0 s -> offset >= 1.52 s) fades cleanly to exact silence.
    const auto pastEofStart = static_cast<std::size_t>(1.52 * kOutRate);
    const std::span<const float> tail(activeAndTail.left.data() + pastEofStart,
                                      activeAndTail.left.size() - pastEofStart);
    CHECK(peakAbs(tail) == 0.0);

    // No click / large step discontinuity across the EOF transition boundary.
    const auto eofWindowStart = static_cast<std::size_t>(1.45 * kOutRate);
    const auto eofWindowLen = static_cast<std::size_t>(0.10 * kOutRate);
    const std::span<const float> eofWindow(activeAndTail.left.data() + eofWindowStart,
                                           eofWindowLen);
    const double maxTheoreticalSineStep = 0.6 * (2.0 * std::numbers::pi * 440.0 / kOutRate);
    CHECK(maxStepDiff(eofWindow) <= maxTheoreticalSineStep * 2.5);
}

TEST_CASE("RecordingPlayback: multi-rate adaptation preserves duration and pitch",
          "[audio][recording_playback]") {
    const Song song = simpleSong(2, 120.0); // 4.0 s
    const std::array anchors{RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.0}};
    const RecordingSyncMap syncMap(song, anchors);

    SECTION("44100 Hz recording rendered at 48000 Hz output") {
        constexpr double kSrcRate = 44100.0;
        constexpr double kRecSeconds = 2.0;
        const auto mono = makeMonoSine(440.0, kSrcRate, kRecSeconds, 0.5f);
        MemoryRecordingReader reader(
            RecordingInfo{.sampleRate = static_cast<std::uint32_t>(kSrcRate),
                          .channels = 1,
                          .frames = static_cast<std::uint64_t>(mono.size())},
            mono);

        RecordingPlayback playback({.outputSampleRate = kOutRate,
                                    .sourceSampleRate = kSrcRate,
                                    .sourceChannels = 1,
                                    .sourceFrames = static_cast<std::uint64_t>(mono.size()),
                                    .volume = 1.0});
        playback.setSyncMap(syncMap);

        const auto rendered = renderOfflineRange(playback, reader, 0.0, 2.5, kOutRate);
        REQUIRE(allFinite(rendered.left));

        // Active duration matches 2.0 s at 48000 Hz (still active at 1.95 s, silent past 2.02 s).
        const auto nearEnd = static_cast<std::size_t>(1.85 * kOutRate);
        const auto beforeEofLen = static_cast<std::size_t>(0.10 * kOutRate);
        CHECK(rmsLevel(std::span<const float>(rendered.left).subspan(nearEnd, beforeEofLen)) >
              0.20);

        const auto afterEof = static_cast<std::size_t>(2.02 * kOutRate);
        CHECK(peakAbs(std::span<const float>(rendered.left).subspan(afterEof)) == 0.0);

        // Fundamental pitch stays 440.0 Hz (not shifted by 48000/44100 = 478.9 Hz).
        const auto steadyStart = static_cast<std::size_t>(0.20 * kOutRate);
        const auto steadyLen = static_cast<std::size_t>(1.50 * kOutRate);
        const double detected = medianDetectedFrequency(
            std::span<const float>(rendered.left).subspan(steadyStart, steadyLen), kOutRate);
        CHECK(std::abs(detected - 440.0) < 4.0);
    }

    SECTION("extreme 22050 Hz recording rendered at 48000 Hz output via pre-resampler") {
        constexpr double kSrcRate = 22050.0;
        constexpr double kRecSeconds = 2.0;
        const auto mono = makeMonoSine(330.0, kSrcRate, kRecSeconds, 0.5f);
        MemoryRecordingReader reader(
            RecordingInfo{.sampleRate = static_cast<std::uint32_t>(kSrcRate),
                          .channels = 1,
                          .frames = static_cast<std::uint64_t>(mono.size())},
            mono);

        RecordingPlayback playback({.outputSampleRate = kOutRate,
                                    .sourceSampleRate = kSrcRate,
                                    .sourceChannels = 1,
                                    .sourceFrames = static_cast<std::uint64_t>(mono.size()),
                                    .volume = 1.0});
        playback.setSyncMap(syncMap);

        const auto rendered = renderOfflineRange(playback, reader, 0.0, 2.2, kOutRate);
        REQUIRE(allFinite(rendered.left));
        const auto steadyStart = static_cast<std::size_t>(0.20 * kOutRate);
        const auto steadyLen = static_cast<std::size_t>(1.50 * kOutRate);
        const double detected = medianDetectedFrequency(
            std::span<const float>(rendered.left).subspan(steadyStart, steadyLen), kOutRate);
        CHECK(std::abs(detected - 330.0) < 5.0);
        const auto afterEof = static_cast<std::size_t>(2.02 * kOutRate);
        CHECK(peakAbs(std::span<const float>(rendered.left).subspan(afterEof)) == 0.0);
    }
}

TEST_CASE("RecordingPlayback: a repeat inside a block starts the recording on its frame",
          "[audio][recording_playback]") {
    // A measure at 117 BPM ends inside a block of any usual size.
    Song song = simpleSong(2, 117.0);
    song.measureHeader(0).repeatStart = true;
    song.measureHeader(0).repeatTimes = 2;
    constexpr double kMeasure = 4.0 * 60.0 / 117.0;

    // A hit of 40 ms on the recording's first downbeat, and nothing else.
    std::vector<float> rec = makeMonoSine(1000.0, kOutRate, 0.04, 0.6f);
    rec.resize(static_cast<std::size_t>(3.0 * kMeasure * kOutRate), 0.0f);
    const RecordingInfo info{.sampleRate = static_cast<std::uint32_t>(kOutRate),
                             .channels = 1,
                             .frames = static_cast<std::uint64_t>(rec.size())};
    const std::array anchors{RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.0}};
    const RecordingSyncMap syncMap(song, anchors);

    const auto render = [&](std::size_t blockFrames) {
        MemoryRecordingReader reader(info, rec);
        RecordingPlayback playback({.outputSampleRate = kOutRate,
                                    .sourceSampleRate = kOutRate,
                                    .sourceChannels = 1,
                                    .sourceFrames = info.frames,
                                    .volume = 1.0});
        playback.setSyncMap(syncMap);
        return renderOfflineRange(playback, reader, 0.0, 2.5 * kMeasure, kOutRate, 1.0, blockFrames)
            .left;
    };

    const std::vector<float> whole = render(2048);
    const auto secondPass = static_cast<std::size_t>(std::ceil(kMeasure * kOutRate));
    CHECK(peakAbs(std::span<const float>(whole).subspan(secondPass - 480, 480)) < 0.05);
    CHECK(peakAbs(std::span<const float>(whole).subspan(secondPass, 960)) > 0.5);
    // The jump falls on the same frame whatever the size of the blocks.
    CHECK(render(480) == whole);
    CHECK(render(4096) == whole);
    CHECK(render(1021) == whole);
}

TEST_CASE("RecordingPlayback: Speed Trainer stretches time while preserving pitch and anchors",
          "[audio][recording_playback]") {
    const Song song = simpleSong(4, 120.0); // written measures: 2.0 s each
    // Recording plays 220 Hz for [0..2.0 s) (measure 0) and 440 Hz for [2.0..4.0 s) (measure 1).
    std::vector<float> rec = makeMonoSine(220.0, kOutRate, 2.0, 0.5f);
    const std::vector<float> secondHalf = makeMonoSine(440.0, kOutRate, 2.0, 0.5f);
    rec.insert(rec.end(), secondHalf.begin(), secondHalf.end());
    const std::vector<RecordingSyncPoint> anchors{
        {.measure = 0, .recordingSeconds = 0.0},
        {.measure = 1, .recordingSeconds = 2.0},
        {.measure = 2, .recordingSeconds = 4.0},
    };

    for (const double speed : {0.75, 1.25}) {
        const Sequence seq(song, SequenceOptions{.speed = speed});
        const RecordingSyncMap syncMap(song, anchors);           // asked at the written tempo
        const double measure1SeqStart = seq.measures()[1].start; // 2.0 / speed
        const double measure2SeqStart = seq.measures()[2].start; // 4.0 / speed

        MemoryRecordingReader reader(
            RecordingInfo{.sampleRate = static_cast<std::uint32_t>(kOutRate),
                          .channels = 1,
                          .frames = static_cast<std::uint64_t>(rec.size())},
            rec);
        RecordingPlayback playback({.outputSampleRate = kOutRate,
                                    .sourceSampleRate = kOutRate,
                                    .sourceChannels = 1,
                                    .sourceFrames = static_cast<std::uint64_t>(rec.size()),
                                    .volume = 1.0});
        playback.setSyncMap(syncMap);

        const auto rendered =
            renderOfflineRange(playback, reader, 0.0, measure2SeqStart + 0.3, kOutRate, speed);
        REQUIRE(allFinite(rendered.left));

        // Measure 0 window [0.25 .. measure1SeqStart - 0.15] must hold ~220 Hz.
        const auto m0Start = static_cast<std::size_t>(0.25 * kOutRate);
        const auto m0End = static_cast<std::size_t>((measure1SeqStart - 0.15) * kOutRate);
        CHECK(std::abs(medianDetectedFrequency(
                           std::span<const float>(rendered.left).subspan(m0Start, m0End - m0Start),
                           kOutRate) -
                       220.0) < 5.0);

        // Measure 1 window [measure1SeqStart + 0.25 .. measure2SeqStart - 0.15] must hold ~440 Hz.
        const auto m1Start = static_cast<std::size_t>((measure1SeqStart + 0.25) * kOutRate);
        const auto m1End = static_cast<std::size_t>((measure2SeqStart - 0.15) * kOutRate);
        CHECK(std::abs(medianDetectedFrequency(
                           std::span<const float>(rendered.left).subspan(m1Start, m1End - m1Start),
                           kOutRate) -
                       440.0) < 6.0);

        // Beyond measure 2 (recording EOF) settles cleanly to silence.
        const auto afterEnd = static_cast<std::size_t>((measure2SeqStart + 0.05) * kOutRate);
        CHECK(peakAbs(std::span<const float>(rendered.left).subspan(afterEnd)) == 0.0);
    }
}

TEST_CASE("RecordingPlayback: a block of many chunks moves through the song at the speed",
          "[audio][recording_playback]") {
    // Asked at the written tempo with the speed beside (ADR-0392): inside one block,
    // each chunk starts that many output seconds times the speed further into the song.
    const Song song = simpleSong(4, 120.0);
    const std::array anchors{RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.0}};
    const RecordingSyncMap syncMap(song, anchors);

    // One second of silence, then the tone: at half speed it starts 2 s into the output.
    std::vector<float> rec(static_cast<std::size_t>(kOutRate), 0.0f);
    const std::vector<float> tone = makeMonoSine(440.0, kOutRate, 2.0, 0.5f);
    rec.insert(rec.end(), tone.begin(), tone.end());
    MemoryRecordingReader reader(RecordingInfo{.sampleRate = static_cast<std::uint32_t>(kOutRate),
                                               .channels = 1,
                                               .frames = static_cast<std::uint64_t>(rec.size())},
                                 rec);
    RecordingPlayback playback({.outputSampleRate = kOutRate,
                                .sourceSampleRate = kOutRate,
                                .sourceChannels = 1,
                                .sourceFrames = static_cast<std::uint64_t>(rec.size()),
                                .volume = 1.0});
    playback.setSyncMap(syncMap);

    constexpr double kSpeed = 0.5;
    constexpr double kSeconds = 3.0;
    const auto oneBlock = static_cast<std::size_t>(kSeconds * kOutRate);
    const auto rendered =
        renderOfflineRange(playback, reader, 0.0, kSeconds, kOutRate, kSpeed, oneBlock);
    REQUIRE(allFinite(rendered.left));
    const auto onset =
        std::ranges::find_if(rendered.left, [](float x) { return std::abs(x) > 0.1f; });
    REQUIRE(onset != rendered.left.end());
    const double onsetSeconds = static_cast<double>(onset - rendered.left.begin()) / kOutRate;
    CHECK_THAT(onsetSeconds, WithinAbs(2.0, 0.1));
}

TEST_CASE("RecordingPlayback: fine tuning referenceA4Hz shifts pitch accurately",
          "[audio][recording_playback]") {
    const Song song = simpleSong(2, 120.0);
    const std::array anchors{RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.0}};
    const RecordingSyncMap syncMap(song, anchors);

    const auto mono = makeMonoSine(440.0, kOutRate, 2.0, 0.5f);

    for (const double targetA4 : {432.0, 444.0}) {
        MemoryRecordingReader reader(
            RecordingInfo{.sampleRate = static_cast<std::uint32_t>(kOutRate),
                          .channels = 1,
                          .frames = static_cast<std::uint64_t>(mono.size())},
            mono);
        RecordingPlayback playback({.outputSampleRate = kOutRate,
                                    .sourceSampleRate = kOutRate,
                                    .sourceChannels = 1,
                                    .sourceFrames = static_cast<std::uint64_t>(mono.size()),
                                    .volume = 1.0});
        playback.setSyncMap(syncMap);
        playback.setReferenceA4Hz(targetA4);
        CHECK_THAT(playback.referenceA4Hz(), WithinAbs(targetA4, 1e-9));

        const auto rendered = renderOfflineRange(playback, reader, 0.0, 1.8);
        const auto steadyStart = static_cast<std::size_t>(0.20 * kOutRate);
        const double detected = medianDetectedFrequency(
            std::span<const float>(rendered.left).subspan(steadyStart), kOutRate);
        CHECK(std::abs(detected - targetA4) < 3.0);
    }

    // Reference A4 clamping bounds.
    RecordingPlayback clampCheck;
    clampCheck.setReferenceA4Hz(300.0);
    CHECK_THAT(clampCheck.referenceA4Hz(), WithinAbs(kMinReferenceA4Hz, 1e-9));
    clampCheck.setReferenceA4Hz(550.0);
    CHECK_THAT(clampCheck.referenceA4Hz(), WithinAbs(kMaxReferenceA4Hz, 1e-9));
    clampCheck.setReferenceA4Hz(std::numeric_limits<double>::quiet_NaN());
    CHECK_THAT(clampCheck.referenceA4Hz(), WithinAbs(440.0, 1e-9));
}

TEST_CASE("RecordingPlayback: A-B loop jump and discontinuous seek avoid clicks and land cleanly",
          "[audio][recording_playback]") {
    const Song song = simpleSong(4, 120.0); // 8.0 s
    const std::array anchors{RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.0}};
    const RecordingSyncMap syncMap(song, anchors);

    // Section A [0..2 s): 330 Hz; Section B [2..4 s): 660 Hz.
    std::vector<float> rec = makeMonoSine(330.0, kOutRate, 2.0, 0.5f);
    const std::vector<float> sectionB = makeMonoSine(660.0, kOutRate, 2.0, 0.5f);
    rec.insert(rec.end(), sectionB.begin(), sectionB.end());

    MemoryRecordingReader reader(RecordingInfo{.sampleRate = static_cast<std::uint32_t>(kOutRate),
                                               .channels = 1,
                                               .frames = static_cast<std::uint64_t>(rec.size())},
                                 rec);
    RecordingPlayback playback({.outputSampleRate = kOutRate,
                                .sourceSampleRate = kOutRate,
                                .sourceChannels = 1,
                                .sourceFrames = static_cast<std::uint64_t>(rec.size()),
                                .volume = 1.0});
    playback.setSyncMap(syncMap);

    // Play 1.2 s inside section B (starting at seq 2.0 s -> 660 Hz).
    const auto partB = renderOfflineRange(playback, reader, 2.0, 1.2);
    CHECK(std::abs(medianDetectedFrequency(std::span<const float>(partB.left)
                                               .subspan(static_cast<std::size_t>(0.2 * kOutRate)),
                                           kOutRate) -
                   660.0) < 6.0);

    // Jump backward to section A (seq 0.2 s -> 330 Hz) as in an A-B loop wrap.
    const auto partA = renderOfflineRange(playback, reader, 0.2, 1.2);
    REQUIRE(allFinite(partA.left));
    CHECK(std::abs(medianDetectedFrequency(std::span<const float>(partA.left)
                                               .subspan(static_cast<std::size_t>(0.2 * kOutRate)),
                                           kOutRate) -
                   330.0) < 5.0);

    // Check continuity across the B -> A boundary sample!
    const double boundaryStep =
        std::abs(static_cast<double>(partA.left.front() - partB.left.back()));
    CHECK(boundaryStep < 0.02);
    CHECK(maxStepDiff(partA.left) < 0.08);
}

TEST_CASE(
    "RecordingPlayback: mono fans out evenly, stereo stays distinct, and mute/volume ramp smoothly",
    "[audio][recording_playback]") {
    const Song song = simpleSong(2, 120.0);
    const std::array anchors{RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.0}};
    const RecordingSyncMap syncMap(song, anchors);

    SECTION("mono fans out equally to left and right") {
        const auto mono = makeMonoSine(440.0, kOutRate, 1.5, 0.5f);
        MemoryRecordingReader reader(
            RecordingInfo{.sampleRate = static_cast<std::uint32_t>(kOutRate),
                          .channels = 1,
                          .frames = static_cast<std::uint64_t>(mono.size())},
            mono);
        RecordingPlayback playback({.outputSampleRate = kOutRate,
                                    .sourceSampleRate = kOutRate,
                                    .sourceChannels = 1,
                                    .sourceFrames = static_cast<std::uint64_t>(mono.size()),
                                    .volume = 1.0});
        playback.setSyncMap(syncMap);

        const auto out = renderOfflineRange(playback, reader, 0.0, 1.2);
        REQUIRE(out.left.size() == out.right.size());
        double maxChannelDelta = 0.0;
        for (std::size_t i = 0; i < out.left.size(); ++i) {
            maxChannelDelta = std::max(maxChannelDelta,
                                       std::abs(static_cast<double>(out.left[i] - out.right[i])));
        }
        CHECK(maxChannelDelta < 1e-5);
        CHECK(rmsLevel(out.left) > 0.20);
        CHECK_THAT(rmsLevel(out.left), WithinAbs(rmsLevel(out.right), 1e-5));
    }

    SECTION("stereo separation and smooth mute/volume gain transitions") {
        const auto stereo = makeStereoSine(330.0, 660.0, kOutRate, 3.0, 0.5f);
        MemoryRecordingReader reader(
            RecordingInfo{.sampleRate = static_cast<std::uint32_t>(kOutRate),
                          .channels = 2,
                          .frames = static_cast<std::uint64_t>(stereo.size() / 2U)},
            stereo);
        RecordingPlayback playback({.outputSampleRate = kOutRate,
                                    .sourceSampleRate = kOutRate,
                                    .sourceChannels = 2,
                                    .sourceFrames = static_cast<std::uint64_t>(stereo.size() / 2U),
                                    .volume = 1.0});
        playback.setSyncMap(syncMap);

        // Volume clamping bounds.
        playback.setVolume(-0.5);
        CHECK_THAT(playback.volume(), WithinAbs(0.0, 1e-9));
        playback.setVolume(3.0);
        CHECK_THAT(playback.volume(), WithinAbs(2.0, 1e-9));
        playback.setVolume(std::numeric_limits<double>::quiet_NaN());
        CHECK_THAT(playback.volume(), WithinAbs(0.0, 1e-9));
        playback.setVolume(1.0);

        const auto warm = renderOfflineRange(playback, reader, 0.0, 0.6);
        const auto steadyStart = static_cast<std::size_t>(0.20 * kOutRate);
        CHECK(std::abs(medianDetectedFrequency(
                           std::span<const float>(warm.left).subspan(steadyStart), kOutRate) -
                       330.0) < 5.0);
        CHECK(std::abs(medianDetectedFrequency(
                           std::span<const float>(warm.right).subspan(steadyStart), kOutRate) -
                       660.0) < 6.0);

        // Toggle mute ON: ramps down over ~5 ms with no step click, then reaches silence.
        playback.setMuted(true);
        const auto muted = renderOfflineRange(playback, reader, 0.6, 0.4);
        CHECK(std::abs(static_cast<double>(muted.left.front() - warm.left.back())) < 0.05);
        CHECK(maxStepDiff(muted.left) < 0.06);
        const auto afterRamp = static_cast<std::size_t>(0.02 * kOutRate);
        CHECK(peakAbs(std::span<const float>(muted.left).subspan(afterRamp)) == 0.0);

        // Toggle mute OFF and set volume 1.5: ramps back up smoothly and stays in sync.
        playback.setMuted(false);
        playback.setVolume(1.5);
        const auto unmuted = renderOfflineRange(playback, reader, 1.0, 0.6);
        CHECK(std::abs(static_cast<double>(unmuted.left.front() - muted.left.back())) < 0.02);
        CHECK(rmsLevel(std::span<const float>(unmuted.left).subspan(afterRamp)) > 0.35);
    }
}

TEST_CASE("RecordingPlayback: live RecordingStream and offline RecordingReader agree",
          "[audio][recording_playback]") {
    const Song song = simpleSong(2, 120.0);
    const std::array anchors{RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.0}};
    const RecordingSyncMap syncMap(song, anchors);

    constexpr double kSrcRate = 44100.0;
    const auto stereo = makeStereoSine(293.66, 440.0, kSrcRate, 2.0, 0.5f);
    const RecordingInfo info{.sampleRate = static_cast<std::uint32_t>(kSrcRate),
                             .channels = 2,
                             .frames = static_cast<std::uint64_t>(stereo.size() / 2U)};

    MemoryRecordingReader offlineReader(info, stereo);
    RecordingPlayback offlinePlayback({.outputSampleRate = kOutRate,
                                       .sourceSampleRate = kSrcRate,
                                       .sourceChannels = 2,
                                       .sourceFrames = info.frames,
                                       .volume = 0.9});
    offlinePlayback.setSyncMap(syncMap);
    const auto offlineOut = renderOfflineRange(offlinePlayback, offlineReader, 0.0, 1.8);

    auto liveReader = std::make_unique<MemoryRecordingReader>(info, stereo);
    RecordingStream stream(std::move(liveReader));
    waitUntilReady(stream, 32768U);

    RecordingPlayback livePlayback({.outputSampleRate = kOutRate,
                                    .sourceSampleRate = kSrcRate,
                                    .sourceChannels = 2,
                                    .sourceFrames = info.frames,
                                    .volume = 0.9});
    livePlayback.setSyncMap(syncMap);

    const std::size_t totalFrames = offlineOut.left.size();
    std::vector<float> liveLeft(totalFrames, 0.0f);
    std::vector<float> liveRight(totalFrames, 0.0f);
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    for (std::size_t done = 0; done < totalFrames; done += kBlockFrames) {
        while (!stream.endOfStream() && stream.available() < kBlockFrames * 4U) {
            REQUIRE(std::chrono::steady_clock::now() < deadline);
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        const std::size_t n = std::min(kBlockFrames, totalFrames - done);
        const double seqSec = static_cast<double>(done) / kOutRate;
        livePlayback.renderLiveBlock(stream, seqSec, 1.0,
                                     std::span<float>(liveLeft).subspan(done, n),
                                     std::span<float>(liveRight).subspan(done, n));
    }

    REQUIRE(liveLeft.size() == offlineOut.left.size());
    double maxDelta = 0.0;
    for (std::size_t i = 0; i < totalFrames; ++i) {
        maxDelta =
            std::max(maxDelta, std::abs(static_cast<double>(liveLeft[i] - offlineOut.left[i])));
        maxDelta =
            std::max(maxDelta, std::abs(static_cast<double>(liveRight[i] - offlineOut.right[i])));
    }
    CHECK(maxDelta < 1e-4);
}

TEST_CASE("RecordingPlayback: reader errors surface cleanly in offline mode",
          "[audio][recording_playback]") {
    const Song song = simpleSong(2, 120.0);
    const std::array anchors{RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.0}};
    const RecordingSyncMap syncMap(song, anchors);

    const auto mono = makeMonoSine(440.0, kOutRate, 1.0, 0.5f);
    MemoryRecordingReader reader(RecordingInfo{.sampleRate = static_cast<std::uint32_t>(kOutRate),
                                               .channels = 1,
                                               .frames = static_cast<std::uint64_t>(mono.size())},
                                 mono);
    RecordingPlayback playback({.outputSampleRate = kOutRate,
                                .sourceSampleRate = kOutRate,
                                .sourceChannels = 1,
                                .sourceFrames = static_cast<std::uint64_t>(mono.size())});
    playback.setSyncMap(syncMap);

    std::vector<float> l(kBlockFrames, 0.0f);
    std::vector<float> r(kBlockFrames, 0.0f);

    reader.setFailSeek(true);
    const auto seekErr = playback.renderOfflineBlock(reader, 0.0, 1.0, l, r);
    CHECK_FALSE(seekErr.has_value());

    reader.setFailSeek(false);
    reader.setFailRead(true);
    const auto readErr = playback.renderOfflineBlock(reader, 0.0, 1.0, l, r);
    CHECK_FALSE(readErr.has_value());
}

TEST_CASE("RecordingPlayback realtime: live playback is nonblocking across pre-roll, seek/loop, "
          "mute, and EOF",
          "[audio][recording_playback][realtime]") {
    const Song song = simpleSong(4, 120.0); // 8.0 s
    const std::array anchors{RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.0}};
    const RecordingSyncMap syncMap(song, anchors);

    // Section A [0..1.5 s): 330 Hz; Section B [1.5..3.0 s): 660 Hz.
    std::vector<float> rec = makeMonoSine(330.0, kOutRate, 1.5, 0.5f);
    const std::vector<float> secB = makeMonoSine(660.0, kOutRate, 1.5, 0.5f);
    rec.insert(rec.end(), secB.begin(), secB.end());

    const RecordingInfo info{.sampleRate = static_cast<std::uint32_t>(kOutRate),
                             .channels = 1,
                             .frames = static_cast<std::uint64_t>(rec.size())};
    auto reader = std::make_unique<MemoryRecordingReader>(info, rec);
    RecordingStream stream(std::move(reader));
    waitUntilReady(stream, 32768U);

    RecordingPlayback playback({.outputSampleRate = kOutRate,
                                .sourceSampleRate = kOutRate,
                                .sourceChannels = 1,
                                .sourceFrames = info.frames,
                                .volume = 1.0});
    playback.setSyncMap(syncMap);

    std::vector<float> outLeft(kBlockFrames, 0.0f);
    std::vector<float> outRight(kBlockFrames, 0.0f);

    // 1. Pre-roll silence (count-in at negative sequence time).
    runRealtimeBlock(playback, stream, -0.5, 1.0, outLeft, outRight);
    CHECK(peakAbs(outLeft) == 0.0);

    // 2. Normal live playback in section A (0.0..0.5 s).
    std::vector<float> accumA;
    for (int b = 0; b < 45; ++b) {
        const double seqSec = static_cast<double>(b) * static_cast<double>(kBlockFrames) / kOutRate;
        runRealtimeBlock(playback, stream, seqSec, 1.0, outLeft, outRight);
        accumA.insert(accumA.end(), outLeft.begin(), outLeft.end());
    }
    CHECK(rmsLevel(std::span<const float>(accumA).subspan(
              static_cast<std::size_t>(0.15 * kOutRate))) > 0.20);

    // 3. Live mute / unmute / volume / tuning controls inside [[clang::nonblocking]].
    const double afterASec = 45.0 * static_cast<double>(kBlockFrames) / kOutRate;
    exerciseRealtimeControls(playback, stream, afterASec, outLeft, outRight);

    // 4. Discontinuous forward jump to section B (1.8 s) inside [[clang::nonblocking]]: the
    //    block posts the seek to the stream, whose worker serves it with no one else calling.
    runRealtimeBlock(playback, stream, 1.8, 1.0, outLeft, outRight);
    waitUntilReady(stream, 32768U);
    std::vector<float> accumB;
    for (int b = 0; b < 45; ++b) {
        const double seqSec =
            1.8 + (static_cast<double>(b) * static_cast<double>(kBlockFrames) / kOutRate);
        runRealtimeBlock(playback, stream, seqSec, 1.0, outLeft, outRight);
        accumB.insert(accumB.end(), outLeft.begin(), outLeft.end());
    }
    const double pitchB = medianDetectedFrequency(
        std::span<const float>(accumB).subspan(static_cast<std::size_t>(0.15 * kOutRate)),
        kOutRate);
    CHECK(std::abs(pitchB - 660.0) < 6.0);

    // 5. Backward A-B loop wrap back to 0.2 s (330 Hz) inside [[clang::nonblocking]]: the
    //    stream is asked for 0.2 s, read from no slot yet whether or not its worker served it.
    runRealtimeBlock(playback, stream, 0.2, 1.0, outLeft, outRight);
    CHECK(stream.framePosition() == static_cast<std::uint64_t>(0.2 * kOutRate));
    // Once the worker has served the seek, render the first block at 0.2 s only
    // once. Repeating it after the stream has advanced requests another seek.
    waitUntilReady(stream, 32768U);

    std::vector<float> accumLoopBack;
    for (int b = 0; b < 45; ++b) {
        const double seqSec =
            0.2 + (static_cast<double>(b) * static_cast<double>(kBlockFrames) / kOutRate);
        runRealtimeBlock(playback, stream, seqSec, 1.0, outLeft, outRight);
        if (b == 0) {
            CHECK(stream.framePosition() > static_cast<std::uint64_t>(0.2 * kOutRate));
        }
        accumLoopBack.insert(accumLoopBack.end(), outLeft.begin(), outLeft.end());
    }
    const double pitchLoopBack = medianDetectedFrequency(
        std::span<const float>(accumLoopBack).subspan(static_cast<std::size_t>(0.15 * kOutRate)),
        kOutRate);
    CHECK(std::abs(pitchLoopBack - 330.0) < 5.0);

    // 6. EOF silence (smoothly decays the prior sample over ~5 ms, then pure 0.0),
    //    unready stream transition, and nonblocking reset().
    runRealtimeBlock(playback, stream, 3.5, 1.0, outLeft, outRight);
    CHECK(maxStepDiff(outLeft) < 0.02);
    CHECK(peakAbs(std::span<const float>(outLeft).subspan(256U)) == 0.0);
    runRealtimeBlock(playback, stream, 3.5 + (static_cast<double>(kBlockFrames) / kOutRate), 1.0,
                     outLeft, outRight);
    CHECK(peakAbs(outLeft) == 0.0);
    stream.seek(0);
    runRealtimeBlock(playback, stream, 0.0, 1.0, outLeft, outRight);
    waitUntilReady(stream);
    resetRealtimePlayback(playback);
    CHECK_FALSE(playback.isActive());
}

TEST_CASE("RecordingPlayback: latency compensation aligns burst timing and concurrent updates are "
          "race-free",
          "[audio][recording_playback]") {
    const Song song = simpleSong(4, 120.0);
    const std::array anchors{RecordingSyncPoint{.measure = 0, .recordingSeconds = 0.0}};
    const RecordingSyncMap syncMap(song, anchors);

    // Place a crisp 440 Hz tone burst starting exactly at t = 0.500 s.
    constexpr double kBurstTime = 0.500;
    const auto totalFrames = static_cast<std::size_t>(2.0 * kOutRate);
    std::vector<float> rec(totalFrames, 0.0f);
    const auto burstFrame = static_cast<std::size_t>(kBurstTime * kOutRate);
    for (std::size_t i = burstFrame; i < totalFrames; ++i) {
        rec[i] = static_cast<float>(0.6 * std::sin(2.0 * std::numbers::pi * 440.0 *
                                                   static_cast<double>(i - burstFrame) / kOutRate));
    }

    const RecordingInfo info{.sampleRate = static_cast<std::uint32_t>(kOutRate),
                             .channels = 1,
                             .frames = static_cast<std::uint64_t>(rec.size())};
    MemoryRecordingReader reader(info, rec);
    RecordingPlayback playback({.outputSampleRate = kOutRate,
                                .sourceSampleRate = kOutRate,
                                .sourceChannels = 1,
                                .sourceFrames = info.frames,
                                .volume = 1.0,
                                .compensateLatency = true});
    playback.setSyncMap(syncMap);

    const auto out = renderOfflineRange(playback, reader, 0.0, 1.2);
    // Before 0.43 s must remain near-silent; after 0.55 s must hold full energy.
    const auto earlyEnd = static_cast<std::size_t>(0.42 * kOutRate);
    const auto onsetStart = static_cast<std::size_t>(0.55 * kOutRate);
    CHECK(peakAbs(std::span<const float>(out.left).first(earlyEnd)) < 0.02);
    CHECK(rmsLevel(std::span<const float>(out.left).subspan(onsetStart)) > 0.25);

    // Concurrent control updates (setSyncMap, setVolume, setMuted, setReferenceA4Hz) while the
    // audio thread renders live blocks, its loop wraps posting seeks the stream's worker serves.
    auto liveReader = std::make_unique<MemoryRecordingReader>(info, rec);
    RecordingStream stream(std::move(liveReader));
    waitUntilReady(stream);
    RecordingPlayback livePlayback({.outputSampleRate = kOutRate,
                                    .sourceSampleRate = kOutRate,
                                    .sourceChannels = 1,
                                    .sourceFrames = info.frames,
                                    .volume = 1.0});
    livePlayback.setSyncMap(syncMap);

    std::atomic<bool> stopAudio{false};
    std::atomic<bool> nonFiniteSeen{false};
    std::thread audioThread([&] {
        std::vector<float> l(kBlockFrames, 0.0f);
        std::vector<float> r(kBlockFrames, 0.0f);
        double seqSec = 0.0;
        for (int iter = 0; iter < 120 && !stopAudio.load(std::memory_order_acquire); ++iter) {
            livePlayback.renderLiveBlock(stream, seqSec, 1.0, l, r);
            if (!allFinite(l) || !allFinite(r)) {
                nonFiniteSeen.store(true, std::memory_order_release);
                break;
            }
            seqSec += static_cast<double>(kBlockFrames) / kOutRate;
            if (seqSec >= 1.4) {
                seqSec = 0.1;
            }
            std::this_thread::yield();
        }
    });

    for (int step = 0; step < 30; ++step) {
        livePlayback.setVolume(step % 2 == 0 ? 0.8 : 0.4);
        livePlayback.setMuted((step % 5) == 0);
        livePlayback.setReferenceA4Hz(step % 2 == 0 ? 440.0 : 442.0);
        livePlayback.setSyncMap(syncMap);
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    stopAudio.store(true, std::memory_order_release);
    audioThread.join();
    CHECK_FALSE(nonFiniteSeen.load(std::memory_order_acquire));
}
