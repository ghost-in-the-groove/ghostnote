// SPDX-License-Identifier: AGPL-3.0-or-later
// Micro-benchmarks for the meters and the utility's lows in mono (ADR-0386):
// what a metered point costs the audio thread with and without a reader, what
// the reader's analysis costs, and the lows' crossover. Run optimised builds
// only:
//   python scripts/ghostnote.py bench -- "[meters]"

#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/meters.hpp>
#include <ghostnote/audio/player.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/audio/sound_bank.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include "bench_songs.hpp"
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <cstddef>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <vector>

namespace {

using ghostnote::audio::MeterPoint;

// The large song with each track sent to both buses, so that their returns
// carry sound to meter.
ghostnote::core::Song sentSong() {
    ghostnote::core::Song song = ghostnote::bench::largeSong();
    for (std::size_t t = 0; t < song.trackCount(); ++t) {
        song.track(t).setSends({.reverb = 0.3, .delay = 0.2});
    }
    return song;
}

std::unique_ptr<ghostnote::audio::Player> playing(const ghostnote::core::Song& song,
                                                  const ghostnote::audio::Sequence& sequence) {
    auto player = std::make_unique<ghostnote::audio::Player>(48000.0);
    player->setSoundBank(ghostnote::audio::builtinBank());
    player->load(song, sequence);
    player->setLoop(0.0, 60.0);
    player->play();
    return player;
}

// One second in 512-frame blocks; with `meters`, read every ten blocks
// (about 100 ms), as a shown meter would be on another thread.
float second(ghostnote::audio::Player& player, std::vector<float>& left, std::vector<float>& right,
             std::span<ghostnote::audio::Meter> meters) {
    for (int b = 0; b < 94; ++b) {
        player.render(left, right);
        if (b % 10 == 9) {
            for (ghostnote::audio::Meter& meter : meters) {
                static_cast<void>(meter.read());
            }
        }
    }
    return left[0];
}

// A second of a stereo sine at 1 kHz, its sides a quarter-turn apart.
std::vector<float> stereoSine() {
    std::vector<float> frames(2 * 48000);
    for (std::size_t i = 0; i < 48000; ++i) {
        const double phase = 2.0 * std::numbers::pi * 1000.0 * static_cast<double>(i) / 48000.0;
        frames[2 * i] = static_cast<float>(0.5 * std::sin(phase));
        frames[(2 * i) + 1] = static_cast<float>(0.5 * std::cos(phase));
    }
    return frames;
}

} // namespace

TEST_CASE("meter benchmarks", "[benchmark][audio][player][meters]") {
    const ghostnote::core::Song song = sentSong();
    const ghostnote::audio::Sequence sequence(song);
    std::vector<float> left(512);
    std::vector<float> right(512);

    // No meter: the audio thread loads the tap mask once a block.
    const auto plain = playing(song, sequence);
    BENCHMARK("1 s of the large song playing, its tracks sent to both buses, no meter") {
        return second(*plain, left, right, {});
    };

    // The master, both buses and a track metered, each read every 100 ms.
    const auto metered = playing(song, sequence);
    std::vector<ghostnote::audio::Meter> meters;
    for (const MeterPoint point :
         {MeterPoint::master(), MeterPoint::ofBus(ghostnote::core::Bus::Reverb),
          MeterPoint::ofBus(ghostnote::core::Bus::Delay), MeterPoint::ofTrack(0)}) {
        std::optional<ghostnote::audio::Meter> meter = metered->meter(point);
        REQUIRE(meter.has_value());
        meters.push_back(std::move(*meter));
    }
    BENCHMARK("1 s of the same with the master, both buses and a track metered, each read every "
              "100 ms on the same thread (the reading included)") {
        return second(*metered, left, right, meters);
    };

    // The same four points with nobody reading: the rings fill, then every
    // block's frames are dropped and counted.
    const auto unread = playing(song, sequence);
    std::vector<ghostnote::audio::Meter> idle;
    for (const MeterPoint point :
         {MeterPoint::master(), MeterPoint::ofBus(ghostnote::core::Bus::Reverb),
          MeterPoint::ofBus(ghostnote::core::Bus::Delay), MeterPoint::ofTrack(0)}) {
        std::optional<ghostnote::audio::Meter> meter = unread->meter(point);
        REQUIRE(meter.has_value());
        idle.push_back(std::move(*meter));
    }
    BENCHMARK("1 s of the same metered at four points that nobody reads (their rings full)") {
        return second(*unread, left, right, {});
    };

    // The reader's side alone.
    const std::vector<float> sine = stereoSine();
    ghostnote::audio::MeterAnalysis analysis(48000.0);
    BENCHMARK("1 s of stereo frames through a meter's analysis (loudness, true peak, "
              "correlation)") {
        analysis.add(sine);
        return analysis.take().momentary;
    };
    std::array<float, ghostnote::audio::kSpectrumBands> bands{};
    BENCHMARK("a spectrum of a meter's last frames (8192-point FFT, 31 bands)") {
        analysis.spectrum(bands);
        return bands[17];
    };
    BENCHMARK("make a meter's analysis at 48 kHz") {
        return ghostnote::audio::MeterAnalysis(48000.0).take().frames;
    };
}

TEST_CASE("utility lows benchmarks", "[benchmark][audio][effects][meters]") {
    using P = ghostnote::core::UtilityParameter;
    std::vector<float> left(512);
    std::vector<float> right(512);
    const std::vector<float> sine = stereoSine();
    const auto run = [&](ghostnote::audio::EffectChain& chain) {
        for (int b = 0; b < 94; ++b) {
            for (std::size_t i = 0; i < 512; ++i) {
                const std::size_t at = ((static_cast<std::size_t>(b) * 512) + i) % 48000;
                left[i] = sine[2 * at];
                right[i] = sine[(2 * at) + 1];
            }
            chain.process(left, right);
        }
        return left[0];
    };
    ghostnote::core::Effect lows =
        ghostnote::core::Effect::of(ghostnote::core::EffectKind::Utility);
    lows.values[P::kMonoBelow] = 120.0;
    const std::vector<ghostnote::core::Effect> one{lows};
    ghostnote::audio::EffectChain steady(one, 48000.0);
    BENCHMARK("1 s of a utility keeping the lows in mono below 120 Hz (512-frame blocks)") {
        return run(steady);
    };
    ghostnote::core::Effect swap =
        ghostnote::core::Effect::of(ghostnote::core::EffectKind::Utility);
    swap.values[P::kSwap] = 1.0;
    const std::vector<ghostnote::core::Effect> swapped{swap};
    ghostnote::audio::EffectChain swapping(swapped, 48000.0);
    BENCHMARK("1 s of a utility swapping left and right") {
        return run(swapping);
    };
    // The copying alone, to take off the rows above.
    BENCHMARK("1 s of copying the sine into the blocks (what the rows above include)") {
        for (int b = 0; b < 94; ++b) {
            for (std::size_t i = 0; i < 512; ++i) {
                const std::size_t at = ((static_cast<std::size_t>(b) * 512) + i) % 48000;
                left[i] = sine[2 * at];
                right[i] = sine[(2 * at) + 1];
            }
        }
        return left[0];
    };
}
