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
#include <cmath>
#include <complex>
#include <cstddef>
#include <format>
#include <numbers>
#include <numeric>
#include <span>
#include <vector>

using ghostnote::audio::EffectChain;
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
