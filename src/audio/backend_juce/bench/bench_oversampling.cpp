// SPDX-License-Identifier: AGPL-3.0-or-later
// Ghostnote's oversampling against juce::dsp::Oversampling (ADR-0344): the
// time each takes to raise and lower a second of stereo frames, the images
// raising leaves, and the aliasing a driven curve leaves through each. Built
// on demand by `ghostnote.py bench`, the only benchmark that sees JUCE
// (ADR-0002); never part of the gate.
#include "oversampler.hpp"
#include "saturation_core.hpp"
#include "spectrum.hpp"
#include <catch2/benchmark/catch_benchmark.hpp>
#include <catch2/catch_test_macros.hpp>
#include <juce_dsp/juce_dsp.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <memory>
#include <numbers>
#include <numeric>
#include <span>
#include <string>
#include <vector>

namespace {

using ghostnote::audio::detail::Curve;
using ghostnote::audio::detail::Oversampler;
using ghostnote::audio::detail::Shaper;

constexpr double kRate = 44100.0;
constexpr std::size_t kBlock = 512;
constexpr std::size_t kSecond = 44032; // 86 blocks

using Juce = juce::dsp::Oversampling<float>;

// JUCE's 2x (order 1) or 4x (order 2), its polyphase IIR or its FIR, in its
// maximum quality.
std::unique_ptr<Juce> juceOf(std::size_t factor, Juce::FilterType type) {
    auto made = std::make_unique<Juce>(2, factor == 2 ? 1U : 2U, type, true, false);
    made->initProcessing(kBlock);
    return made;
}

// Frames of a sine at `frequency`.
std::vector<float> sine(double frequency, std::size_t frames, double amplitude) {
    std::vector<float> out(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        out[i] = static_cast<float>(amplitude * std::sin(2.0 * std::numbers::pi * frequency *
                                                         static_cast<double>(i) / kRate));
    }
    return out;
}

// Runs `left` and `right` through JUCE's oversampling in blocks, `atRate`
// working the raised frames.
template <class AtRate>
void throughJuce(Juce& juce, std::vector<float>& left, std::vector<float>& right, AtRate atRate) {
    for (std::size_t at = 0; at < left.size(); at += kBlock) {
        const std::size_t n = std::min(kBlock, left.size() - at);
        std::array<float*, 2> channels{left.data() + at, right.data() + at};
        juce::dsp::AudioBlock<float> block(channels.data(), 2, n);
        juce::dsp::AudioBlock<float> high = juce.processSamplesUp(block);
        atRate(high.getChannelPointer(0), high.getChannelPointer(1), high.getNumSamples());
        juce.processSamplesDown(block);
    }
}

template <class AtRate>
void throughOurs(Oversampler& ours, std::vector<float>& left, std::vector<float>& right,
                 AtRate atRate) {
    for (std::size_t at = 0; at < left.size(); at += kBlock) {
        const std::size_t n = std::min(kBlock, left.size() - at);
        ours.process(
            std::span<float>(left).subspan(at, n), std::span<float>(right).subspan(at, n),
            [&](std::span<float> l, std::span<float> r) { atRate(l.data(), r.data(), l.size()); });
    }
}

// The hard curve driven 24 dB and antialiased, on two channels.
struct Driven {
    std::array<Shaper, 2> shapers{Shaper(Curve::Hard), Shaper(Curve::Hard)};
    void operator()(float* left, float* right, std::size_t n) {
        for (std::size_t i = 0; i < n; ++i) {
            left[i] = shapers[0].run(16.0f * left[i]);
            right[i] = shapers[1].run(16.0f * right[i]);
        }
    }
};

// What folded back below 20 kHz against the harmonics, in dB, for a sine of
// `bin` over 8192 frames through `run`.
template <class Run>
double aliasing(std::size_t bin, Run run) {
    constexpr std::size_t n = 8192;
    std::vector<float> left = ghostnote::test::binSine(bin, n, 2 * n, 0.5);
    std::vector<float> right = left;
    run(left, right);
    const std::vector<double> power =
        ghostnote::test::powers(std::span<const float>(left).subspan(n));
    const auto heard = static_cast<std::size_t>(20000.0 * n / kRate);
    const ghostnote::test::SineSpectrum spectrum = ghostnote::test::sineSpectrum(power, bin, heard);
    const double harmonics =
        std::accumulate(spectrum.harmonics.begin(), spectrum.harmonics.end(), 0.0);
    return ghostnote::test::powerDb(spectrum.rest / harmonics);
}

// What a 15 kHz sine raised leaves above 22.05 kHz (its images), against it.
template <class Raise>
double images(std::size_t factor, Raise raise) {
    constexpr std::size_t n = 4096;
    constexpr std::size_t bin = 1393;
    std::vector<float> left = ghostnote::test::binSine(bin, n, 2 * n, 0.5);
    std::vector<float> right = left;
    std::vector<float> high;
    raise(left, right, [&](float* l, float* /*r*/, std::size_t count) {
        high.insert(high.end(), l, l + count);
    });
    const std::vector<double> power =
        ghostnote::test::powers(std::span<const float>(high).subspan(factor * n));
    double others = 0.0;
    for (std::size_t k = 0; k < power.size(); ++k) {
        if (k != bin) {
            others += power[k];
        }
    }
    return ghostnote::test::powerDb(others / power[bin]);
}

} // namespace

TEST_CASE("oversampling against JUCE's: speed", "[benchmark][audio][oversampling]") {
    std::vector<float> left = sine(441.0, kSecond, 0.5);
    std::vector<float> right = sine(660.0, kSecond, 0.5);
    const auto nothing = [](float*, float*, std::size_t) {
    };
    for (const std::size_t factor : {std::size_t{2}, std::size_t{4}}) {
        Oversampler ours(kRate, factor, 4);
        const auto iir = juceOf(factor, Juce::filterHalfBandPolyphaseIIR);
        const auto fir = juceOf(factor, Juce::filterHalfBandFIREquiripple);
        BENCHMARK(std::format("1 s of stereo frames up {}x and down: Ghostnote's", factor)) {
            throughOurs(ours, left, right, nothing);
            return left[0];
        };
        BENCHMARK(
            std::format("1 s of stereo frames up {}x and down: JUCE's polyphase IIR", factor)) {
            throughJuce(*iir, left, right, nothing);
            return left[0];
        };
        BENCHMARK(std::format("1 s of stereo frames up {}x and down: JUCE's FIR", factor)) {
            throughJuce(*fir, left, right, nothing);
            return left[0];
        };
        Driven driven;
        BENCHMARK(std::format("1 s driven at {}x, antialiased: Ghostnote's oversampling", factor)) {
            throughOurs(ours, left, right, driven);
            return left[0];
        };
        BENCHMARK(std::format("1 s driven at {}x, antialiased: JUCE's polyphase IIR", factor)) {
            throughJuce(*iir, left, right, driven);
            return left[0];
        };
    }
}

TEST_CASE("oversampling against JUCE's: images, aliasing and latency",
          "[benchmark][audio][oversampling]") {
    for (const std::size_t factor : {std::size_t{2}, std::size_t{4}}) {
        std::string row = std::format("{}x:", factor);
        {
            Oversampler ours(kRate, factor, 4);
            row += std::format(
                " Ghostnote's latency {:.2f}, images {:.1f} dB, aliasing", ours.latency(),
                images(factor, [&](auto& l, auto& r, auto at) { throughOurs(ours, l, r, at); }));
            for (const std::size_t bin : {185U, 451U, 1109U, 2075U}) { // 1, 2.4, 6, 11.2 kHz
                Oversampler fresh(kRate, factor, 4);
                row += std::format(" {:.1f}", aliasing(bin, [&](auto& l, auto& r) {
                                       throughOurs(fresh, l, r, Driven{});
                                   }));
            }
        }
        for (const auto type :
             {Juce::filterHalfBandPolyphaseIIR, Juce::filterHalfBandFIREquiripple}) {
            const auto juce = juceOf(factor, type);
            row += std::format(
                "; JUCE's {} latency {:.2f}, images {:.1f} dB, aliasing",
                type == Juce::filterHalfBandPolyphaseIIR ? "IIR" : "FIR",
                juce->getLatencyInSamples(),
                images(factor, [&](auto& l, auto& r, auto at) { throughJuce(*juce, l, r, at); }));
            for (const std::size_t bin : {185U, 451U, 1109U, 2075U}) {
                const auto fresh = juceOf(factor, type);
                row += std::format(" {:.1f}", aliasing(bin, [&](auto& l, auto& r) {
                                       throughJuce(*fresh, l, r, Driven{});
                                   }));
            }
        }
        WARN(row);
    }
}
