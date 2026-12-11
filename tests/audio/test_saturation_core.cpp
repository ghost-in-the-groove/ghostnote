// SPDX-License-Identifier: AGPL-3.0-or-later
// The saturation core (ADR-0344): the aliasing a sine sweep leaves through the
// shaper at 2x and 4x against an 8x reference, what the antialiasing saves,
// DC taken off, the latency as reported, the emphasis undone, silence kept
// silent and the output the same however the frames are split; and, in a
// table, saturating blocks in a row each on its own section or sharing one
// (ADR-0410, section 4).
#include "amp_core.hpp"
#include "oversampler.hpp"
#include "saturation_core.hpp"
#include "spectrum.hpp"
#include "stages_in_a_row.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <format>
#include <memory>
#include <numbers>
#include <numeric>
#include <span>
#include <string>
#include <vector>

using ghostnote::audio::detail::AmpCore;
using ghostnote::audio::detail::Curve;
using ghostnote::audio::detail::Oversampler;
using ghostnote::audio::detail::SaturationCore;
using ghostnote::audio::detail::SaturationSettings;

namespace {

constexpr double kRate = 44100.0;
constexpr std::size_t kN = 8192; // the spectrum's size

// The bins of a sweep from 1 to 15 kHz, each odd so that no folded harmonic
// lands on another's bin.
std::vector<std::size_t> sweepBins() {
    std::vector<std::size_t> bins;
    for (double f = 1000.0; f < 16000.0; f *= 1.57) {
        auto bin = static_cast<std::size_t>(f * kN / kRate);
        bins.push_back(bin | 1U);
    }
    return bins;
}

// Runs `core` over `frames` in blocks of 512.
void run(SaturationCore& core, std::span<float> frames) {
    for (std::size_t at = 0; at < frames.size(); at += 512) {
        const std::size_t n = std::min<std::size_t>(512, frames.size() - at);
        core.process(frames.subspan(at, n), {});
    }
}

// What a sine of `bin` and `amplitude` leaves through a core of `settings`:
// its harmonics and what folded back, in its steady state.
ghostnote::test::SineSpectrum through(const SaturationSettings& settings, std::size_t bin,
                                      double amplitude) {
    SaturationCore core(kRate, 8);
    core.set(settings, 0);
    // The first kN frames let the DC blocker settle.
    std::vector<float> frames = ghostnote::test::binSine(bin, kN, 2 * kN, amplitude);
    run(core, frames);
    const std::vector<double> power =
        ghostnote::test::powers(std::span<const float>(frames).subspan(kN));
    // What folds into the band heard, up to 20 kHz; between 20 and 22 kHz
    // is the filters' transition band, where anything left folds back
    // above 20 kHz whatever the factor.
    const auto heard = static_cast<std::size_t>(20000.0 * kN / kRate);
    return ghostnote::test::sineSpectrum(power, bin, heard);
}

// What folded back below 20 kHz against the harmonics, in dB.
double aliasing(const SaturationSettings& settings, std::size_t bin, double amplitude) {
    const ghostnote::test::SineSpectrum spectrum = through(settings, bin, amplitude);
    const double harmonics =
        std::accumulate(spectrum.harmonics.begin(), spectrum.harmonics.end(), 0.0);
    return ghostnote::test::powerDb(spectrum.rest / harmonics);
}

SaturationSettings driven(Curve curve, double driveDb, std::size_t factor, bool antialiased) {
    SaturationSettings settings;
    settings.curve = curve;
    settings.drive = std::pow(10.0, driveDb / 20.0);
    settings.factor = factor;
    settings.antialiased = antialiased;
    return settings;
}

const char* curveName(Curve curve) {
    switch (curve) {
    case Curve::Soft:
        return "soft";
    case Curve::Hard:
        return "hard";
    case Curve::Fold:
        return "fold";
    case Curve::Steps:
        return "steps";
    }
    return "";
}

} // namespace

TEST_CASE("saturation core: the aliasing a sweep leaves at 2x and 4x against an 8x reference",
          "[audio][saturation]") {
    // A sine at -6 dBFS driven 24 dB into each curve, swept from 1 to 15 kHz:
    // what folds back below 20 kHz, against the harmonics. The limits are
    // ADR-0344's figures with a few dB to spare, antialiased 8x the
    // reference. For the hard curve, whose aliasing matters most, antialiased
    // 2x folds back no more than a plain one at 4x, give or take 6 dB.
    struct Limit {
        double upTo5k;  // the most, for a sine up to 5 kHz
        double upTo15k; // the most, for any
    };
    constexpr Limit k2x{.upTo5k = -45.0, .upTo15k = -25.0};
    constexpr Limit k4x{.upTo5k = -58.0, .upTo15k = -40.0};
    constexpr Limit k8x{.upTo5k = -80.0, .upTo15k = -65.0};
    for (const Curve curve : {Curve::Soft, Curve::Hard}) {
        for (const std::size_t bin : sweepBins()) {
            const double f = static_cast<double>(bin) * kRate / kN;
            const double a2 = aliasing(driven(curve, 24.0, 2, true), bin, 0.5);
            const double a4 = aliasing(driven(curve, 24.0, 4, true), bin, 0.5);
            const double a8 = aliasing(driven(curve, 24.0, 8, true), bin, 0.5);
            const double p4 = aliasing(driven(curve, 24.0, 4, false), bin, 0.5);
            INFO(std::format("{} at {:.0f} Hz: antialiased 2x {:.1f}, 4x {:.1f}, 8x {:.1f}, "
                             "plain 4x {:.1f} dB",
                             curveName(curve), f, a2, a4, a8, p4));
            const bool low = f <= 5000.0;
            CHECK(a2 < (low ? k2x.upTo5k : k2x.upTo15k));
            CHECK(a4 < (low ? k4x.upTo5k : k4x.upTo15k));
            CHECK(a8 < (low ? k8x.upTo5k : k8x.upTo15k));
            CHECK(a4 < a2);
            if (curve == Curve::Hard) {
                CHECK(a2 < p4 + 6.0);
            }
        }
    }
}

TEST_CASE("saturation core: what the fold and the steps fold back at 2x and 4x",
          "[audio][saturation]") {
    // As above, the measures of ADR-0425 with a few dB to spare. The fold's
    // harmonics end near the 10th at this drive: far below a clip's
    // aliasing while they stay under the high rate, above it from 9 kHz.
    // The steps' edges reach up without end: a little more than the clip
    // below 4 kHz, less above; 4x folds back less than 2x wherever 2x stands
    // above the floor (-100 dB here).
    for (const std::size_t bin : sweepBins()) {
        const double f = static_cast<double>(bin) * kRate / kN;
        const double fold2 = aliasing(driven(Curve::Fold, 24.0, 2, true), bin, 0.5);
        const double fold4 = aliasing(driven(Curve::Fold, 24.0, 4, true), bin, 0.5);
        const double steps2 = aliasing(driven(Curve::Steps, 24.0, 2, true), bin, 0.5);
        const double steps4 = aliasing(driven(Curve::Steps, 24.0, 4, true), bin, 0.5);
        INFO(std::format("at {:.0f} Hz: fold 2x {:.1f}, 4x {:.1f}; steps 2x {:.1f}, 4x {:.1f} dB",
                         f, fold2, fold4, steps2, steps4));
        if (f < 7000.0) {
            CHECK(fold2 < -60.0);
        }
        if (f < 10000.0) {
            CHECK(fold4 < -75.0);
        }
        CHECK(fold4 < -45.0);
        if (fold2 > -90.0) {
            CHECK(fold4 < fold2);
        }
        CHECK(steps2 < -38.0);
        CHECK(steps4 < -42.0);
        CHECK(steps4 < steps2);
    }
}

TEST_CASE("saturation core: the DC a bias leaves is taken off", "[audio][saturation]") {
    SaturationSettings settings = driven(Curve::Soft, 12.0, 2, true);
    settings.bias = 0.6;
    SaturationCore core(kRate, 4);
    core.set(settings, 0);
    std::vector<float> frames = ghostnote::test::binSine(37, 4096, 44100, 0.5); // 398 Hz
    run(core, frames);
    // Over the last whole periods, after the blocker has settled.
    const std::span<const float> tail = std::span<const float>(frames).subspan(44100 - 4096);
    const double mean = std::accumulate(tail.begin(), tail.end(), 0.0) / 4096.0;
    CHECK(std::abs(mean) < 1e-4);
}

TEST_CASE("saturation core: a clean setting is late by the latency it reports",
          "[audio][saturation]") {
    const std::size_t factor = GENERATE(std::size_t{2}, std::size_t{4});
    // Driven by almost nothing, the curve is a straight line.
    SaturationSettings settings = driven(Curve::Soft, 0.0, factor, true);
    settings.drive = 1e-3;
    settings.makeup = 1e3;
    settings.dcCut = 0.0;
    SaturationCore core(kRate, 4);
    core.set(settings, 0);
    const double latency = core.latency();
    CHECK(latency > 3.0);
    CHECK(latency < 7.0);
    constexpr std::size_t bin = 13;
    std::vector<float> frames = ghostnote::test::binSine(bin, 8192, 2 * 8192, 0.1);
    const std::vector<float> in = frames;
    run(core, frames);
    std::complex<double> out = 0.0;
    std::complex<double> was = 0.0;
    const double w = 2.0 * std::numbers::pi * bin / 8192.0;
    for (std::size_t i = 8192; i < frames.size(); ++i) {
        out += static_cast<double>(frames[i]) * std::polar(1.0, -w * static_cast<double>(i));
        was += static_cast<double>(in[i]) * std::polar(1.0, -w * static_cast<double>(i));
    }
    CHECK(std::abs(out) == Catch::Approx(std::abs(was)).epsilon(1e-3));
    CHECK(-std::arg(out / was) / w == Catch::Approx(latency).margin(0.02));
}

TEST_CASE("saturation core: the emphasis is undone on the dry sound", "[audio][saturation]") {
    SaturationSettings settings = driven(Curve::Soft, 24.0, 2, true);
    settings.lowShelf = 4.0;   // +12 dB
    settings.highShelf = 0.25; // -12 dB
    settings.mix = 0.0;        // all dry
    SaturationCore core(kRate, 4);
    core.set(settings, 0);
    SaturationSettings plain = settings;
    plain.lowShelf = plain.highShelf = 1.0;
    SaturationCore reference(kRate, 4);
    reference.set(plain, 0);
    std::vector<float> a = ghostnote::test::binSine(17, 1024, 8192, 0.3);
    for (std::size_t i = 0; i < a.size(); ++i) {
        a[i] += static_cast<float>(0.2 * std::sin(0.9 * static_cast<double>(i)));
    }
    std::vector<float> b = a;
    run(core, a);
    run(reference, b);
    double most = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) {
        most = std::max(most, static_cast<double>(std::abs(a[i] - b[i])));
    }
    CHECK(most < 1e-5);
}

TEST_CASE("saturation core: silence stays silent and the split does not matter",
          "[audio][saturation]") {
    SaturationSettings settings = driven(Curve::Soft, 18.0, 2, true);
    settings.bias = 0.6;
    settings.lowCut = 100.0;
    settings.lowShelf = 2.0;
    settings.highLoss = 6000.0;
    settings.highLossPoles = 2;
    settings.bumpGain = 1.4;
    settings.tone = 0.5;
    settings.mix = 0.7;
    settings.output = 0.8;
    const Curve curve = GENERATE(Curve::Soft, Curve::Hard, Curve::Fold, Curve::Steps);
    settings.curve = curve;
    SaturationCore whole(kRate, 4);
    whole.set(settings, 0);
    std::vector<float> silence(3000, 0.0f);
    whole.process(silence, silence);
    CHECK(std::ranges::all_of(silence, [](float s) { return s == 0.0f; }));

    whole.reset();
    std::vector<float> a = ghostnote::test::binSine(71, 1024, 5000, 0.8);
    std::vector<float> b = a;
    whole.process(a, {});
    SaturationCore split(kRate, 4);
    split.set(settings, 0);
    std::size_t at = 0;
    for (const std::size_t size : {1U, 63U, 64U, 65U, 300U, 7U, 1024U, 2000U, 3000U}) {
        const std::size_t n = std::min<std::size_t>(size, b.size() - at);
        split.process(std::span<float>(b).subspan(at, n), {});
        at += n;
    }
    REQUIRE(at == b.size());
    CHECK(a == b);
}

TEST_CASE("saturation core: a glide moves the drive without a jump", "[audio][saturation]") {
    SaturationCore core(kRate, 4);
    SaturationSettings settings = driven(Curve::Soft, 0.0, 2, true);
    core.set(settings, 0);
    std::vector<float> frames(2048, 0.25f);
    core.process(std::span<float>(frames).first(1024), {});
    settings.drive = 8.0;
    core.set(settings, 256);
    core.process(std::span<float>(frames).subspan(1024), {});
    double most = 0.0;
    for (std::size_t i = 1025; i < frames.size(); ++i) {
        most = std::max(most, static_cast<double>(std::abs(frames[i] - frames[i - 1])));
    }
    // A step of the whole change (0.24 to 0.89 at once) would be 0.5 or more.
    CHECK(most < 0.02);
}

TEST_CASE("saturation core: the level is matched at -12 dBFS", "[audio][saturation]") {
    for (const Curve curve : {Curve::Soft, Curve::Hard}) {
        for (const double db : {0.0, 12.0, 24.0, 40.0}) {
            SaturationSettings settings = driven(curve, db, 2, true);
            settings.makeup =
                ghostnote::audio::detail::matchedMakeup(curve, settings.drive, settings.bias);
            SaturationCore core(kRate, 4);
            core.set(settings, 0);
            std::vector<float> frames = ghostnote::test::binSine(23, 1024, 16384, 0.25);
            run(core, frames);
            const std::span<const float> steady = std::span<const float>(frames).subspan(8192);
            double squares = 0.0;
            for (const float s : steady) {
                squares += static_cast<double>(s) * static_cast<double>(s);
            }
            const double rms = std::sqrt(squares / static_cast<double>(steady.size()));
            CHECK(20.0 * std::log10(rms / (0.25 / std::numbers::sqrt2)) ==
                  Catch::Approx(0.0).margin(0.25));
        }
    }
}

TEST_CASE("saturation core: aliasing table", "[.][audio][saturation][table]") {
    for (const Curve curve : {Curve::Soft, Curve::Hard, Curve::Fold, Curve::Steps}) {
        for (const std::size_t bin : sweepBins()) {
            std::string row = std::format("{} {:6.0f} Hz:", curveName(curve),
                                          static_cast<double>(bin) * kRate / kN);
            for (const auto& [factor, smooth] :
                 {std::pair{1, false}, std::pair{2, false}, std::pair{4, false},
                  std::pair{8, false}, std::pair{1, true}, std::pair{2, true}, std::pair{4, true},
                  std::pair{8, true}}) {
                const ghostnote::test::SineSpectrum s = through(
                    driven(curve, 24.0, static_cast<std::size_t>(factor), smooth), bin, 0.5);
                const double h = std::accumulate(s.harmonics.begin(), s.harmonics.end(), 0.0);
                row += std::format(" {}{}x {:6.1f}", smooth ? "a" : "p", factor,
                                   ghostnote::test::powerDb(s.rest / h));
            }
            WARN(row);
        }
    }
}

TEST_CASE("saturation core: the fold and the steps antialiased are their curves' means",
          "[audio][saturation]") {
    using ghostnote::audio::detail::fastSin;
    using ghostnote::audio::detail::Shaper;
    // fastSin against the library, near 0 and far out.
    double worst = 0.0;
    for (int i = -20000; i <= 20000; ++i) {
        const float x = static_cast<float>(i) * 0.0123f;
        worst = std::max(
            worst, std::abs(static_cast<double>(fastSin(x)) - std::sin(static_cast<double>(x))));
    }
    CHECK(worst < 1e-6);
    // The mean of each curve between two inputs, (F(b) - F(a)) / (b - a),
    // against its integral summed finely; and the curve itself when the two
    // are one.
    const auto mean = [](Curve curve, double a, double b) {
        constexpr int kSteps = 200000;
        double sum = 0.0;
        for (int k = 0; k < kSteps; ++k) {
            const double x = a + ((b - a) * (k + 0.5) / kSteps);
            sum += curve == Curve::Fold ? std::sin(x) : std::round(x);
        }
        return sum / kSteps;
    };
    for (const Curve curve : {Curve::Fold, Curve::Steps}) {
        for (const auto& [a, b] : {std::pair{0.1, 0.3}, std::pair{-2.7, 4.2}, std::pair{0.45, 0.55},
                                   std::pair{3.0, -9.5}, std::pair{12.4, 12.6},
                                   std::pair{0.4999, 0.5001}, std::pair{-30.2, -31.7}}) {
            const auto from = static_cast<float>(a);
            const auto to = static_cast<float>(b);
            const float y = Shaper::at(curve, to, from);
            INFO(std::format("{} from {} to {}", curveName(curve), a, b));
            CHECK(static_cast<double>(y) ==
                  Catch::Approx(mean(curve, static_cast<double>(from), static_cast<double>(to)))
                      .margin(2e-5));
        }
        CHECK(Shaper::at(curve, 0.7f, 0.7f) ==
              Catch::Approx(curve == Curve::Fold ? std::sin(0.7) : 1.0).margin(1e-6));
    }
}

namespace {

using ghostnote::core::EffectKind;
using ghostnote::test::InARow;

// What folded back below 20 kHz against the harmonics, in dB, for a sine of
// `bin` and `amplitude` through `chain`, in its steady state.
double aliasingThrough(InARow& chain, std::size_t bin, double amplitude) {
    std::vector<float> frames = ghostnote::test::binSine(bin, kN, 2 * kN, amplitude);
    for (std::size_t at = 0; at < frames.size(); at += 512) {
        chain.process(
            std::span<float>(frames).subspan(at, std::min<std::size_t>(512, frames.size() - at)));
    }
    const std::vector<double> power =
        ghostnote::test::powers(std::span<const float>(frames).subspan(kN));
    const auto heard = static_cast<std::size_t>(20000.0 * kN / kRate);
    const ghostnote::test::SineSpectrum s = ghostnote::test::sineSpectrum(power, bin, heard);
    const double h = std::accumulate(s.harmonics.begin(), s.harmonics.end(), 0.0);
    return ghostnote::test::powerDb(s.rest / h);
}

} // namespace

TEST_CASE("saturation core: aliasing table of drives into the amp, apart and shared",
          "[.][audio][saturation][table]") {
    struct Row {
        const char* name;
        std::vector<EffectKind> drives;
    };
    const std::vector<Row> rows{
        {"overdrive, amp", {EffectKind::Overdrive}},
        {"overdrive, distortion, amp", {EffectKind::Overdrive, EffectKind::Distortion}},
        {"fuzz, amp", {EffectKind::Fuzz}},
        {"saturation at 4x, amp", {EffectKind::Saturation}},
    };
    for (const bool exporting : {false, true}) {
        for (const Row& row : rows) {
            for (const auto& [driveDb, ampGain] : {std::pair{12.0, 50.0}, std::pair{30.0, 80.0}}) {
                for (const double amplitude : {0.1, 0.5}) {
                    double worstApart = -300.0;
                    double worstShared = -300.0;
                    std::string line = std::format(
                        "{}{} drive {:.0f} dB gain {:.0f} % at {:.1f}:", exporting ? "export " : "",
                        row.name, driveDb, ampGain, amplitude);
                    for (const std::size_t bin : sweepBins()) {
                        InARow apart(kRate, row.drives, driveDb, ampGain, false, exporting);
                        InARow shared(kRate, row.drives, driveDb, ampGain, true, exporting);
                        const double a = aliasingThrough(apart, bin, amplitude);
                        const double b = aliasingThrough(shared, bin, amplitude);
                        worstApart = std::max(worstApart, a);
                        worstShared = std::max(worstShared, b);
                        line += std::format(" {:.0f} Hz {:.1f}/{:.1f}",
                                            static_cast<double>(bin) * kRate / kN, a, b);
                    }
                    line += std::format("; worst apart {:.1f}, shared {:.1f} dB", worstApart,
                                        worstShared);
                    WARN(line);
                }
            }
        }
    }
}
