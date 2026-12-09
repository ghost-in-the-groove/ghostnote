// SPDX-License-Identifier: AGPL-3.0-or-later
// The utility's swap and its lows kept mono (ADR-0386), as a chain runs them.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

using Catch::Matchers::WithinAbs;
using ghostnote::audio::EffectChain;
using ghostnote::audio::EffectLane;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using P = ghostnote::core::UtilityParameter;

namespace {

constexpr double kRate = 48000.0;

Effect utility(double monoBelow, bool swap = false) {
    Effect effect = Effect::of(EffectKind::Utility);
    effect.values[P::kMonoBelow] = monoBelow;
    effect.values[P::kSwap] = swap ? 1.0 : 0.0;
    return effect;
}

// A sine of `frequency` at `phase` (radians), `n` frames.
std::vector<float> sine(double frequency, double phase, std::size_t n, double amplitude = 0.5) {
    std::vector<float> out(n);
    for (std::size_t i = 0; i < n; ++i) {
        out[i] = static_cast<float>(amplitude * std::sin((2.0 * std::numbers::pi * frequency *
                                                          static_cast<double>(i) / kRate) +
                                                         phase));
    }
    return out;
}

double energy(std::span<const float> x) {
    double sum = 0.0;
    for (const float v : x) {
        sum += static_cast<double>(v) * static_cast<double>(v);
    }
    return sum;
}

// The correlation of two signals: +1 the same, 0 unrelated, -1 opposed.
double correlation(std::span<const float> a, std::span<const float> b) {
    double ab = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        ab += static_cast<double>(a[i]) * static_cast<double>(b[i]);
    }
    return ab / std::sqrt(energy(a) * energy(b));
}

double decibels(double ratio) {
    return 10.0 * std::log10(ratio);
}

// The largest step between two frames in a row, on either side.
float largestStep(std::span<const float> left, std::span<const float> right) {
    float most = 0.0f;
    for (std::size_t i = 1; i < left.size(); ++i) {
        most = std::max({most, std::abs(left[i] - left[i - 1]), std::abs(right[i] - right[i - 1])});
    }
    return most;
}

// The second half of a signal, the filters settled.
std::span<const float> settled(const std::vector<float>& x) {
    return std::span(x).subspan(x.size() / 2);
}

} // namespace

TEST_CASE("Utility: swap puts the left on the right and the right on the left",
          "[audio][effects][utility]") {
    std::vector<float> left = sine(440.0, 0.0, 1000);
    std::vector<float> right = sine(1000.0, 1.0, 1000, 0.25);
    const std::vector<float> wasLeft = left;
    const std::vector<float> wasRight = right;
    const std::vector<Effect> effects{utility(0.0, true)};
    EffectChain chain(effects, kRate);
    chain.process(left, right);
    CHECK(left == wasRight);
    CHECK(right == wasLeft);

    // A mono track has no sides to swap.
    std::vector<float> mono = sine(440.0, 0.0, 100);
    const std::vector<float> wasMono = mono;
    EffectChain monoChain(effects, kRate);
    monoChain.process(mono, {});
    CHECK(mono == wasMono);
}

TEST_CASE("Utility: a swap turned on while playing glides, through the sides' sum",
          "[audio][effects][utility]") {
    std::vector<Effect> effects{utility(0.0)};
    EffectChain chain(effects, kRate);
    std::vector<float> left(400, 0.5f);
    std::vector<float> right(400, -0.5f);
    chain.process(left, right);
    effects[0].values[P::kSwap] = 1.0;
    REQUIRE(chain.update(effects));
    std::ranges::fill(left, 0.5f);
    std::ranges::fill(right, -0.5f);
    chain.process(left, right);
    // From 0.5 to -0.5 a step a frame over 256 frames, never a jump.
    CHECK(largestStep(left, right) < 1.01f / 256.0f);
    CHECK_THAT(left[127], WithinAbs(0.0, 0.01));
    CHECK(left[300] == -0.5f);
    CHECK(right[300] == 0.5f);
}

TEST_CASE("Utility: below its frequency the lows are mono, above it the sides are kept",
          "[audio][effects][utility]") {
    constexpr std::size_t kN = 48000;
    const std::vector<Effect> effects{utility(200.0)};
    SECTION("40 Hz a quarter turn apart on the sides comes out the same on both") {
        std::vector<float> left = sine(40.0, 0.0, kN);
        std::vector<float> right = sine(40.0, std::numbers::pi / 2.0, kN);
        CHECK_THAT(correlation(settled(left), settled(right)), WithinAbs(0.0, 0.01));
        EffectChain chain(effects, kRate);
        chain.process(left, right);
        CHECK(correlation(settled(left), settled(right)) > 0.99);
    }
    SECTION("a side alone at 30 Hz is taken away") {
        std::vector<float> left = sine(30.0, 0.0, kN);
        std::vector<float> right = sine(30.0, std::numbers::pi, kN);
        const double before = energy(settled(left));
        EffectChain chain(effects, kRate);
        chain.process(left, right);
        // A fourth-order high-pass at 200 Hz: about 66 dB down at 30 Hz.
        CHECK(decibels(energy(settled(left)) / before) < -60.0);
    }
    SECTION("2 kHz a quarter turn apart keeps its sides, and its level") {
        std::vector<float> left = sine(2000.0, 0.0, kN);
        std::vector<float> right = sine(2000.0, std::numbers::pi / 2.0, kN);
        const double before = energy(settled(left));
        EffectChain chain(effects, kRate);
        chain.process(left, right);
        CHECK_THAT(correlation(settled(left), settled(right)), WithinAbs(0.0, 0.01));
        CHECK_THAT(decibels(energy(settled(left)) / before), WithinAbs(0.0, 0.01));
    }
}

TEST_CASE("Utility: with the lows mono, the sides' sum is as flat as it went in",
          "[audio][effects][utility]") {
    // Sound on the left only: its mid and its side are equal, so the
    // crossover is heard whole. The sum of the sides is the mid through the
    // allpass the crossover adds up to: no level changes at any frequency.
    constexpr std::size_t kN = 48000;
    const std::vector<Effect> effects{utility(150.0)};
    for (const double frequency : {20.0, 60.0, 120.0, 150.0, 190.0, 400.0, 2000.0, 12000.0}) {
        std::vector<float> left = sine(frequency, 0.0, kN);
        std::vector<float> right(kN, 0.0f);
        const double before = energy(settled(left));
        EffectChain chain(effects, kRate);
        chain.process(left, right);
        std::vector<float> sum(kN);
        for (std::size_t i = 0; i < kN; ++i) {
            sum[i] = left[i] + right[i];
        }
        INFO("at " << frequency << " Hz");
        CHECK_THAT(decibels(energy(settled(sum)) / before), WithinAbs(0.0, 0.01));
    }
}

TEST_CASE("Utility: moving the frequency, or turning it on and off, never clicks",
          "[audio][effects][utility]") {
    // A low sine on one side: the lows are moved to the middle while the
    // frequency jumps every 300 frames, in blocks of 300; no frame steps
    // further than the sine and its filtered self can in one frame.
    std::vector<Effect> effects{utility(0.0)};
    EffectChain chain(effects, kRate);
    constexpr std::size_t kBlock = 300;
    const std::vector<float> wave = sine(80.0, 0.0, 60 * kBlock, 0.8);
    std::vector<float> left;
    std::vector<float> right;
    const double frequencies[] = {0.0, 120.0, 400.0, 30.0, 0.0, 250.0, 10.0, 500.0, 0.0};
    for (std::size_t block = 0; block < 60; ++block) {
        effects[0].values[P::kMonoBelow] = frequencies[(block / 3) % std::size(frequencies)];
        REQUIRE(chain.update(effects));
        std::vector<float> l(wave.begin() + static_cast<std::ptrdiff_t>(block * kBlock),
                             wave.begin() + static_cast<std::ptrdiff_t>((block + 1) * kBlock));
        std::vector<float> r(kBlock, 0.0f);
        chain.process(l, r);
        left.insert(left.end(), l.begin(), l.end());
        right.insert(right.end(), r.begin(), r.end());
    }
    // The sine moves at most 0.8 x 2 pi 80 / 48000 = 0.0084 a frame.
    CHECK(largestStep(left, right) < 0.02f);
}

TEST_CASE("Utility: the lows' frequency changes during the song as other values do",
          "[audio][effects][utility]") {
    // A lane from 50 Hz up to 300 Hz over the first second, in blocks of
    // any size: the same frames, gliding on the grid (ADR-0342).
    std::vector<Effect> effects{utility(50.0)};
    effects[0].changes = {{.measure = 0, .offset = {}, .parameter = P::kMonoBelow, .value = 50.0,
                           .gradual = true}};
    const std::vector<EffectLane> lanes{
        {.effect = 0,
         .parameter = P::kMonoBelow,
         .points = {{.time = 0.0, .value = 50.0, .gradual = true},
                    {.time = 1.0, .value = 300.0, .gradual = false}}}};
    constexpr std::size_t kN = 72000;
    const std::vector<float> wave = sine(100.0, 0.0, kN);
    const std::vector<float> other = sine(170.0, 2.0, kN, 0.3);
    std::vector<float> wholeLeft = wave;
    std::vector<float> wholeRight = other;
    EffectChain whole(effects, kRate, lanes);
    REQUIRE(whole.moves());
    whole.process(wholeLeft, wholeRight, 0, false);
    std::vector<float> splitLeft = wave;
    std::vector<float> splitRight = other;
    EffectChain split(effects, kRate, lanes);
    const std::size_t sizes[] = {1, 37, 256, 1000, 4800, 441};
    std::size_t done = 0;
    for (std::size_t k = 0; done < kN; ++k) {
        const std::size_t n = std::min(sizes[k % std::size(sizes)], kN - done);
        split.process(std::span(splitLeft).subspan(done, n), std::span(splitRight).subspan(done, n),
                      static_cast<std::int64_t>(done), false);
        done += n;
    }
    CHECK(wholeLeft == splitLeft);
    CHECK(wholeRight == splitRight);
    CHECK(largestStep(wholeLeft, wholeRight) < 0.05f);
    // At 300 Hz both sines, at 100 and 170 Hz, are in the middle.
    const std::span<const float> end = std::span<const float>(wholeLeft).last(12000);
    const std::span<const float> endRight = std::span<const float>(wholeRight).last(12000);
    CHECK(correlation(end, endRight) > 0.99);
}

TEST_CASE("Utility: the lows' filters ring out, then the chain sleeps",
          "[audio][effects][utility]") {
    const std::vector<Effect> effects{utility(100.0)};
    EffectChain chain(effects, kRate);
    std::vector<float> left = sine(60.0, 0.0, 4800);
    std::vector<float> right = sine(60.0, 1.0, 4800);
    chain.process(left, right);
    CHECK(chain.awake());
    // Silence: it rings at 100 Hz for 16 time constants, about 0.04 s.
    std::vector<float> silenceLeft(9600, 0.0f);
    std::vector<float> silenceRight(9600, 0.0f);
    chain.process(silenceLeft, silenceRight);
    CHECK_FALSE(chain.awake());
    CHECK(std::abs(silenceLeft[100]) > 1e-4f);
    CHECK(std::abs(silenceLeft.back()) < 1e-6f);
}
