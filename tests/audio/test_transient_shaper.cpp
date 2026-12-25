// SPDX-License-Identifier: AGPL-3.0-or-later
// The transient shaper (ADR-0349), measured through the chain on synthetic
// plucks: the attack raised and lowered where a sound starts, the sustain
// raised and lowered along its tail, the same at any level, steady sounds and
// low notes left alone, no zipper noise when a value moves, the sides linked
// or not, mono, no denormal numbers and no NaN, the tail the values give, and
// the same output whatever the blocks.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/transient_curve.hpp>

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
constexpr double kStart = 0.1; // seconds of silence before a pluck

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

// A pluck on both sides starting at kStart: a sine of `frequency` and its
// octave, a start 0.5 ms long, then falling by `decay` dB a second, of
// `level` dBFS at its loudest.
Frames pluck(double level, double decay, double frequency = 196.0, double seconds = 1.6) {
    Frames out = silence(static_cast<std::size_t>(seconds * kRate));
    const auto first = static_cast<std::size_t>(kStart * kRate);
    for (std::size_t i = first; i < out.left.size(); ++i) {
        const double t = static_cast<double>(i - first) / kRate;
        const double w = 2.0 * std::numbers::pi * frequency * t;
        const double wave = (std::sin(w) + (0.4 * std::sin((2.0 * w) + 0.7))) / 1.4;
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
    return 10.0 * std::log10((sum / static_cast<double>(b - a)) + 1e-30);
}

// What the effect did to `in` over [from, to) seconds, in dB.
double changeOf(const Frames& in, const Frames& out, double from, double to) {
    return rms(out, from, to) - rms(in, from, to);
}

// The same for one side's samples.
double changeOfSide(const std::vector<float>& in, const std::vector<float>& out, double from,
                    double to) {
    return changeOf({.left = in, .right = in}, {.left = out, .right = out}, from, to);
}

// The gain, in dB, `out` has over `in` at sample `i`.
double gainAt(const Frames& in, const Frames& out, std::size_t i) {
    return db(static_cast<double>(out.left[i]) / static_cast<double>(in.left[i]));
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

TEST_CASE("Transient shaper: the attack is raised and lowered where a sound starts",
          "[audio][effects][transient-shaper]") {
    const double amount = GENERATE(-12.0, -6.0, 6.0, 12.0, 24.0);
    const Frames in = pluck(-12.0, 20.0);
    const Frames out = through(shaper({{P::kAttack, amount}}), in);
    INFO("attack " << amount << " dB");
    // The first 5 ms of the pluck get all of it; it has faded by 40 ms, and
    // the tail is left as it was.
    CHECK(std::abs(changeOf(in, out, kStart, kStart + 0.005) - amount) < 0.1);
    CHECK(std::abs(changeOf(in, out, kStart + 0.010, kStart + 0.014) - amount) <
          0.1 * std::abs(amount));
    CHECK(std::abs(changeOf(in, out, kStart + 0.080, kStart + 0.084)) < 0.1 * std::abs(amount));
    CHECK(std::abs(changeOf(in, out, kStart + 0.2, kStart + 1.2)) < 0.01);
}

TEST_CASE("Transient shaper: the sustain is raised and lowered along a sound's tail",
          "[audio][effects][transient-shaper]") {
    const double amount = GENERATE(-12.0, -6.0, 6.0, 12.0, 24.0);
    const Frames in = pluck(-12.0, 20.0);
    const Frames out = through(shaper({{P::kSustain, amount}}), in);
    INFO("sustain " << amount << " dB");
    // The start is left as it was, the tail takes all of it.
    CHECK(std::abs(changeOf(in, out, kStart, kStart + 0.040)) < 0.01);
    CHECK(std::abs(changeOf(in, out, kStart + 0.4, kStart + 0.6) - amount) < 0.1);
    CHECK(std::abs(changeOf(in, out, kStart + 1.0, kStart + 1.2) - amount) < 0.1);
}

TEST_CASE("Transient shaper: a slower fall gets less of the sustain, a faster one all",
          "[audio][effects][transient-shaper]") {
    // The sustain follows how fast a sound falls: how far the slow follower
    // stays above the fast one.
    double last = 0.0;
    for (const double decay : {4.0, 10.0, 20.0}) {
        const Frames in = pluck(-12.0, decay);
        const Frames out = through(shaper({{P::kSustain, 12.0}}), in);
        const double heard = changeOf(in, out, kStart + 0.5, kStart + 0.7);
        INFO("falling " << decay << " dB a second: " << heard << " dB");
        CHECK(heard > last);
        last = heard;
    }
    CHECK(last > 11.9);
}

TEST_CASE("Transient shaper: what it does is the same at any level",
          "[audio][effects][transient-shaper]") {
    const Effect effect = shaper({{P::kAttack, 9.0}, {P::kSustain, -9.0}});
    const double decay = GENERATE(10.0, 30.0);
    const Frames loud = pluck(-6.0, decay);
    const Frames quiet = pluck(-30.0, decay);
    const Frames quieter = pluck(-60.0, decay);
    const Frames outLoud = through(effect, loud);
    const Frames outQuiet = through(effect, quiet);
    const Frames outQuieter = through(effect, quieter);
    for (const double from : {0.0, 0.003, 0.01, 0.02, 0.04, 0.1, 0.3, 0.6, 1.0}) {
        INFO("at " << from << " s, falling " << decay << " dB a second");
        const double atLoud = changeOf(loud, outLoud, kStart + from, kStart + from + 0.004);
        CHECK(std::abs(changeOf(quiet, outQuiet, kStart + from, kStart + from + 0.004) - atLoud) <
              0.02);
        CHECK(std::abs(changeOf(quieter, outQuieter, kStart + from, kStart + from + 0.004) -
                       atLoud) < 0.1);
    }
}

TEST_CASE("Transient shaper: a steady sound, and a low note's waves, are left alone",
          "[audio][effects][transient-shaper]") {
    const auto [frequency, most] =
        GENERATE(std::pair{82.4, 0.001}, std::pair{196.0, 0.001}, std::pair{1000.0, 0.001},
                 std::pair{8000.0, 0.001}, std::pair{41.2, 1.5});
    const Frames in = sine(static_cast<std::size_t>(2.0 * kRate), frequency, 0.5f);
    for (const double amount : {-24.0, 24.0}) {
        const Frames out = through(shaper({{P::kAttack, amount}, {P::kSustain, amount}}), in);
        double low = 0.0;
        double high = 0.0;
        for (std::size_t i = static_cast<std::size_t>(1.0 * kRate); i < in.left.size(); ++i) {
            if (std::abs(in.left[i]) > 0.25f) {
                const double g = gainAt(in, out, i);
                low = std::min(low, g);
                high = std::max(high, g);
            }
        }
        INFO(frequency << " Hz, " << amount << " dB: " << low << " to " << high << " dB");
        // The lowest guitar string and up keep their level to the thousandth
        // of a dB; the bass's lowest, whose waves are longer than the
        // follower, to within a dB.
        CHECK(low > -most);
        CHECK(high < most);
    }
}

TEST_CASE("Transient shaper: a second sound over the first's tail is shaped as well",
          "[audio][effects][transient-shaper]") {
    Frames in = pluck(-12.0, 20.0);
    const Frames second = pluck(-12.0, 20.0);
    // The same pluck again at 0.7 s, added.
    const auto offset = static_cast<std::size_t>(0.7 * kRate);
    for (std::size_t i = offset; i < in.left.size(); ++i) {
        in.left[i] += second.left[i - offset + static_cast<std::size_t>(kStart * kRate)];
        in.right[i] = in.left[i];
    }
    const Frames out = through(shaper({{P::kAttack, 12.0}, {P::kSpeed, 300.0}}), in);
    // Over the first tail (some 12 dB down) the follower that holds the level
    // is above the new sound for a few ms, and then the start is heard: at a
    // higher speed, the second gets most of the attack soon after it begins.
    const double again = changeOf(in, out, 0.7 + 0.008, 0.7 + 0.018);
    const double slower =
        changeOf(in, through(shaper({{P::kAttack, 12.0}}), in), 0.7 + 0.008, 0.7 + 0.018);
    INFO("the second start: " << again << " dB at speed 300 %, " << slower << " dB at 100 %");
    CHECK(again > 2.5);
    CHECK(again > slower + 1.0);
}

TEST_CASE("Transient shaper: mix, output and clip", "[audio][effects][transient-shaper]") {
    const Frames in = pluck(-12.0, 20.0);
    SECTION("at no mix it is the dry sound, to the bit, even with the attack raised") {
        const Frames out = through(shaper({{P::kAttack, 12.0}, {P::kMix, 0.0}}), in);
        CHECK(out.left == in.left);
        CHECK(out.right == in.right);
    }
    SECTION("half mixed, it is half way between the gains") {
        const Frames out = through(shaper({{P::kAttack, 12.0}, {P::kMix, 50.0}}), in);
        const double half = db(0.5 + (0.5 * fromDb(12.0)));
        CHECK(std::abs(changeOf(in, out, kStart, kStart + 0.005) - half) < 0.1);
    }
    SECTION("its output is a gain on what comes out") {
        const Frames out = through(shaper({{P::kOutput, -6.0}}), in);
        CHECK(std::abs(changeOf(in, out, 0.0, 1.0) + 6.0) < 1e-4);
        const Frames both = through(shaper({{P::kAttack, 12.0}, {P::kOutput, 6.0}}), in);
        CHECK(std::abs(changeOf(in, both, kStart, kStart + 0.005) - 18.0) < 0.1);
    }
    SECTION("the clip, the saturation core's, leaves what is below full scale and holds the "
            "rest there") {
        const Frames loud = pluck(-3.0, 20.0);
        const Frames raised = through(shaper({{P::kAttack, 24.0}}), loud);
        const Frames clipped = through(shaper({{P::kAttack, 24.0}, {P::kClip, 1.0}}), loud);
        float most = 0.0f;
        float raisedMost = 0.0f;
        for (std::size_t i = 0; i < loud.left.size(); ++i) {
            most = std::max(most, std::abs(clipped.left[i]));
            raisedMost = std::max(raisedMost, std::abs(raised.left[i]));
        }
        // Its tail, far under full scale, comes out as it went in, a few
        // frames late (ADR-0412).
        const double tail = changeOf(raised, clipped, 0.6, 1.5);
        INFO(
            std::format("peak {} against {} raised; the tail moved {} dB", most, raisedMost, tail));
        CHECK(raisedMost > 1.5f);
        CHECK(most <= 1.0f);
        CHECK(most > 0.95f);
        CHECK(std::abs(tail) < 0.05);
        EffectChain chain(std::vector{shaper({{P::kClip, 1.0}})}, kRate);
        CHECK(chain.latency() == 5);
    }
    SECTION("at its defaults it passes the sound as it is, and does nothing") {
        Frames out = in;
        EffectChain chain(std::vector{Effect::of(EffectKind::TransientShaper)}, kRate);
        run(chain, out);
        CHECK(out.left == in.left);
        CHECK_FALSE(chain.awake());
    }
}

TEST_CASE("Transient shaper: its sides listen as one, or each on its own",
          "[audio][effects][transient-shaper]") {
    // A pluck on the left, a steady sine 36 dB below it on the right.
    Frames in = pluck(-12.0, 20.0);
    in.right = sine(in.left.size(), 330.0, 0.004f).left;
    const Effect apart = shaper({{P::kAttack, 12.0}, {P::kLink, 0.0}});
    const Frames together = through(shaper({{P::kAttack, 12.0}, {P::kLink, 100.0}}), in);
    const Frames own = through(apart, in);
    // Linked, the pluck's start is heard on the right as it is on the left: the
    // same gain, sample by sample.
    CHECK(std::abs(changeOfSide(in.left, together.left, kStart, kStart + 0.005) - 12.0) < 0.1);
    CHECK(std::abs(changeOfSide(in.right, together.right, kStart, kStart + 0.005) - 12.0) < 0.1);
    CHECK(changeOfSide(in.right, together.right, kStart + 0.005, kStart + 0.015) > 3.0);
    double apartMost = 0.0;
    for (std::size_t i = static_cast<std::size_t>(kStart * kRate); i < in.left.size(); ++i) {
        if (std::abs(in.left[i]) > 0.02f && std::abs(in.right[i]) > 0.02f) {
            const double left = gainAt(in, together, i);
            const double right =
                db(static_cast<double>(together.right[i]) / static_cast<double>(in.right[i]));
            apartMost = std::max(apartMost, std::abs(left - right));
        }
    }
    CHECK(apartMost < 1e-3);
    // Apart, the right keeps its level, and the left is what a mono chain
    // gives its one side, to the bit.
    const auto settled = static_cast<std::size_t>(0.2 * kRate); // the sine's own start is past
    CHECK(std::ranges::equal(std::span(own.right).subspan(settled),
                             std::span(in.right).subspan(settled)));
    std::vector<float> mono = in.left;
    EffectChain chain(std::vector{apart}, kRate);
    for (std::size_t at = 0; at < mono.size(); at += 512) {
        const std::size_t n = std::min<std::size_t>(512, mono.size() - at);
        chain.process(std::span(mono).subspan(at, n), {}, static_cast<std::int64_t>(at), false);
    }
    CHECK(mono == own.left);
    // Half linked, the right hears part of what the left's followers do.
    const Frames half = through(shaper({{P::kAttack, 12.0}, {P::kLink, 50.0}}), in);
    const double some = changeOfSide(in.right, half.right, kStart + 0.005, kStart + 0.015);
    CHECK(some > 0.5);
    CHECK(some < changeOfSide(in.right, together.right, kStart + 0.005, kStart + 0.015));
}

TEST_CASE("Transient shaper: its gain moves without a click",
          "[audio][effects][transient-shaper]") {
    // The gain a pluck gets, from one sample to the next, with the most both
    // moved at once, 24 dB of each: under 0.2 dB, where the attack falls away.
    const Frames in = pluck(-12.0, 20.0);
    const Frames out = through(shaper({{P::kAttack, 24.0}, {P::kSustain, 24.0}}), in);
    double most = 0.0;
    for (std::size_t i = static_cast<std::size_t>(kStart * kRate) + 40; i < in.left.size(); ++i) {
        if (std::abs(in.left[i]) > 0.02f && std::abs(in.left[i - 1]) > 0.02f) {
            most = std::max(most, std::abs(gainAt(in, out, i) - gainAt(in, out, i - 1)));
        }
    }
    INFO("the most a sample moved the gain: " << most << " dB");
    CHECK(most < 0.2);
}

TEST_CASE("Transient shaper: a value that rises from nothing does not take a steady sound "
          "for a start",
          "[audio][effects][transient-shaper]") {
    // A steady sine and an attack and sustain that step from 0 to 12 dB at
    // 0.5 s: an effect whose values move runs all the time, so that its
    // followers know the sine by then, and it keeps its level.
    Effect effect = shaper({});
    effect.changes.push_back({.parameter = P::kAttack, .value = 0.0});
    effect.changes.push_back({.parameter = P::kSustain, .value = 0.0});
    const std::vector<EffectLane> lanes{
        {.effect = 0, .parameter = P::kAttack, .points = {{.time = 0.5, .value = 12.0}}},
        {.effect = 0, .parameter = P::kSustain, .points = {{.time = 0.5, .value = 12.0}}}};
    EffectChain chain(std::vector{effect}, kRate, lanes);
    Frames out = sine(static_cast<std::size_t>(1.5 * kRate), 330.0, 0.25f);
    run(chain, out);
    float most = 0.0f;
    for (std::size_t i = static_cast<std::size_t>(0.2 * kRate); i < out.left.size(); ++i) {
        most = std::max(most, std::abs(out.left[i]));
    }
    CHECK(most < 0.2501f);
}

TEST_CASE("Transient shaper: a link that drops leaves a steady sound alone on both sides",
          "[audio][effects][transient-shaper]") {
    std::vector<Effect> effects{shaper({{P::kAttack, 24.0}})};
    EffectChain chain(effects, kRate);
    const auto most = [&chain](std::size_t from) {
        Frames out = sine(static_cast<std::size_t>(kRate), 330.0, 0.25f);
        run(chain, out);
        float peak = 0.0f;
        for (std::size_t i = from; i < out.left.size(); ++i) {
            peak = std::max({peak, std::abs(out.left[i]), std::abs(out.right[i])});
        }
        return peak;
    };
    CHECK(most(24000) < 0.2501f); // past its start, which is raised
    // The right side goes on from the sound it heard while linked.
    effects[0].values[P::kLink] = 50.0;
    REQUIRE(chain.update(effects));
    CHECK(most(0) < 0.2501f);
}

TEST_CASE("Transient shaper: values that move during the song make no click",
          "[audio][effects][transient-shaper]") {
    // The output gain stepping from 0 to -12 dB at 1 s and gliding back at
    // 2 s, the attack moving, the clip going on, the speed gliding.
    Effect effect = shaper({});
    effect.changes.push_back({.parameter = P::kOutput, .value = 0.0});
    effect.changes.push_back({.parameter = P::kAttack, .value = 0.0});
    effect.changes.push_back({.parameter = P::kClip, .value = 0.0});
    effect.changes.push_back({.parameter = P::kSpeed, .value = 100.0});
    const std::vector<EffectLane> lanes{
        {.effect = 0,
         .parameter = P::kOutput,
         .points = {{.time = 1.0, .value = -12.0}, {.time = 2.0, .value = 0.0, .gradual = true}}},
        {.effect = 0,
         .parameter = P::kAttack,
         .points = {{.time = 0.5, .value = 20.0, .gradual = true}, {.time = 2.5, .value = -20.0}}},
        {.effect = 0, .parameter = P::kClip, .points = {{.time = 1.5, .value = 1.0}}},
        {.effect = 0,
         .parameter = P::kSpeed,
         .points = {{.time = 1.0, .value = 400.0, .gradual = true}}}};
    EffectChain chain(std::vector{effect}, kRate, lanes);
    REQUIRE(chain.moves());
    constexpr double kFrequency = 330.0;
    constexpr float kAmplitude = 0.25f;
    Frames out = sine(static_cast<std::size_t>(3.5 * kRate), kFrequency, kAmplitude);
    run(chain, out, 441);
    const double w = 2.0 * std::numbers::pi * kFrequency / kRate;
    const double smooth = static_cast<double>(kAmplitude) * w * w;
    // From a sound that has been playing for a while: its first moments are a
    // start, which the attack, rising, shapes.
    const double rough =
        roughness(out.left, static_cast<std::size_t>(0.2 * kRate), out.left.size());
    // A gain that glides over 256 frames bends where it starts and stops by
    // the amplitude times its slope (a step of 12 dB: 0.75 of the sine); a
    // step in one frame would be 256 times that.
    const double corner = static_cast<double>(kAmplitude) * 0.75 / 256.0;
    INFO(std::format("{:.6f} against a sine's {:.6f} and a glide's corner {:.6f}", rough, smooth,
                     corner));
    CHECK(rough < smooth + (1.5 * corner));
}

TEST_CASE("Transient shaper: no denormal numbers, no NaN, and silence once its tail has run",
          "[audio][effects][transient-shaper]") {
    const double link = GENERATE(100.0, 30.0);
    EffectChain chain(
        std::vector{shaper({{P::kAttack, 24.0}, {P::kSustain, 24.0}, {P::kLink, link}})}, kRate);
    Frames quiet = silence(4096);
    run(chain, quiet);
    CHECK(std::ranges::all_of(quiet.left, [](float x) { return x == 0.0f; }));
    CHECK_FALSE(chain.awake());
    // A loud burst, then a long silence.
    const auto frames = static_cast<std::size_t>(8.0 * kRate);
    Frames out = silence(frames);
    for (std::size_t i = 0; i < 2000; ++i) {
        out.left[i] = (i % 7 < 3) ? 0.9f : -0.9f;
        out.right[i] = 1e-30f;
    }
    run(chain, out, 256);
    bool finite = true;
    bool denormal = false;
    for (std::size_t i = 0; i < frames; ++i) {
        for (const float x : {out.left[i], out.right[i]}) {
            finite = finite && std::isfinite(x);
            denormal = denormal || (x != 0.0f && std::abs(x) < std::numeric_limits<float>::min());
        }
    }
    CHECK(finite);
    CHECK_FALSE(denormal);
    CHECK_FALSE(chain.awake());
}

TEST_CASE("Transient shaper: its tail depends on its values alone",
          "[audio][effects][transient-shaper]") {
    // It rings nothing, but what it remembers of a sound it holds for four
    // times its slow follower's time: awake that long after the last sound,
    // asleep after, and the sooner for a higher speed.
    const double speed = GENERATE(100.0, 400.0);
    const double tail = 4.0 * 0.300 / (speed / 100.0);
    const Effect effect = shaper({{P::kAttack, 6.0}, {P::kSpeed, speed}});
    // The pluck's last frame is its last sound: silence from there on.
    Frames in = pluck(-12.0, 20.0, 196.0, 0.3);
    const auto more = static_cast<std::size_t>((tail - 0.05) * kRate);
    in.left.resize(in.left.size() + more, 0.0f);
    in.right.resize(in.left.size(), 0.0f);
    EffectChain chain(std::vector{effect}, kRate);
    run(chain, in);
    CHECK(chain.awake());
    Frames after = silence(static_cast<std::size_t>(0.1 * kRate));
    run(chain, after);
    CHECK_FALSE(chain.awake());
    // Nothing shaped, nothing remembered: no tail at all.
    EffectChain plain(std::vector{shaper({{P::kOutput, -3.0}})}, kRate);
    Frames burst = silence(2048);
    burst.left[0] = 0.5f;
    burst.right[0] = 0.5f;
    run(plain, burst);
    CHECK_FALSE(plain.awake());
}

TEST_CASE("Transient shaper: a chain that slept starts again from what it remembers of nothing",
          "[audio][effects][transient-shaper]") {
    // Two plucks, 5 s apart: it sleeps between, and the second is shaped as
    // the first was, to the bit.
    const Frames one = pluck(-12.0, 20.0, 196.0, 1.0);
    const auto gap = static_cast<std::size_t>(5.0 * kRate);
    Frames in = one;
    in.left.resize(one.left.size() + gap, 0.0f);
    in.right.resize(in.left.size(), 0.0f);
    in.left.insert(in.left.end(), one.left.begin(), one.left.end());
    in.right.insert(in.right.end(), one.right.begin(), one.right.end());
    const Frames out = through(shaper({{P::kAttack, 12.0}, {P::kSustain, 6.0}}), in);
    const auto second = one.left.size() + gap;
    for (std::size_t i = 0; i < one.left.size(); ++i) {
        REQUIRE(out.left[second + i] == out.left[i]);
    }
}

TEST_CASE("Transient shaper: its output does not depend on how the frames are split into blocks",
          "[audio][effects][transient-shaper]") {
    const double link = GENERATE(100.0, 40.0);
    Effect effect = shaper({{P::kAttack, 9.0},
                            {P::kSustain, -7.0},
                            {P::kLink, link},
                            {P::kClip, 1.0},
                            {P::kMix, 80.0},
                            {P::kLows, 120.0}});
    effect.changes.push_back({.parameter = P::kSustain, .value = -7.0});
    effect.changes.push_back({.parameter = P::kLows, .value = 120.0});
    effect.changes.push_back({.parameter = P::kSpeed, .value = 100.0});
    effect.changes.push_back({.parameter = P::kAttack, .value = 9.0});
    const std::vector<EffectLane> lanes{
        {.effect = 0,
         .parameter = P::kSustain,
         .points = {{.time = 0.3, .value = 12.0, .gradual = true}, {.time = 1.1, .value = -12.0}}},
        {.effect = 0, .parameter = P::kSpeed, .points = {{.time = 0.9, .value = 250.0}}},
        {.effect = 0,
         .parameter = P::kLows,
         .points = {{.time = 0.5, .value = 300.0, .gradual = true},
                    {.time = 1.2, .value = 0.0},
                    {.time = 1.8, .value = 80.0}}},
        {.effect = 0,
         .parameter = P::kAttack,
         .points = {{.time = 1.4, .value = 0.0, .gradual = true}}}};
    const auto frames = static_cast<std::size_t>(2.5 * kRate);
    Frames in = silence(frames);
    std::uint32_t state = 12345;
    for (const std::size_t start : {std::size_t{1000}, static_cast<std::size_t>(0.8 * kRate),
                                    static_cast<std::size_t>(1.5 * kRate)}) {
        for (std::size_t i = start; i < start + 12000; ++i) {
            state = (state * 1664525U) + 1013904223U;
            const double fall = std::pow(10.0, -2.0 * static_cast<double>(i - start) / kRate);
            in.left[i] =
                static_cast<float>(((static_cast<double>(state >> 8U) / 16777216.0) - 0.5) * fall);
            in.right[i] = 0.5f * in.left[i];
        }
    }
    const auto split = [&](std::size_t block) {
        Frames out = in;
        EffectChain chain(std::vector{effect}, kRate, lanes);
        run(chain, out, block);
        return out;
    };
    const Frames whole = split(frames);
    for (const std::size_t block :
         {std::size_t{7}, std::size_t{37}, std::size_t{512}, std::size_t{2048}}) {
        INFO("blocks of " << block);
        const Frames pieces = split(block);
        CHECK(pieces.left == whole.left);
        CHECK(pieces.right == whole.right);
    }
}

// ---- The lows left alone (ADR-0412) ------------------------------------------

namespace {

// A pluck of two parts from kStart, each at `level` dBFS and falling by
// `decay` dB a second: a 50 Hz sine and a 3 kHz one.
Frames lowAndHigh(double level, double decay, double seconds = 1.6) {
    Frames out = silence(static_cast<std::size_t>(seconds * kRate));
    const auto first = static_cast<std::size_t>(kStart * kRate);
    for (std::size_t i = first; i < out.left.size(); ++i) {
        const double t = static_cast<double>(i - first) / kRate;
        const double envelope = (1.0 - std::exp(-t / 0.0005)) * fromDb(-decay * t);
        const double wave = std::sin(2.0 * std::numbers::pi * 50.0 * t) +
                            std::sin(2.0 * std::numbers::pi * 3000.0 * t);
        const auto x = static_cast<float>(fromDb(level) * envelope * wave);
        out.left[i] = x;
        out.right[i] = x;
    }
    return out;
}

// The amplitude at `frequency` of the left side over [from, to) seconds,
// from a Goertzel filter.
double amplitudeAt(const Frames& frames, double frequency, double from, double to) {
    const auto a = static_cast<std::size_t>(from * kRate);
    const auto b = static_cast<std::size_t>(to * kRate);
    const double c = 2.0 * std::cos(2.0 * std::numbers::pi * frequency / kRate);
    double s1 = 0.0;
    double s2 = 0.0;
    for (std::size_t i = a; i < b; ++i) {
        const double s = static_cast<double>(frames.left[i]) + (c * s1) - s2;
        s2 = s1;
        s1 = s;
    }
    return 2.0 * std::sqrt((s1 * s1) + (s2 * s2) - (c * s1 * s2)) / static_cast<double>(b - a);
}

} // namespace

TEST_CASE("Transient shaper: the lows left alone keep their sound while the band above is shaped",
          "[audio][effects][transient-shaper][colour]") {
    const Frames in = lowAndHigh(-12.0, 20.0);
    const Frames whole = through(shaper({{P::kAttack, 9.0}, {P::kSustain, -12.0}}), in);
    const Frames above =
        through(shaper({{P::kAttack, 9.0}, {P::kSustain, -12.0}, {P::kLows, 200.0}}), in);
    // Over the tail, where the sustain lowers it.
    const auto change = [&](const Frames& out, double frequency) {
        return db(amplitudeAt(out, frequency, 0.5, 1.5) / amplitudeAt(in, frequency, 0.5, 1.5));
    };
    INFO(std::format("50 Hz: {} dB shaped whole, {} dB left alone; 3 kHz: {} dB, {} dB",
                     change(whole, 50.0), change(above, 50.0), change(whole, 3000.0),
                     change(above, 3000.0)));
    CHECK(change(whole, 50.0) < -3.0);
    CHECK(std::abs(change(above, 50.0)) < 0.2);
    CHECK(change(above, 3000.0) < -3.0);
    CHECK(std::abs(change(above, 3000.0) - change(whole, 3000.0)) < 1.0);
    // It adds no latency of its own.
    EffectChain chain(std::vector{shaper({{P::kAttack, 9.0}, {P::kLows, 200.0}})}, kRate);
    CHECK(chain.latency() == 0);
}

TEST_CASE("Transient shaper: the lows left alone turned on, moved and off make no click",
          "[audio][effects][transient-shaper][colour]") {
    // A steady sine, which it leaves at its level, through a shaper whose
    // lows are turned on at 1 s, glide up at 1.5 s and are turned off at 2.5 s.
    Effect effect = shaper({{P::kAttack, 9.0}});
    effect.changes.push_back({.parameter = P::kLows, .value = 0.0});
    const std::vector<EffectLane> lanes{{.effect = 0,
                                         .parameter = P::kLows,
                                         .points = {{.time = 1.0, .value = 120.0},
                                                    {.time = 1.5, .value = 400.0, .gradual = true},
                                                    {.time = 2.5, .value = 0.0}}}};
    EffectChain chain(std::vector{effect}, kRate, lanes);
    constexpr double kFrequency = 150.0;
    constexpr float kAmplitude = 0.25f;
    Frames out = sine(static_cast<std::size_t>(3.0 * kRate), kFrequency, kAmplitude);
    run(chain, out, 441);
    // No frame steps much further from the one before than the sine's own
    // steps do.
    const double w = 2.0 * std::numbers::pi * kFrequency / kRate;
    const double sineStep = static_cast<double>(kAmplitude) * w;
    double largest = 0.0;
    for (std::size_t i = static_cast<std::size_t>(0.5 * kRate); i < out.left.size(); ++i) {
        largest = std::max(largest, std::abs(static_cast<double>(out.left[i] - out.left[i - 1])));
    }
    INFO(std::format("largest step {:.6f} against a sine's {:.6f}", largest, sineStep));
    CHECK(largest < 1.5 * sineStep);
    // Its level stays: the crossover's two parts add up to an allpass.
    CHECK(std::abs(amplitudeAt(out, kFrequency, 1.2, 1.4) - static_cast<double>(kAmplitude)) <
          0.01);
}

TEST_CASE("Transient shaper: the gain it applies is the one core's followers ask for",
          "[audio][effects][transient-shaper][view]") {
    // What a window draws of the followers (core::TransientFollowers, run over
    // the frames before the effect) is what the processor does: the gain it
    // gives each sample of a pluck is core's, within the approximate log it
    // runs, and it is the same at another speed.
    for (const double speed : {100.0, 250.0}) {
        const Effect effect = shaper({{P::kAttack, 12.0}, {P::kSustain, -9.0}, {P::kSpeed, speed}});
        const Frames in = pluck(-12.0, 20.0);
        const Frames out = through(effect, in);
        const ghostnote::core::TransientSteps steps =
            ghostnote::core::TransientSteps::at(speed, kRate);
        ghostnote::core::TransientFollowers followers;
        std::size_t compared = 0;
        std::size_t acting = 0;
        double worst = 0.0;
        for (std::size_t i = 0; i < in.left.size(); ++i) {
            const double x = static_cast<double>(in.left[i]);
            ghostnote::core::advanceFollowers(followers, steps, x * x);
            if (std::abs(x) < 0.02) {
                continue;
            }
            const double wanted = ghostnote::core::transientGainDb(
                ghostnote::core::followersDifferenceDb(followers), 12.0, -9.0);
            const double heard = db(static_cast<double>(out.left[i]) / x);
            worst = std::max(worst, std::abs(heard - wanted));
            acting += wanted != 0.0 ? 1 : 0;
            ++compared;
        }
        INFO(std::format("speed {}: {} samples, {} acting, worst {:.4f} dB", speed, compared,
                         acting, worst));
        CHECK(compared > 1000);
        CHECK(acting > 100);
        CHECK(worst < 0.05);
    }
}
