// SPDX-License-Identifier: AGPL-3.0-or-later
// The oversampling (ADR-0344): the half-band filters' design against its
// figures, frames raised and lowered again unchanged but for the latency it
// reports, no images left, silence kept silent, and the output the same
// however the frames are split.
#include "oversampler.hpp"
#include "spectrum.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <numbers>
#include <span>
#include <vector>

using ghostnote::audio::detail::halfBandCoefficients;
using ghostnote::audio::detail::halfBandDelay;
using ghostnote::audio::detail::halfBandResponse;
using ghostnote::audio::detail::Oversampler;

namespace {

constexpr double kRate = 44100.0;

double magnitudeDb(std::span<const double> c, double f) {
    return 20.0 * std::log10(std::abs(halfBandResponse(c, f)) + 1e-300);
}

// The most the response reaches from `from` to `to` (cycles per sample).
double mostDb(std::span<const double> c, double from, double to) {
    double most = -1000.0;
    for (int i = 0; i <= 2000; ++i) {
        const double f = from + ((to - from) * i / 2000.0);
        most = std::max(most, magnitudeDb(c, f));
    }
    return most;
}

// The amplitude and phase of `samples` at `bin` cycles over its size.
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

TEST_CASE("half-band filters: the first stage passes 20 kHz and stops 100 dB from 24.1 kHz",
          "[audio][oversampling]") {
    // At 44.1 kHz the first stage runs at 88.2 kHz: 20 kHz is 0.2268 of it.
    const double transition = 0.25 - (20000.0 / 88200.0);
    const std::vector<double> c = halfBandCoefficients(10, transition);
    REQUIRE(c.size() == 10);
    CHECK(std::ranges::is_sorted(c));
    CHECK(c.front() > 0.0);
    CHECK(c.back() < 1.0);
    CHECK(mostDb(c, 0.25 + transition, 0.5) < -100.0);
    // Allpasses summed: what is not stopped passes whole.
    for (int i = 0; i <= 100; ++i) {
        const double f = (0.25 - transition) * i / 100.0;
        CHECK(std::abs(magnitudeDb(c, f)) < 1e-6);
    }
    // The second and third stages, wider.
    const double second = 0.125 + (transition / 2.0);
    CHECK(mostDb(halfBandCoefficients(6, second), 0.25 + second, 0.5) < -110.0);
    const double third = 0.125 + (second / 2.0);
    CHECK(mostDb(halfBandCoefficients(4, third), 0.25 + third, 0.5) < -95.0);
}

TEST_CASE("half-band filters: the delay at 0 Hz is the phase's slope", "[audio][oversampling]") {
    const std::vector<double> c = halfBandCoefficients(10, 0.0232);
    const double f = 1e-4;
    const double df = 1e-7;
    const double slope =
        -(std::arg(halfBandResponse(c, f + df)) - std::arg(halfBandResponse(c, f))) /
        (2.0 * std::numbers::pi * df);
    CHECK(halfBandDelay(c) == Catch::Approx(slope).epsilon(1e-4));
    CHECK(halfBandDelay(c) == Catch::Approx(3.934).margin(0.001));
}

TEST_CASE("Oversampler: frames come back as they went in, late by the latency it reports",
          "[audio][oversampling]") {
    const std::size_t factor = GENERATE(std::size_t{2}, std::size_t{4}, std::size_t{8});
    Oversampler oversampler(kRate, factor, 8);
    REQUIRE(oversampler.factor() == factor);
    const double latency = oversampler.latency();
    CHECK(latency > 3.0);
    CHECK(latency < 7.0);
    constexpr std::size_t n = 8192;
    for (const std::size_t bin : {std::size_t{19}, std::size_t{1001}, std::size_t{3715}}) {
        // 102 Hz, 5.4 kHz and 20 kHz.
        oversampler.reset();
        std::vector<float> left = ghostnote::test::binSine(bin, n, 2 * n, 0.5);
        std::vector<float> right = left;
        const std::vector<float> in = left;
        std::size_t raised = 0;
        oversampler.process(left, right, [&](std::span<float> l, std::span<float> r) {
            CHECK(l.size() == r.size());
            raised += l.size();
        });
        CHECK(raised == factor * 2 * n);
        CHECK(left == right);
        const std::span<const float> steady = std::span<const float>(left).subspan(n);
        const std::complex<double> out = atBin(steady, bin);
        const std::complex<double> was = atBin(std::span<const float>(in).subspan(n), bin);
        CHECK(std::abs(out) == Catch::Approx(std::abs(was)).epsilon(1e-4));
        if (bin == 19) {
            // At 102 Hz the delay is the one at 0 Hz.
            const double w = 2.0 * std::numbers::pi * static_cast<double>(bin) / n;
            const double delay = -std::arg(out / was) / w;
            CHECK(delay == Catch::Approx(latency).margin(0.01));
        }
    }
}

TEST_CASE("Oversampler: raising leaves no image above the band", "[audio][oversampling]") {
    const std::size_t factor = GENERATE(std::size_t{2}, std::size_t{4});
    Oversampler oversampler(kRate, factor, 4);
    constexpr std::size_t n = 4096;
    constexpr std::size_t bin = 1393; // 15 kHz
    std::vector<float> left = ghostnote::test::binSine(bin, n, 2 * n, 0.5);
    std::vector<float> high;
    oversampler.process(left, {}, [&](std::span<float> l, std::span<float> r) {
        CHECK(r.empty());
        high.insert(high.end(), l.begin(), l.end());
    });
    const std::span<const float> steady = std::span<const float>(high).subspan(factor * n);
    const std::vector<double> power = ghostnote::test::powers(steady);
    const double sine = power[bin];
    CHECK(ghostnote::test::powerDb(sine / 0.125) > -0.01);
    double others = 0.0;
    for (std::size_t k = 0; k < power.size(); ++k) {
        if (k != bin) {
            others += power[k];
        }
    }
    // The images at 29.1 kHz (and at 73.2 and 103.2 kHz for 4x) stopped.
    CHECK(ghostnote::test::powerDb(others / sine) < -95.0);
}

TEST_CASE("Oversampler: silence stays silent and the split does not matter",
          "[audio][oversampling]") {
    const std::size_t factor = GENERATE(std::size_t{2}, std::size_t{4});
    Oversampler whole(kRate, factor, 4);
    std::vector<float> silence(1000, 0.0f);
    whole.process(silence, silence, [](std::span<float>, std::span<float>) {});
    CHECK(std::ranges::all_of(silence, [](float s) { return s == 0.0f; }));

    whole.reset();
    std::vector<float> a = ghostnote::test::binSine(77, 1024, 3000, 0.7);
    std::vector<float> b = a;
    // A tail that fades to nothing: its filters' memory flushed to zero.
    for (std::size_t i = 1500; i < a.size(); ++i) {
        a[i] = b[i] = 0.0f;
    }
    const auto shape = [](std::span<float> l, std::span<float> /*r*/) {
        for (float& s : l) {
            s = std::tanh(3.0f * s);
        }
    };
    whole.process(a, {}, shape);
    Oversampler split(kRate, factor, 4);
    std::size_t at = 0;
    for (const std::size_t size : {1U, 7U, 64U, 100U, 333U, 1U, 512U, 999U, 2000U}) {
        const std::size_t n = std::min<std::size_t>(size, b.size() - at);
        split.process(std::span<float>(b).subspan(at, n), {}, shape);
        at += n;
    }
    REQUIRE(at == b.size());
    CHECK(a == b);
    CHECK(std::abs(a.back()) < 1e-15f);
}

TEST_CASE("Oversampler: at 1x it calls straight through", "[audio][oversampling]") {
    Oversampler oversampler(kRate, 1, 4);
    CHECK(oversampler.factor() == 1);
    CHECK(oversampler.latency() == 0.0);
    std::vector<float> left{1.0f, 2.0f, 3.0f};
    oversampler.process(left, {}, [](std::span<float> l, std::span<float>) {
        for (float& s : l) {
            s *= 2.0f;
        }
    });
    CHECK(left == std::vector<float>{2.0f, 4.0f, 6.0f});
    oversampler.setFactor(4);
    CHECK(oversampler.factor() == 4);
}
