// SPDX-License-Identifier: AGPL-3.0-or-later
// The amp (ADR-0416): the tone stack against its analytic response, the
// harmonics each voicing adds, the aliasing at 4x and 8x, silence kept silent,
// the output the same however the frames are split, and a knob that glides
// without a jump.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include "amp_core.hpp"
#include "spectrum.hpp"
#include <catch2/catch_test_macros.hpp>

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
using ghostnote::audio::detail::AmpCore;
using ghostnote::audio::detail::AmpSettings;
using ghostnote::audio::detail::ampSettings;
using ghostnote::audio::detail::toneStackAnalog;
using ghostnote::audio::detail::toneStackFilter;
using ghostnote::audio::detail::toneStackKnobs;
using ghostnote::audio::detail::toneStackResponse;
using ghostnote::core::AmpVoicing;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using P = ghostnote::core::AmpParameter;

namespace {

constexpr double kRate = 44100.0;
constexpr std::size_t kN = 8192;

double db(double ratio) {
    return 20.0 * std::log10(ratio);
}

Effect amp(AmpVoicing voicing, double gain) {
    Effect effect = Effect::of(EffectKind::Amp);
    effect.values[P::kVoicing] = static_cast<double>(voicing);
    effect.values[P::kGain] = gain;
    return effect;
}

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

double aliasing(const AmpSettings& settings, std::size_t bin, double amplitude) {
    AmpCore core(kRate);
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

TEST_CASE("amp: the tone stack's filter follows its analytic response", "[audio][effects][amp]") {
    struct Setting {
        double bass;
        double middle;
        double treble;
    };
    for (const Setting s : {Setting{50, 50, 50}, Setting{100, 100, 100}, Setting{0, 0, 0},
                            Setting{80, 20, 60}, Setting{20, 90, 10}, Setting{50, 0, 100}}) {
        const auto knobs = toneStackKnobs(s.bass, s.middle, s.treble);
        const auto filter = toneStackFilter(knobs, kRate);
        for (const double f : {30.0, 60.0, 120.0, 250.0, 500.0, 1000.0, 2000.0, 4000.0}) {
            const double analytic = db(std::abs(toneStackAnalog(knobs, f)));
            const double digital = db(std::abs(toneStackResponse(filter, kRate, f)));
            INFO(std::format(
                "bass {} middle {} treble {} at {} Hz: analytic {:.2f} digital {:.2f} dB", s.bass,
                s.middle, s.treble, f, analytic, digital));
            // The bilinear transform bends the frequency axis a little at the
            // top; below 1 kHz it is exact to a hundredth of a dB.
            CHECK(std::abs(analytic - digital) < (f <= 1000.0 ? 0.05 : 0.6));
        }
    }
}

// The transfer function exactly as Yeh and Smith print it (DAFx 2006, eq. 1),
// term by term, with their component values: the reference.
namespace {

std::complex<double> paperResponse(double t, double l, double m, double frequency) {
    constexpr double R1 = 250e3;
    constexpr double R2 = 1e6;
    constexpr double R3 = 25e3;
    constexpr double R4 = 56e3;
    constexpr double C1 = 0.25e-9;
    constexpr double C2 = 20e-9;
    constexpr double C3 = 20e-9;
    const double b1 =
        (t * C1 * R1) + (m * C3 * R3) + (l * (C1 * R2 + C2 * R2)) + (C1 * R3 + C2 * R3);
    const double b2 = (t * (C1 * C2 * R1 * R4 + C1 * C3 * R1 * R4)) -
                      (m * m * (C1 * C3 * R3 * R3 + C2 * C3 * R3 * R3)) +
                      (m * (C1 * C3 * R1 * R3 + C1 * C3 * R3 * R3 + C2 * C3 * R3 * R3)) +
                      (l * (C1 * C2 * R1 * R2 + C1 * C2 * R2 * R4 + C1 * C3 * R2 * R4)) +
                      (l * m * (C1 * C3 * R2 * R3 + C2 * C3 * R2 * R3)) +
                      (C1 * C2 * R1 * R3 + C1 * C2 * R3 * R4 + C1 * C3 * R3 * R4);
    const double b3 = (l * m * (C1 * C2 * C3 * R1 * R2 * R3 + C1 * C2 * C3 * R2 * R3 * R4)) -
                      (m * m * (C1 * C2 * C3 * R1 * R3 * R3 + C1 * C2 * C3 * R3 * R3 * R4)) +
                      (m * (C1 * C2 * C3 * R1 * R3 * R3 + C1 * C2 * C3 * R3 * R3 * R4)) +
                      (t * C1 * C2 * C3 * R1 * R3 * R4) - (t * m * C1 * C2 * C3 * R1 * R3 * R4) +
                      (t * l * C1 * C2 * C3 * R1 * R2 * R4);
    const double a1 = (C1 * R1 + C1 * R3 + C2 * R3 + C2 * R4 + C3 * R4) + (m * C3 * R3) +
                      (l * (C1 * R2 + C2 * R2));
    const double a2 =
        (m * (C1 * C3 * R1 * R3 - C2 * C3 * R3 * R4 + C1 * C3 * R3 * R3 + C2 * C3 * R3 * R3)) +
        (l * m * (C1 * C3 * R2 * R3 + C2 * C3 * R2 * R3)) -
        (m * m * (C1 * C3 * R3 * R3 + C2 * C3 * R3 * R3)) +
        (l * (C1 * C2 * R2 * R4 + C1 * C2 * R1 * R2 + C1 * C3 * R2 * R4 + C2 * C3 * R2 * R4)) +
        (C1 * C2 * R1 * R4 + C1 * C3 * R1 * R4 + C1 * C2 * R3 * R4 + C1 * C2 * R1 * R3 +
         C1 * C3 * R3 * R4 + C2 * C3 * R3 * R4);
    const double a3 = (l * m * (C1 * C2 * C3 * R1 * R2 * R3 + C1 * C2 * C3 * R2 * R3 * R4)) -
                      (m * m * (C1 * C2 * C3 * R1 * R3 * R3 + C1 * C2 * C3 * R3 * R3 * R4)) +
                      (m * (C1 * C2 * C3 * R3 * R3 * R4 + C1 * C2 * C3 * R1 * R3 * R3 -
                            C1 * C2 * C3 * R1 * R3 * R4)) +
                      (l * C1 * C2 * C3 * R1 * R2 * R4) + (C1 * C2 * C3 * R1 * R3 * R4);
    const std::complex<double> s(0.0, 2.0 * std::numbers::pi * frequency);
    return ((b1 * s) + (b2 * s * s) + (b3 * s * s * s)) /
           (1.0 + (a1 * s) + (a2 * s * s) + (a3 * s * s * s));
}

} // namespace

TEST_CASE("amp: the tone stack's coefficients are the paper's", "[audio][effects][amp]") {
    // Yeh and Smith's expressions, term by term, against the amp's analog
    // response, for the knobs as pot positions.
    for (const double t : {0.0, 0.3, 0.5, 1.0}) {
        for (const double l : {0.0, 0.001, 0.2, 1.0}) {
            for (const double m : {0.0, 0.5, 1.0}) {
                const ghostnote::audio::detail::ToneStackKnobs knobs{
                    .treble = t, .bass = l, .middle = m};
                for (const double f : {20.0, 100.0, 400.0, 1500.0, 6000.0}) {
                    const std::complex<double> mine = toneStackAnalog(knobs, f);
                    const std::complex<double> paper = paperResponse(t, l, m, f);
                    INFO(std::format("t {} l {} m {} at {} Hz", t, l, m, f));
                    CHECK(std::abs(mine - paper) <= 1e-9 * std::abs(paper) + 1e-15);
                }
            }
        }
    }
}

TEST_CASE("amp: the tone stack sounds as the network does", "[audio][effects][amp]") {
    const auto at = [](double bass, double middle, double treble, double f) {
        return db(std::abs(toneStackAnalog(toneStackKnobs(bass, middle, treble), f)));
    };
    // It passes nothing at DC, and the treble knob lifts the highs...
    CHECK(at(50, 50, 50, 1.0) < -40.0);
    CHECK(at(50, 50, 100, 8000.0) > at(50, 50, 0, 8000.0) + 10.0);
    // ...the bass knob the lows...
    CHECK(at(100, 50, 50, 40.0) > at(0, 50, 50, 40.0) + 10.0);
    // ...and the middle knob the mids, which a low setting scoops out.
    CHECK(at(100, 100, 50, 800.0) > at(100, 0, 50, 800.0) + 10.0);
    // The knobs lean on each other: the bass moves where the mids sit.
    CHECK(std::abs(at(100, 50, 50, 300.0) - at(0, 50, 50, 300.0)) > 2.0);
    const double trebleWithMids = at(50, 100, 100, 3000.0) - at(50, 100, 0, 3000.0);
    const double trebleWithoutMids = at(50, 0, 100, 3000.0) - at(50, 0, 0, 3000.0);
    CHECK(std::abs(trebleWithMids - trebleWithoutMids) > 0.5);
}

TEST_CASE("amp: harmonics tell the voicings apart", "[audio][effects][amp]") {
    constexpr std::size_t bin = 82; // 441 Hz
    const Harmonics clean = harmonics(amp(AmpVoicing::Clean, 25.0), bin, 0.2);
    const Harmonics crunch = harmonics(amp(AmpVoicing::Crunch, 25.0), bin, 0.2);
    const Harmonics lead = harmonics(amp(AmpVoicing::Lead, 25.0), bin, 0.2);
    const auto total = [](const Harmonics& h) {
        return ghostnote::test::powerDb((h.even + h.odd) / h.fundamental);
    };
    INFO(std::format(
        "clean {:.1f}, crunch {:.1f}, lead {:.1f} dB of harmonics over the fundamental; "
        "even over odd {:.1f}, {:.1f}, {:.1f}",
        total(clean), total(crunch), total(lead), ghostnote::test::powerDb(clean.even / clean.odd),
        ghostnote::test::powerDb(crunch.even / crunch.odd),
        ghostnote::test::powerDb(lead.even / lead.odd)));
    CHECK(total(crunch) > total(clean) + 6.0);
    CHECK(total(lead) > total(crunch) + 1.0);
    // The biased stages leave even harmonics beside the odd ones.
    CHECK(clean.even > 0.0);
    CHECK(ghostnote::test::powerDb(clean.even / clean.odd) > -30.0);
}

TEST_CASE("amp: the gain knob drives the stages harder", "[audio][effects][amp]") {
    constexpr std::size_t bin = 82;
    const auto thd = [&](double gain) {
        const Harmonics h = harmonics(amp(AmpVoicing::Crunch, gain), bin, 0.2);
        return ghostnote::test::powerDb((h.even + h.odd) / h.fundamental);
    };
    CHECK(thd(20.0) < thd(50.0));
    CHECK(thd(50.0) < thd(90.0));
}

TEST_CASE("amp: the aliasing at 4x and 8x stays within limits", "[audio][effects][amp]") {
    for (const AmpVoicing voicing : {AmpVoicing::Clean, AmpVoicing::Crunch, AmpVoicing::Lead}) {
        const Effect effect = amp(voicing, 70.0);
        for (double f = 1000.0; f < 16000.0; f *= 1.57) {
            const auto bin = static_cast<std::size_t>(f * kN / kRate) | 1U;
            const double hz = static_cast<double>(bin) * kRate / kN;
            const double a4 = aliasing(ampSettings(effect.values, false), bin, 0.3);
            const double a8 = aliasing(ampSettings(effect.values, true), bin, 0.3);
            INFO(std::format("voicing {} at {:.0f} Hz: 4x {:.1f}, 8x {:.1f} dB",
                             static_cast<int>(voicing), hz, a4, a8));
            CHECK(a4 < (hz <= 5000.0 ? -50.0 : -30.0));
            CHECK((a8 < a4 || a4 < -100.0));
        }
    }
}

TEST_CASE("amp: silence stays silent and the split does not matter", "[audio][effects][amp]") {
    for (const AmpVoicing voicing : {AmpVoicing::Clean, AmpVoicing::Crunch, AmpVoicing::Lead}) {
        const Effect effect = amp(voicing, 80.0);
        std::vector<float> silence(20000, 0.0f);
        run(effect, silence);
        CHECK(std::ranges::all_of(silence, [](float s) { return s == 0.0f; }));

        std::vector<float> whole = ghostnote::test::binSine(37, kN, 12000, 0.3);
        std::vector<float> split = whole;
        run(effect, whole, 12000);
        run(effect, split, 97);
        CHECK(whole == split);
    }
}

TEST_CASE("amp: a knob turned during the sound glides without a jump", "[audio][effects][amp]") {
    Effect before = amp(AmpVoicing::Crunch, 30.0);
    AmpCore core(kRate);
    core.set(ampSettings(before.values, false), 0);
    std::vector<float> frames = ghostnote::test::binSine(82, kN, 6 * 512, 0.2);
    core.process(std::span<float>(frames).first(3 * 512), {});
    Effect after = before;
    after.values[P::kBass] = 100.0;
    after.values[P::kTreble] = 0.0;
    after.values[P::kMaster] = -12.0;
    core.set(ampSettings(after.values, false), 256);
    core.process(std::span<float>(frames).subspan(3 * 512), {});
    float biggest = 0.0f;
    for (std::size_t i = 3 * 512; i + 1 < frames.size(); ++i) {
        biggest = std::max(biggest, std::abs(frames[i + 1] - frames[i]));
    }
    // A 441 Hz sine's step is small; a jump would be a large part of a unit.
    INFO(std::format("largest step {:.3f}", biggest));
    CHECK(biggest < 0.35f);
}
