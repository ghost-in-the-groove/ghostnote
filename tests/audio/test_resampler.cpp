// SPDX-License-Identifier: AGPL-3.0-or-later
// The windowed-sinc resampler a cabinet's impulse responses go through
// (ADR-0410, section 10).
#include "resampler.hpp"
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>
#include <vector>

using ghostnote::audio::detail::resample;

namespace {

std::vector<float> sine(double frequency, double rate, std::size_t size) {
    std::vector<float> out(size);
    for (std::size_t i = 0; i < size; ++i) {
        out[i] = static_cast<float>(
            std::sin(2.0 * std::numbers::pi * frequency * static_cast<double>(i) / rate));
    }
    return out;
}

// The amplitude of `frequency` in `samples` at `rate`, away from both ends
// (where the kernel runs out of samples): a sine and a cosine fitted by
// least squares, so that no window of whole cycles is needed.
double amplitude(std::span<const float> samples, double frequency, double rate) {
    double cc = 0.0;
    double cs = 0.0;
    double ss = 0.0;
    double xc = 0.0;
    double xs = 0.0;
    for (std::size_t i = samples.size() / 4; i < samples.size() * 3 / 4; ++i) {
        const double phase = 2.0 * std::numbers::pi * frequency * static_cast<double>(i) / rate;
        const double c = std::cos(phase);
        const double s = std::sin(phase);
        cc += c * c;
        cs += c * s;
        ss += s * s;
        xc += static_cast<double>(samples[i]) * c;
        xs += static_cast<double>(samples[i]) * s;
    }
    const double det = (cc * ss) - (cs * cs);
    const double a = ((xc * ss) - (xs * cs)) / det;
    const double b = ((xs * cc) - (xc * cs)) / det;
    return std::hypot(a, b);
}

// The largest difference from a sine of `frequency` at `rate`, away from
// both ends.
double error(std::span<const float> samples, double frequency, double rate) {
    const std::vector<float> wanted = sine(frequency, rate, samples.size());
    double worst = 0.0;
    for (std::size_t i = samples.size() / 4; i < samples.size() * 3 / 4; ++i) {
        worst = std::max(
            worst, std::abs(static_cast<double>(samples[i]) - static_cast<double>(wanted[i])));
    }
    return worst;
}

} // namespace

TEST_CASE("Resampler: equal rates give the samples as they are", "[audio][resampler]") {
    const std::vector<float> in = sine(1000.0, 48000.0, 100);
    CHECK(resample(in, 48000.0, 48000.0) == in);
    CHECK(resample({}, 44100.0, 48000.0).empty());
}

TEST_CASE("Resampler: as many samples as the time takes at the new rate", "[audio][resampler]") {
    const std::vector<float> in(44100, 0.0f);
    CHECK(resample(in, 44100.0, 48000.0).size() == 48000);
    CHECK(resample(in, 44100.0, 96000.0).size() == 96000);
    CHECK(resample(in, 44100.0, 22050.0).size() == 22050);
    CHECK(resample(std::vector<float>(3, 1.0f), 44100.0, 48000.0).size() == 3);
}

TEST_CASE("Resampler: a tone keeps its pitch, level and phase", "[audio][resampler]") {
    struct Case {
        double from;
        double to;
        double frequency;
    };
    for (const Case c : {Case{44100.0, 48000.0, 1000.0}, Case{48000.0, 44100.0, 1000.0},
                         Case{96000.0, 48000.0, 5000.0}, Case{44100.0, 96000.0, 15000.0},
                         Case{48000.0, 44100.0, 18000.0}, Case{22050.0, 48000.0, 440.0}}) {
        CAPTURE(c.from, c.to, c.frequency);
        const std::vector<float> out = resample(sine(c.frequency, c.from, 8192), c.from, c.to);
        CHECK(amplitude(out, c.frequency, c.to) == Catch::Approx(1.0).margin(1e-3));
        CHECK(error(out, c.frequency, c.to) < 1e-3);
    }
}

TEST_CASE("Resampler: going down, what is above the new Nyquist frequency is gone",
          "[audio][resampler]") {
    // 30 kHz at 96 kHz would fold back to 18 kHz at 48 kHz; 23.5 kHz to
    // 24.5 kHz, just over the edge.
    for (const double frequency : {30000.0, 24500.0}) {
        CAPTURE(frequency);
        const std::vector<float> out = resample(sine(frequency, 96000.0, 16384), 96000.0, 48000.0);
        const double folded = 48000.0 - frequency;
        CHECK(20.0 * std::log10(amplitude(out, folded, 48000.0)) < -80.0);
    }
}

TEST_CASE("Resampler: an impulse stays an impulse at its place", "[audio][resampler]") {
    std::vector<float> in(4410, 0.0f);
    in[441] = 1.0f; // 10 ms in
    const std::vector<float> out = resample(in, 44100.0, 48000.0);
    std::size_t peak = 0;
    for (std::size_t i = 1; i < out.size(); ++i) {
        if (std::abs(out[i]) > std::abs(out[peak])) {
            peak = i;
        }
    }
    CHECK(peak == 480);
    // Its energy, scaled by the rates (an impulse up-sampled spreads over
    // more samples of the same band).
    double energy = 0.0;
    for (const float sample : out) {
        energy += static_cast<double>(sample) * static_cast<double>(sample);
    }
    CHECK(energy == Catch::Approx(0.94 * 48000.0 / 44100.0).epsilon(0.02));
}
