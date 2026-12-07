// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/block_timer.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <thread>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::audio::BasicBlockTimer;
using ghostnote::audio::BlockTimer;
using ghostnote::audio::BlockTiming;
using ghostnote::audio::formatBlockTiming;
using ghostnote::audio::Player;
using ghostnote::audio::Sequence;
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

TEST_CASE("BlockTimer: empty state and format-only budget", "[audio][block_timer]") {
    BlockTimer timer;
    const BlockTiming empty = timer.snapshot();
    CHECK(empty.count == 0);
    CHECK(empty.sampled == 0);
    CHECK(empty.sampleRate == 0.0);
    CHECK(empty.blockSize == 0);
    CHECK(empty.budgetUs == 0.0);
    CHECK(empty.medianUs == 0.0);
    CHECK(empty.p99Us == 0.0);
    CHECK(empty.worstUs == 0.0);
    CHECK(empty.overruns == 0);
    CHECK(empty.medianPercent == 0.0);
    CHECK(empty.p99Percent == 0.0);
    CHECK(empty.worstPercent == 0.0);

    timer.setFormat(48000.0, 128);
    const BlockTiming formatted = timer.snapshot();
    CHECK(formatted.count == 0);
    CHECK(formatted.sampleRate == 48000.0);
    CHECK(formatted.blockSize == 128);
    CHECK_THAT(formatted.budgetUs, WithinAbs(2666.6667, 0.001));
    CHECK(formatted.medianUs == 0.0);
    CHECK(formatted.overruns == 0);
}

TEST_CASE("BlockTimer: single sample, median, 99th percentile, worst, and budget math",
          "[audio][block_timer]") {
    SECTION("one sample sets median, p99, and worst identically") {
        BlockTimer timer;
        timer.record(std::chrono::microseconds(500), 48000.0, 480); // budget = 10000 us
        const BlockTiming s = timer.snapshot();
        CHECK(s.count == 1);
        CHECK(s.sampled == 1);
        CHECK(s.sampleRate == 48000.0);
        CHECK(s.blockSize == 480);
        CHECK_THAT(s.budgetUs, WithinAbs(10000.0, 0.001));
        CHECK_THAT(s.medianUs, WithinAbs(500.0, 0.001));
        CHECK_THAT(s.p99Us, WithinAbs(500.0, 0.001));
        CHECK_THAT(s.worstUs, WithinAbs(500.0, 0.001));
        CHECK_THAT(s.medianPercent, WithinAbs(5.0, 0.001));
        CHECK_THAT(s.p99Percent, WithinAbs(5.0, 0.001));
        CHECK_THAT(s.worstPercent, WithinAbs(5.0, 0.001));
        CHECK(s.overruns == 0);
    }

    SECTION("known 100-sample distribution computes exact median and nearest-rank p99") {
        BlockTimer timer;
        // 1..100 us in reverse order so sorting is exercised.
        for (int i = 100; i >= 1; --i) {
            timer.record(std::chrono::microseconds(i), 48000.0, 128);
        }
        const BlockTiming s = timer.snapshot();
        CHECK(s.count == 100);
        CHECK(s.sampled == 100);
        CHECK_THAT(s.budgetUs, WithinAbs(2666.6667, 0.001));
        CHECK_THAT(s.medianUs, WithinAbs(50.5, 0.001));
        CHECK_THAT(s.p99Us, WithinAbs(99.0, 0.001));
        CHECK_THAT(s.worstUs, WithinAbs(100.0, 0.001));
        CHECK(s.overruns == 0);
    }

    SECTION("sub-microsecond precision is kept in nanoseconds") {
        BlockTimer timer;
        timer.record(std::chrono::nanoseconds(1500), 48000.0, 480);
        timer.record(std::chrono::nanoseconds(2500), 48000.0, 480);
        timer.record(std::chrono::nanoseconds(3500), 48000.0, 480);
        const BlockTiming s = timer.snapshot();
        CHECK(s.count == 3);
        CHECK_THAT(s.medianUs, WithinAbs(2.5, 0.001));
        CHECK_THAT(s.p99Us, WithinAbs(3.5, 0.001));
        CHECK_THAT(s.worstUs, WithinAbs(3.5, 0.001));
    }
}

TEST_CASE("BlockTimer: overruns count blocks strictly exceeding frame budget",
          "[audio][block_timer]") {
    BlockTimer timer;
    // 480 frames at 48000 Hz = exact budget of 10,000,000 ns (10,000 us).
    timer.record(std::chrono::nanoseconds(9'999'999), 48000.0, 480);
    timer.record(std::chrono::nanoseconds(10'000'000), 48000.0, 480); // exact budget: not overrun
    timer.record(std::chrono::nanoseconds(10'000'001), 48000.0, 480); // 1 ns over: overrun
    timer.record(std::chrono::microseconds(15'000), 48000.0, 480);    // 150 %: overrun

    const BlockTiming s = timer.snapshot();
    CHECK(s.count == 4);
    CHECK(s.overruns == 2);
    CHECK_THAT(s.worstUs, WithinAbs(15000.0, 0.001));
    CHECK_THAT(s.worstPercent, WithinAbs(150.0, 0.001));
}

TEST_CASE("BlockTimer: ring wrap-around retains recent slots while preserving worst and overruns",
          "[audio][block_timer]") {
    BasicBlockTimer<8> timer;
    // First block is a huge overrun spike that will rotate out of the 8-slot ring.
    timer.record(std::chrono::microseconds(5000), 48000.0, 128); // overrun (budget 2666.7 us)
    // Push 11 more blocks: total = 12. Slots hold the last 8 values: 200..900 us.
    for (int i = 1; i <= 11; ++i) {
        timer.record(std::chrono::microseconds(i * 100), 48000.0, 128);
    }
    // Note: i=1..11 gives 100..1100, wait: last 8 are i=4..11 -> 400..1100 us.
    const BlockTiming s = timer.snapshot();
    CHECK(s.count == 12);
    CHECK(s.sampled == 8);
    // Recent 8 values: 400, 500, 600, 700, 800, 900, 1000, 1100 -> median = 750, p99 = 1100.
    CHECK_THAT(s.medianUs, WithinAbs(750.0, 0.001));
    CHECK_THAT(s.p99Us, WithinAbs(1100.0, 0.001));
    // Early spike and overrun count survived ring wrap-around.
    CHECK_THAT(s.worstUs, WithinAbs(5000.0, 0.001));
    CHECK(s.overruns == 1);
}

TEST_CASE("BlockTimer: reset clears statistics and allows fresh recording",
          "[audio][block_timer]") {
    BasicBlockTimer<4> timer;
    timer.record(std::chrono::microseconds(4000), 48000.0, 128);
    timer.record(std::chrono::microseconds(500), 48000.0, 128);
    REQUIRE(timer.snapshot().count == 2);

    timer.reset();
    const BlockTiming cleared = timer.snapshot();
    CHECK(cleared.count == 0);
    CHECK(cleared.sampled == 0);
    CHECK(cleared.sampleRate == 0.0);
    CHECK(cleared.blockSize == 0);
    CHECK(cleared.budgetUs == 0.0);
    CHECK(cleared.worstUs == 0.0);
    CHECK(cleared.overruns == 0);

    timer.record(std::chrono::microseconds(250), 44100.0, 256);
    const BlockTiming after = timer.snapshot();
    CHECK(after.count == 1);
    CHECK(after.sampled == 1);
    CHECK(after.sampleRate == 44100.0);
    CHECK(after.blockSize == 256);
    CHECK_THAT(after.budgetUs, WithinAbs((256.0 / 44100.0) * 1'000'000.0, 0.01));
    CHECK_THAT(after.medianUs, WithinAbs(250.0, 0.001));
    CHECK(after.overruns == 0);
}

TEST_CASE("BlockTimer: concurrent producer and reader stay consistent", "[audio][block_timer]") {
    BasicBlockTimer<64> timer;
    std::atomic<bool> stop{false};
    std::thread producer([&] {
        for (int i = 1; i <= 2000; ++i) {
            timer.record(std::chrono::microseconds(100 + (i % 50)), 48000.0, 128);
        }
        stop.store(true, std::memory_order_release);
    });
    while (!stop.load(std::memory_order_acquire)) {
        const BlockTiming s = timer.snapshot();
        if (s.count > 0) {
            CHECK(s.sampleRate == 48000.0);
            CHECK(s.blockSize == 128);
            CHECK(s.medianUs >= 100.0);
            CHECK(s.p99Us >= s.medianUs);
            CHECK(s.worstUs >= s.p99Us);
            CHECK(s.overruns == 0);
        }
    }
    producer.join();
    const BlockTiming finalStats = timer.snapshot();
    CHECK(finalStats.count == 2000);
    CHECK(finalStats.sampled == 64);
}

TEST_CASE("BlockTimer: concurrent resets keep snapshots self-consistent", "[audio][block_timer]") {
    BasicBlockTimer<32> timer;
    std::atomic<bool> stop{false};
    std::thread producer([&] {
        for (int i = 1; i <= 4000; ++i) {
            timer.record(std::chrono::microseconds(200 + (i % 40)), 48000.0, 256);
        }
        stop.store(true, std::memory_order_release);
    });
    std::thread resetter([&] {
        for (int r = 0; r < 50 && !stop.load(std::memory_order_acquire); ++r) {
            timer.reset();
            std::this_thread::yield();
        }
    });
    while (!stop.load(std::memory_order_acquire)) {
        const BlockTiming s = timer.snapshot();
        if (s.count > 0) {
            CHECK(s.sampleRate == 48000.0);
            CHECK(s.blockSize == 256);
            CHECK(s.worstUs >= s.p99Us);
            CHECK(s.p99Us >= s.medianUs);
            CHECK(s.overruns == 0);
        }
    }
    producer.join();
    resetter.join();
}

TEST_CASE("BlockTimer: formatBlockTiming writes the audio-blocks measurement line",
          "[audio][block_timer]") {
    BlockTiming timing;
    timing.count = 3750;
    timing.sampled = 3750;
    timing.sampleRate = 48000.0;
    timing.blockSize = 128;
    timing.budgetUs = 2666.7;
    timing.medianUs = 142.3;
    timing.p99Us = 410.8;
    timing.worstUs = 980.2;
    timing.overruns = 0;
    timing.medianPercent = 5.3;
    timing.p99Percent = 15.4;
    timing.worstPercent = 36.8;

    CHECK(formatBlockTiming(timing) ==
          "audio-blocks: 3750 blocks @ 48000 Hz, 128 frames (budget 2666.7 us): "
          "median 142.3 us (5.3 %), 99th percentile 410.8 us (15.4 %), "
          "worst 980.2 us (36.8 %), 0 overruns");
}

TEST_CASE("Player: wasActive tracks active playback and ringing voices vs idle silence",
          "[audio][block_timer][player]") {
    Song s;
    s.addTrack(
        Track("Guitar", Instrument{.kind = InstrumentKind::Fretted, .midiProgram = 25}, {Staff{}}));
    s.appendMeasures(1);
    s.track(0).staff(0).measure(0).voices[0].beats = {Beat{
        .duration = Duration(NoteValue::Whole), .notes = {Note{.pitch = Pitch::fromMidi(60)}}}};

    Player player(48000.0);
    std::vector<float> left(256);
    std::vector<float> right(256);

    // No song loaded yet: idle.
    player.render(left, right);
    CHECK_FALSE(player.wasActive());

    // Loaded but paused: idle.
    player.load(s, Sequence(s));
    player.render(left, right);
    CHECK_FALSE(player.wasActive());

    // Playing: active.
    player.play();
    player.render(left, right);
    CHECK(player.wasActive());

    // Paused while voices ring out: active until they decay, then idle.
    player.pause();
    player.render(left, right);
    CHECK(player.wasActive());
    for (int i = 0; i < 400 && player.wasActive(); ++i) {
        player.render(left, right);
    }
    CHECK_FALSE(player.wasActive());
}
