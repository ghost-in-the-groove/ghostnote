// SPDX-License-Identifier: AGPL-3.0-or-later
// Ghostnote's partitioned convolution against juce::dsp::Convolution at its
// zero-latency setting (ADR-0410, section 10): the time each takes for a
// second of mono frames through responses of 20, 100 and 500 ms at 48 kHz, in
// blocks of 64, 128 and 512 frames; the slowest block of each; and how far
// their outputs are apart. Built on demand by `ghostnote.py bench` with the
// oversampling's, the only benchmarks that see JUCE (ADR-0002); never part of
// the gate.
#include "convolution.hpp"
#include "fft.hpp"
#include "lanes4.hpp"
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>
#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <format>
#include <memory>
#include <random>
#include <span>
#include <string>
#include <thread>
#include <vector>

namespace {

using ghostnote::audio::detail::Convolution;
using ghostnote::audio::detail::ConvolutionResponse;
using ghostnote::audio::detail::Fft;

constexpr double kRate = 48000.0;
constexpr std::size_t kSecond = 48000;
constexpr std::array<std::size_t, 3> kResponses{960, 4800, 24000}; // 20, 100, 500 ms
constexpr std::array<std::size_t, 3> kBlocks{64, 128, 512};
constexpr std::array<std::size_t, 3> kPartitions{64, 128, 256};

// Frames of noise in [-1, 1].
std::vector<float> noise(std::size_t frames, unsigned seed) {
    std::mt19937 random(seed);
    std::uniform_real_distribution<float> uniform(-1.0f, 1.0f);
    std::vector<float> out(frames);
    for (float& x : out) {
        x = uniform(random);
    }
    return out;
}

// A response of `frames`: noise falling 60 dB over its length.
std::vector<float> response(std::size_t frames) {
    std::vector<float> out = noise(frames, 17);
    for (std::size_t i = 0; i < frames; ++i) {
        out[i] *= 0.1f * std::exp(-6.9f * static_cast<float>(i) / static_cast<float>(frames));
    }
    return out;
}

// JUCE's convolution at zero latency with `h`, ready: its engine loaded on
// its own thread and faded in.
std::unique_ptr<juce::dsp::Convolution> juceOf(const std::vector<float>& h, std::size_t block) {
    auto made = std::make_unique<juce::dsp::Convolution>();
    made->prepare({kRate, static_cast<juce::uint32>(block), 1});
    juce::AudioBuffer<float> buffer(1, static_cast<int>(h.size()));
    std::copy(h.begin(), h.end(), buffer.getWritePointer(0));
    made->loadImpulseResponse(std::move(buffer), kRate, juce::dsp::Convolution::Stereo::no,
                              juce::dsp::Convolution::Trim::no,
                              juce::dsp::Convolution::Normalise::no);
    std::vector<float> silence(block, 0.0f);
    std::array<float*, 1> channels{silence.data()};
    const auto run = [&] {
        std::ranges::fill(silence, 0.0f);
        juce::dsp::AudioBlock<float> audio(channels.data(), 1, block);
        made->process(juce::dsp::ProcessContextReplacing<float>(audio));
    };
    for (int tries = 0; made->getCurrentIRSize() != static_cast<int>(h.size()) && tries < 5000;
         ++tries) {
        run();
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    REQUIRE(made->getCurrentIRSize() == static_cast<int>(h.size()));
    REQUIRE(made->getLatency() == 0);
    for (std::size_t done = 0; done < kSecond; done += block) { // past the fade
        run();
    }
    made->reset();
    return made;
}

void throughJuce(juce::dsp::Convolution& juce, std::span<float> frames, std::size_t block) {
    for (std::size_t at = 0; at < frames.size(); at += block) {
        const std::size_t n = std::min(block, frames.size() - at);
        std::array<float*, 1> channels{frames.data() + at};
        juce::dsp::AudioBlock<float> audio(channels.data(), 1, n);
        juce.process(juce::dsp::ProcessContextReplacing<float>(audio));
    }
}

void throughOurs(Convolution& ours, std::span<float> frames, std::size_t block) {
    for (std::size_t at = 0; at < frames.size(); at += block) {
        ours.process(frames.subspan(at, std::min(block, frames.size() - at)));
    }
}

// The slowest block of ten seconds through `run`, in microseconds, and the
// mean's.
template <class Run>
std::pair<double, double> slowestAndMean(std::span<float> frames, std::size_t block, Run run) {
    using Clock = std::chrono::steady_clock;
    double slowest = 0.0;
    double total = 0.0;
    std::size_t blocks = 0;
    for (int second = 0; second < 10; ++second) {
        for (std::size_t at = 0; at + block <= frames.size(); at += block) {
            const auto start = Clock::now();
            run(frames.subspan(at, block));
            const double took =
                std::chrono::duration<double, std::micro>(Clock::now() - start).count();
            slowest = std::max(slowest, took);
            total += took;
            ++blocks;
        }
    }
    return {slowest, total / static_cast<double>(blocks)};
}

std::string milliseconds(std::size_t frames) {
    return std::format("{} ms", frames * 1000 / kSecond);
}

} // namespace

TEST_CASE("convolution against JUCE's: speed", "[benchmark][audio][convolution]") {
    const std::vector<float> input = noise(kSecond, 3);
    std::vector<float> frames = input;
    for (const std::size_t length : kResponses) {
        const std::vector<float> h = response(length);
        for (const std::size_t block : kBlocks) {
            for (const std::size_t partition : kPartitions) {
                Convolution ours(ConvolutionResponse::make(h, partition));
                BENCHMARK(std::format("1 s mono through {}, blocks of {}: Ghostnote's, "
                                      "partitions of {}",
                                      milliseconds(length), block, partition)) {
                    std::ranges::copy(input, frames.begin());
                    throughOurs(ours, frames, block);
                    return frames[0];
                };
            }
            const auto juce = juceOf(h, block);
            BENCHMARK(std::format("1 s mono through {}, blocks of {}: JUCE's", milliseconds(length),
                                  block)) {
                std::ranges::copy(input, frames.begin());
                throughJuce(*juce, frames, block);
                return frames[0];
            };
        }
    }
}

TEST_CASE("convolution against JUCE's: slowest block and difference",
          "[benchmark][audio][convolution]") {
    const std::vector<float> input = noise(kSecond, 3);
    WARN(std::format("pffft SIMD: {}; direct partition in lanes: {}", Fft::simd(),
                     ghostnote::audio::detail::f4::kLanes));
    for (const std::size_t length : kResponses) {
        const std::vector<float> h = response(length);
        for (const std::size_t block : kBlocks) {
            std::string row = std::format(
                "{}, blocks of {}: slowest / mean block in us:", milliseconds(length), block);
            std::vector<float> theirs = input;
            const auto juce = juceOf(h, block);
            throughJuce(*juce, theirs, block);
            for (const std::size_t partition : kPartitions) {
                Convolution ours(ConvolutionResponse::make(h, partition));
                std::vector<float> mine = input;
                throughOurs(ours, mine, block);
                float apart = 0.0f;
                for (std::size_t i = 0; i < mine.size(); ++i) {
                    apart = std::max(apart, std::abs(mine[i] - theirs[i]));
                }
                std::vector<float> frames = input;
                const auto [slowest, mean] = slowestAndMean(
                    frames, block, [&](std::span<float> piece) { ours.process(piece); });
                row += std::format(" ours/{} {:.1f} / {:.2f} (apart {:.1e});", partition, slowest,
                                   mean, apart);
            }
            std::vector<float> frames = input;
            const auto [slowest, mean] = slowestAndMean(frames, block, [&](std::span<float> piece) {
                std::array<float*, 1> channels{piece.data()};
                juce::dsp::AudioBlock<float> audio(channels.data(), 1, piece.size());
                juce->process(juce::dsp::ProcessContextReplacing<float>(audio));
            });
            row += std::format(" JUCE's {:.1f} / {:.2f}", slowest, mean);
            WARN(row);
        }
    }
}
