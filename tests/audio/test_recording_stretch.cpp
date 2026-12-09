// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/pitch_detector.hpp>
#include <ghostnote/audio/recording_stretch.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <span>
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

using ghostnote::audio::PitchDetector;
using ghostnote::audio::RecordingStretchDriver;
using ghostnote::audio::RecordingStretcher;

constexpr double kRate = 48000.0;
constexpr std::size_t kBlockFrames = 512;

void fillSine(std::span<float> dst, double frequency, double sampleRate, std::size_t startFrame,
              float amplitude = 0.5f) {
    const double step = 2.0 * std::numbers::pi * frequency / sampleRate;
    for (std::size_t i = 0; i < dst.size(); ++i) {
        const double phase = step * static_cast<double>(startFrame + i);
        dst[i] = static_cast<float>(static_cast<double>(amplitude) * std::sin(phase));
    }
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

bool allFinite(std::span<const float> samples) {
    return std::ranges::all_of(samples, [](float s) { return std::isfinite(s); });
}

struct StretchOutput {
    std::vector<float> left;
    std::vector<float> right;
    std::size_t inputFramesConsumed = 0;
};

StretchOutput runStereoSineStretch(RecordingStretcher& stretcher, double leftFreq, double rightFreq,
                                   double speedRatio, double outputSeconds) {
    RecordingStretchDriver driver;
    const auto totalOutFrames = static_cast<std::size_t>(outputSeconds * kRate);
    StretchOutput result;
    result.left.reserve(totalOutFrames);
    result.right.reserve(totalOutFrames);

    std::vector<float> inLeft(stretcher.maxInputFrames(), 0.0f);
    std::vector<float> inRight(stretcher.maxInputFrames(), 0.0f);
    std::vector<float> outLeft(kBlockFrames, 0.0f);
    std::vector<float> outRight(kBlockFrames, 0.0f);

    std::size_t inPos = 0;
    for (std::size_t outPos = 0; outPos < totalOutFrames; outPos += kBlockFrames) {
        const std::size_t outN = std::min(kBlockFrames, totalOutFrames - outPos);
        const std::size_t inN =
            driver.nextInputFrames(outN, speedRatio, stretcher.maxInputFrames());
        fillSine(std::span<float>(inLeft).first(inN), leftFreq, kRate, inPos);
        fillSine(std::span<float>(inRight).first(inN), rightFreq, kRate, inPos);
        inPos += inN;

        stretcher.process(std::span<const float>(inLeft).first(inN),
                          std::span<const float>(inRight).first(inN), inN,
                          std::span<float>(outLeft).first(outN),
                          std::span<float>(outRight).first(outN), outN);

        result.left.insert(result.left.end(), outLeft.begin(),
                           outLeft.begin() + static_cast<std::ptrdiff_t>(outN));
        result.right.insert(result.right.end(), outRight.begin(),
                            outRight.begin() + static_cast<std::ptrdiff_t>(outN));
    }
    result.inputFramesConsumed = inPos;
    return result;
}

double medianDetectedFrequency(std::span<const float> signal) {
    PitchDetector detector(kRate);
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

void runNonblockingExercise(RecordingStretcher& stretcher, RecordingStretchDriver& driver,
                            std::span<const float> inLeft, std::span<const float> inRight,
                            std::span<float> outLeft, std::span<float> outRight,
                            std::size_t seekFrames) noexcept GHOSTNOTE_NONBLOCKING {
    stretcher.reset();
    stretcher.seek(inLeft.first(seekFrames), inRight.first(seekFrames), seekFrames, 0.75);
    stretcher.setSemitones(1.5);
    stretcher.setSemitones(1.5);
    for (int block = 0; block < 16; ++block) {
        const std::size_t inN =
            driver.nextInputFrames(outLeft.size(), 0.75, stretcher.maxInputFrames());
        stretcher.process(inLeft.first(inN), inRight.first(inN), inN, outLeft, outRight,
                          outLeft.size());
    }
    stretcher.setSemitones(0.0);
    static_cast<void>(stretcher.inputLatencyFrames());
    static_cast<void>(stretcher.outputLatencyFrames());
    static_cast<void>(stretcher.maxBlockFrames());
}

} // namespace

TEST_CASE("RecordingStretcher preserves fundamental pitch across time-stretch ratios",
          "[audio][stretch]") {
    RecordingStretcher stretcher({.sampleRate = kRate, .channels = 2});
    REQUIRE(stretcher.inputLatencyFrames() > 0);
    REQUIRE(stretcher.outputLatencyFrames() > 0);
    REQUIRE(stretcher.seekHistoryFrames() > 0);
    REQUIRE(stretcher.memoryBytes() > 0);

    // Skip initial STFT pre-roll + latency (0.4 s = 19,200 frames).
    constexpr std::size_t kWarmupFrames = 19200;

    for (const double ratio : {0.75, 1.35}) {
        stretcher.reset();
        const auto output = runStereoSineStretch(stretcher, 440.0, 440.0, ratio, 2.0);
        REQUIRE(output.left.size() == 96000);
        REQUIRE(allFinite(output.left));
        REQUIRE(allFinite(output.right));

        // Verify input advanced proportionally to `ratio`.
        const double expectedInput = 96000.0 * ratio;
        CHECK(std::abs(static_cast<double>(output.inputFramesConsumed) - expectedInput) <= 2.0);

        const std::span<const float> steadyLeft =
            std::span<const float>(output.left).subspan(kWarmupFrames);
        const std::span<const float> steadyRight =
            std::span<const float>(output.right).subspan(kWarmupFrames);

        CHECK(rmsLevel(steadyLeft) > 0.25);
        CHECK(rmsLevel(steadyLeft) < 0.45);
        CHECK(std::abs(medianDetectedFrequency(steadyLeft) - 440.0) < 4.0);
        CHECK(std::abs(medianDetectedFrequency(steadyRight) - 440.0) < 4.0);
    }
}

TEST_CASE("RecordingStretcher shifts pitch cleanly with setSemitones", "[audio][stretch]") {
    RecordingStretcher stretcher({.sampleRate = kRate, .channels = 2});
    constexpr std::size_t kWarmupFrames = 19200;

    // Clamping and finite fallback checks.
    stretcher.setSemitones(-24.0);
    CHECK(stretcher.semitones() == -12.0);
    stretcher.setSemitones(24.0);
    CHECK(stretcher.semitones() == 12.0);
    stretcher.setSemitones(std::numeric_limits<double>::quiet_NaN());
    CHECK(stretcher.semitones() == 0.0);

    // +2 semitones: 440 Hz -> ~493.88 Hz.
    stretcher.reset();
    stretcher.setSemitones(2.0);
    const auto up = runStereoSineStretch(stretcher, 440.0, 440.0, 1.0, 2.0);
    const double upExpected = 440.0 * std::exp2(2.0 / 12.0);
    CHECK(std::abs(medianDetectedFrequency(std::span<const float>(up.left).subspan(kWarmupFrames)) -
                   upExpected) < 5.0);

    // -3 semitones: 440 Hz -> ~369.99 Hz.
    stretcher.reset();
    stretcher.setSemitones(-3.0);
    const auto down = runStereoSineStretch(stretcher, 440.0, 440.0, 1.0, 2.0);
    const double downExpected = 440.0 * std::exp2(-3.0 / 12.0);
    CHECK(
        std::abs(medianDetectedFrequency(std::span<const float>(down.left).subspan(kWarmupFrames)) -
                 downExpected) < 5.0);
}

TEST_CASE("RecordingStretcher RMS stability, stereo separation, silence, and edge cases",
          "[audio][stretch]") {
    RecordingStretcher stretcher({.sampleRate = kRate, .channels = 2});
    constexpr std::size_t kWarmupFrames = 19200;

    // RMS stability across broad range of stretch factors.
    for (const double ratio : {0.25, 0.5, 1.0, 1.5, 2.0}) {
        stretcher.reset();
        const auto output = runStereoSineStretch(stretcher, 220.0, 220.0, ratio, 1.5);
        REQUIRE(allFinite(output.left));
        REQUIRE(allFinite(output.right));
        const double rms = rmsLevel(std::span<const float>(output.left).subspan(kWarmupFrames));
        CHECK(rms > 0.20);
        CHECK(rms < 0.50);
    }

    // Stereo channel separation: distinct tones per channel stay distinct.
    stretcher.reset();
    const auto stereo = runStereoSineStretch(stretcher, 330.0, 660.0, 0.8, 1.8);
    CHECK(std::abs(
              medianDetectedFrequency(std::span<const float>(stereo.left).subspan(kWarmupFrames)) -
              330.0) < 5.0);
    CHECK(std::abs(
              medianDetectedFrequency(std::span<const float>(stereo.right).subspan(kWarmupFrames)) -
              660.0) < 6.0);

    // Silence in -> silence out after reset.
    stretcher.reset();
    std::vector<float> zerosIn(kBlockFrames, 0.0f);
    std::vector<float> outLeft(kBlockFrames, 1.0f);
    std::vector<float> outRight(kBlockFrames, 1.0f);
    for (int block = 0; block < 8; ++block) {
        stretcher.process(zerosIn, zerosIn, kBlockFrames, outLeft, outRight, kBlockFrames);
        for (std::size_t i = 0; i < kBlockFrames; ++i) {
            CHECK(std::abs(outLeft[i]) < 1e-6f);
            CHECK(std::abs(outRight[i]) < 1e-6f);
        }
    }

    // Mono configuration, move semantics, and oversized tail zero-fill.
    RecordingStretcher mono(
        {.sampleRate = 44100.0, .channels = 1, .maxOutputFrames = 256, .maxInputFrames = 512});
    CHECK(mono.channels() == 1);
    CHECK(mono.sampleRate() == 44100.0);
    CHECK(mono.maxBlockFrames() == 256);
    CHECK(mono.maxInputFrames() == 512);

    RecordingStretcher moved(std::move(mono));
    std::vector<float> monoIn(512, 0.0f);
    fillSine(monoIn, 440.0, 44100.0, 0);
    std::vector<float> monoOutLeft(512, 99.0f);
    std::vector<float> monoOutRight(512, 99.0f);
    moved.process(monoIn, {}, 512, monoOutLeft, monoOutRight, 512);
    CHECK(allFinite(monoOutLeft));
    // Requested 512 > maxOutputFrames (256), so tail [256..512) must be zeroed cleanly.
    for (std::size_t i = 256; i < 512; ++i) {
        CHECK(monoOutLeft[i] == 0.0f);
        CHECK(monoOutRight[i] == 0.0f);
    }

    // Reconfiguration preserves semitone setting and updates parameters.
    moved.setSemitones(1.0);
    moved.configure({.sampleRate = 48000.0, .channels = 2});
    CHECK(moved.sampleRate() == 48000.0);
    CHECK(moved.channels() == 2);
    CHECK(moved.semitones() == 1.0);
}

TEST_CASE("RecordingStretchDriver tracks fractional phase without cumulative drift",
          "[audio][stretch]") {
    RecordingStretchDriver driver;
    std::size_t totalInput = 0;
    for (int block = 0; block < 1000; ++block) {
        totalInput += driver.nextInputFrames(512, 0.73);
    }
    // 1000 * 512 * 0.73 = 373760.0 frames (IEEE-754 rounding may leave ~1-1e-11 in phase_).
    const double totalAdvanced = static_cast<double>(totalInput) + driver.fractionalPhase();
    CHECK(std::abs(totalAdvanced - 373760.0) < 1e-8);
    CHECK(totalInput >= 373759);
    CHECK(totalInput <= 373760);

    driver.resetPhase();
    CHECK(driver.fractionalPhase() == 0.0);
    CHECK(driver.nextInputFrames(0, 1.0) == 0);
    CHECK(driver.nextInputFrames(100, 0.01) == 12); // clamped to min 0.125 -> 12.5
    CHECK(driver.fractionalPhase() == 0.5);

    driver.resetPhase();
    CHECK(driver.nextInputFrames(100, 10.0, 250) == 250); // clamped to 4.0 -> 400, capped at 250
    CHECK(driver.fractionalPhase() == 0.0);

    driver.resetPhase();
    CHECK(driver.nextInputFrames(100, std::numeric_limits<double>::infinity()) == 100);
}

TEST_CASE("RecordingStretcher realtime: process, seek, setSemitones, and reset are nonblocking",
          "[audio][stretch][realtime]") {
    RecordingStretcher stretcher(
        {.sampleRate = kRate, .channels = 2, .maxOutputFrames = 512, .maxInputFrames = 16384});
    RecordingStretchDriver driver;

    const std::size_t seekFrames =
        std::min(stretcher.seekHistoryFrames(), stretcher.maxInputFrames());
    std::vector<float> inLeft(stretcher.maxInputFrames(), 0.0f);
    std::vector<float> inRight(stretcher.maxInputFrames(), 0.0f);
    fillSine(inLeft, 440.0, kRate, 0);
    fillSine(inRight, 440.0, kRate, 0);

    std::vector<float> outLeft(512, 0.0f);
    std::vector<float> outRight(512, 0.0f);

    runNonblockingExercise(stretcher, driver, inLeft, inRight, outLeft, outRight, seekFrames);

    CHECK(allFinite(outLeft));
    CHECK(allFinite(outRight));
    CHECK(rmsLevel(outLeft) > 0.05);
}
