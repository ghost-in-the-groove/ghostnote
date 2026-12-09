// SPDX-License-Identifier: AGPL-3.0-or-later
// The limiter (ADR-0348), measured through the chain: nothing above its
// ceiling, the samples' peaks and the true peaks between them; its latency
// fixed and reported, what is under the ceiling coming out untouched that
// late; its release, slower after limiting long when automatic; the gain it
// takes off reported; no click when its ceiling moves while it limits; no
// denormal numbers and no NaN; silence after its tail; and its output
// whatever the blocks.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/loudness.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include <catch2/catch_approx.hpp>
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
#include <string_view>
#include <utility>
#include <vector>

using ghostnote::audio::EffectChain;
using ghostnote::audio::EffectLane;
using ghostnote::audio::TruePeakMeter;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using P = ghostnote::core::LimiterParameter;

namespace {

constexpr double kRate = 48000.0;

// A limiter with `values` set by their places, the rest at their defaults.
Effect limiter(std::initializer_list<std::pair<std::size_t, double>> values) {
    Effect effect = Effect::of(EffectKind::Limiter);
    for (const auto& [p, value] : values) {
        effect.values[p] = value;
    }
    return effect;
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

// A sine of `amplitude` at `frequency`, starting at `phase`, on both sides.
Frames sine(std::size_t frames, double frequency, float amplitude, double phase = 0.0) {
    Frames out = silence(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        const auto x =
            amplitude *
            static_cast<float>(std::sin(
                (2.0 * std::numbers::pi * frequency * static_cast<double>(i) / kRate) + phase));
        out.left[i] = x;
        out.right[i] = x;
    }
    return out;
}

// Something a master limits: a bass, a chord, and hits with a high crest
// factor on either side, each a short burst of noise from a fixed seed, at
// `gain` times the level of a loud mix.
Frames music(std::size_t frames, float gain) {
    Frames out = silence(frames);
    std::uint32_t seed = 12345;
    const auto noise = [&seed] {
        seed = (seed * 1664525U) + 1013904223U;
        return (static_cast<float>(seed >> 8U) / 8388608.0f) - 1.0f;
    };
    for (std::size_t i = 0; i < frames; ++i) {
        const double t = static_cast<double>(i) / kRate;
        const double tone = (0.35 * std::sin(2.0 * std::numbers::pi * 55.0 * t)) +
                            (0.12 * std::sin(2.0 * std::numbers::pi * 440.0 * t)) +
                            (0.10 * std::sin(2.0 * std::numbers::pi * 554.4 * t)) +
                            (0.08 * std::sin(2.0 * std::numbers::pi * 3520.0 * t));
        // A hit every 250 ms, falling over 30 ms, louder on the left.
        const double since = std::fmod(t, 0.25);
        const double hit = since < 0.03 ? std::exp(-since / 0.008) : 0.0;
        out.left[i] = gain * static_cast<float>(tone + (0.9 * hit * static_cast<double>(noise())));
        out.right[i] = gain * static_cast<float>(tone + (0.5 * hit * static_cast<double>(noise())));
    }
    return out;
}

// The largest magnitude of either side from `from` on.
float samplePeak(const Frames& frames, std::size_t from = 0) {
    float most = 0.0f;
    for (std::size_t i = from; i < frames.left.size(); ++i) {
        most = std::max({most, std::abs(frames.left[i]), std::abs(frames.right[i])});
    }
    return most;
}

// The true peak of both sides from `from` on (BS.1770, as an export reports
// it).
float truePeak(const Frames& frames, std::size_t from = 0) {
    TruePeakMeter meter;
    std::vector<float> interleaved;
    interleaved.reserve(2 * frames.left.size());
    for (std::size_t i = from; i < frames.left.size(); ++i) {
        interleaved.push_back(frames.left[i]);
        interleaved.push_back(frames.right[i]);
    }
    meter.add(interleaved);
    return meter.peak();
}

double decibels(double x) {
    return 20.0 * std::log10(x);
}

double decibels(float x) {
    return decibels(static_cast<double>(x));
}

// The most the second difference of `x` moves over [from, to): what a click
// stands out by.
double roughness(std::span<const float> x, std::size_t from, std::size_t to) {
    double most = 0.0;
    for (std::size_t i = std::max<std::size_t>(from, 1); i + 1 < to; ++i) {
        const double d = static_cast<double>(x[i + 1]) - (2.0 * static_cast<double>(x[i])) +
                         static_cast<double>(x[i - 1]);
        most = std::max(most, std::abs(d));
    }
    return most;
}

// The lookahead's frames at 48 kHz (5 ms, odd) and the true peak's eleven.
constexpr std::int64_t kLatency = 241 - 1 + 11;

} // namespace

TEST_CASE("Limiter: no sample goes above its ceiling, however far it is driven",
          "[audio][effects][limiter]") {
    const double ceiling = GENERATE(0.0, -1.0, -6.0, -12.0);
    const double gain = GENERATE(0.0, 12.0, 24.0);
    const double release = GENERATE(1.0, 100.0);
    INFO(std::format("ceiling {} dB, gain {} dB, release {} ms", ceiling, gain, release));
    EffectChain chain(std::vector{limiter({{P::kCeiling, ceiling},
                                           {P::kGain, gain},
                                           {P::kRelease, release},
                                           {P::kTruePeak, 0.0}})},
                      kRate);
    Frames out = music(static_cast<std::size_t>(2.0 * kRate), 1.5f);
    run(chain, out, 441);
    const auto most = static_cast<double>(samplePeak(out));
    CHECK(decibels(most) <= ceiling + 1e-5);
    // And it is not limited to silence: the loudest reaches the ceiling.
    CHECK(decibels(most) > ceiling - 0.5);
}

TEST_CASE("Limiter: with true peak, the peaks between the samples stay under the ceiling too",
          "[audio][effects][limiter]") {
    // A sine at a quarter of the rate whose samples fall 45 degrees from its
    // peaks: they read 3 dB under what plays back. And one near the top of
    // the band, and the music.
    const double ceiling = GENERATE(-1.0, -3.0);
    const auto frames = static_cast<std::size_t>(1.0 * kRate);
    // Each starting at once and stopping at once, then silence, which the
    // limiter hears as the meter does: the sound around a cut rings too.
    const auto ended = [](Frames cut) {
        cut.left.resize(cut.left.size() + 4800, 0.0f);
        cut.right.resize(cut.right.size() + 4800, 0.0f);
        return cut;
    };
    for (const auto& [what, signal] :
         {std::pair{"quarter of the rate",
                    ended(sine(frames, kRate / 4.0, 1.0f, std::numbers::pi / 4.0))},
          std::pair{"15 kHz", ended(sine(frames, 15000.0, 1.0f, 0.3))},
          std::pair{"music", ended(music(frames, 2.0f))}}) {
        INFO(std::format("{} under {} dBTP", what, ceiling));
        Frames held = signal;
        EffectChain truly(std::vector{limiter({{P::kCeiling, ceiling}, {P::kTruePeak, 1.0}})},
                          kRate);
        run(truly, held, 512);
        const double measured = decibels(truePeak(held));
        UNSCOPED_INFO(std::format("true peak {:.4f} dBTP", measured));
        CHECK(measured <= ceiling + 0.02);
        // The samples alone let more through between them.
        Frames sampled = signal;
        EffectChain samples(std::vector{limiter({{P::kCeiling, ceiling}, {P::kTruePeak, 0.0}})},
                            kRate);
        run(samples, sampled, 512);
        CHECK(decibels(samplePeak(sampled)) <= ceiling + 1e-5);
        if (std::string_view(what) == "quarter of the rate") {
            CHECK(decibels(truePeak(sampled)) > ceiling + 0.9);
        }
    }
}

TEST_CASE("Limiter: its latency is fixed and reported, what is under its ceiling comes out "
          "that late and untouched",
          "[audio][effects][limiter]") {
    const double rate = GENERATE(44100.0, 48000.0, 96000.0);
    const auto truePeakOn = GENERATE(0.0, 1.0);
    EffectChain chain(std::vector{limiter({{P::kTruePeak, truePeakOn}})}, rate);
    // 5 ms to the odd frame, and the true peak's eleven frames, whether it runs
    // or not.
    auto lookahead = std::llround(0.005 * rate);
    if (lookahead % 2 == 0) {
        ++lookahead;
    }
    const std::int64_t latency = lookahead - 1 + 11;
    INFO(std::format("{} Hz, true peak {}", rate, truePeakOn));
    CHECK(chain.latency() == latency);
    Frames out = silence(4096);
    out.left[100] = 0.5f;
    out.right[100] = -0.25f;
    out.left[1000] = 0.8f; // -1.9 dB: under the ceiling of -1 dB
    for (std::size_t at = 0; at < out.left.size(); at += 300) {
        const std::size_t n = std::min<std::size_t>(300, out.left.size() - at);
        chain.process(std::span(out.left).subspan(at, n), std::span(out.right).subspan(at, n));
    }
    const auto delay = static_cast<std::size_t>(latency);
    CHECK(out.left[100 + delay] == 0.5f);
    CHECK(out.right[100 + delay] == -0.25f);
    CHECK(out.left[1000 + delay] == 0.8f);
    std::size_t sounding = 0;
    for (std::size_t i = 0; i < out.left.size(); ++i) {
        sounding += out.left[i] != 0.0f || out.right[i] != 0.0f ? 1U : 0U;
    }
    CHECK(sounding == 2);
}

TEST_CASE("Limiter: a hit is down in time and the gain comes back at the release",
          "[audio][effects][limiter]") {
    // A quiet level, and on it one hit 12 dB over the ceiling: the gain
    // comes down over the lookahead before it and back after it.
    const double release = GENERATE(20.0, 200.0);
    EffectChain chain(std::vector{limiter({{P::kRelease, release},
                                           {P::kAutoRelease, 0.0},
                                           {P::kTruePeak, 0.0},
                                           {P::kCeiling, -12.0}})},
                      kRate);
    const auto frames = static_cast<std::size_t>(3.0 * kRate);
    Frames out = silence(frames);
    std::ranges::fill(out.left, 0.1f); // -20 dB
    std::ranges::fill(out.right, 0.1f);
    const auto hit = static_cast<std::size_t>(0.5 * kRate);
    out.left[hit] = 1.0f;
    const Frames dry = out;
    run(chain, out, 512);
    const auto delay = static_cast<std::size_t>(kLatency);
    CHECK(decibels(std::abs(out.left[hit + delay])) == Catch::Approx(-12.0).margin(1e-4));
    // Before the lookahead, nothing taken off.
    CHECK(out.left[hit + delay - 300] == dry.left[hit - 300]);
    // The gain on a frame: what came out over what went in.
    const auto gainAt = [&](std::size_t at) {
        return static_cast<double>(out.right[at + delay]) / static_cast<double>(dry.right[at]);
    };
    // 12 dB down at the hit, held over the lookahead after it, then let go
    // with the release's time constant: 1 - 1/e of the reduction back one
    // release time on (the moving averages centre the gain half a lookahead
    // later), all of it after ten.
    const double down = std::pow(10.0, -12.0 / 20.0);
    const auto after = [&](double seconds) {
        return gainAt(hit + 120 + static_cast<std::size_t>(seconds * kRate));
    };
    const double one = after(release / 1000.0);
    CHECK(one > down + (0.55 * (1.0 - down)));
    CHECK(one < down + (0.70 * (1.0 - down)));
    CHECK(after(10.0 * release / 1000.0) > 0.999);
}

TEST_CASE("Limiter: automatic, it lets go slower after limiting long than after a hit",
          "[audio][effects][limiter]") {
    // The same 100 ms release after a hit and after half a second of
    // limiting, measured 150 ms after each ends.
    const auto recovered = [](bool automatic, double seconds) {
        EffectChain chain(std::vector{limiter({{P::kRelease, 100.0},
                                               {P::kAutoRelease, automatic ? 1.0 : 0.0},
                                               {P::kTruePeak, 0.0},
                                               {P::kCeiling, -12.0}})},
                          kRate);
        const auto frames = static_cast<std::size_t>(2.0 * kRate);
        Frames out = silence(frames);
        const auto loud = static_cast<std::size_t>(seconds * kRate);
        for (std::size_t i = 0; i < frames; ++i) {
            out.left[i] = i < loud ? 1.0f : 0.1f; // a square loud, then quiet
            out.right[i] = out.left[i];
        }
        run(chain, out, 512);
        const std::size_t at = loud + static_cast<std::size_t>(0.15 * kRate) + kLatency;
        return static_cast<double>(out.left[at]) / 0.1;
    };
    const double afterHit = recovered(true, 0.004);
    const double afterLong = recovered(true, 0.5);
    INFO(std::format("after a hit {:.3f}, after limiting long {:.3f}", afterHit, afterLong));
    CHECK(afterLong < afterHit - 0.1);
    // Without, the same either way.
    CHECK(recovered(false, 0.5) == Catch::Approx(recovered(false, 0.004)).margin(0.01));
    // And automatic after a hit is as quick as without.
    CHECK(afterHit == Catch::Approx(recovered(false, 0.004)).margin(0.02));
}

TEST_CASE("Limiter: it reports the most it took off in its last block",
          "[audio][effects][limiter]") {
    EffectChain chain(
        std::vector{limiter({{P::kCeiling, -6.0}, {P::kAutoRelease, 0.0}, {P::kTruePeak, 0.0}})},
        kRate);
    CHECK(chain.gainReduction(0) == 0.0f);
    // A sine at full scale under a ceiling of -6 dB: 6 dB off, once settled.
    Frames out = sine(static_cast<std::size_t>(0.5 * kRate), 220.0, 1.0f);
    run(chain, out, 512);
    CHECK(chain.gainReduction(0) == Catch::Approx(6.0).margin(0.05));
    Frames quiet = sine(static_cast<std::size_t>(1.5 * kRate), 220.0, 0.1f);
    run(chain, quiet, 512);
    CHECK(chain.gainReduction(0) < 0.001f);
}

TEST_CASE("Limiter: a ceiling that moves while it limits glides, without a click",
          "[audio][effects][limiter]") {
    // Limiting a sine 6 dB over the ceiling, which changes at once from -6 to
    // -12 dB, then gradually to -3 over half a second.
    Effect effect = limiter({{P::kCeiling, -6.0}, {P::kTruePeak, 1.0}});
    effect.changes.push_back({.parameter = P::kCeiling, .value = -12.0});
    const std::vector<EffectLane> lanes{{.effect = 0,
                                         .parameter = P::kCeiling,
                                         .points = {{.time = 1.0, .value = -12.0},
                                                    {.time = 1.5, .value = -12.0, .gradual = true},
                                                    {.time = 2.0, .value = -3.0}}}};
    EffectChain chain(std::vector{effect}, kRate, lanes);
    REQUIRE(chain.moves());
    constexpr double kFrequency = 220.0;
    Frames out = sine(static_cast<std::size_t>(2.5 * kRate), kFrequency, 1.0f);
    run(chain, out, 441);
    const double w = 2.0 * std::numbers::pi * kFrequency / kRate;
    const double smooth = w * w; // a full-scale sine's
    const double rough = roughness(out.left, kLatency + 64, out.left.size());
    INFO(std::format("{:.6f} against a sine's {:.6f}", rough, smooth));
    CHECK(rough < smooth);
    // It follows the ceiling where it stands.
    const auto at = [&](double seconds) {
        const auto from = static_cast<std::size_t>(seconds * kRate);
        float most = 0.0f;
        for (std::size_t i = from; i < from + 4800; ++i) {
            most = std::max(most, std::abs(out.left[i]));
        }
        return decibels(most);
    };
    CHECK(at(0.5) == Catch::Approx(-6.0).margin(0.1));
    CHECK(at(1.1) == Catch::Approx(-12.0).margin(0.1));
    CHECK(at(2.2) == Catch::Approx(-3.0).margin(0.1));
}

TEST_CASE("Limiter: no denormal numbers, no NaN, and silence once its tail has run",
          "[audio][effects][limiter]") {
    EffectChain chain(std::vector{limiter({{P::kGain, 24.0}, {P::kCeiling, -24.0}})}, kRate);
    Frames quiet = silence(4096);
    run(chain, quiet);
    CHECK(std::ranges::all_of(quiet.left, [](float x) { return x == 0.0f; }));
    CHECK_FALSE(chain.awake());
    // Huge, then tiny, then silence.
    const auto frames = static_cast<std::size_t>(1.0 * kRate);
    Frames out = silence(frames);
    for (std::size_t i = 0; i < 2000; ++i) {
        out.left[i] = (i % 7 < 3) ? 1e6f : -1e6f;
        out.right[i] = 1e-30f;
    }
    for (std::size_t i = 2000; i < 4000; ++i) {
        out.left[i] = 1e-6f;
        out.right[i] = -1e-35f;
    }
    run(chain, out, 256);
    bool finite = true;
    bool denormal = false;
    std::size_t last = 0;
    for (std::size_t i = 0; i < frames; ++i) {
        for (const float x : {out.left[i], out.right[i]}) {
            finite = finite && std::isfinite(x);
            denormal = denormal || (x != 0.0f && std::abs(x) < std::numeric_limits<float>::min());
            last = x != 0.0f ? i : last;
        }
    }
    CHECK(finite);
    CHECK_FALSE(denormal);
    CHECK(decibels(samplePeak(out)) <= -24.0 + 0.1);
    // Its tail is its latency: asleep right after.
    CHECK(last == 3999 + kLatency);
    CHECK_FALSE(chain.awake());
}

TEST_CASE("Limiter: its output does not depend on how the frames are split into blocks",
          "[audio][effects][limiter]") {
    const auto truePeakOn = GENERATE(0.0, 1.0);
    const auto automatic = GENERATE(0.0, 1.0);
    Effect effect = limiter({{P::kGain, 9.0},
                             {P::kRelease, 30.0},
                             {P::kAutoRelease, automatic},
                             {P::kTruePeak, truePeakOn}});
    effect.changes.push_back({.parameter = P::kCeiling, .value = -4.0});
    const std::vector<EffectLane> lanes{
        {.effect = 0,
         .parameter = P::kCeiling,
         .points = {{.time = 0.3, .value = -4.0, .gradual = true}, {.time = 0.6, .value = -0.5}}}};
    const auto frames = static_cast<std::size_t>(1.2 * kRate);
    Frames source = music(frames, 1.0f);
    // A silence long enough to sleep in, then sound again.
    std::fill(source.left.begin() + 20000, source.left.begin() + 30000, 0.0f);
    std::fill(source.right.begin() + 20000, source.right.begin() + 30000, 0.0f);
    Frames reference = source;
    EffectChain one(std::vector{effect}, kRate, lanes);
    run(one, reference, 4800);
    for (const std::size_t block :
         {std::size_t{1}, std::size_t{37}, std::size_t{256}, std::size_t{1000}}) {
        Frames split = source;
        EffectChain chain(std::vector{effect}, kRate, lanes);
        run(chain, split, block);
        INFO(std::format("blocks of {}", block));
        CHECK(split.left == reference.left);
        CHECK(split.right == reference.right);
    }
}

TEST_CASE("Limiter: on a mono chain it limits the one side", "[audio][effects][limiter]") {
    EffectChain chain(std::vector{limiter({{P::kCeiling, -6.0}})}, kRate);
    Frames out = music(static_cast<std::size_t>(0.5 * kRate), 1.5f);
    for (std::size_t at = 0; at < out.left.size(); at += 512) {
        const std::size_t n = std::min<std::size_t>(512, out.left.size() - at);
        chain.process(std::span(out.left).subspan(at, n), std::span<float>());
    }
    Frames mono{.left = out.left, .right = std::vector<float>(out.left.size(), 0.0f)};
    CHECK(decibels(truePeak(mono, kLatency)) <= -6.0 + 0.1);
    CHECK(decibels(samplePeak(mono)) > -6.5);
}

TEST_CASE("Limiter: at the end of the master it takes the soft limiter's place",
          "[audio][effects][limiter]") {
    // EffectChain::limits(): a limiter that runs last.
    using ghostnote::core::UtilityParameter;
    Effect after = Effect::of(EffectKind::Utility);
    after.values[UtilityParameter::kGain] = -3.0;
    Effect unity = Effect::of(EffectKind::Utility);
    Effect bypassed = limiter({});
    bypassed.bypassed = true;
    Frames out = sine(512, 440.0, 0.5f);
    const auto limits = [&](std::vector<Effect> effects) {
        EffectChain chain(effects, kRate);
        Frames frames = out;
        run(chain, frames);
        return chain.limits();
    };
    CHECK(limits({limiter({})}));
    CHECK(limits({after, limiter({})}));
    CHECK(limits({limiter({}), unity})); // a utility at unity does not run
    CHECK_FALSE(limits({limiter({}), after}));
    CHECK_FALSE(limits({bypassed}));
    CHECK_FALSE(limits({after}));
    CHECK_FALSE(limits({}));
}
