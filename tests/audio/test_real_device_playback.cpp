// SPDX-License-Identifier: AGPL-3.0-or-later
// Deterministic unit and real-time-safety tests for first-sample playback
// latency tracking and block timing across built-in, SoundFont, and SFZ engines.
#include <ghostnote/audio/block_timer.hpp>
#include <ghostnote/audio/output_device.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sample_rate.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sfz_bank.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/audio/sound_font.hpp>
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/core/song.hpp>

#include "../temporary_path.hpp"
#include "test_soundfont.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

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
#define GHOSTNOTE_NONBLOCKING [[clang::nonblocking]]
#else
#define GHOSTNOTE_NONBLOCKING
#endif

namespace {

using Catch::Matchers::WithinAbs;
using ghostnote::audio::BlockTimer;
using ghostnote::audio::BlockTiming;
using ghostnote::audio::FirstSampleTiming;
using ghostnote::audio::FirstSampleTracker;
using ghostnote::audio::formatFirstSampleTiming;
using ghostnote::audio::kDefaultSampleRate;
using ghostnote::audio::OutputDevice;
using ghostnote::audio::OutputDeviceChoice;
using ghostnote::audio::OutputDeviceInfo;
using ghostnote::audio::Player;
using ghostnote::audio::Sequence;
using ghostnote::audio::SfzBank;
using ghostnote::audio::SoundFont;
using ghostnote::audio::test::defaultTestPresets;
using ghostnote::audio::test::writeTestSoundFont;
using ghostnote::core::Beat;
using ghostnote::core::Duration;
using ghostnote::core::Instrument;
using ghostnote::core::InstrumentKind;
using ghostnote::core::Note;
using ghostnote::core::NoteValue;
using ghostnote::core::Pitch;
using ghostnote::core::Song;
using ghostnote::core::Staff;
using ghostnote::core::Track;
using ghostnote::testing::RemovedAfter;
using ghostnote::testing::temporaryPath;

using Clock = std::chrono::steady_clock;

class MinimalOutputDevice final : public OutputDevice {
public:
    [[nodiscard]] std::expected<void, std::string> open(const OutputDeviceChoice&) override {
        return {};
    }
    [[nodiscard]] std::vector<OutputDeviceInfo> outputDevices() override { return {}; }
    [[nodiscard]] std::string deviceDescription() const override { return {}; }
    [[nodiscard]] double sampleRate() const override { return 0.0; }
    void setSource(ghostnote::audio::AudioSource*) override {}
    void playTone(double, double) noexcept override {}
    void stop() noexcept override {}
    [[nodiscard]] bool isPlaying() const noexcept override { return false; }
    [[nodiscard]] BlockTiming blockTiming() const override { return {}; }
    void resetBlockTiming() noexcept override {}
};

Song makeImmediateGuitarSong() {
    Song song;
    song.addTrack(
        Track("Guitar", Instrument{.kind = InstrumentKind::Fretted, .midiProgram = 25}, {Staff{}}));
    song.appendMeasures(1);
    song.track(0).staff(0).measure(0).voices[0].beats = {Beat{
        .duration = Duration(NoteValue::Whole), .notes = {Note{.pitch = Pitch::fromMidi(64)}}}};
    return song;
}

std::filesystem::path writeTestSfz(const std::filesystem::path& folder) {
    std::filesystem::create_directories(folder);
    constexpr std::uint32_t kRate = 48000;
    constexpr std::size_t kFrames = 24000;
    std::vector<float> samples(kFrames);
    for (std::size_t i = 0; i < kFrames; ++i) {
        const double phase =
            2.0 * std::numbers::pi * 329.6276 * static_cast<double>(i) / static_cast<double>(kRate);
        samples[i] = 0.25f * static_cast<float>(std::sin(phase));
    }
    const auto wavPath = folder / "e4.wav";
    REQUIRE(ghostnote::audio::writeWavPcm16(wavPath, samples, {.sampleRate = kRate, .channels = 1})
                .has_value());
    const auto sfzPath = folder / "instrument.sfz";
    std::ofstream sfz(sfzPath);
    sfz << "<region> sample=e4.wav pitch_keycenter=64 lokey=0 hikey=127\n";
    return sfzPath;
}

// Mirrors ToneCallback's audio-thread path inside a Clang RealtimeSanitizer
// nonblocking context (pass explicit timestamps so the helper has no I/O or locks).
bool processCallbackBlockRealtime(Player& player, BlockTimer& blockTimer,
                                  FirstSampleTracker& firstSample, std::span<float> left,
                                  std::span<float> right, double sampleRate,
                                  std::size_t outputLatencyFrames,
                                  Clock::time_point blockDone) noexcept GHOSTNOTE_NONBLOCKING {
    const bool waiting = firstSample.isWaiting();
    player.render(left, right);
    bool sawNonZero = false;
    std::size_t firstFrame = 0;
    if (waiting) {
        for (std::size_t i = 0; i < left.size(); ++i) {
            if (left[i] != 0.0f || right[i] != 0.0f) {
                sawNonZero = true;
                firstFrame = i;
                break;
            }
        }
    }
    if (sawNonZero) {
        firstSample.recordFirstSample(firstFrame, sampleRate, outputLatencyFrames, blockDone);
    } else if (waiting && !left.empty()) {
        firstSample.recordSilentBlock(left.size());
    }
    if (player.wasActive() && !left.empty()) {
        blockTimer.record(std::chrono::microseconds(50), sampleRate, left.size());
    }
    return sawNonZero;
}

} // namespace

TEST_CASE("FirstSampleTracker: idle state, first play wins, and silent block accumulation",
          "[audio][real_device]") {
    FirstSampleTracker tracker;
    CHECK_FALSE(tracker.isWaiting());
    CHECK_FALSE(tracker.snapshot().recorded);

    const Clock::time_point t0 = Clock::time_point{} + std::chrono::milliseconds(100);
    const Clock::time_point tLater = t0 + std::chrono::milliseconds(50);
    const Clock::time_point tFirst = t0 + std::chrono::microseconds(12500);
    const Clock::time_point tSecond = t0 + std::chrono::milliseconds(40);

    // First play request arms the tracker; a second call must not move t0.
    tracker.markPlayRequested(t0);
    REQUIRE(tracker.isWaiting());
    tracker.markPlayRequested(tLater);
    CHECK(tracker.isWaiting());

    // Two silent blocks of 256 frames precede the first non-zero sample at frame 17.
    tracker.recordSilentBlock(256);
    tracker.recordSilentBlock(256);
    CHECK_FALSE(tracker.snapshot().recorded);

    tracker.recordFirstSample(17, 44100.0, 441, tFirst);
    CHECK_FALSE(tracker.isWaiting());

    const FirstSampleTiming s = tracker.snapshot();
    CHECK(s.recorded);
    CHECK_THAT(s.latencyUs, WithinAbs(12500.0, 0.001));
    CHECK(s.framesWait == 529);
    CHECK(s.sampleRate == 44100.0);
    CHECK(s.outputLatencyFrames == 441);
    CHECK_THAT(s.outputLatencyMs, WithinAbs(10.0, 0.001));

    // Subsequent requests and samples in the same epoch must not overwrite the first measurement.
    tracker.markPlayRequested(tSecond);
    tracker.recordSilentBlock(512);
    tracker.recordFirstSample(0, 48000.0, 128, tSecond);
    CHECK(tracker.snapshot() == s);
}

TEST_CASE("FirstSampleTracker: reset starts a new epoch and clamps negative skew",
          "[audio][real_device]") {
    FirstSampleTracker tracker;
    const Clock::time_point t0 = Clock::time_point{} + std::chrono::milliseconds(200);
    tracker.markPlayRequested(t0);
    tracker.recordSilentBlock(128);
    tracker.recordFirstSample(10, 48000.0, 256, t0 + std::chrono::milliseconds(5));
    REQUIRE(tracker.snapshot().recorded);

    tracker.reset();
    CHECK_FALSE(tracker.isWaiting());
    CHECK_FALSE(tracker.snapshot().recorded);

    // Next epoch starts its frame count from zero and clamps backwards timestamps to 0 us.
    const Clock::time_point t1 = t0 + std::chrono::seconds(1);
    tracker.markPlayRequested(t1);
    tracker.recordFirstSample(24, 48000.0, 0, t1 - std::chrono::microseconds(50));
    const FirstSampleTiming s = tracker.snapshot();
    CHECK(s.recorded);
    CHECK(s.latencyUs == 0.0);
    CHECK(s.framesWait == 24);
    CHECK(s.sampleRate == 48000.0);
    CHECK(s.outputLatencyFrames == 0);
    CHECK(s.outputLatencyMs == 0.0);
}

TEST_CASE("FirstSampleTracker: formatFirstSampleTiming with and without device latency",
          "[audio][real_device]") {
    FirstSampleTiming withLatency{
        .recorded = true,
        .latencyUs = 12345.6,
        .framesWait = 441,
        .sampleRate = 44100.0,
        .outputLatencyFrames = 882,
        .outputLatencyMs = 20.0,
    };
    CHECK(formatFirstSampleTiming(withLatency) ==
          "first-sample: 12.35 ms (12345.6 us, 441 frames @ 44100 Hz; "
          "device latency 882 frames / 20.0 ms)");

    FirstSampleTiming withoutLatency{
        .recorded = true,
        .latencyUs = 5000.0,
        .framesWait = 240,
        .sampleRate = 48000.0,
    };
    CHECK(formatFirstSampleTiming(withoutLatency) ==
          "first-sample: 5.00 ms (5000.0 us, 240 frames @ 48000 Hz)");
}

TEST_CASE("FirstSampleTracker: concurrent requests, callbacks, reads, and resets stay consistent",
          "[audio][real_device]") {
    FirstSampleTracker tracker;
    std::atomic<bool> stop{false};

    std::thread requester([&] {
        for (int i = 0; i < 4000; ++i) {
            tracker.markPlayRequested();
            if (i % 5 == 0) {
                tracker.reset();
            }
        }
        stop.store(true, std::memory_order_release);
    });
    std::thread audioThread([&] {
        while (!stop.load(std::memory_order_acquire)) {
            if (tracker.isWaiting()) {
                tracker.recordSilentBlock(128);
                tracker.recordFirstSample(12, 48000.0, 256);
            } else {
                std::this_thread::yield();
            }
        }
    });
    while (!stop.load(std::memory_order_acquire)) {
        const FirstSampleTiming s = tracker.snapshot();
        if (s.recorded) {
            CHECK(s.sampleRate == 48000.0);
            CHECK(s.outputLatencyFrames == 256);
            CHECK(s.latencyUs >= 0.0);
            CHECK((s.framesWait % 128) == 12);
        }
    }
    requester.join();
    audioThread.join();
}

TEST_CASE("OutputDevice: default first-sample methods are harmless no-ops",
          "[audio][real_device]") {
    MinimalOutputDevice device;
    device.markPlayRequested();
    CHECK_FALSE(device.firstSampleTiming().recorded);
}

TEST_CASE("Callback timing and first-sample tracking stay real-time-safe across all sound engines",
          "[audio][real_device][realtime]") {
    const Song song = makeImmediateGuitarSong();
    const Sequence sequence(song);
    const std::filesystem::path dir = temporaryPath("real-device-playback");
    const RemovedAfter cleanup{dir};
    std::filesystem::create_directories(dir);

    const std::filesystem::path sf2Path = dir / "test.sf2";
    writeTestSoundFont(sf2Path, defaultTestPresets());
    const auto sf2Bank = SoundFont::open(sf2Path);
    REQUIRE(sf2Bank.has_value());

    const std::filesystem::path sfzPath = writeTestSfz(dir / "sfz");
    const auto sfzBank = SfzBank::open(sfzPath);
    REQUIRE(sfzBank.has_value());

    const auto runEngine = [&](const std::string& label,
                               const std::shared_ptr<const ghostnote::audio::SoundBank>& bank) {
        DYNAMIC_SECTION(label) {
            Player player(kDefaultSampleRate);
            if (bank != nullptr) {
                player.setSoundBank(bank);
            }
            player.load(song, sequence);

            BlockTimer blockTimer;
            blockTimer.setFormat(kDefaultSampleRate, 256);
            FirstSampleTracker firstSample;
            std::vector<float> left(256, 0.0f);
            std::vector<float> right(256, 0.0f);

            const Clock::time_point t0 = Clock::time_point{} + std::chrono::seconds(1);
            firstSample.markPlayRequested(t0);
            player.play();

            bool foundNonZero = false;
            for (int block = 0; block < 20; ++block) {
                const auto done = t0 + std::chrono::microseconds(2500 * (block + 1));
                foundNonZero = processCallbackBlockRealtime(player, blockTimer, firstSample, left,
                                                            right, kDefaultSampleRate, 512, done) ||
                               foundNonZero;
            }
            REQUIRE(foundNonZero);
            const FirstSampleTiming latency = firstSample.snapshot();
            CHECK(latency.recorded);
            CHECK(latency.latencyUs >= 2500.0);
            CHECK(latency.sampleRate == kDefaultSampleRate);
            CHECK(latency.outputLatencyFrames == 512);
            const BlockTiming blocks = blockTimer.snapshot();
            CHECK(blocks.count == 20);
            CHECK(blocks.overruns == 0);
        }
    };

    runEngine("built-in synthesizer", nullptr);
    runEngine("SoundFont", *sf2Bank);
    runEngine("SFZ library", *sfzBank);
}
