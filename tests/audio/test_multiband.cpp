// SPDX-License-Identifier: AGPL-3.0-or-later
// Multiband dynamics (ADR-0389), as a chain runs them: bands that add up flat,
// each compressed on its own, one depth for all, and changes during the song.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <span>
#include <vector>

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using ghostnote::audio::EffectChain;
using ghostnote::audio::EffectLane;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using P = ghostnote::core::MultibandParameter;

namespace {

constexpr double kRate = 48000.0;

// Multiband dynamics that hear nothing below 0 dB: every band's threshold at
// 0 dB, so that a sound under -3 dB (the knee's lower edge) is left as it is,
// yet it runs (ratios above 1, all deep).
Effect untouched(bool three = true) {
    Effect effect = Effect::of(EffectKind::Multiband);
    effect.values[P::kBands] = three ? 1.0 : 0.0;
    effect.values[P::kDepth] = 100.0;
    for (std::size_t band = 0; band < P::kMostBands; ++band) {
        effect.values[P::threshold(band)] = 0.0;
        effect.values[P::ratio(band)] = 4.0;
    }
    return effect;
}

// Only band `band` compresses, from -30 dB at 4:1, fast.
Effect onlyBand(std::size_t band, double depth = 100.0) {
    Effect effect = Effect::of(EffectKind::Multiband);
    effect.values[P::kDepth] = depth;
    effect.values[P::kAttack] = 1.0;
    effect.values[P::kRelease] = 50.0;
    for (std::size_t b = 0; b < P::kMostBands; ++b) {
        effect.values[P::ratio(b)] = 1.0;
    }
    effect.values[P::threshold(band)] = -30.0;
    effect.values[P::ratio(band)] = 4.0;
    return effect;
}

std::vector<float> sine(double frequency, std::size_t n, double amplitude = 0.5,
                        double phase = 0.0) {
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

// What the chain makes of a sine of `frequency` on both sides, in dB of its
// energy over the last half second, against the sine's.
double through(const std::vector<Effect>& effects, double frequency, double amplitude) {
    constexpr std::size_t kN = 48000;
    const std::vector<float> wave = sine(frequency, kN, amplitude);
    std::vector<float> left = wave;
    std::vector<float> right = sine(frequency, kN, amplitude, 0.3);
    const std::vector<float> wasRight = right;
    EffectChain chain(effects, kRate);
    chain.process(left, right);
    const auto last = [](const std::vector<float>& x) {
        return std::span<const float>(x).last(24000);
    };
    return 10.0 * std::log10((energy(last(left)) + energy(last(right))) /
                             (energy(last(wave)) + energy(last(wasRight))));
}

// The largest step between two frames in a row, on either side.
float largestStep(std::span<const float> left, std::span<const float> right) {
    float most = 0.0f;
    for (std::size_t i = 1; i < left.size(); ++i) {
        most = std::max({most, std::abs(left[i] - left[i - 1]), std::abs(right[i] - right[i - 1])});
    }
    return most;
}

} // namespace

TEST_CASE("Multiband: what nothing compresses comes out at its level, at every frequency",
          "[audio][effects][multiband]") {
    // The bands add up to two allpasses: flat, whatever the frequency, with
    // three bands or two.
    for (const bool three : {true, false}) {
        const std::vector<Effect> effects{untouched(three)};
        for (const double frequency :
             {20.0, 60.0, 150.0, 400.0, 1000.0, 2500.0, 6000.0, 12000.0, 19000.0}) {
            INFO(frequency << " Hz, " << (three ? "three" : "two") << " bands");
            CHECK_THAT(through(effects, frequency, 0.25), WithinAbs(0.0, 0.01));
        }
    }
}

TEST_CASE("Multiband: a band compresses its own frequencies alone, and says how much",
          "[audio][effects][multiband]") {
    const std::vector<Effect> lows{onlyBand(0)};
    // A loud bass, 24 dB over the low band's threshold, is brought down...
    CHECK(through(lows, 60.0, 0.5) < -10.0);
    // ... a loud high sine is not.
    CHECK_THAT(through(lows, 5000.0, 0.5), WithinAbs(0.0, 0.05));

    EffectChain chain(lows, kRate);
    std::vector<float> left = sine(60.0, 9600);
    std::vector<float> right = sine(60.0, 9600);
    chain.process(left, right);
    CHECK(chain.bands(0) == 3);
    CHECK(chain.bandReduction(0, 0) > 10.0f);
    CHECK(chain.bandReduction(0, 1) == 0.0f);
    CHECK(chain.bandReduction(0, 2) == 0.0f);
    CHECK(chain.gainReduction(0) == chain.bandReduction(0, 0));

    // The highs, alone.
    const std::vector<Effect> highs{onlyBand(2)};
    CHECK(through(highs, 8000.0, 0.5) < -10.0);
    CHECK_THAT(through(highs, 60.0, 0.5), WithinAbs(0.0, 0.05));
}

TEST_CASE("Multiband: depth takes off its share of what each band's curve asks for",
          "[audio][effects][multiband]") {
    std::vector<float> reductions;
    for (const double depth : {100.0, 50.0, 25.0}) {
        const std::vector<Effect> effects{onlyBand(1, depth)};
        EffectChain chain(effects, kRate);
        std::vector<float> left = sine(800.0, 9600);
        std::vector<float> right = sine(800.0, 9600, 0.4);
        chain.process(left, right);
        reductions.push_back(chain.bandReduction(0, 1));
    }
    REQUIRE(reductions[0] > 10.0f);
    CHECK_THAT(reductions[1], WithinRel(reductions[0] / 2.0f, 1e-5f));
    CHECK_THAT(reductions[2], WithinRel(reductions[0] / 4.0f, 1e-5f));

    // No depth: nothing to do, and the chain skips it.
    Effect none = onlyBand(1, 0.0);
    CHECK_FALSE(ghostnote::core::changesSound(none));
}

TEST_CASE("Multiband: each band's gain, after it", "[audio][effects][multiband]") {
    Effect effect = onlyBand(0);
    effect.values[P::kLowRatio] = 1.0; // nothing compressed
    effect.values[P::kLowGain] = 6.0;
    effect.values[P::kHighGain] = -12.0;
    REQUIRE(ghostnote::core::changesSound(effect));
    const std::vector<Effect> effects{effect};
    CHECK_THAT(through(effects, 30.0, 0.1), WithinAbs(6.0, 0.02));
    CHECK_THAT(through(effects, 700.0, 0.1), WithinAbs(0.0, 0.1));
    CHECK_THAT(through(effects, 12000.0, 0.1), WithinAbs(-12.0, 0.05));
}

TEST_CASE("Multiband: with two bands the middle band takes everything above the lows",
          "[audio][effects][multiband]") {
    Effect effect = onlyBand(2); // the high band's own settings are not heard
    effect.values[P::kBands] = 0.0;
    effect.values[P::kHighGain] = 12.0;
    std::vector<Effect> effects{effect};
    CHECK_THAT(through(effects, 8000.0, 0.5), WithinAbs(0.0, 0.05));
    effects[0] = onlyBand(1);
    effects[0].values[P::kBands] = 0.0;
    CHECK(through(effects, 8000.0, 0.5) < -10.0);
    EffectChain chain(effects, kRate);
    std::vector<float> left = sine(8000.0, 4800);
    std::vector<float> right = sine(8000.0, 4800);
    chain.process(left, right);
    CHECK(chain.bands(0) == 2);
}

TEST_CASE("Multiband: a mono sound is compressed as a stereo one's side",
          "[audio][effects][multiband]") {
    const std::vector<Effect> effects{onlyBand(0)};
    EffectChain chain(effects, kRate);
    std::vector<float> mono = sine(60.0, 24000);
    const std::vector<float> was = mono;
    chain.process(mono, {});
    const auto last = std::span<const float>(mono).last(4800);
    const auto wasLast = std::span<const float>(was).last(4800);
    CHECK(10.0 * std::log10(energy(last) / energy(wasLast)) < -10.0);
}

TEST_CASE("Multiband: crossovers, bands and depth change during the song without a click",
          "[audio][effects][multiband]") {
    // The low crossover from 100 Hz up to 800 Hz over the first second, the
    // depth down to a quarter, and two bands from the second half on, in
    // blocks of any size: the same frames, gliding on the grid (ADR-0342).
    std::vector<Effect> effects{onlyBand(0)};
    effects[0].values[P::kMidThreshold] = -20.0;
    effects[0].values[P::kMidRatio] = 3.0;
    effects[0].changes = {
        {.measure = 0, .offset = {}, .parameter = P::kBands, .value = 1.0, .gradual = false},
        {.measure = 0,
         .offset = {},
         .parameter = P::kLowCrossover,
         .value = 100.0,
         .gradual = true},
        {.measure = 0, .offset = {}, .parameter = P::kDepth, .value = 100.0, .gradual = true}};
    const std::vector<EffectLane> lanes{
        {.effect = 0,
         .parameter = P::kLowCrossover,
         .points = {{.time = 0.0, .value = 100.0, .gradual = true},
                    {.time = 1.0, .value = 800.0, .gradual = false}}},
        {.effect = 0,
         .parameter = P::kDepth,
         .points = {{.time = 0.0, .value = 100.0, .gradual = true},
                    {.time = 1.2, .value = 25.0, .gradual = false}}},
        {.effect = 0,
         .parameter = P::kBands,
         .points = {{.time = 0.0, .value = 1.0, .gradual = false},
                    {.time = 0.75, .value = 0.0, .gradual = false}}}};
    constexpr std::size_t kN = 72000;
    std::vector<float> wave = sine(90.0, kN, 0.4);
    const std::vector<float> high = sine(3000.0, kN, 0.2, 1.0);
    for (std::size_t i = 0; i < kN; ++i) {
        wave[i] += high[i];
    }
    const std::vector<float> other = sine(90.0, kN, 0.3, 0.5);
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
    // The input moves at most 0.4 * 2 pi 90 / 48000 + 0.2 * 2 pi 3000 / 48000
    // a frame, about 0.083: nothing jumps beyond what it lets through.
    CHECK(largestStep(wholeLeft, wholeRight) < 0.1f);
    CHECK(whole.bands(0) == 2);
}

TEST_CASE("Multiband: turned on and off over a sound, it crosses in and out without a jump",
          "[audio][effects][multiband]") {
    // Neutral, it leaves the frames as they came; at work, its crossovers turn
    // their phase: at any frequency, wherever in the wave it goes in or out.
    // Alone in its chain, or with a gain before it that keeps the chain awake.
    Effect neutral = untouched();
    neutral.values[P::kDepth] = 0.0;
    Effect gained = neutral;
    gained.values[P::kLowGain] = 1.0;
    Effect unmixed = gained;
    unmixed.values[P::kMix] = 0.0;
    Effect gain = Effect::of(EffectKind::Utility);
    gain.values[ghostnote::core::UtilityParameter::kGain] = -1.0;
    constexpr std::size_t kBefore = 9600;
    constexpr double kAmplitude = 0.25;
    for (const bool alone : {true, false}) {
        const auto chained = [&](const Effect& effect) {
            return alone ? std::vector{effect} : std::vector{gain, effect};
        };
        for (const Effect& off : {neutral, unmixed}) {
            for (const double frequency : {80.0, 120.0, 330.0, 1000.0, 3000.0}) {
                for (int phase = 0; phase < 8; ++phase) {
                    CAPTURE(alone, off.values[P::kMix], frequency, phase);
                    std::vector<float> left =
                        sine(frequency, 4 * kBefore, kAmplitude, phase * std::numbers::pi / 4.0);
                    std::vector<float> right = left;
                    const std::vector<float> in = left;
                    EffectChain chain(chained(off), kRate);
                    const auto play = [&](std::size_t from, std::size_t n) {
                        chain.process(std::span(left).subspan(from, n),
                                      std::span(right).subspan(from, n));
                    };
                    play(0, kBefore);
                    REQUIRE(chain.update(chained(gained)));
                    play(kBefore, kBefore);
                    REQUIRE(chain.update(chained(off)));
                    play(2 * kBefore, kBefore);
                    play(3 * kBefore, kBefore);
                    const double steepest = kAmplitude * 2.0 * std::numbers::pi * frequency / kRate;
                    CHECK(static_cast<double>(largestStep(left, right)) < (1.2 * steepest) + 0.005);
                    if (alone) {
                        // Off, bit for bit as it came, once it has crossed out.
                        CHECK(std::equal(left.begin(), left.begin() + kBefore, in.begin()));
                        CHECK(std::equal(left.end() - 4800, left.end(), in.end() - 4800));
                    }
                }
            }
        }
    }
}

TEST_CASE("Multiband: it rings out and lets go, then the chain sleeps",
          "[audio][effects][multiband]") {
    const std::vector<Effect> effects{onlyBand(0)};
    EffectChain chain(effects, kRate);
    std::vector<float> left = sine(60.0, 4800);
    std::vector<float> right = sine(60.0, 4800);
    chain.process(left, right);
    CHECK(chain.awake());
    // Its tail: the 50 ms release falling from 60 dB to 0.01 dB, about 0.43
    // s, and the 150 Hz crossover's ringing, 0.02 s.
    std::vector<float> silenceLeft(24000, 0.0f);
    std::vector<float> silenceRight(24000, 0.0f);
    chain.process(silenceLeft, silenceRight);
    CHECK_FALSE(chain.awake());
    CHECK(std::abs(silenceLeft[50]) > 1e-4f);
    CHECK(silenceLeft.back() == 0.0f);
}
