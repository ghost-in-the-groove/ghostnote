// SPDX-License-Identifier: AGPL-3.0-or-later
// The rotary speaker (ADR-0428), measured through the chain: the horn's and
// the drum's swell turning at their speeds, the Doppler shift of a tone in
// the horn's band, the speed moving between slow and fast as the rotors'
// weight lets it, a crossover that adds up to a level sound, silence in
// giving silence out, the same samples however the frames are split, and a
// width of 0 giving both sides alike.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

using ghostnote::audio::EffectChain;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::RotarySpeed;
using P = ghostnote::core::RotaryParameter;

namespace {

constexpr double kRate = 48000.0;

Effect rotary(std::initializer_list<std::pair<std::size_t, double>> values) {
    Effect effect = Effect::of(EffectKind::Rotary);
    for (const auto& [place, value] : values) {
        effect.values[place] = value;
    }
    return effect;
}

struct Frames {
    std::vector<float> left;
    std::vector<float> right;
};

Frames silence(std::size_t frames) {
    return {.left = std::vector<float>(frames, 0.0f), .right = std::vector<float>(frames, 0.0f)};
}

Frames sine(std::size_t frames, double frequency, float amplitude = 0.5f) {
    Frames out = silence(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        const auto x = amplitude * static_cast<float>(std::sin(2.0 * std::numbers::pi * frequency *
                                                               static_cast<double>(i) / kRate));
        out.left[i] = x;
        out.right[i] = x;
    }
    return out;
}

void run(EffectChain& chain, Frames& frames, std::size_t from, std::size_t to,
         std::size_t block = 512) {
    for (std::size_t at = from; at < to; at += block) {
        const std::size_t n = std::min(block, to - at);
        chain.process(std::span(frames.left).subspan(at, n),
                      std::span(frames.right).subspan(at, n));
    }
}

// The upward crossings of `series`' mean, in seconds (one value each `spacing`).
std::vector<double> crossings(const std::vector<double>& series, double spacing) {
    double mean = 0.0;
    for (const double x : series) {
        mean += x;
    }
    mean /= static_cast<double>(series.size());
    std::vector<double> found;
    for (std::size_t i = 1; i < series.size(); ++i) {
        if (series[i - 1] < mean && series[i] >= mean) {
            const double share = (mean - series[i - 1]) / (series[i] - series[i - 1]);
            found.push_back((static_cast<double>(i - 1) + share) * spacing);
        }
    }
    return found;
}

double hertzOf(const std::vector<double>& series, double spacing) {
    const std::vector<double> at = crossings(series, spacing);
    if (at.size() < 3) {
        return 0.0;
    }
    return static_cast<double>(at.size() - 1) / (at.back() - at.front());
}

// The level over each 10 ms of `x`, from frame `from` to `to`.
std::vector<double> levels(const std::vector<float>& x, std::size_t from, std::size_t to) {
    constexpr std::size_t kWindow = 480;
    std::vector<double> out;
    for (std::size_t at = from; at + kWindow <= to; at += kWindow) {
        double sum = 0.0;
        for (std::size_t i = at; i < at + kWindow; ++i) {
            sum += static_cast<double>(x[i]) * static_cast<double>(x[i]);
        }
        out.push_back(std::sqrt(sum / static_cast<double>(kWindow)));
    }
    return out;
}

constexpr double kLevelSpacing = 480.0 / kRate;

double rms(const std::vector<float>& x, std::size_t from, std::size_t to) {
    double sum = 0.0;
    for (std::size_t i = from; i < to; ++i) {
        sum += static_cast<double>(x[i]) * static_cast<double>(x[i]);
    }
    return std::sqrt(sum / static_cast<double>(to - from));
}

Frames noise(std::size_t frames) {
    Frames out = silence(frames);
    std::uint32_t state = 777;
    for (std::size_t i = 0; i < frames; ++i) {
        state = (state * 1664525u) + 1013904223u;
        out.left[i] = (static_cast<float>(state >> 8) / 8388608.0f) - 1.0f;
        state = (state * 1664525u) + 1013904223u;
        out.right[i] = (static_cast<float>(state >> 8) / 8388608.0f) - 1.0f;
    }
    return out;
}

} // namespace

TEST_CASE("Rotary: the horn's and the drum's swell turn at their speeds",
          "[audio][effects][rotary]") {
    struct Case {
        double speed;
        double tone;
        double expected;
    };
    // The horn plays what is above the crossover, the drum what is below; the
    // drum turns a tenth slower.
    for (const Case& c : {Case{1.0, 3000.0, 6.0}, Case{0.0, 3000.0, 0.7}, Case{1.0, 100.0, 5.4},
                          Case{0.0, 100.0, 0.63}}) {
        EffectChain chain(std::vector{rotary({{P::kSpeed, c.speed}})}, kRate);
        Frames out = sine(static_cast<std::size_t>(12.0 * kRate), c.tone);
        run(chain, out, 0, out.left.size());
        const double hertz = hertzOf(levels(out.left, 0, out.left.size()), kLevelSpacing);
        INFO(std::format("{} Hz tone, speed {}", c.tone, c.speed));
        CHECK(hertz == Catch::Approx(c.expected).epsilon(0.04));
    }
}

TEST_CASE("Rotary: the horn's tone is bent by the Doppler shift, by its depth",
          "[audio][effects][rotary]") {
    // The delay swings by 0.5 ms about the horn's radius at 6 turns a second:
    // 3 kHz bent by 2 pi * 6 * 0.0005 = 1.9 %, 56 Hz each way.
    for (const double depth : {0.0, 100.0}) {
        EffectChain chain(std::vector{rotary({{P::kSpeed, 1.0}, {P::kDepth, depth}})}, kRate);
        Frames out = sine(static_cast<std::size_t>(4.0 * kRate), 3000.0);
        run(chain, out, 0, out.left.size());
        // The frequency of each cycle, from the interpolated upward zero
        // crossings after the first second.
        std::vector<double> times;
        for (std::size_t i = static_cast<std::size_t>(kRate); i + 1 < out.left.size(); ++i) {
            if (out.left[i] < 0.0f && out.left[i + 1] >= 0.0f) {
                const double share = static_cast<double>(-out.left[i]) /
                                     static_cast<double>(out.left[i + 1] - out.left[i]);
                times.push_back((static_cast<double>(i) + share) / kRate);
            }
        }
        double lowest = 1e9;
        double highest = 0.0;
        for (std::size_t i = 1; i < times.size(); ++i) {
            const double hertz = 1.0 / (times[i] - times[i - 1]);
            lowest = std::min(lowest, hertz);
            highest = std::max(highest, hertz);
        }
        INFO(depth);
        if (depth == 0.0) {
            CHECK(highest - lowest < 3.0);
        } else {
            CHECK((highest - lowest) == Catch::Approx(112.0).epsilon(0.25));
            CHECK(((highest + lowest) / 2.0) == Catch::Approx(3000.0).epsilon(0.01));
        }
    }
}

TEST_CASE("Rotary: a new speed is moved to as the rotors' weight lets it",
          "[audio][effects][rotary]") {
    EffectChain chain(std::vector{rotary({{P::kRamp, 2.0}})}, kRate);
    Frames out = sine(static_cast<std::size_t>(24.0 * kRate), 3000.0);
    const auto switchAt = static_cast<std::size_t>(8.0 * kRate);
    run(chain, out, 0, switchAt);
    chain.setValue(0, P::kSpeed, 1.0);
    run(chain, out, switchAt, out.left.size());
    const auto at = [&](double from, double to) {
        return hertzOf(levels(out.left, static_cast<std::size_t>(from * kRate),
                              static_cast<std::size_t>(to * kRate)),
                       kLevelSpacing);
    };
    const double before = at(1.0, 8.0);
    const double early = at(8.0, 9.5);
    const double after = at(18.0, 24.0);
    CHECK(before == Catch::Approx(0.7).epsilon(0.1));
    CHECK(after == Catch::Approx(6.0).epsilon(0.04));
    // Still on its way a moment after the switch, past the slow speed.
    CHECK(early > before);
    CHECK(early < 0.85 * after);
}

TEST_CASE("Rotary: the crossover adds up to a level sound", "[audio][effects][rotary]") {
    // No Doppler, no swell: only the crossover and the delay, a pure delay
    // whatever the tone's place against the crossover.
    for (const double tone : {100.0, 800.0, 3000.0, 8000.0}) {
        EffectChain chain(std::vector{rotary({{P::kDepth, 0.0}})}, kRate);
        Frames out = sine(static_cast<std::size_t>(2.0 * kRate), tone);
        run(chain, out, 0, out.left.size());
        const auto from = static_cast<std::size_t>(kRate);
        INFO(tone);
        // The horn and the drum differ in their delays, so that the two sum
        // to a comb: only the tones far from the crossover keep their level.
        if (tone != 800.0) {
            CHECK(rms(out.left, from, out.left.size()) ==
                  Catch::Approx(0.5 / std::numbers::sqrt2).epsilon(0.1));
        }
    }
}

TEST_CASE("Rotary: silence in gives silence out", "[audio][effects][rotary]") {
    EffectChain chain(std::vector{rotary({{P::kSpeed, 1.0}})}, kRate);
    Frames out = silence(6000);
    run(chain, out, 0, out.left.size());
    CHECK(std::ranges::all_of(out.left, [](float x) { return x == 0.0f; }));
    CHECK(std::ranges::all_of(out.right, [](float x) { return x == 0.0f; }));
}

TEST_CASE("Rotary: the same samples however the frames are split", "[audio][effects][rotary]") {
    const Effect effect = rotary({{P::kSpeed, 1.0}, {P::kWidth, 70.0}});
    const Frames input = noise(20000);
    Frames whole = input;
    EffectChain a(std::vector{effect}, kRate);
    run(a, whole, 0, whole.left.size(), 512);
    for (const std::size_t block : {1uz, 7uz, 100uz, 4096uz}) {
        Frames split = input;
        EffectChain b(std::vector{effect}, kRate);
        run(b, split, 0, split.left.size(), block);
        INFO(block);
        CHECK(split.left == whole.left);
        CHECK(split.right == whole.right);
    }
}

TEST_CASE("Rotary: mono is the left mic, and a width of 0 makes both alike",
          "[audio][effects][rotary]") {
    const Effect effect = rotary({{P::kSpeed, 1.0}});
    Frames stereo = sine(8000, 1500.0);
    EffectChain a(std::vector{effect}, kRate);
    run(a, stereo, 0, stereo.left.size());
    std::vector<float> mono = sine(8000, 1500.0).left;
    EffectChain b(std::vector{effect}, kRate);
    for (std::size_t at = 0; at < mono.size(); at += 512) {
        const std::size_t n = std::min<std::size_t>(512, mono.size() - at);
        b.process(std::span(mono).subspan(at, n), std::span<float>{});
    }
    CHECK(mono == stereo.left);
    CHECK(stereo.left != stereo.right);

    Frames narrow = sine(8000, 1500.0);
    EffectChain c(std::vector{rotary({{P::kSpeed, 1.0}, {P::kWidth, 0.0}})}, kRate);
    run(c, narrow, 0, narrow.left.size());
    CHECK(narrow.left == narrow.right);
}
