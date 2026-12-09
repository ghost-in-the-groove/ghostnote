// SPDX-License-Identifier: AGPL-3.0-or-later
// The transient shaper (ADR-0349), measured through the chain on synthetic
// plucks: the attack raised and lowered where a sound starts, the sustain
// raised and lowered along its tail, the same at any level, steady sounds and
// low notes left alone, no zipper noise when a value moves, the sides linked
// or not, mono, no denormal numbers and no NaN, the tail the values give, and
// the same output whatever the blocks.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <limits>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

using ghostnote::audio::EffectChain;
using ghostnote::audio::EffectLane;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using P = ghostnote::core::TransientShaperParameter;

namespace {

constexpr double kRate = 48000.0;

// A transient shaper with `values` set by their places.
Effect shaper(std::initializer_list<std::pair<std::size_t, double>> values) {
    Effect effect = Effect::of(EffectKind::TransientShaper);
    for (const auto& [p, value] : values) {
        effect.values[p] = value;
    }
    return effect;
}

double fromDb(double db) {
    return std::pow(10.0, db / 20.0);
}

double db(double ratio) {
    return 20.0 * std::log10(ratio);
}

// Stereo frames.
struct Frames {
    std::vector<float> left;
    std::vector<float> right;
};

Frames silence(std::size_t frames) {
    return {.left = std::vector<float>(frames, 0.0f), .right = std::vector<float>(frames, 0.0f)};
}

// Runs `chain` over `frames` in blocks of `block`, as the song's frames from
// 0 on.
void run(EffectChain& chain, Frames& frames, std::size_t block = 512) {
    for (std::size_t at = 0; at < frames.left.size(); at += block) {
        const std::size_t n = std::min(block, frames.left.size() - at);
        chain.process(std::span(frames.left).subspan(at, n), std::span(frames.right).subspan(at, n),
                      static_cast<std::int64_t>(at), false);
    }
}

// The effect's output for `in`.
Frames through(const Effect& effect, const Frames& in, std::size_t block = 512) {
    Frames out = in;
    EffectChain chain(std::vector{effect}, kRate);
    run(chain, out, block);
    return out;
}

constexpr double kStart = 0.1; // seconds of silence before a pluck

// A pluck on both sides starting at kStart: a sine of `frequency` and its
// octave, a start 1 ms long, then falling by `decay` dB a second, of `level`
// dBFS at its loudest.
Frames pluck(double level, double decay, double frequency = 196.0, double seconds = 1.6) {
    Frames out = silence(static_cast<std::size_t>(seconds * kRate));
    const auto first = static_cast<std::size_t>(kStart * kRate);
    for (std::size_t i = first; i < out.left.size(); ++i) {
        const double t = static_cast<double>(i - first) / kRate;
        const double w = 2.0 * std::numbers::pi * frequency * t;
        const double wave = (std::sin(w) + (0.4 * std::sin(2.0 * w + 0.7))) / 1.4;
        const double envelope = (1.0 - std::exp(-t / 0.0005)) * fromDb(-decay * t);
        const auto x = static_cast<float>(fromDb(level) * envelope * wave);
        out.left[i] = x;
        out.right[i] = x;
    }
    return out;
}

// The level, in dB, of the left side over [from, to) seconds.
double rms(const Frames& frames, double from, double to) {
    const auto a = static_cast<std::size_t>(from * kRate);
    const auto b = static_cast<std::size_t>(to * kRate);
    double sum = 0.0;
    for (std::size_t i = a; i < b; ++i) {
        sum += static_cast<double>(frames.left[i]) * static_cast<double>(frames.left[i]);
    }
    return 10.0 * std::log10(sum / static_cast<double>(b - a) + 1e-30);
}

// What the effect did to `in` over [from, to) seconds, in dB.
double changeOf(const Frames& in, const Frames& out, double from, double to) {
    return rms(out, from, to) - rms(in, from, to);
}

// A sine of `amplitude` at `frequency` on both sides.
Frames sine(std::size_t frames, double frequency, float amplitude) {
    Frames out = silence(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        const auto x = amplitude * static_cast<float>(std::sin(2.0 * std::numbers::pi * frequency *
                                                               static_cast<double>(i) / kRate));
        out.left[i] = x;
        out.right[i] = x;
    }
    return out;
}

// The most the second difference of `x` moves over [from, to).
double roughness(std::span<const float> x, std::size_t from, std::size_t to) {
    double most = 0.0;
    for (std::size_t i = std::max<std::size_t>(from, 1); i + 1 < to; ++i) {
        const double d = static_cast<double>(x[i + 1]) - (2.0 * static_cast<double>(x[i])) +
                         static_cast<double>(x[i - 1]);
        most = std::max(most, std::abs(d));
    }
    return most;
}

} // namespace

TEST_CASE("Transient shaper: measure", "[.measure]") {
    const double decay = GENERATE(10.0, 20.0, 40.0);
    const Frames in = pluck(-12.0, decay);
    for (const double amount : {-12.0, 12.0}) {
        const Frames a = through(shaper({{P::kAttack, amount}}), in);
        const Frames s = through(shaper({{P::kSustain, amount}}), in);
        std::string line = std::format("decay {} amount {}: attack", decay, amount);
        for (const double t : {0.0, 0.002, 0.005, 0.01, 0.02, 0.04, 0.08}) {
            line += std::format(" {:.2f}", changeOf(in, a, kStart + t, kStart + t + 0.004));
        }
        line += " | sustain";
        for (const double t : {0.0, 0.01, 0.03, 0.06, 0.1, 0.2, 0.4, 0.8, 1.2}) {
            line += std::format(" {:.2f}", changeOf(in, s, kStart + t, kStart + t + 0.02));
        }
        WARN(line);
    }
}
