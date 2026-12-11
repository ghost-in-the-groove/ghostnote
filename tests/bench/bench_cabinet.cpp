// SPDX-License-Identifier: AGPL-3.0-or-later
// What a cabinet costs (ADR-0410, section 10): its responses prepared on a
// worker, and its block run on the audio thread.
#include <ghostnote/audio/wav_writer.hpp>
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include "cabinet.hpp"
#include "resampler.hpp"
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

namespace {

namespace audio = ghostnote::audio;
namespace core = ghostnote::core;

// A second of noise falling 60 dB over 300 ms, at `rate`: a cabinet's
// response recorded longer than it rings, as most are.
std::vector<float> recorded(double rate, std::uint32_t seed) {
    std::vector<float> out(static_cast<std::size_t>(rate));
    for (std::size_t i = 0; i < out.size(); ++i) {
        seed = (seed * 1664525U) + 1013904223U;
        const double noise = (static_cast<double>(seed >> 8U) / (1U << 24U)) - 0.5;
        out[i] = static_cast<float>(noise *
                                    std::pow(10.0, -3.0 * static_cast<double>(i) / (0.3 * rate)));
    }
    return out;
}

core::AssetRef fileOf(const std::vector<float>& samples, double rate) {
    const std::vector<std::byte> wav =
        audio::encodeWav(samples, {.sampleRate = static_cast<std::uint32_t>(rate),
                                   .channels = 1,
                                   .encoding = audio::WavEncoding::Pcm24});
    std::vector<std::uint8_t> bytes(wav.size());
    std::memcpy(bytes.data(), wav.data(), wav.size());
    return core::Asset::make(std::move(bytes), {.kind = core::AssetKind::ImpulseResponse,
                                                .extension = "wav",
                                                .name = {},
                                                .author = {},
                                                .licence = {}});
}

} // namespace

TEST_CASE("cabinet benchmarks", "[benchmark][cabinet]") {
    const std::vector<float> one = recorded(44100.0, 1);
    BENCHMARK("resample a second from 44.1 to 48 kHz") {
        return audio::detail::resample(one, 44100.0, 48000.0).size();
    };
    BENCHMARK("resample a second from 96 to 48 kHz") {
        return audio::detail::resample(recorded(96000.0, 2), 96000.0, 48000.0).size();
    };

    // Two microphones, 24-bit WAV at 44.1 kHz, a second each.
    const std::vector files{fileOf(one, 44100.0), fileOf(recorded(44100.0, 3), 44100.0)};
    const auto samples = audio::detail::cabinetSamples(files, 50.0, 48000.0);
    REQUIRE(samples.has_value());
    std::printf("cabinet: two 1 s responses at 44.1 kHz trimmed to %zu frames at 48 kHz\n",
                samples->size());
    BENCHMARK("prepare a cabinet of two 1 s responses at 44.1 kHz for 48 kHz") {
        return audio::detail::cabinetSamples(files, 50.0, 48000.0)->size();
    };
    // A first track's cabinet holds the response; a second finds it kept.
    const auto held = audio::detail::cabinetResponse(files, 50.0, 48000.0).value();
    BENCHMARK("the same, kept: a second track with the same cabinet") {
        return audio::detail::cabinetResponse(files, 50.0, 48000.0).value()->length();
    };

    // The block on the audio thread, a second of 48 kHz in blocks of 128.
    audio::detail::Cabinet cabinet(core::Effect::of(core::EffectKind::Cabinet), 48000.0);
    cabinet.offer(held);
    std::vector<float> frames(48000);
    for (std::size_t i = 0; i < frames.size(); ++i) {
        frames[i] = static_cast<float>(std::sin(0.05 * static_cast<double>(i)));
    }
    BENCHMARK("a cabinet over a second of 48 kHz, in blocks of 128") {
        for (std::size_t at = 0; at < frames.size(); at += 128) {
            cabinet.prepare();
            cabinet.run(std::span(frames).subspan(at, 128), {});
        }
        return frames[0];
    };
}
