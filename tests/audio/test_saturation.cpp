// SPDX-License-Identifier: AGPL-3.0-or-later
// The saturation effect (ADR-0344) in a chain: the harmonics each style adds,
// the curves they draw, a dry mix bit for bit the frames that came in, a
// blend of dry and wet with no comb, the latency it reports, silence and the
// split.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include "saturation_core.hpp"
#include "spectrum.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <format>
#include <numbers>
#include <numeric>
#include <span>
#include <utility>
#include <vector>

using ghostnote::audio::EffectChain;
using ghostnote::audio::EffectLane;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::SaturationStyle;
using P = ghostnote::core::SaturationParameter;

namespace {

constexpr double kRate = 44100.0;

Effect saturation(SaturationStyle style, double drive = 12.0) {
    Effect effect = Effect::of(EffectKind::Saturation);
    effect.values[P::kStyle] = static_cast<double>(style);
    effect.values[P::kDrive] = drive;
    return effect;
}

// Runs a chain of `effect` over `left` (and `right`, for stereo) in blocks of
// `block` frames.
void run(const Effect& effect, std::span<float> left, std::span<float> right = {},
         std::size_t block = 512) {
    const std::vector<Effect> effects{effect};
    EffectChain chain(effects, kRate);
    for (std::size_t at = 0; at < left.size(); at += block) {
        const std::size_t n = std::min(block, left.size() - at);
        chain.process(left.subspan(at, n), right.empty() ? right : right.subspan(at, n));
    }
}

// The sum of the even harmonics' power and of the odd ones', above the
// fundamental, of a sine of `bin` through `effect`.
struct EvenOdd {
    double even = 0.0;
    double odd = 0.0;
    double second = 0.0;
    double third = 0.0;
};

EvenOdd harmonics(const Effect& effect, std::size_t bin, double amplitude) {
    constexpr std::size_t n = 8192;
    std::vector<float> frames = ghostnote::test::binSine(bin, n, 2 * n, amplitude);
    run(effect, frames);
    const std::vector<double> power =
        ghostnote::test::powers(std::span<const float>(frames).subspan(n));
    const ghostnote::test::SineSpectrum spectrum = ghostnote::test::sineSpectrum(power, bin);
    EvenOdd out;
    for (std::size_t h = 1; h < spectrum.harmonics.size(); ++h) {
        (h % 2 == 1 ? out.even : out.odd) += spectrum.harmonics[h];
    }
    out.second = spectrum.harmonics[1];
    out.third = spectrum.harmonics[2];
    return out;
}

// The amplitude and phase at `bin` cycles over `samples`' size.
std::complex<double> atBin(std::span<const float> samples, std::size_t bin) {
    std::complex<double> sum = 0.0;
    const double w =
        2.0 * std::numbers::pi * static_cast<double>(bin) / static_cast<double>(samples.size());
    for (std::size_t i = 0; i < samples.size(); ++i) {
        sum += static_cast<double>(samples[i]) * std::polar(1.0, -w * static_cast<double>(i));
    }
    return sum * 2.0 / static_cast<double>(samples.size());
}

} // namespace

TEST_CASE("saturation: a tube adds even harmonics first, a clip odd ones", "[audio][saturation]") {
    // A 441 Hz sine at -6 dBFS, at the default drive (12 dB).
    constexpr std::size_t bin = 82;
    const EvenOdd tube = harmonics(saturation(SaturationStyle::Tube), bin, 0.5);
    const EvenOdd clip = harmonics(saturation(SaturationStyle::Clip, 18.0), bin, 0.5);
    const EvenOdd tape = harmonics(saturation(SaturationStyle::Tape), bin, 0.5);
    const EvenOdd warm = harmonics(saturation(SaturationStyle::Warm), bin, 0.5);
    INFO(std::format("tube H2 {:.1f} H3 {:.1f}; clip even {:.1f} odd {:.1f}; tape even {:.1f} "
                     "odd {:.1f}; warm even {:.1f} odd {:.1f} dB",
                     ghostnote::test::powerDb(tube.second), ghostnote::test::powerDb(tube.third),
                     ghostnote::test::powerDb(clip.even), ghostnote::test::powerDb(clip.odd),
                     ghostnote::test::powerDb(tape.even), ghostnote::test::powerDb(tape.odd),
                     ghostnote::test::powerDb(warm.even), ghostnote::test::powerDb(warm.odd)));
    // Tube: the second harmonic over the third, the even ones over the odd.
    CHECK(ghostnote::test::powerDb(tube.second / tube.third) > 3.0);
    CHECK(tube.even > tube.odd);
    // Clip: symmetric, so odd harmonics only.
    CHECK(ghostnote::test::powerDb(clip.even / clip.odd) < -60.0);
    CHECK(ghostnote::test::powerDb(clip.odd / 0.125) > -30.0);
    // Tape is symmetric too: odd harmonics; warm's bias adds some even ones.
    CHECK(tape.odd > 100.0 * tape.even);
    CHECK(warm.even > 100.0 * tape.even);
}

TEST_CASE("saturation: the seven styles draw seven curves", "[audio][saturation]") {
    using ghostnote::audio::detail::SaturationCore;
    using ghostnote::audio::detail::saturationSettings;
    std::vector<std::vector<double>> curves;
    for (const SaturationStyle style :
         {SaturationStyle::Tube, SaturationStyle::Tape, SaturationStyle::Warm,
          SaturationStyle::Clip, SaturationStyle::Fuzz, SaturationStyle::Fold,
          SaturationStyle::Crush}) {
        const Effect effect = saturation(style, 18.0);
        const auto settings = saturationSettings(effect.values, false);
        std::vector<double> curve;
        for (int i = -10; i <= 10; ++i) {
            curve.push_back(SaturationCore::curve(settings, i / 10.0));
        }
        // Each passes through the origin, and all but the fold rise.
        CHECK(curve[10] == Catch::Approx(0.0).margin(1e-12));
        CHECK(std::ranges::is_sorted(curve) == (style != SaturationStyle::Fold));
        curves.push_back(curve);
    }
    for (std::size_t a = 0; a < curves.size(); ++a) {
        for (std::size_t b = a + 1; b < curves.size(); ++b) {
            double most = 0.0;
            for (std::size_t i = 0; i < curves[a].size(); ++i) {
                most = std::max(most, std::abs(curves[a][i] - curves[b][i]));
            }
            INFO(std::format("styles {} and {}", a, b));
            CHECK(most > 0.05);
        }
    }
}

TEST_CASE("saturation: all dry, the frames come out as they went in", "[audio][saturation]") {
    Effect effect = saturation(SaturationStyle::Clip, 30.0);
    effect.values[P::kMix] = 0.0;
    std::vector<float> left = ghostnote::test::binSine(31, 1024, 4096, 0.9);
    std::vector<float> right = ghostnote::test::binSine(57, 1024, 4096, 0.7);
    const std::vector<float> l = left;
    const std::vector<float> r = right;
    run(effect, left, right);
    CHECK(left == l);
    CHECK(right == r);
    CHECK_FALSE(ghostnote::core::changesSound(effect));
    // At an output gain, only the gain.
    effect.values[P::kOutput] = -6.0;
    run(effect, left, right);
    const auto gain = static_cast<float>(std::pow(10.0, -6.0 / 20.0));
    for (std::size_t i = 0; i < left.size(); ++i) {
        CHECK(left[i] == l[i] * gain);
    }
}

TEST_CASE("saturation: a mix moved to 0 ends on the dry frames, bit for bit",
          "[audio][saturation]") {
    std::vector<Effect> effects{saturation(SaturationStyle::Tube, 24.0)};
    EffectChain chain(effects, kRate);
    std::vector<float> frames = ghostnote::test::binSine(31, 1024, 8192, 0.5);
    const std::vector<float> in = frames;
    chain.process(std::span<float>(frames).first(2048), {});
    effects[0].values[P::kMix] = 0.0;
    REQUIRE(chain.update(effects));
    for (std::size_t at = 2048; at < frames.size(); at += 512) {
        chain.process(std::span<float>(frames).subspan(at, 512), {});
    }
    // The mix glides over 256 frames; at the next block the crossing takes
    // 64 more.
    for (std::size_t i = 2048 + 512 + 64; i < frames.size(); ++i) {
        REQUIRE(frames[i] == in[i]);
    }
    // No jump on the way: no step from one frame to the next larger than the
    // driven sound's or the dry sound's own.
    const auto steepest = [&](std::size_t from, std::size_t to) {
        double most = 0.0;
        for (std::size_t i = from; i < to; ++i) {
            most = std::max(most, static_cast<double>(std::abs(frames[i] - frames[i - 1])));
        }
        return most;
    };
    const double driven = steepest(1025, 2048);
    const double dry = steepest(4097, 8192);
    CHECK(steepest(2048, 2048 + 1024) <= std::max(driven, dry) * 1.05);
}

TEST_CASE("saturation: a mix that reaches 0 or leaves it keeps the output's level",
          "[audio][saturation]") {
    const bool toDry = GENERATE(true, false);
    CAPTURE(toDry);
    std::vector<Effect> effects{Effect::of(EffectKind::Saturation)};
    effects[0].values[P::kMix] = toDry ? 50.0 : 0.0;
    EffectChain chain(effects, kRate);
    std::vector<float> frames = ghostnote::test::binSine(31, 1024, 6144, 0.5);
    const auto play = [&](std::size_t from) {
        for (std::size_t at = from; at < from + 2048; at += 512) {
            chain.process(std::span<float>(frames).subspan(at, 512), {});
        }
    };
    play(0);
    effects[0].values[P::kOutput] = -24.0;
    REQUIRE(chain.update(effects));
    play(2048);
    effects[0].values[P::kMix] = toDry ? 0.0 : 50.0;
    REQUIRE(chain.update(effects));
    play(4096);
    const auto peak = [&](std::size_t from) {
        float most = 0.0f;
        for (std::size_t i = from; i < from + 1024; ++i) {
            most = std::max(most, std::abs(frames[i]));
        }
        return most;
    };
    const float before = peak(3072);
    const float after = peak(5120);
    const float crossing = peak(4096);
    INFO(std::format("{:.4f} before, {:.4f} crossing, {:.4f} after", before, crossing, after));
    CHECK(crossing < 1.1f * std::max(before, after));
}

TEST_CASE("saturation: a drive or a style that jumps is no burst over both its ends",
          "[audio][saturation]") {
    // The drive and the makeup that undoes it, half way between two values far
    // apart, once gave together up to 78 dB more than either end.
    const auto burst = [](const Effect& from, const Effect& to, std::size_t bin = 61,
                          double amplitude = 0.25) {
        EffectChain chain(std::vector{from}, kRate);
        std::vector<float> frames = ghostnote::test::binSine(bin, 8192, 24576, amplitude);
        const auto play = [&](std::size_t first, std::size_t end) {
            for (std::size_t at = first; at < end; at += 512) {
                chain.process(std::span<float>(frames).subspan(at, 512), {});
            }
        };
        const auto peak = [&](std::size_t first, std::size_t end) {
            double most = 0.0;
            for (std::size_t i = first; i < end; ++i) {
                most = std::max(most, static_cast<double>(std::abs(frames[i])));
            }
            return most;
        };
        play(0, 8192);
        REQUIRE(chain.update(std::vector{to}));
        play(8192, frames.size());
        return peak(8192, 16384) / std::max(peak(4096, 8192), peak(20480, 24576));
    };
    for (const SaturationStyle style :
         {SaturationStyle::Tube, SaturationStyle::Tape, SaturationStyle::Warm,
          SaturationStyle::Clip, SaturationStyle::Fuzz, SaturationStyle::Fold,
          SaturationStyle::Crush}) {
        for (const double drive : {30.0, 48.0}) {
            CAPTURE(static_cast<int>(style), drive);
            CHECK(burst(saturation(style, drive), saturation(style, 0.0)) < 2.0);
            CHECK(burst(saturation(style, 0.0), saturation(style, drive)) < 2.0);
        }
        CAPTURE(static_cast<int>(style));
        CHECK(burst(saturation(SaturationStyle::Tube, 24.0), saturation(style, 24.0)) < 2.0);
        CHECK(burst(saturation(style, 24.0), saturation(SaturationStyle::Tube, 24.0)) < 2.0);
    }
    // Into a biased curve from one that leaves no offset but its rounding: a
    // quiet sound has none to go on from.
    for (const SaturationStyle style :
         {SaturationStyle::Tape, SaturationStyle::Clip, SaturationStyle::Fold}) {
        for (const double drive : {24.0, 30.0}) {
            CAPTURE(static_cast<int>(style), drive);
            CHECK(burst(saturation(style, drive), saturation(SaturationStyle::Fuzz, drive), 19,
                        0.001) < 1.5);
        }
    }
    // With the dynamics on, each bend keeps its own: a crush's go the other
    // way.
    const auto dynamic = [](SaturationStyle style, double drive) {
        Effect effect = saturation(style, drive);
        effect.values[P::kDynamics] = 100.0;
        return effect;
    };
    for (const SaturationStyle style :
         {SaturationStyle::Tube, SaturationStyle::Tape, SaturationStyle::Fuzz}) {
        for (const double drive : {0.0, 24.0}) {
            CAPTURE(static_cast<int>(style), drive);
            const Effect crush = dynamic(SaturationStyle::Crush, drive);
            CHECK(burst(crush, dynamic(style, drive), 19, 0.9) < 1.5);
            CHECK(burst(dynamic(style, drive), crush, 19, 0.9) < 1.5);
        }
    }
}

TEST_CASE("saturation: a drive moved again while it crosses ends where it was last put",
          "[audio][saturation]") {
    // A fuzz's bias follows its drive, so that all of the curve moves.
    const SaturationStyle style = GENERATE(SaturationStyle::Tube, SaturationStyle::Fuzz);
    CAPTURE(static_cast<int>(style));
    const std::vector<float> sound = ghostnote::test::binSine(61, 8192, 24576, 0.25);
    // From 0 dB to 48 at frame 4096 and, 100 frames on, to `last`.
    const auto moved = [&](double last) {
        EffectChain chain(std::vector{saturation(style, 0.0)}, kRate);
        std::vector<float> frames = sound;
        chain.process(std::span<float>(frames).first(4096), {});
        REQUIRE(chain.update(std::vector{saturation(style, 48.0)}));
        chain.process(std::span<float>(frames).subspan(4096, 100), {});
        REQUIRE(chain.update(std::vector{saturation(style, last)}));
        chain.process(std::span<float>(frames).subspan(4196), {});
        return frames;
    };
    const std::vector<float> back = moved(12.0);
    // The crossing under way goes on as it was, to its end 256 frames on.
    const std::vector<float> on = moved(48.0);
    CHECK(std::equal(back.begin(), back.begin() + 4352, on.begin()));
    std::vector<float> still = sound;
    run(saturation(style, 12.0), still);
    float apart = 0.0f;
    for (std::size_t i = 20480; i < still.size(); ++i) {
        apart = std::max(apart, std::abs(back[i] - still[i]));
    }
    CHECK(apart < 1e-4f);
}

TEST_CASE("saturation: a fuzz's drive that rises along the song leaves no offset, whatever the "
          "blocks",
          "[audio][saturation]") {
    // Each step of the grid crosses to another drive, whose DC blocker goes on
    // from the offset the one before had found.
    Effect effect = saturation(SaturationStyle::Fuzz, 0.0);
    effect.changes.push_back({.parameter = P::kDrive, .value = 0.0});
    const std::vector<EffectLane> lanes{
        {.effect = 0,
         .parameter = P::kDrive,
         .points = {{.time = 0.1, .value = 0.0, .gradual = true}, {.time = 0.6, .value = 30.0}}}};
    std::vector<float> whole = ghostnote::test::binSine(64, 8192, 32768, 0.25);
    std::vector<float> cut = whole;
    const auto play = [&](std::vector<float>& frames, std::span<const std::size_t> sizes) {
        EffectChain chain(std::vector{effect}, kRate, lanes);
        std::size_t next = 0;
        for (std::size_t at = 0; at < frames.size();) {
            const std::size_t n = std::min(sizes[next++ % sizes.size()], frames.size() - at);
            chain.process(std::span<float>(frames).subspan(at, n), {},
                          static_cast<std::int64_t>(at), false);
            at += n;
        }
    };
    play(whole, std::array<std::size_t, 1>{4096});
    play(cut, std::array<std::size_t, 5>{1, 7, 64, 333, 100});
    CHECK(whole == cut);
    double most = 0.0;
    for (std::size_t at = 6144; at + 128 <= whole.size(); at += 128) { // a period each
        const double sum =
            std::accumulate(whole.begin() + static_cast<std::ptrdiff_t>(at),
                            whole.begin() + static_cast<std::ptrdiff_t>(at + 128), 0.0);
        most = std::max(most, std::abs(sum / 128.0));
    }
    CHECK(most < 0.03);
}

TEST_CASE("saturation: values taken asleep stand as in a new chain once it wakes",
          "[audio][saturation]") {
    const bool toDry = GENERATE(true, false);
    CAPTURE(toDry);
    std::vector<Effect> effects{Effect::of(EffectKind::Saturation)};
    effects[0].values[P::kMix] = toDry ? 50.0 : 0.0;
    EffectChain chain(effects, kRate);
    std::vector<float> before = ghostnote::test::binSine(31, 1024, 2048, 0.5);
    chain.process(before, {});
    chain.sleep();
    effects[0].values[P::kOutput] = -24.0;
    effects[0].values[P::kMix] = toDry ? 0.0 : 50.0;
    REQUIRE(chain.update(effects));
    std::vector<float> woken = ghostnote::test::binSine(31, 1024, 2048, 0.5);
    std::vector<float> made = woken;
    chain.process(woken, {});
    run(effects[0], made);
    CHECK(woken == made);
}

TEST_CASE("saturation: all dry, an output that changes during the song does not depend on the "
          "blocks",
          "[audio][saturation]") {
    Effect effect = Effect::of(EffectKind::Saturation);
    effect.values[P::kMix] = 0.0;
    effect.changes.push_back({.parameter = P::kOutput, .value = 0.0});
    const std::vector<EffectLane> lanes{
        {.effect = 0,
         .parameter = P::kOutput,
         .points = {{.time = 0.0, .value = 0.0, .gradual = true}, {.time = 0.1, .value = -24.0}}}};
    std::vector<float> whole = ghostnote::test::binSine(31, 1024, 8192, 0.5);
    std::vector<float> cut = whole;
    const auto play = [&](std::vector<float>& frames, std::span<const std::size_t> sizes) {
        EffectChain chain(std::vector{effect}, kRate, lanes);
        std::size_t next = 0;
        for (std::size_t at = 0; at < frames.size();) {
            const std::size_t n = std::min(sizes[next++ % sizes.size()], frames.size() - at);
            chain.process(std::span<float>(frames).subspan(at, n), {},
                          static_cast<std::int64_t>(at), false);
            at += n;
        }
    };
    play(whole, std::array<std::size_t, 1>{4096});
    play(cut, std::array<std::size_t, 5>{1, 7, 64, 333, 100});
    CHECK(whole == cut);
}

TEST_CASE("saturation: dry and wet blend in phase, with no comb", "[audio][saturation]") {
    // A clip at 0 dB drive bends nothing a sine at -6 dBFS reaches: its wet
    // is its dry, so half of each is the input, late by the latency, at any
    // frequency, as it would not be were the dry not raised with the wet. The
    // shaper's roll-off, corrected, leaves under 0.6 dB at 18 kHz.
    Effect effect = saturation(SaturationStyle::Clip, 0.0);
    effect.values[P::kMix] = 50.0;
    constexpr std::size_t n = 8192;
    for (const std::size_t bin : {std::size_t{37}, std::size_t{371}, std::size_t{1857},
                                  std::size_t{3343}}) { // 200 Hz, 2, 10 and 18 kHz
        std::vector<float> frames = ghostnote::test::binSine(bin, n, 2 * n, 0.5);
        const std::vector<float> in = frames;
        run(effect, frames);
        const std::complex<double> out = atBin(std::span<const float>(frames).subspan(n), bin);
        const std::complex<double> was = atBin(std::span<const float>(in).subspan(n), bin);
        INFO(std::format("bin {}", bin));
        CHECK(20.0 * std::log10(std::abs(out) / std::abs(was)) ==
              Catch::Approx(0.0).margin(bin > 3000 ? 0.6 : 0.1));
    }
}

TEST_CASE("saturation: the chain reports its latency, which the sound shows",
          "[audio][saturation]") {
    const bool four = GENERATE(false, true);
    Effect effect = saturation(SaturationStyle::Clip, 0.0);
    effect.values[P::kOversampling] = four ? 1.0 : 0.0;
    const std::vector<Effect> effects{effect};
    EffectChain chain(effects, kRate);
    constexpr std::size_t n = 8192;
    constexpr std::size_t bin = 19;
    std::vector<float> frames = ghostnote::test::binSine(bin, n, 2 * n, 0.5);
    const std::vector<float> in = frames;
    for (std::size_t at = 0; at < frames.size(); at += 512) {
        chain.process(std::span<float>(frames).subspan(at, 512), {});
    }
    // Whole frames, as the compressor's (ADR-0343): the core's to the nearest.
    const auto latency = static_cast<double>(chain.latency());
    CHECK(latency >= 4.0);
    CHECK(latency <= (four ? 6.0 : 5.0));
    const std::complex<double> out = atBin(std::span<const float>(frames).subspan(n), bin);
    const std::complex<double> was = atBin(std::span<const float>(in).subspan(n), bin);
    const double w = 2.0 * std::numbers::pi * static_cast<double>(bin) / static_cast<double>(n);
    // The DC blocker at 10 Hz leads a 102 Hz sine by a little.
    const double lead = std::atan(10.0 / 102.0) / w;
    CHECK(-std::arg(out / was) / w + lead == Catch::Approx(latency).margin(0.5));
}

TEST_CASE("saturation: silent in, silent out, and the split does not matter",
          "[audio][saturation]") {
    const auto style = GENERATE(SaturationStyle::Tube, SaturationStyle::Tape, SaturationStyle::Warm,
                                SaturationStyle::Clip, SaturationStyle::Fuzz, SaturationStyle::Fold,
                                SaturationStyle::Crush);
    Effect effect = saturation(style, 20.0);
    effect.values[P::kTone] = -40.0;
    effect.values[P::kMix] = 80.0;
    effect.values[P::kClean] = 1.0;
    std::vector<float> silence(4096, 0.0f);
    run(effect, silence, silence);
    CHECK(std::ranges::all_of(silence, [](float s) { return s == 0.0f; }));

    std::vector<float> a(30000, 0.0f);
    const std::vector<float> burst = ghostnote::test::binSine(53, 1024, 3000, 0.6);
    std::copy(burst.begin(), burst.end(), a.begin() + 1000);
    std::vector<float> b = a;
    run(effect, a, {}, 512);
    const std::vector<Effect> effects{effect};
    EffectChain chain(effects, kRate);
    std::size_t at = 0;
    std::size_t size = 1;
    while (at < b.size()) {
        const std::size_t count = std::min(size, b.size() - at);
        chain.process(std::span<float>(b).subspan(at, count), {});
        at += count;
        size = (size * 7 + 3) % 900 + 1;
    }
    CHECK(a == b);
    // Its tail rang out and it fell asleep.
    CHECK_FALSE(chain.awake());
    CHECK(a.back() == 0.0f);
}

TEST_CASE("saturation: the level is matched by default, an estimate", "[audio][saturation]") {
    const auto style = GENERATE(SaturationStyle::Tube, SaturationStyle::Tape, SaturationStyle::Warm,
                                SaturationStyle::Clip, SaturationStyle::Fuzz, SaturationStyle::Fold,
                                SaturationStyle::Crush);
    for (const double drive : {0.0, 12.0, 30.0}) {
        // A 1 kHz sine at -12 dBFS.
        std::vector<float> frames = ghostnote::test::binSine(93, 4096, 16384, 0.25);
        run(saturation(style, drive), frames);
        double squares = 0.0;
        for (std::size_t i = 8192; i < frames.size(); ++i) {
            squares += static_cast<double>(frames[i]) * static_cast<double>(frames[i]);
        }
        const double rms = std::sqrt(squares / 8192.0);
        INFO(std::format("style {} drive {}", static_cast<int>(style), drive));
        // Within 2 dB: the emphasis and the style's filters move it.
        CHECK(std::abs(20.0 * std::log10(rms / (0.25 / std::numbers::sqrt2))) < 2.0);
    }
}

TEST_CASE("saturation: a fuzz is lopsided, a fold reaches high, a crush keeps fewer bits",
          "[audio][saturation]") {
    // A 441 Hz sine at -6 dBFS.
    constexpr std::size_t bin = 82;
    const EvenOdd clip = harmonics(saturation(SaturationStyle::Clip, 18.0), bin, 0.5);
    const EvenOdd fuzz = harmonics(saturation(SaturationStyle::Fuzz, 18.0), bin, 0.5);
    INFO(std::format("clip even {:.1f} odd {:.1f}; fuzz even {:.1f} odd {:.1f} dB",
                     ghostnote::test::powerDb(clip.even), ghostnote::test::powerDb(clip.odd),
                     ghostnote::test::powerDb(fuzz.even), ghostnote::test::powerDb(fuzz.odd)));
    // The fuzz's bias makes even harmonics a clip has none of.
    CHECK(ghostnote::test::powerDb(fuzz.even / fuzz.odd) > -20.0);
    CHECK(fuzz.even > 1e4 * clip.even);

    // The harmonics' mean order: the fold puts its power further up than a
    // clip driven as hard, and further still the harder it is driven.
    const auto meanOrder = [&](const Effect& effect) {
        constexpr std::size_t n = 8192;
        std::vector<float> frames = ghostnote::test::binSine(bin, n, 2 * n, 0.5);
        run(effect, frames);
        const std::vector<double> power =
            ghostnote::test::powers(std::span<const float>(frames).subspan(n));
        const ghostnote::test::SineSpectrum spectrum = ghostnote::test::sineSpectrum(power, bin);
        double weighted = 0.0;
        double total = 0.0;
        for (std::size_t h = 1; h < spectrum.harmonics.size(); ++h) {
            weighted += static_cast<double>(h + 1) * spectrum.harmonics[h];
            total += spectrum.harmonics[h];
        }
        return weighted / total;
    };
    const double clipOrder = meanOrder(saturation(SaturationStyle::Clip, 24.0));
    const double foldOrder = meanOrder(saturation(SaturationStyle::Fold, 24.0));
    const double harderFold = meanOrder(saturation(SaturationStyle::Fold, 36.0));
    INFO(std::format("mean order: clip {:.1f}, fold {:.1f}, fold at 36 dB {:.1f}", clipOrder,
                     foldOrder, harderFold));
    CHECK(foldOrder > clipOrder);
    CHECK(harderFold > foldOrder + 2.0);

    // The crush: as good as clean at 0 dB (16 bits), then the more drive the
    // fewer bits and the more of the sine turned into steps.
    double before = -400.0;
    for (const double drive : {0.0, 16.0, 32.0, 48.0}) {
        const EvenOdd crushed = harmonics(saturation(SaturationStyle::Crush, drive), bin, 0.5);
        const double distortion = ghostnote::test::powerDb((crushed.even + crushed.odd) / 0.125);
        INFO(std::format("crush at {} dB: {:.1f} dB", drive, distortion));
        if (drive == 0.0) {
            CHECK(distortion < -80.0);
        }
        CHECK(distortion > before + 10.0);
        before = distortion;
    }
}

namespace {

// The level of `bin` in the second half of `frames`, in dB below full scale.
double levelAt(std::span<const float> frames, std::size_t bin) {
    const std::size_t n = frames.size() / 2;
    return 20.0 * std::log10(std::abs(atBin(frames.subspan(n), bin)));
}

// The power of a sine of `bin` and `amplitude` through `effect` that is not
// its fundamental, against the fundamental's, in dB.
double distortionDb(const Effect& effect, std::size_t bin, double amplitude) {
    constexpr std::size_t n = 8192;
    std::vector<float> frames = ghostnote::test::binSine(bin, n, 3 * n, amplitude);
    run(effect, frames);
    const std::vector<double> power =
        ghostnote::test::powers(std::span<const float>(frames).subspan(2 * n));
    const ghostnote::test::SineSpectrum spectrum = ghostnote::test::sineSpectrum(power, bin);
    const double others =
        std::accumulate(spectrum.harmonics.begin() + 1, spectrum.harmonics.end(), 0.0) +
        spectrum.rest;
    return ghostnote::test::powerDb(others / spectrum.harmonics[0]);
}

} // namespace

TEST_CASE("saturation: the low cut keeps the lows out of the curve, not out of the dry",
          "[audio][saturation]") {
    // A 102 Hz sine at -6 dBFS through a tube at 0 dB of drive.
    constexpr std::size_t bin = 19;
    constexpr std::size_t n = 8192;
    const auto through = [&](double lowCut, double mix) {
        Effect effect = saturation(SaturationStyle::Tube, 0.0);
        effect.values[P::kLowCut] = lowCut;
        effect.values[P::kMix] = mix;
        std::vector<float> frames = ghostnote::test::binSine(bin, n, 2 * n, 0.5);
        run(effect, frames);
        return levelAt(frames, bin);
    };
    const double plain = through(0.0, 100.0);
    const double cut = through(800.0, 100.0);
    const double half = through(800.0, 50.0);
    INFO(std::format("102 Hz: {:.1f} dB plain, {:.1f} cut at 800 Hz, {:.1f} half wet", plain, cut,
                     half));
    // Two octaves and more below a 12 dB/octave cut, the wet keeps little;
    // half of it wet, the dry half is all that is left, 6 dB down.
    CHECK(cut < plain - 30.0);
    CHECK(half == Catch::Approx(plain - 6.0).margin(0.5));
}

TEST_CASE("saturation: the high cut takes the shaped highs off", "[audio][saturation]") {
    // A clip driven hard by a 441 Hz sine: its odd harmonics reach far up.
    constexpr std::size_t bin = 82;
    const auto above = [&](double highCut) {
        Effect effect = saturation(SaturationStyle::Clip, 24.0);
        effect.values[P::kHighCut] = highCut;
        std::vector<float> frames = ghostnote::test::binSine(bin, 8192, 2 * 8192, 0.5);
        run(effect, frames);
        const std::vector<double> power =
            ghostnote::test::powers(std::span<const float>(frames).subspan(8192));
        const ghostnote::test::SineSpectrum spectrum = ghostnote::test::sineSpectrum(power, bin);
        // From the 15th harmonic (6.6 kHz) up.
        return std::accumulate(spectrum.harmonics.begin() + 14, spectrum.harmonics.end(), 0.0);
    };
    const double open = above(P::kNoHighCut);
    const double cut = above(2000.0);
    INFO(std::format("above 6.6 kHz: {:.1f} dB open, {:.1f} cut at 2 kHz",
                     ghostnote::test::powerDb(open), ghostnote::test::powerDb(cut)));
    CHECK(ghostnote::test::powerDb(cut / open) < -20.0);
}

TEST_CASE("saturation: the dynamics drive loud sounds harder, or quiet ones",
          "[audio][saturation]") {
    // A 441 Hz sine 15 dB below and 6 dB above the reference (-12 dBFS)
    // through a tube at no drive, where its distortion still grows with the
    // level all the way (driven harder, it hardly grows near full scale).
    constexpr std::size_t bin = 82;
    const auto distortion = [&](double dynamics, double amplitude) {
        Effect effect = saturation(SaturationStyle::Tube, 0.0);
        effect.values[P::kDynamics] = dynamics;
        return distortionDb(effect, bin, amplitude);
    };
    const double quiet = 0.25 * std::pow(10.0, -15.0 / 20.0);
    const double loud = 0.25 * std::pow(10.0, 6.0 / 20.0);
    const double quietPlain = distortion(0.0, quiet);
    const double loudPlain = distortion(0.0, loud);
    const double quietUp = distortion(100.0, quiet);
    const double loudUp = distortion(100.0, loud);
    const double quietDown = distortion(-100.0, quiet);
    const double loudDown = distortion(-100.0, loud);
    INFO(std::format("quiet {:.1f} plain, {:.1f} following, {:.1f} reversed; loud {:.1f}, {:.1f}, "
                     "{:.1f} dB",
                     quietPlain, quietUp, quietDown, loudPlain, loudUp, loudDown));
    CHECK(quietUp < quietPlain - 6.0);
    CHECK(loudUp > loudPlain + 3.0);
    CHECK(quietDown > quietPlain + 6.0);
    CHECK(loudDown < loudPlain - 3.0);
    // At the reference the drive is the one set.
    CHECK(distortion(100.0, 0.25) == Catch::Approx(distortion(0.0, 0.25)).margin(0.5));
}

TEST_CASE("saturation: the cuts and the dynamics keep silence silent and the split",
          "[audio][saturation]") {
    const auto style = GENERATE(SaturationStyle::Tube, SaturationStyle::Clip, SaturationStyle::Fuzz,
                                SaturationStyle::Crush);
    const double dynamics = GENERATE(-70.0, 60.0);
    Effect effect = saturation(style, 20.0);
    effect.values[P::kLowCut] = 150.0;
    effect.values[P::kHighCut] = 6000.0;
    effect.values[P::kDynamics] = dynamics;
    effect.values[P::kMix] = 80.0;
    std::vector<float> silence(4096, 0.0f);
    run(effect, silence, silence);
    CHECK(std::ranges::all_of(silence, [](float s) { return s == 0.0f; }));

    std::vector<float> a(40000, 0.0f);
    const std::vector<float> burst = ghostnote::test::binSine(53, 1024, 3000, 0.6);
    std::copy(burst.begin(), burst.end(), a.begin() + 1000);
    // A quieter one after, which the level has to fall to.
    for (std::size_t i = 0; i < 4000; ++i) {
        a[6000 + i] = 0.05f * static_cast<float>(std::sin(0.07 * static_cast<double>(i)));
    }
    std::vector<float> b = a;
    run(effect, a, {}, 512);
    const std::vector<Effect> effects{effect};
    EffectChain chain(effects, kRate);
    std::size_t at = 0;
    std::size_t size = 1;
    while (at < b.size()) {
        const std::size_t count = std::min(size, b.size() - at);
        chain.process(std::span<float>(b).subspan(at, count), {});
        at += count;
        size = (size * 7 + 3) % 900 + 1;
    }
    CHECK(a == b);
    CHECK_FALSE(chain.awake());
    CHECK(a.back() == 0.0f);
}

TEST_CASE("saturation: the cuts and the dynamics move while it plays, smoothly",
          "[audio][saturation]") {
    // Turned on, moved and turned off over a sounding sine: no step from one
    // frame to the next much larger than the sound's own.
    std::vector<Effect> effects{saturation(SaturationStyle::Tube, 18.0)};
    EffectChain chain(effects, kRate);
    std::vector<float> frames = ghostnote::test::binSine(31, 1024, 16384, 0.3);
    const auto steps = std::to_array<std::pair<std::size_t, double>>({{P::kDynamics, 80.0},
                                                                      {P::kLowCut, 300.0},
                                                                      {P::kHighCut, 5000.0},
                                                                      {P::kLowCut, 600.0},
                                                                      {P::kDynamics, -50.0},
                                                                      {P::kHighCut, 2500.0},
                                                                      {P::kDynamics, 0.0}});
    std::size_t at = 0;
    for (std::size_t s = 0; s <= steps.size(); ++s) {
        for (std::size_t k = 0; k < 4; ++k, at += 512) {
            chain.process(std::span<float>(frames).subspan(at, 512), {});
        }
        if (s < steps.size()) {
            effects[0].values[steps[s].first] = steps[s].second;
            REQUIRE(chain.update(effects));
        }
    }
    double most = 0.0;
    std::size_t where = 0;
    double settled = 0.0;
    for (std::size_t i = 1025; i < at; ++i) {
        const double step = std::abs(static_cast<double>(frames[i] - frames[i - 1]));
        if (step > most) {
            most = step;
            where = i;
        }
        if (i < 2048) {
            settled = std::max(settled, step);
        }
    }
    INFO(
        std::format("steepest {:.4f} at frame {}, before any change {:.4f}", most, where, settled));
    CHECK(most < 2.0 * settled);
}

namespace {

// A saturation split into `bands` (2 or 3) at 250 Hz and 3 kHz, every band
// a clip at `drive`, `low` the lows' drive.
Effect banded(double bands, double drive, double low) {
    Effect effect = saturation(SaturationStyle::Clip, drive);
    effect.values[P::kBands] = bands - 1.0;
    effect.values[P::kLowDrive] = low;
    effect.values[P::kLowStyle] = static_cast<double>(SaturationStyle::Clip);
    effect.values[P::kHighDrive] = drive;
    effect.values[P::kHighStyle] = static_cast<double>(SaturationStyle::Clip);
    return effect;
}

} // namespace

TEST_CASE("saturation: its bands add up flat", "[audio][saturation]") {
    // Clips at 0 dB bend nothing a sine at -6 dBFS reaches: three bands, or
    // two, give back the sine at its level (each band's split an allpass).
    const double bands = GENERATE(2.0, 3.0);
    constexpr std::size_t n = 8192;
    for (const std::size_t bin : {std::size_t{19}, std::size_t{93}, std::size_t{371},
                                  std::size_t{1114}, std::size_t{2786}}) { // 100 Hz to 15 kHz
        std::vector<float> frames = ghostnote::test::binSine(bin, n, 2 * n, 0.5);
        const std::vector<float> in = frames;
        run(banded(bands, 0.0, 0.0), frames);
        const double out = levelAt(frames, bin);
        const double was = levelAt(in, bin);
        INFO(std::format("{} bands, bin {}: {:.2f} dB", bands, bin, out - was));
        CHECK(out - was == Catch::Approx(0.0).margin(bin > 2000 ? 0.6 : 0.15));
    }
}

TEST_CASE("saturation: each band bends in its own style", "[audio][saturation]") {
    // The lows clipped hard, the rest clean: a 100 Hz sine comes out bent, a
    // 5 kHz one as it went in.
    const Effect effect = banded(3.0, 0.0, 30.0);
    const double lows = distortionDb(effect, 19, 0.5);
    const double highs = distortionDb(effect, 929, 0.5);
    INFO(std::format("distortion at 100 Hz {:.1f} dB, at 5 kHz {:.1f} dB", lows, highs));
    CHECK(lows > -25.0);
    CHECK(highs < -50.0);
    // The whole sound clipped as the lows are, for comparison.
    CHECK(distortionDb(banded(3.0, 30.0, 30.0), 929, 0.5) > -25.0);
}

TEST_CASE("saturation: a band soloed or muted", "[audio][saturation]") {
    constexpr std::size_t n = 8192;
    const auto level = [&](Effect effect, std::size_t bin) {
        std::vector<float> frames = ghostnote::test::binSine(bin, n, 2 * n, 0.5);
        run(effect, frames);
        return levelAt(frames, bin) - 20.0 * std::log10(0.5);
    };
    // 100 Hz in the lows, 1 kHz in the middle, 8 kHz in the highs.
    constexpr std::size_t low = 19;
    constexpr std::size_t mid = 186;
    constexpr std::size_t high = 1486;
    Effect soloed = banded(3.0, 0.0, 0.0);
    soloed.values[P::kSolo] = static_cast<double>(ghostnote::core::SaturationSolo::Low);
    CHECK(level(soloed, low) > -1.0);
    CHECK(level(soloed, mid) < -24.0);
    CHECK(level(soloed, high) < -40.0);
    Effect muted = banded(3.0, 0.0, 0.0);
    muted.values[P::kMidMute] = 1.0;
    CHECK(level(muted, low) > -1.0);
    CHECK(level(muted, mid) < -20.0);
    CHECK(level(muted, high) > -1.0);
    // With two bands the middle is the rest: muted, the highs go too; a
    // solo of the highs it has not is no solo.
    Effect two = banded(2.0, 0.0, 0.0);
    two.values[P::kMidMute] = 1.0;
    CHECK(level(two, high) < -40.0);
    two.values[P::kMidMute] = 0.0;
    two.values[P::kSolo] = static_cast<double>(ghostnote::core::SaturationSolo::High);
    CHECK(level(two, high) > -1.0);
    CHECK(level(two, low) > -1.0);
    // All dry, a band muted still changes the sound.
    muted.values[P::kMix] = 0.0;
    CHECK(ghostnote::core::changesSound(muted));
    CHECK(level(muted, mid) < -20.0);
}

TEST_CASE("saturation: bands keep silence silent, the split and the latency",
          "[audio][saturation]") {
    const double bands = GENERATE(2.0, 3.0);
    Effect effect = banded(bands, 18.0, 30.0);
    effect.values[P::kLowStyle] = static_cast<double>(SaturationStyle::Tube);
    effect.values[P::kHighStyle] = static_cast<double>(SaturationStyle::Fold);
    effect.values[P::kMix] = 80.0;
    effect.values[P::kHighMute] = 1.0;
    effect.values[P::kDynamics] = 40.0;
    std::vector<float> silence(4096, 0.0f);
    run(effect, silence, silence);
    CHECK(std::ranges::all_of(silence, [](float s) { return s == 0.0f; }));

    std::vector<float> a(40000, 0.0f);
    const std::vector<float> burst = ghostnote::test::binSine(53, 1024, 3000, 0.6);
    std::copy(burst.begin(), burst.end(), a.begin() + 1000);
    std::vector<float> b = a;
    std::vector<float> ar = a;
    std::vector<float> br = a;
    run(effect, a, ar, 512);
    const std::vector<Effect> effects{effect};
    EffectChain chain(effects, kRate);
    std::size_t at = 0;
    std::size_t size = 1;
    while (at < b.size()) {
        const std::size_t count = std::min(size, b.size() - at);
        chain.process(std::span<float>(b).subspan(at, count),
                      std::span<float>(br).subspan(at, count));
        at += count;
        size = (size * 7 + 3) % 900 + 1;
    }
    CHECK(a == b);
    CHECK(ar == br);
    CHECK_FALSE(chain.awake());
    CHECK(a.back() == 0.0f);
    // As late as one band.
    const std::vector<Effect> one{saturation(SaturationStyle::Clip, 18.0)};
    EffectChain plain(one, kRate);
    std::vector<float> frame(64, 0.1f);
    plain.process(frame, {});
    chain.process(frame, {});
    CHECK(chain.latency() == plain.latency());
}

TEST_CASE("saturation: splits, mutes and solos move while it plays, smoothly",
          "[audio][saturation]") {
    std::vector<Effect> effects{banded(3.0, 6.0, 12.0)};
    effects[0].values[P::kStyle] = static_cast<double>(SaturationStyle::Tube);
    EffectChain chain(effects, kRate);
    // A sine with something in every band.
    std::vector<float> frames(16384);
    for (std::size_t i = 0; i < frames.size(); ++i) {
        const auto t = static_cast<double>(i);
        frames[i] = static_cast<float>(0.2 * std::sin(0.012 * t) + 0.1 * std::sin(0.15 * t) +
                                       0.05 * std::sin(0.9 * t));
    }
    const auto steps = std::to_array<std::pair<std::size_t, double>>({{P::kLowSplit, 600.0},
                                                                      {P::kHighMute, 1.0},
                                                                      {P::kHighSplit, 6000.0},
                                                                      {P::kSolo, 2.0},
                                                                      {P::kSolo, 0.0},
                                                                      {P::kHighMute, 0.0},
                                                                      {P::kLowSplit, 120.0}});
    std::size_t at = 0;
    for (std::size_t s = 0; s <= steps.size(); ++s) {
        for (std::size_t k = 0; k < 4; ++k, at += 512) {
            chain.process(std::span<float>(frames).subspan(at, 512), {});
        }
        if (s < steps.size()) {
            effects[0].values[steps[s].first] = steps[s].second;
            REQUIRE(chain.update(effects));
        }
    }
    double most = 0.0;
    double settled = 0.0;
    for (std::size_t i = 1025; i < at; ++i) {
        const double step = std::abs(static_cast<double>(frames[i] - frames[i - 1]));
        most = std::max(most, step);
        if (i < 2048) {
            settled = std::max(settled, step);
        }
    }
    INFO(std::format("steepest {:.4f}, before any change {:.4f}", most, settled));
    CHECK(most < 1.5 * settled);
}

TEST_CASE("saturation: the curve the window draws is made of the numbers the processor runs",
          "[audio][saturation]") {
    using ghostnote::audio::detail::SaturationCore;
    using ghostnote::audio::detail::saturationSettings;
    using ghostnote::core::saturationShape;
    for (const SaturationStyle style :
         {SaturationStyle::Tube, SaturationStyle::Tape, SaturationStyle::Warm,
          SaturationStyle::Clip, SaturationStyle::Fuzz, SaturationStyle::Fold,
          SaturationStyle::Crush}) {
        for (const double drive : {0.0, 9.0, 30.0, 48.0}) {
            for (const double match : {0.0, 1.0}) {
                Effect effect = saturation(style, drive);
                effect.values[P::kMatch] = match;
                effect.values[P::kMix] = 80.0;
                effect.values[P::kOutput] = -3.0;
                const auto settings = saturationSettings(effect.values, false);
                const auto shape = saturationShape(effect.values);
                INFO(std::format("style {} drive {} match {}", static_cast<int>(style), drive,
                                 match));
                CHECK(settings.curve == shape.curve);
                CHECK(settings.drive == shape.drive);
                CHECK(settings.bias == shape.bias);
                CHECK(settings.makeup == shape.makeup);
                CHECK(settings.mix == shape.mix);
                CHECK(settings.output == shape.output);
                for (const double x : {-0.9, -0.2, 0.05, 0.4, 1.0}) {
                    CHECK(SaturationCore::curve(settings, x) == shape.at(x));
                }
            }
        }
    }
}

TEST_CASE("saturation: the harmonics the window shows are those the processor makes",
          "[audio][saturation]") {
    using ghostnote::core::saturationHarmonics;
    using ghostnote::core::saturationShape;
    constexpr std::size_t bin = 186; // about 1 kHz
    constexpr std::size_t n = 8192;
    constexpr double amplitude = 0.5;
    for (const SaturationStyle style :
         {SaturationStyle::Tube, SaturationStyle::Clip, SaturationStyle::Fold}) {
        Effect effect = saturation(style, 18.0);
        effect.values[P::kOversampling] = 1.0; // 4x
        std::vector<float> frames = ghostnote::test::binSine(bin, n, 2 * n, amplitude);
        run(effect, frames);
        const std::vector<double> power =
            ghostnote::test::powers(std::span<const float>(frames).subspan(n));
        const ghostnote::test::SineSpectrum spectrum = ghostnote::test::sineSpectrum(power, bin);
        const auto expected =
            saturationHarmonics(saturationShape(effect.values), 20.0 * std::log10(amplitude));
        for (std::size_t k = 1; k < 6; ++k) {
            const double wanted = static_cast<double>(expected[k] - expected[0]);
            if (wanted < -60.0) {
                continue; // a harmonic the shape has not, or nearly
            }
            const double heard =
                ghostnote::test::powerDb(spectrum.harmonics[k] / spectrum.harmonics[0]);
            INFO(std::format("style {} harmonic {}: window {:.2f} dB, processor {:.2f} dB",
                             static_cast<int>(style), k + 1, wanted, heard));
            CHECK(heard == Catch::Approx(wanted).margin(1.0));
        }
    }
}
