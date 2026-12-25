// SPDX-License-Identifier: AGPL-3.0-or-later
// The drive pedals (ADR-0411): the harmonics that tell an overdrive, a
// distortion and a fuzz apart, a fuzz that gates when starved, the aliasing
// each leaves at 2x (playback) and 4x (export), silence kept silent and the
// output the same however the frames are split.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include "saturation_core.hpp"
#include "spectrum.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <numeric>
#include <span>
#include <utility>
#include <vector>

using ghostnote::audio::EffectChain;
using ghostnote::audio::detail::drivePedalSettings;
using ghostnote::audio::detail::SaturationCore;
using ghostnote::audio::detail::SaturationSettings;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using P = ghostnote::core::DrivePedalParameter;

namespace {

constexpr double kRate = 44100.0;
constexpr std::size_t kN = 8192;

void run(const Effect& effect, std::span<float> frames, std::size_t block = 512) {
    const std::vector<Effect> effects{effect};
    EffectChain chain(effects, kRate);
    for (std::size_t at = 0; at < frames.size(); at += block) {
        const std::size_t n = std::min(block, frames.size() - at);
        chain.process(frames.subspan(at, n), {});
    }
}

struct Harmonics {
    double even = 0.0;
    double odd = 0.0;
    double fundamental = 0.0;
};

// Even and odd harmonics' power of a sine of `bin` through `effect`.
Harmonics harmonics(const Effect& effect, std::size_t bin, double amplitude) {
    std::vector<float> frames = ghostnote::test::binSine(bin, kN, 2 * kN, amplitude);
    run(effect, frames);
    const std::vector<double> power =
        ghostnote::test::powers(std::span<const float>(frames).subspan(kN));
    const ghostnote::test::SineSpectrum spectrum = ghostnote::test::sineSpectrum(power, bin);
    Harmonics out;
    out.fundamental = spectrum.harmonics[0];
    for (std::size_t h = 1; h < spectrum.harmonics.size(); ++h) {
        (h % 2 == 1 ? out.even : out.odd) += spectrum.harmonics[h];
    }
    return out;
}

double rms(const Effect& effect, std::size_t bin, double amplitude) {
    std::vector<float> frames = ghostnote::test::binSine(bin, kN, 2 * kN, amplitude);
    run(effect, frames);
    double sum = 0.0;
    for (std::size_t i = kN; i < frames.size(); ++i) {
        const auto sample = static_cast<double>(frames[i]);
        sum += sample * sample;
    }
    return std::sqrt(sum / static_cast<double>(kN));
}

Effect pedal(EffectKind kind) {
    return Effect::of(kind);
}

double aliasing(const SaturationSettings& settings, std::size_t bin, double amplitude) {
    SaturationCore core(kRate, 8);
    core.set(settings, 0);
    std::vector<float> frames = ghostnote::test::binSine(bin, kN, 2 * kN, amplitude);
    for (std::size_t at = 0; at < frames.size(); at += 512) {
        core.process(std::span<float>(frames).subspan(at, 512), {});
    }
    const std::vector<double> power =
        ghostnote::test::powers(std::span<const float>(frames).subspan(kN));
    const auto heard = static_cast<std::size_t>(20000.0 * kN / kRate);
    const ghostnote::test::SineSpectrum spectrum = ghostnote::test::sineSpectrum(power, bin, heard);
    const double all = std::accumulate(spectrum.harmonics.begin(), spectrum.harmonics.end(), 0.0);
    return ghostnote::test::powerDb(spectrum.rest / all);
}

} // namespace

TEST_CASE("drive pedals: harmonics tell the three apart", "[audio][effects][drive-pedals]") {
    constexpr std::size_t bin = 82; // 441 Hz
    const Harmonics over = harmonics(pedal(EffectKind::Overdrive), bin, 0.5);
    const Harmonics dist = harmonics(pedal(EffectKind::Distortion), bin, 0.5);
    const Harmonics fuzz = harmonics(pedal(EffectKind::Fuzz), bin, 0.5);
    const auto db = [](double v) {
        return ghostnote::test::powerDb(v);
    };
    INFO(std::format("overdrive even {:.1f} odd {:.1f}; distortion even {:.1f} odd {:.1f}; fuzz "
                     "even {:.1f} odd {:.1f} (fundamental {:.1f}, {:.1f}, {:.1f}) dB",
                     db(over.even), db(over.odd), db(dist.even), db(dist.odd), db(fuzz.even),
                     db(fuzz.odd), db(over.fundamental), db(dist.fundamental),
                     db(fuzz.fundamental)));
    // The overdrive is asymmetric: its even harmonics are heard.
    CHECK(db(over.even / over.odd) > -12.0);
    // The distortion is nearly symmetric: odd harmonics lead by far.
    CHECK(db(dist.even / dist.odd) < db(over.even / over.odd) - 6.0);
    // More gain: more harmonics against the fundamental, in each step up.
    CHECK(db((dist.even + dist.odd) / dist.fundamental) >
          db((over.even + over.odd) / over.fundamental) + 3.0);
    // The fuzz is asymmetric and hard: even harmonics as strong as the
    // overdrive's, and its total as dense as the distortion's.
    CHECK(db(fuzz.even / fuzz.odd) > db(dist.even / dist.odd) + 6.0);
    CHECK(db((fuzz.even + fuzz.odd) / fuzz.fundamental) >
          db((over.even + over.odd) / over.fundamental) + 3.0);
}

TEST_CASE("drive pedals: a starved fuzz gates the quiet and passes the loud",
          "[audio][effects][drive-pedals]") {
    constexpr std::size_t bin = 82;
    Effect fuzz = pedal(EffectKind::Fuzz);
    fuzz.values[P::kDrive] = 12.0;
    fuzz.values[P::kLevel] = 0.0;
    const auto quietToLoud = [&](double starve) {
        fuzz.values[P::kStarve] = starve;
        return 20.0 * std::log10(rms(fuzz, bin, 0.01) / rms(fuzz, bin, 0.5));
    };
    const double fed = quietToLoud(0.0);
    const double starved = quietToLoud(100.0);
    INFO(std::format("quiet against loud: fed {:.1f} dB, starved {:.1f} dB", fed, starved));
    // Fed, the quiet sound is only as much lower as the loud one hits the
    // curve; starved, it is gated far below.
    CHECK(starved < fed - 20.0);
    CHECK(starved < -50.0);
}

TEST_CASE("drive pedals: the aliasing at 2x and 4x stays within limits",
          "[audio][effects][drive-pedals]") {
    // Each pedal at its default values, a sine at -6 dBFS swept from 1 to
    // 15 kHz: what folds back below 20 kHz against the harmonics.
    for (const EffectKind kind :
         {EffectKind::Overdrive, EffectKind::Distortion, EffectKind::Fuzz}) {
        const Effect effect = pedal(kind);
        for (double f = 1000.0; f < 16000.0; f *= 1.57) {
            const auto bin = static_cast<std::size_t>(f * kN / kRate) | 1U;
            const double hz = static_cast<double>(bin) * kRate / kN;
            SaturationSettings two = drivePedalSettings(kind, effect.values, false);
            SaturationSettings four = drivePedalSettings(kind, effect.values, true);
            const double a2 = aliasing(two, bin, 0.5);
            const double a4 = aliasing(four, bin, 0.5);
            INFO(std::format("{} at {:.0f} Hz: 2x {:.1f}, 4x {:.1f} dB",
                             ghostnote::core::nameOf(kind), hz, a2, a4));
            CHECK(two.factor == 2);
            CHECK(four.factor == 4);
            CHECK(a2 < (hz <= 5000.0 ? -40.0 : -20.0));
            CHECK(a4 < (hz <= 5000.0 ? -55.0 : -35.0));
            // Near the noise floor the order means nothing.
            CHECK((a4 < a2 || a2 < -100.0));
        }
    }
}

TEST_CASE("drive pedals: silence stays silent and the split does not matter",
          "[audio][effects][drive-pedals]") {
    for (const EffectKind kind :
         {EffectKind::Overdrive, EffectKind::Distortion, EffectKind::Fuzz}) {
        Effect effect = pedal(kind);
        if (kind == EffectKind::Fuzz) {
            effect.values[P::kStarve] = 40.0;
        }
        INFO(ghostnote::core::nameOf(kind));
        std::vector<float> silence(20000, 0.0f);
        run(effect, silence);
        CHECK(std::ranges::all_of(silence, [](float s) { return s == 0.0f; }));

        std::vector<float> whole = ghostnote::test::binSine(37, kN, 12000, 0.4);
        std::vector<float> split = whole;
        run(effect, whole, 12000);
        run(effect, split, 97);
        CHECK(whole == split);
    }
}

TEST_CASE("drive pedals: a drive that jumps is no burst over both its ends",
          "[audio][effects][drive-pedals]") {
    for (const EffectKind kind :
         {EffectKind::Overdrive, EffectKind::Distortion, EffectKind::Fuzz}) {
        for (const auto& [from, to] : {std::pair{30.0, 0.0}, std::pair{0.0, 30.0}}) {
            INFO(ghostnote::core::nameOf(kind) << " from " << from << " to " << to);
            Effect effect = pedal(kind);
            effect.values[P::kDrive] = from;
            EffectChain chain(std::vector{effect}, kRate);
            std::vector<float> frames = ghostnote::test::binSine(61, kN, 3 * kN, 0.25);
            const auto peak = [&](std::size_t first, std::size_t end) {
                double most = 0.0;
                for (std::size_t i = first; i < end; ++i) {
                    most = std::max(most, static_cast<double>(std::abs(frames[i])));
                }
                return most;
            };
            chain.process(std::span<float>(frames).first(kN), {});
            effect.values[P::kDrive] = to;
            REQUIRE(chain.update(std::vector{effect}));
            chain.process(std::span<float>(frames).subspan(kN), {});
            CHECK(peak(kN, 2 * kN) < 2.0 * std::max(peak(kN / 2, kN), peak((5 * kN) / 2, 3 * kN)));
        }
    }
}

TEST_CASE("drive pedals: the level knob moves the output", "[audio][effects][drive-pedals]") {
    Effect effect = pedal(EffectKind::Overdrive);
    const double base = rms(effect, 82, 0.5);
    effect.values[P::kLevel] = -6.0;
    const double lower = rms(effect, 82, 0.5);
    CHECK(std::abs(20.0 * std::log10(lower / base) + 6.0) < 0.2);
}
