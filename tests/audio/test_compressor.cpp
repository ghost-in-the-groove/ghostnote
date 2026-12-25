// SPDX-License-Identifier: AGPL-3.0-or-later
// The compressor (ADR-0343): its static curve against the analytic transfer
// function (Giannoulis, Massberg and Reiss, 2012), its attack and release
// time constants measured from step responses, a limiter at a ratio of
// infinity, mix, stereo link, the side-chain high-pass, a release that
// follows the music, hold, lookahead and oversampling with their latency,
// characters that differ, the gain reduction it reports, and its output
// whatever the blocks.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/core/compressor_curve.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <initializer_list>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <utility>
#include <vector>

using ghostnote::audio::EffectChain;
using ghostnote::core::CompressorCharacter;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using P = ghostnote::core::CompressorParameter;

namespace {

constexpr double kRate = 48000.0;
constexpr double kInfinity = std::numeric_limits<double>::infinity();

// A compressor with `values` set by their places, the rest at their
// defaults.
Effect compressor(std::initializer_list<std::pair<std::size_t, double>> values) {
    Effect effect = Effect::of(EffectKind::Compressor);
    for (const auto& [p, value] : values) {
        effect.values[p] = value;
    }
    return effect;
}

double toDb(double gain) {
    return 20.0 * std::log10(gain);
}

double fromDb(double db) {
    return std::pow(10.0, db / 20.0);
}

// What the static curve takes off a level `x` dB, threshold `t`, ratio `r`
// and knee `w` (Giannoulis, Massberg and Reiss, 2012, the soft knee), at most
// `range`.
double analyticReduction(double x, double t, double r, double w, double range = 60.0) {
    const double slope = 1.0 / r; // 0 at a ratio of infinity
    double y = x;
    if (2.0 * (x - t) > w) {
        y = t + ((x - t) * slope);
    } else if (2.0 * std::abs(x - t) <= w && w > 0.0) {
        const double over = x - t + (w / 2.0);
        y = x + ((slope - 1.0) * over * over / (2.0 * w));
    }
    return std::min(x - y, range);
}

// Runs `chain` over `left` and `right` (empty for mono) in blocks of
// `block` frames.
void run(EffectChain& chain, std::span<float> left, std::span<float> right,
         std::size_t block = 512) {
    for (std::size_t at = 0; at < left.size(); at += block) {
        const std::size_t n = std::min(block, left.size() - at);
        chain.process(left.subspan(at, n), right.empty() ? right : right.subspan(at, n));
    }
}

// A level that stands still: every frame of the same size, its sign
// alternating, as the curve sees a steady level.
std::vector<float> steady(double levelDb, std::size_t frames) {
    std::vector<float> out(frames);
    const auto a = static_cast<float>(fromDb(levelDb));
    for (std::size_t i = 0; i < frames; ++i) {
        out[i] = i % 2 == 0 ? a : -a;
    }
    return out;
}

// The gain in dB `effect` gives a steady level of `levelDb` once settled,
// on both sides of a stereo pair.
double settledGainDb(const Effect& effect, double levelDb) {
    const std::vector<Effect> effects{effect};
    EffectChain chain(effects, kRate);
    std::vector<float> left = steady(levelDb, 24000);
    std::vector<float> right = left;
    run(chain, left, right);
    return toDb(std::abs(static_cast<double>(left.back())) / fromDb(levelDb));
}

// The gain reduction in dB of each frame of `effect` over `levels`, one a
// frame, on a mono steady signal.
std::vector<double> reductions(const Effect& effect, std::span<const double> levels,
                               double rate = kRate) {
    const std::vector<Effect> effects{effect};
    EffectChain chain(effects, rate);
    std::vector<float> frames(levels.size());
    for (std::size_t i = 0; i < levels.size(); ++i) {
        frames[i] = static_cast<float>(fromDb(levels[i]) * (i % 2 == 0 ? 1.0 : -1.0));
    }
    std::vector<float> out = frames;
    run(chain, out, {});
    std::vector<double> r(levels.size());
    for (std::size_t i = 0; i < levels.size(); ++i) {
        r[i] = -toDb(static_cast<double>(out[i]) / static_cast<double>(frames[i]));
    }
    return r;
}

// `first` frames at `low` dB, then `second` at `high`, then `third` at `low`.
std::vector<double> steps(double low, double high, std::size_t first, std::size_t second,
                          std::size_t third) {
    std::vector<double> levels(first, low);
    levels.insert(levels.end(), second, high);
    levels.insert(levels.end(), third, low);
    return levels;
}

// The frames from `from` until the reduction first comes within 1/e of
// `target` from where it stood at `from - 1`: a one-pole's time constant.
std::size_t timeConstantFrames(std::span<const double> r, std::size_t from, double target) {
    const double start = from > 0 ? r[from - 1] : 0.0;
    const double mark = target + ((start - target) / std::numbers::e);
    for (std::size_t i = from; i < r.size(); ++i) {
        const bool rising = target > start;
        if (rising ? r[i] >= mark : r[i] <= mark) {
            return i - from + 1;
        }
    }
    return r.size();
}

// Pseudo-random noise in [-amplitude, amplitude] (a fixed linear
// congruential sequence, the same on every system).
std::vector<float> noise(std::size_t frames, double amplitude, std::uint32_t seed = 1) {
    std::vector<float> out(frames);
    std::uint32_t state = seed;
    for (float& sample : out) {
        state = (state * 1664525U) + 1013904223U;
        const double unit = (static_cast<double>(state >> 8) / 8388608.0) - 1.0;
        sample = static_cast<float>(unit * amplitude);
    }
    return out;
}

// The power of `frames` at `frequency`, from a Goertzel filter over all of
// them, as the amplitude of a sine there.
double amplitudeAt(std::span<const float> frames, double frequency, double rate) {
    const double w = 2.0 * std::numbers::pi * frequency / rate;
    const double c = 2.0 * std::cos(w);
    double s1 = 0.0;
    double s2 = 0.0;
    for (const float x : frames) {
        const double s = static_cast<double>(x) + (c * s1) - s2;
        s2 = s1;
        s1 = s;
    }
    const double power = (s1 * s1) + (s2 * s2) - (c * s1 * s2);
    return 2.0 * std::sqrt(power) / static_cast<double>(frames.size());
}

std::vector<float> sine(std::size_t frames, double frequency, double amplitude, double rate) {
    std::vector<float> out(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        out[i] = static_cast<float>(amplitude * std::sin(2.0 * std::numbers::pi * frequency *
                                                         static_cast<double>(i) / rate));
    }
    return out;
}

} // namespace

TEST_CASE("Compressor: its static curve is the analytic transfer function, knee included",
          "[audio][effects][compressor]") {
    const double knee = GENERATE(0.0, 6.0, 12.0);
    const double ratio = GENERATE(1.5, 4.0, 10.0, kInfinity);
    const double threshold = -20.0;
    const Effect effect = compressor({{P::kThreshold, threshold},
                                      {P::kRatio, ratio},
                                      {P::kKnee, knee},
                                      {P::kAttack, 1.0},
                                      {P::kRelease, 20.0}});
    double worst = 0.0;
    // Every dB from -50 to 0, and through the knee every tenth of a dB.
    std::vector<double> levels;
    for (int x = -50; x <= 0; ++x) {
        levels.push_back(x);
    }
    for (int x = -80; x <= 80; ++x) {
        levels.push_back(threshold + (x / 10.0));
    }
    for (const double x : levels) {
        const double expected = -analyticReduction(x, threshold, ratio, knee);
        worst = std::max(worst, std::abs(settledGainDb(effect, x) - expected));
    }
    INFO(std::format("knee {} dB, ratio {}: worst {} dB", knee, ratio, worst));
    CHECK(worst < 1e-5);
}

TEST_CASE("Compressor: the knee is a parabola joining the two lines with their slopes",
          "[audio][effects][compressor]") {
    const Effect effect =
        compressor({{P::kThreshold, -24.0}, {P::kRatio, 4.0}, {P::kKnee, 12.0}, {P::kAttack, 1.0}});
    const auto outDb = [&](double x) {
        return x + settledGainDb(effect, x);
    };
    const double h = 0.05;
    // Below the knee one to one, above it one to four, through it between.
    CHECK(std::abs(((outDb(-30.0) - outDb(-30.0 - h)) / h) - 1.0) < 0.01);
    CHECK(std::abs(((outDb(-18.0 + h) - outDb(-18.0)) / h) - 0.25) < 0.01);
    CHECK(std::abs(((outDb(-24.0 + h) - outDb(-24.0 - h)) / (2.0 * h)) - 0.625) < 0.01);
    // At the threshold it takes off (1 - 1/R) W / 8.
    CHECK(std::abs(-settledGainDb(effect, -24.0) - (0.75 * 12.0 / 8.0)) < 0.001);
}

TEST_CASE("Compressor: range, makeup and the auto makeup's estimate",
          "[audio][effects][compressor]") {
    // It never takes off more than its range.
    const Effect ranged = compressor(
        {{P::kThreshold, -40.0}, {P::kRatio, kInfinity}, {P::kKnee, 0.0}, {P::kRange, 9.0}});
    CHECK(std::abs(settledGainDb(ranged, -10.0) + 9.0) < 0.001);
    CHECK(std::abs(settledGainDb(ranged, -38.0) + 2.0) < 0.001);
    CHECK(std::abs(settledGainDb(ranged, -35.0) + 5.0) < 0.001);
    // A makeup lifts everything.
    const Effect lifted = compressor({{P::kThreshold, -20.0}, {P::kKnee, 0.0}, {P::kMakeup, 6.0}});
    CHECK(std::abs(settledGainDb(lifted, -40.0) - 6.0) < 0.001);
    CHECK(std::abs(settledGainDb(lifted, -4.0) - (6.0 - 12.0)) < 0.001);
    // The estimate: half what the curve takes off a full-scale level, here
    // (0 - -20) (1 - 1/4) / 2 = 7.5 dB, on top of the makeup set.
    const Effect estimated = compressor(
        {{P::kThreshold, -20.0}, {P::kKnee, 0.0}, {P::kAutoMakeup, 1.0}, {P::kMakeup, 1.0}});
    CHECK(std::abs(settledGainDb(estimated, -40.0) - 8.5) < 0.001);
}

TEST_CASE("Compressor: attack and release are the time constants of its step responses",
          "[audio][effects][compressor]") {
    const double attack = GENERATE(0.5, 5.0, 30.0);
    const double release = GENERATE(20.0, 150.0, 800.0);
    const double rate = GENERATE(44100.0, 48000.0);
    const Effect effect = compressor({{P::kThreshold, -30.0},
                                      {P::kRatio, 4.0},
                                      {P::kKnee, 0.0},
                                      {P::kAttack, attack},
                                      {P::kRelease, release}});
    const auto frames = [&](double ms) {
        return static_cast<std::size_t>(ms * rate / 1000.0);
    };
    // From -50 dB (nothing off) to -10 dB (15 dB off) and back.
    const std::size_t first = 1000;
    const std::size_t second = frames((attack * 12.0) + 50.0);
    const std::vector<double> levels =
        steps(-50.0, -10.0, first, second, frames(release * 12.0) + 100);
    const std::vector<double> r = reductions(effect, levels, rate);
    CHECK(std::abs(r[first + second - 1] - 15.0) < 0.001);
    const double measuredAttack =
        static_cast<double>(timeConstantFrames(r, first, 15.0)) * 1000.0 / rate;
    const double measuredRelease =
        static_cast<double>(timeConstantFrames(r, first + second, 0.0)) * 1000.0 / rate;
    INFO(std::format("attack {} ms measured {} ms, release {} ms measured {} ms", attack,
                     measuredAttack, release, measuredRelease));
    // Within one frame.
    CHECK(std::abs(measuredAttack - attack) <= 1.001 * 1000.0 / rate);
    CHECK(std::abs(measuredRelease - release) <= 1.001 * 1000.0 / rate);
}

TEST_CASE("Compressor: at a ratio of infinity with no attack it is a limiter",
          "[audio][effects][compressor]") {
    const Effect limiter = compressor({{P::kThreshold, -12.0},
                                       {P::kRatio, kInfinity},
                                       {P::kKnee, 0.0},
                                       {P::kAttack, 0.0},
                                       {P::kRelease, 50.0}});
    const std::vector<Effect> effects{limiter};
    EffectChain chain(effects, kRate);
    std::vector<float> left = noise(48000, 1.0, 7);
    std::vector<float> right = noise(48000, 0.9, 11);
    run(chain, left, right);
    const double ceiling = fromDb(-12.0);
    float peak = 0.0f;
    for (std::size_t i = 0; i < left.size(); ++i) {
        peak = std::max({peak, std::abs(left[i]), std::abs(right[i])});
    }
    INFO(std::format("peak {} dB", toDb(static_cast<double>(peak))));
    CHECK(static_cast<double>(peak) <= ceiling * 1.00001);
    CHECK(static_cast<double>(peak) >= ceiling * 0.999);

    // With a short attack, a steady level settles on the ceiling.
    const Effect quick = compressor(
        {{P::kThreshold, -12.0}, {P::kRatio, kInfinity}, {P::kKnee, 0.0}, {P::kAttack, 0.1}});
    CHECK(std::abs(settledGainDb(quick, -2.0) + 10.0) < 0.001);
    CHECK(std::abs(settledGainDb(quick, -20.0)) < 0.001);
}

TEST_CASE("Compressor: mix 0 is the dry sound bit for bit, mix between blends",
          "[audio][effects][compressor]") {
    const std::vector<float> dry = noise(20000, 0.8, 3);
    const auto through = [&](double mix) {
        const std::vector<Effect> effects{
            compressor({{P::kThreshold, -30.0}, {P::kRatio, 8.0}, {P::kMix, mix}})};
        EffectChain chain(effects, kRate);
        std::vector<float> out = dry;
        run(chain, out, {});
        return out;
    };
    const std::vector<float> none = through(0.0);
    CHECK(std::memcmp(none.data(), dry.data(), dry.size() * sizeof(float)) == 0);
    const std::vector<float> wet = through(100.0);
    const std::vector<float> half = through(50.0);
    double worst = 0.0;
    for (std::size_t i = 0; i < dry.size(); ++i) {
        const double blend =
            (0.5 * static_cast<double>(dry[i])) + (0.5 * static_cast<double>(wet[i]));
        worst = std::max(worst, std::abs(static_cast<double>(half[i]) - blend));
    }
    CHECK(worst < 1e-6);
    CHECK(std::memcmp(wet.data(), dry.data(), dry.size() * sizeof(float)) != 0);
}

TEST_CASE("Compressor: unity settings are skipped, the frames left as they are",
          "[audio][effects][compressor]") {
    const std::vector<float> dry = noise(4096, 0.9, 5);
    for (const Effect& effect : {compressor({{P::kRatio, 1.0}}), compressor({{P::kRange, 0.0}}),
                                 compressor({{P::kRatio, 1.0}, {P::kLookahead, 5.0}})}) {
        const std::vector<Effect> effects{effect};
        EffectChain chain(effects, kRate);
        std::vector<float> out = dry;
        run(chain, out, {});
        CHECK(std::memcmp(out.data(), dry.data(), dry.size() * sizeof(float)) == 0);
        CHECK_FALSE(chain.awake());
        CHECK(chain.latency() == 0);
    }
}

TEST_CASE("Compressor: stereo link gives both sides the louder side's reduction",
          "[audio][effects][compressor]") {
    const auto sides = [](double link) {
        const std::vector<Effect> effects{compressor({{P::kThreshold, -30.0},
                                                      {P::kRatio, 4.0},
                                                      {P::kKnee, 0.0},
                                                      {P::kAttack, 1.0},
                                                      {P::kLink, link}})};
        EffectChain chain(effects, kRate);
        std::vector<float> left = steady(-10.0, 9600);  // 15 dB off on its own
        std::vector<float> right = steady(-40.0, 9600); // nothing off on its own
        run(chain, left, right);
        return std::pair{toDb(std::abs(static_cast<double>(left.back())) / fromDb(-10.0)),
                         toDb(std::abs(static_cast<double>(right.back())) / fromDb(-40.0))};
    };
    const auto [linkedLeft, linkedRight] = sides(100.0);
    CHECK(std::abs(linkedLeft + 15.0) < 0.001);
    CHECK(std::abs(linkedRight + 15.0) < 0.001);
    const auto [apartLeft, apartRight] = sides(0.0);
    CHECK(std::abs(apartLeft + 15.0) < 0.001);
    CHECK(std::abs(apartRight) < 0.0001);
    const auto [halfLeft, halfRight] = sides(50.0);
    CHECK(std::abs(halfLeft + 15.0) < 0.001);
    CHECK(std::abs(halfRight + 7.5) < 0.001);
}

TEST_CASE("Compressor: a link that drops keeps the reduction on both sides",
          "[audio][effects][compressor]") {
    std::vector<Effect> effects{
        compressor({{P::kThreshold, -40.0}, {P::kRatio, 20.0}, {P::kAttack, 50.0}})};
    EffectChain chain(effects, kRate);
    std::vector<float> left = steady(-10.0, 48000);
    std::vector<float> right = left;
    run(chain, left, right);
    const double settled = std::abs(static_cast<double>(left.back()));
    // The right side goes on from what was taken off while linked.
    effects[0].values[P::kLink] = 50.0;
    REQUIRE(chain.update(effects));
    left = steady(-10.0, 4800);
    right = left;
    run(chain, left, right);
    for (const std::vector<float>* side : {&left, &right}) {
        double most = 0.0;
        for (const float x : *side) {
            most = std::max(most, std::abs(static_cast<double>(x)));
        }
        CHECK(std::abs(toDb(most / settled)) < 0.01);
    }
}

TEST_CASE("Compressor: the side-chain high-pass keeps the lows from driving it",
          "[audio][effects][compressor]") {
    const auto reductionOf = [](double frequency, double highPass) {
        const std::vector<Effect> effects{compressor({{P::kThreshold, -30.0},
                                                      {P::kRatio, 4.0},
                                                      {P::kKnee, 0.0},
                                                      {P::kAttack, 1.0},
                                                      {P::kRelease, 400.0},
                                                      {P::kSidechainHp, highPass}})};
        EffectChain chain(effects, kRate);
        std::vector<float> frames = sine(48000, frequency, 0.5, kRate);
        run(chain, frames, {});
        return static_cast<double>(chain.gainReduction(0));
    };
    const double lowAlone = reductionOf(40.0, 0.0);
    const double lowFiltered = reductionOf(40.0, 300.0);
    const double highAlone = reductionOf(2997.0, 0.0);
    const double highFiltered = reductionOf(2997.0, 300.0);
    INFO(std::format("40 Hz {} -> {} dB, 3 kHz {} -> {} dB", lowAlone, lowFiltered, highAlone,
                     highFiltered));
    CHECK(lowAlone > 15.0);
    CHECK(lowFiltered < 0.5);
    CHECK(std::abs(highAlone - highFiltered) < 0.1);
}

TEST_CASE("Compressor: the release follows the music when asked", "[audio][effects][compressor]") {
    // How long the reduction takes to fall to 1/e after a burst of `burst`
    // frames at -10 dB.
    const auto releaseAfter = [](double follows, std::size_t burst) {
        const Effect effect = compressor({{P::kThreshold, -30.0},
                                          {P::kRatio, 4.0},
                                          {P::kKnee, 0.0},
                                          {P::kAttack, 2.0},
                                          {P::kRelease, 50.0},
                                          {P::kAutoRelease, follows}});
        const std::vector<double> levels = steps(-60.0, -10.0, 100, burst, 96000);
        const std::vector<double> r = reductions(effect, levels);
        return timeConstantFrames(r, 100 + burst, 0.0);
    };
    const std::size_t shortBurst = 2400; // 50 ms
    const std::size_t longBurst = 96000; // 2 s
    CHECK(releaseAfter(0.0, shortBurst) == releaseAfter(0.0, longBurst));
    const std::size_t quick = releaseAfter(100.0, shortBurst);
    const std::size_t slow = releaseAfter(100.0, longBurst);
    INFO(std::format("after 50 ms: {} frames, after 2 s: {} frames", quick, slow));
    CHECK(slow > 3 * quick);
    // A short hit still lets go about as fast as the release set.
    CHECK(quick < 2 * 2400);
}

TEST_CASE("Compressor: hold keeps the reduction before it releases",
          "[audio][effects][compressor]") {
    const Effect effect = compressor({{P::kThreshold, -30.0},
                                      {P::kRatio, 4.0},
                                      {P::kKnee, 0.0},
                                      {P::kAttack, 1.0},
                                      {P::kRelease, 40.0},
                                      {P::kHold, 25.0}});
    const std::vector<double> levels = steps(-60.0, -10.0, 100, 4800, 9600);
    const std::vector<double> r = reductions(effect, levels);
    // 25 ms of hold, then 40 ms to 1/e: 65 ms from the end of the burst.
    const std::size_t measured = timeConstantFrames(r, 4900, 0.0);
    CHECK(std::abs(static_cast<double>(measured) - (0.065 * kRate)) <= 2.0);
    CHECK(std::abs(r[4900 + 1000] - 15.0) < 0.001); // still held at 21 ms
}

TEST_CASE("Compressor: lookahead and oversampling report their latency",
          "[audio][effects][compressor]") {
    // Below the threshold, the sound comes out as it went in, that late.
    const auto lagOf = [](const Effect& effect, std::int64_t& latency) {
        const std::vector<Effect> effects{effect};
        EffectChain chain(effects, kRate);
        const std::vector<float> in = sine(9600, 997.0, 0.01, kRate);
        std::vector<float> out = in;
        run(chain, out, {});
        latency = chain.latency();
        // The lag whose difference is the least.
        double best = 1e9;
        std::int64_t lag = -1;
        for (std::int64_t d = 0; d < 200; ++d) {
            double error = 0.0;
            for (std::size_t i = 1000; i < 9000; ++i) {
                const double e = static_cast<double>(out[i]) -
                                 static_cast<double>(in[i - static_cast<std::size_t>(d)]);
                error = std::max(error, std::abs(e));
            }
            if (error < best) {
                best = error;
                lag = d;
            }
        }
        return std::pair{lag, best / 0.01};
    };
    std::int64_t latency = -1;
    const auto [plainLag, plainError] = lagOf(compressor({{P::kThreshold, -20.0}}), latency);
    CHECK(plainLag == 0);
    CHECK(latency == 0);
    CHECK(plainError == 0.0);
    const auto [aheadLag, aheadError] =
        lagOf(compressor({{P::kThreshold, -20.0}, {P::kLookahead, 2.5}}), latency);
    CHECK(aheadLag == 120);
    CHECK(latency == 120);
    CHECK(aheadError == 0.0);
    const auto [overLag, overError] =
        lagOf(compressor({{P::kThreshold, -20.0}, {P::kOversample, 1.0}}), latency);
    CHECK(overLag == latency);
    CHECK(latency > 0);
    CHECK(latency < 48); // under a millisecond
    INFO(std::format("oversampled: latency {} frames, error {}", latency, overError));
    CHECK(overError < 1e-4);
    const auto [bothLag, bothError] = lagOf(
        compressor({{P::kThreshold, -20.0}, {P::kOversample, 1.0}, {P::kLookahead, 1.0}}), latency);
    CHECK(bothLag == latency);
    CHECK(bothError < 0.001);

    // With lookahead, a loud step is already turned down when it comes out.
    const Effect ahead = compressor({{P::kThreshold, -30.0},
                                     {P::kRatio, 4.0},
                                     {P::kKnee, 0.0},
                                     {P::kAttack, 0.5},
                                     {P::kLookahead, 2.5}});
    const std::vector<double> r = reductions(ahead, steps(-50.0, -10.0, 1000, 2000, 0));
    CHECK(r[1000 + 120] > 14.0);
}

TEST_CASE("Compressor: oversampled, the gain's fast moves fold back far less",
          "[audio][effects][compressor]") {
    const double rate = 44100.0;
    // A 15 kHz sine through a fast limiter: the gain moves at 30 kHz, which
    // puts sounds at 45 kHz, folded at 44.1 kHz to 900 Hz.
    const auto folded = [&](bool oversample) {
        const std::vector<Effect> effects{compressor({{P::kThreshold, -30.0},
                                                      {P::kRatio, kInfinity},
                                                      {P::kKnee, 0.0},
                                                      {P::kAttack, 0.05},
                                                      {P::kRelease, 5.0},
                                                      {P::kOversample, oversample ? 1.0 : 0.0}})};
        EffectChain chain(effects, rate);
        std::vector<float> frames = sine(44100, 15000.0, 0.5, rate);
        run(chain, frames, {});
        const std::span<const float> settled = std::span<const float>(frames).subspan(4410);
        return toDb(amplitudeAt(settled, 900.0, rate) / amplitudeAt(settled, 15000.0, rate));
    };
    const double plain = folded(false);
    const double over = folded(true);
    INFO(std::format("folded at 900 Hz: {} dB plain, {} dB oversampled", plain, over));
    CHECK(over < plain - 40.0);
    CHECK(over < -90.0);
}

TEST_CASE("Compressor: each character has its own curve and timing",
          "[audio][effects][compressor]") {
    const auto with = [](CompressorCharacter character) {
        return compressor({{P::kThreshold, -30.0},
                           {P::kRatio, 4.0},
                           {P::kKnee, 6.0},
                           {P::kAttack, 5.0},
                           {P::kRelease, 100.0},
                           {P::kCharacter, static_cast<double>(character)}});
    };
    constexpr std::array kAll{CompressorCharacter::Clean, CompressorCharacter::Glue,
                              CompressorCharacter::Punch, CompressorCharacter::Opto};
    std::vector<double> atThreshold;
    std::vector<double> attacks;
    std::vector<double> releases;
    std::vector<std::vector<float>> drums;
    for (const CompressorCharacter character : kAll) {
        const Effect effect = with(character);
        atThreshold.push_back(-settledGainDb(effect, -30.0));
        const std::vector<double> r = reductions(effect, steps(-60.0, -10.0, 100, 24000, 48000));
        const double settled = r[100 + 24000 - 1];
        attacks.push_back(static_cast<double>(timeConstantFrames(r, 100, settled)));
        releases.push_back(static_cast<double>(timeConstantFrames(r, 24100, 0.0)));
        // Hits of noise that fall away, as a drum's.
        std::vector<float> drum = noise(48000, 0.9, 13);
        for (std::size_t i = 0; i < drum.size(); ++i) {
            drum[i] *= static_cast<float>(std::exp(-static_cast<double>(i % 6000) / 900.0));
        }
        const std::vector<Effect> effects{effect};
        EffectChain chain(effects, kRate);
        run(chain, drum, {});
        drums.push_back(std::move(drum));
    }
    for (std::size_t a = 0; a < kAll.size(); ++a) {
        INFO(std::format("{}: {} dB at the threshold, attack {} frames, release {} frames",
                         static_cast<int>(kAll[a]), atThreshold[a], attacks[a], releases[a]));
        if (a > 0) {
            // Each changes the curve and the timing of the clean one.
            CHECK(std::abs(atThreshold[a] - atThreshold[0]) > 0.2);
            CHECK((std::abs(attacks[a] - attacks[0]) > 0.2 * attacks[0] ||
                   std::abs(releases[a] - releases[0]) > 0.2 * releases[0]));
        }
        for (std::size_t b = a + 1; b < kAll.size(); ++b) {
            // And none sounds like another: what tells two apart is at
            // least -25 dB of what they play.
            double difference = 0.0;
            double level = 0.0;
            for (std::size_t i = 0; i < drums[a].size(); ++i) {
                const double d =
                    static_cast<double>(drums[a][i]) - static_cast<double>(drums[b][i]);
                difference += d * d;
                level += static_cast<double>(drums[a][i]) * static_cast<double>(drums[a][i]);
            }
            INFO(std::format("{} against {}: {} dB", static_cast<int>(kAll[a]),
                             static_cast<int>(kAll[b]), 10.0 * std::log10(difference / level)));
            CHECK(10.0 * std::log10(difference / level) > -25.0);
        }
    }
}

TEST_CASE("Compressor: it reports the most it took off in its last block",
          "[audio][effects][compressor]") {
    const std::vector<Effect> effects{
        Effect::of(EffectKind::Utility),
        compressor({{P::kThreshold, -30.0}, {P::kRatio, 4.0}, {P::kKnee, 0.0}, {P::kAttack, 1.0}})};
    EffectChain chain(effects, kRate);
    CHECK(chain.gainReduction(1) == 0.0f);
    std::vector<float> frames = steady(-10.0, 9600);
    run(chain, frames, {});
    CHECK(std::abs(static_cast<double>(chain.gainReduction(1)) - 15.0) < 0.001);
    CHECK(chain.gainReduction(0) == 0.0f);
    CHECK(chain.gainReduction(5) == 0.0f);
}

TEST_CASE("Compressor: silence in is silence out, and it sleeps once its tail has run",
          "[audio][effects][compressor]") {
    const std::vector<Effect> effects{compressor({{P::kRelease, 100.0},
                                                  {P::kLookahead, 3.0},
                                                  {P::kOversample, 1.0},
                                                  {P::kCharacter, 3.0},
                                                  {P::kAutoRelease, 100.0}})};
    EffectChain chain(effects, kRate);
    std::vector<float> silence(4800, 0.0f);
    run(chain, silence, silence);
    CHECK(std::ranges::all_of(silence, [](float x) { return x == 0.0f; }));
    CHECK_FALSE(chain.awake());
    std::vector<float> left = noise(4800, 0.9, 17);
    std::vector<float> right = noise(4800, 0.9, 19);
    run(chain, left, right);
    CHECK(chain.awake());
    // Its tail: the lookahead and the filters, and the release falling to
    // nothing; well under 20 s however slow the release in two stages.
    std::size_t blocks = 0;
    while (chain.awake() && blocks < 2000) {
        std::vector<float> quiet(480, 0.0f);
        std::vector<float> quietRight(480, 0.0f);
        chain.process(quiet, quietRight);
        ++blocks;
    }
    CHECK_FALSE(chain.awake());
    INFO(std::format("asleep after {} ms of silence", blocks * 10));
    CHECK(blocks < 2000);
}

TEST_CASE("Compressor: its output does not depend on how the frames are split into blocks",
          "[audio][effects][compressor]") {
    const auto character = static_cast<double>(GENERATE(0, 1, 2, 3));
    const Effect effect = compressor({{P::kThreshold, -24.0},
                                      {P::kRatio, 6.0},
                                      {P::kAttack, 3.0},
                                      {P::kRelease, 60.0},
                                      {P::kHold, 5.0},
                                      {P::kLookahead, 1.5},
                                      {P::kOversample, 1.0},
                                      {P::kSidechainHp, 120.0},
                                      {P::kAutoRelease, 50.0},
                                      {P::kAutoMakeup, 1.0},
                                      {P::kLink, 60.0},
                                      {P::kMix, 70.0},
                                      {P::kCharacter, character}});
    // Sound with silence between, so that it sleeps and wakes.
    std::vector<float> left = noise(30000, 0.8, 23);
    std::vector<float> right = noise(30000, 0.5, 29);
    for (std::size_t i = 8000; i < 20000; ++i) {
        left[i] = 0.0f;
        right[i] = 0.0f;
    }
    const auto split = [&](std::size_t block) {
        const std::vector<Effect> effects{effect};
        EffectChain chain(effects, kRate);
        std::vector<float> l = left;
        std::vector<float> r = right;
        run(chain, l, r, block);
        return std::pair{l, r};
    };
    const auto whole = split(30000);
    for (const std::size_t block : {1U, 37U, 512U}) {
        const auto pieces = split(block);
        CHECK(std::memcmp(whole.first.data(), pieces.first.data(), left.size() * sizeof(float)) ==
              0);
        CHECK(std::memcmp(whole.second.data(), pieces.second.data(),
                          right.size() * sizeof(float)) == 0);
    }
}

TEST_CASE("Compressor: a makeup moved while playing glides in dB, never in a jump",
          "[audio][effects][compressor]") {
    std::vector<Effect> effects{
        compressor({{P::kThreshold, -60.0}, {P::kRatio, 1.0}, {P::kMakeup, 1.0}})};
    EffectChain chain(effects, kRate);
    std::vector<float> before = steady(-20.0, 512);
    chain.process(before, {});
    effects[0].values[P::kMakeup] = 13.0;
    REQUIRE(chain.update(effects));
    std::vector<float> after = steady(-20.0, 512);
    chain.process(after, {});
    // It moves a step a frame, never more than 12 dB / 256 frames' worth.
    double largest = 0.0;
    double previous = std::abs(static_cast<double>(before.back()));
    for (const float x : after) {
        const double now = std::abs(static_cast<double>(x));
        largest = std::max(largest, std::abs(toDb(now / previous)));
        previous = now;
    }
    CHECK(largest < 0.1);
    CHECK(std::abs(toDb(std::abs(static_cast<double>(after.back())) / fromDb(-20.0)) - 13.0) <
          0.001);
}

// ADR-0412: a colour from the saturation's core, its drive linked to the
// threshold, before or after; the side chain heard.

namespace {

using ghostnote::core::ColourPlace;
using ghostnote::core::EffectColour;

// The amplitude of `effect`'s output at `harmonic` times 1 kHz, against its
// fundamental, in dB, for a 1 kHz sine of `amplitude`, over its last half
// second; and the most it took off in the last block.
struct Heard {
    double harmonicDb = 0.0;
    double reductionDb = 0.0;
    double levelDb = 0.0;      // the fundamental's, against the sine's
    double distortionDb = 0.0; // harmonics 2 to 10 together, against the fundamental
};

Heard heard(const Effect& effect, std::size_t harmonic, double amplitude = 0.5) {
    const std::vector<Effect> effects{effect};
    EffectChain chain(effects, kRate);
    std::vector<float> frames = sine(48000, 1000.0, amplitude, kRate);
    run(chain, frames, {});
    const std::span<const float> settled = std::span<const float>(frames).subspan(24000);
    const double fundamental = amplitudeAt(settled, 1000.0, kRate);
    double harmonics = 0.0;
    for (int h = 2; h <= 10; ++h) {
        const double a = amplitudeAt(settled, 1000.0 * h, kRate);
        harmonics += a * a;
    }
    return {.harmonicDb = toDb(amplitudeAt(settled, 1000.0 * static_cast<double>(harmonic), kRate) /
                               fundamental),
            .reductionDb = static_cast<double>(chain.gainReduction(0)),
            .levelDb = toDb(fundamental / amplitude),
            .distortionDb = toDb(std::sqrt(harmonics) / fundamental)};
}

double colourOf(EffectColour colour) {
    return static_cast<double>(colour);
}

} // namespace

TEST_CASE("Compressor: with no colour and nothing heard, it is as it was",
          "[audio][effects][compressor][colour]") {
    // The colour's drive, place and link do nothing while there is no colour.
    const Effect plain = compressor({{P::kThreshold, -30.0}, {P::kRatio, 4.0}, {P::kAttack, 2.0}});
    Effect moved = plain;
    moved.values[P::kColourDrive] = 20.0;
    moved.values[P::kColourPlace] = 1.0;
    moved.values[P::kColourLink] = 30.0;
    const auto out = [](const Effect& effect) {
        const std::vector<Effect> effects{effect};
        EffectChain chain(effects, kRate);
        std::vector<float> left = noise(9600, 0.8, 3);
        std::vector<float> right = noise(9600, 0.6, 5);
        run(chain, left, right);
        return std::pair{left, right};
    };
    CHECK(out(plain) == out(moved));
    // Unity settings with no colour are still skipped.
    Effect unity = compressor({{P::kRatio, 1.0}, {P::kColourDrive, 24.0}});
    CHECK_FALSE(ghostnote::core::changesSound(unity));
    unity.values[P::kColour] = colourOf(EffectColour::Tube);
    CHECK(ghostnote::core::changesSound(unity));
}

TEST_CASE("Compressor: its colour bends the sound in the saturation's style, its level kept",
          "[audio][effects][compressor][colour]") {
    // Taking nothing off (a ratio of 1), so that only the colour is heard.
    const auto with = [](EffectColour colour) {
        return compressor({{P::kRatio, 1.0},
                           {P::kColour, colourOf(colour)},
                           {P::kColourDrive, 18.0},
                           {P::kColourLink, 0.0}});
    };
    // A sine at the level the match is worked out for (ADR-0344).
    constexpr double kMatched = 0.25;
    const Heard none = heard(with(EffectColour::None), 2, kMatched);
    const Heard tube = heard(with(EffectColour::Tube), 2, kMatched);
    const Heard tube3 = heard(with(EffectColour::Tube), 3, kMatched);
    const Heard clip2 = heard(with(EffectColour::Clip), 2, kMatched);
    const Heard clip3 = heard(with(EffectColour::Clip), 3, kMatched);
    INFO(std::format(
        "none 2nd {} dB; tube 2nd {} 3rd {}, level {} dB; clip 2nd {} 3rd {}, level {} dB",
        none.harmonicDb, tube.harmonicDb, tube3.harmonicDb, tube.levelDb, clip2.harmonicDb,
        clip3.harmonicDb, clip3.levelDb));
    CHECK(none.harmonicDb < -120.0);
    // The tube's bias brings the second harmonic first; the clip is
    // symmetric, odd harmonics only.
    CHECK(tube.harmonicDb > -40.0);
    CHECK(tube.harmonicDb > tube3.harmonicDb);
    CHECK(clip2.harmonicDb < -80.0);
    CHECK(clip3.harmonicDb > -30.0);
    // Its level matched within a few dB (an estimate, ADR-0344).
    CHECK(std::abs(tube.levelDb) < 4.0);
    CHECK(std::abs(clip3.levelDb) < 4.0);
}

TEST_CASE("Compressor: the colour's drive follows the threshold, one move trading compression "
          "for saturation",
          "[audio][effects][compressor][colour]") {
    // Before the compression, so that the colour hears the same sine
    // whatever the threshold.
    const auto with = [](double threshold, double link) {
        return compressor({{P::kThreshold, threshold},
                           {P::kRatio, 4.0},
                           {P::kKnee, 0.0},
                           {P::kColour, colourOf(EffectColour::Tube)},
                           {P::kColourDrive, 6.0},
                           {P::kColourLink, link},
                           {P::kColourPlace, static_cast<double>(ColourPlace::Before)}});
    };
    const Heard low = heard(with(-30.0, 100.0), 2);
    const Heard high = heard(with(-6.0, 100.0), 2);
    const Heard lowApart = heard(with(-30.0, 0.0), 2);
    const Heard highApart = heard(with(-6.0, 0.0), 2);
    INFO(std::format("linked: -30 dB takes off {} dB, distortion {} dB; -6 dB takes off {} dB, "
                     "distortion {} dB",
                     low.reductionDb, low.distortionDb, high.reductionDb, high.distortionDb));
    INFO(std::format("apart: distortion {} dB at -30, {} dB at -6", lowApart.distortionDb,
                     highApart.distortionDb));
    // Raised, the threshold takes less off and the colour drives harder.
    CHECK(high.reductionDb < low.reductionDb - 10.0);
    CHECK(high.distortionDb > low.distortionDb + 6.0);
    // Not linked, the drive stays where it was set.
    CHECK(std::abs(highApart.distortionDb - lowApart.distortionDb) < 1.0);
}

TEST_CASE("Compressor: its colour before is heard by the detector, after it is not",
          "[audio][effects][compressor][colour]") {
    const auto with = [](EffectColour colour, ColourPlace place) {
        return compressor({{P::kThreshold, -20.0},
                           {P::kRatio, 4.0},
                           {P::kKnee, 0.0},
                           {P::kColour, colourOf(colour)},
                           {P::kColourDrive, 24.0},
                           {P::kColourLink, 0.0},
                           {P::kColourPlace, static_cast<double>(place)}});
    };
    const Heard plain = heard(with(EffectColour::None, ColourPlace::After), 3);
    const Heard after = heard(with(EffectColour::Clip, ColourPlace::After), 3);
    const Heard before = heard(with(EffectColour::Clip, ColourPlace::Before), 3);
    INFO(std::format("takes off {} dB plain, {} after, {} before; 3rd {} after, {} before",
                     plain.reductionDb, after.reductionDb, before.reductionDb, after.harmonicDb,
                     before.harmonicDb));
    CHECK(std::abs(after.reductionDb - plain.reductionDb) < 1e-4);
    CHECK(std::abs(before.reductionDb - plain.reductionDb) > 0.5);
    CHECK(after.harmonicDb > -30.0);
    CHECK(before.harmonicDb > -30.0);
}

TEST_CASE("Compressor: its colour reports its latency and crosses in and out without a jump",
          "[audio][effects][compressor][colour]") {
    Effect effect = compressor({{P::kRatio, 1.0},
                                {P::kColour, colourOf(EffectColour::Tape)},
                                {P::kColourDrive, 3.0},
                                {P::kColourLink, 0.0}});
    {
        const std::vector<Effect> effects{effect};
        EffectChain chain(effects, kRate);
        std::vector<float> frames = sine(4800, 100.0, 0.3, kRate);
        run(chain, frames, {});
        // The core's at 2x to the nearest frame (ADR-0344): 5 at 48 kHz.
        CHECK(chain.latency() == 5);
    }
    // Off, then on, then off again while a low sine plays: the largest step
    // from one frame to the next stays near the sine's own.
    effect.values[P::kColour] = colourOf(EffectColour::None);
    std::vector<Effect> effects{effect, Effect::of(EffectKind::Utility)};
    effects[1].values[ghostnote::core::UtilityParameter::kGain] = 0.5; // keeps the chain awake
    EffectChain chain(effects, kRate);
    const std::vector<float> in = sine(14400, 100.0, 0.3, kRate);
    std::vector<float> out = in;
    const std::span<float> all(out);
    run(chain, all.first(4800), {});
    effects[0].values[P::kColour] = colourOf(EffectColour::Tape);
    REQUIRE(chain.update(effects));
    run(chain, all.subspan(4800, 4800), {});
    effects[0].values[P::kColour] = colourOf(EffectColour::None);
    REQUIRE(chain.update(effects));
    run(chain, all.subspan(9600), {});
    double largest = 0.0;
    double sineLargest = 0.0;
    for (std::size_t i = 1; i < out.size(); ++i) {
        largest = std::max(largest, std::abs(static_cast<double>(out[i] - out[i - 1])));
        sineLargest = std::max(sineLargest, std::abs(static_cast<double>(in[i] - in[i - 1])));
    }
    INFO(std::format("largest step {} against the sine's {}", largest, sineLargest));
    CHECK(largest < 2.0 * sineLargest * 1.06); // the utility's 0.5 dB on top
}

TEST_CASE("Compressor: listening, what its detector hears comes out instead of the sound",
          "[audio][effects][compressor][colour]") {
    const auto with = [](double highPass, double lookahead, EffectColour colour,
                         ColourPlace place) {
        return compressor({{P::kThreshold, -30.0},
                           {P::kRatio, 4.0},
                           {P::kKnee, 0.0},
                           {P::kAttack, 1.0},
                           {P::kSidechainHp, highPass},
                           {P::kLookahead, lookahead},
                           {P::kColour, colourOf(colour)},
                           {P::kColourDrive, 18.0},
                           {P::kColourLink, 0.0},
                           {P::kColourPlace, static_cast<double>(place)},
                           {P::kListen, 1.0}});
    };
    // Through a high-pass at 300 Hz: 40 Hz far down, 3 kHz as it came, and
    // nothing taken off, though the detector still reports what it would.
    const auto levelOf = [](const Effect& effect, double frequency, double& reduction) {
        const std::vector<Effect> effects{effect};
        EffectChain chain(effects, kRate);
        std::vector<float> frames = sine(48000, frequency, 0.5, kRate);
        run(chain, frames, {});
        reduction = static_cast<double>(chain.gainReduction(0));
        const std::span<const float> settled = std::span<const float>(frames).subspan(24000);
        return toDb(amplitudeAt(settled, frequency, kRate) / 0.5);
    };
    double reduction = 0.0;
    const double low =
        levelOf(with(300.0, 0.0, EffectColour::None, ColourPlace::After), 40.0, reduction);
    const double high =
        levelOf(with(300.0, 0.0, EffectColour::None, ColourPlace::After), 2997.0, reduction);
    INFO(std::format("listening: 40 Hz at {} dB, 3 kHz at {} dB, {} dB taken off", low, high,
                     reduction));
    CHECK(low < -30.0);
    CHECK(std::abs(high) < 0.1);
    CHECK(reduction > 15.0);
    // As late as the sound would come, its lookahead included.
    {
        const std::vector<Effect> effects{with(0.0, 2.5, EffectColour::None, ColourPlace::After)};
        EffectChain chain(effects, kRate);
        const std::vector<float> in = noise(4800, 0.5, 41);
        std::vector<float> out = in;
        run(chain, out, {});
        CHECK(chain.latency() == 120);
        CHECK(std::equal(in.begin(), in.end() - 120, out.begin() + 120));
    }
    // A colour after it is not heard; one before is, as the detector hears
    // it.
    const Heard after = heard(with(0.0, 0.0, EffectColour::Clip, ColourPlace::After), 3);
    const Heard before = heard(with(0.0, 0.0, EffectColour::Clip, ColourPlace::Before), 3);
    INFO(
        std::format("3rd harmonic {} dB after, {} dB before", after.harmonicDb, before.harmonicDb));
    CHECK(after.harmonicDb < -100.0);
    CHECK(before.harmonicDb > -30.0);
}

TEST_CASE("Compressor: coloured or listening, its output does not depend on the blocks, and "
          "silence in is silence out",
          "[audio][effects][compressor][colour]") {
    const auto place = static_cast<double>(GENERATE(0, 1));
    const auto listen = static_cast<double>(GENERATE(0, 1));
    const Effect effect = compressor({{P::kThreshold, -24.0},
                                      {P::kRatio, 6.0},
                                      {P::kAttack, 3.0},
                                      {P::kRelease, 60.0},
                                      {P::kLookahead, 1.5},
                                      {P::kOversample, 1.0},
                                      {P::kSidechainHp, 120.0},
                                      {P::kLink, 60.0},
                                      {P::kMix, 70.0},
                                      {P::kColour, colourOf(EffectColour::Warm)},
                                      {P::kColourDrive, 9.0},
                                      {P::kColourPlace, place},
                                      {P::kListen, listen}});
    std::vector<float> left = noise(30000, 0.8, 23);
    std::vector<float> right = noise(30000, 0.5, 29);
    for (std::size_t i = 8000; i < 20000; ++i) {
        left[i] = 0.0f;
        right[i] = 0.0f;
    }
    const auto split = [&](std::size_t block) {
        const std::vector<Effect> effects{effect};
        EffectChain chain(effects, kRate);
        std::vector<float> l = left;
        std::vector<float> r = right;
        run(chain, l, r, block);
        return std::pair{l, r};
    };
    const auto whole = split(30000);
    for (const std::size_t block : {1U, 37U, 512U}) {
        const auto pieces = split(block);
        CHECK(std::memcmp(whole.first.data(), pieces.first.data(), left.size() * sizeof(float)) ==
              0);
        CHECK(std::memcmp(whole.second.data(), pieces.second.data(),
                          right.size() * sizeof(float)) == 0);
    }
    // From a reset state, silence in is silence out, and it stays asleep.
    const std::vector<Effect> effects{effect};
    EffectChain chain(effects, kRate);
    std::vector<float> silence(4800, 0.0f);
    std::vector<float> silenceRight(4800, 0.0f);
    run(chain, silence, silenceRight);
    CHECK(std::ranges::all_of(silence, [](float x) { return x == 0.0f; }));
    CHECK_FALSE(chain.awake());
}

TEST_CASE("Compressor: the curve a window draws is the gain the processor settles to",
          "[audio][effects][compressor]") {
    // Core's compressorOutput() is what the view draws (ADR-0413): the
    // processor's steady gain must agree with it for every character, knee,
    // ratio, makeup, auto makeup, mix and range.
    const auto character = static_cast<double>(GENERATE(0, 1, 2, 3));
    const double ratio = GENERATE(2.0, 6.0, kInfinity);
    const double knee = GENERATE(0.0, 9.0);
    const double mix = GENERATE(100.0, 50.0);
    const double autoMakeup = GENERATE(0.0, 1.0);
    const Effect effect = compressor({{P::kThreshold, -24.0},
                                      {P::kRatio, ratio},
                                      {P::kKnee, knee},
                                      {P::kRange, 18.0},
                                      {P::kMakeup, 1.5},
                                      {P::kAutoMakeup, autoMakeup},
                                      {P::kMix, mix},
                                      {P::kCharacter, character},
                                      {P::kAttack, 1.0},
                                      {P::kRelease, 20.0}});
    double worst = 0.0;
    for (const double level : {-50.0, -30.0, -24.0, -18.0, -10.0, -3.0}) {
        const double heard = settledGainDb(effect, level);
        const double drawn = ghostnote::core::compressorOutput(effect.values, level) - level;
        worst = std::max(worst, std::abs(heard - drawn));
    }
    CHECK(worst < 0.05);
}
