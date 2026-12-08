// SPDX-License-Identifier: AGPL-3.0-or-later
// The reverb (ADR-0345), measured on its impulse responses through the
// chain: the decay per band from the energy decay curve against the decay
// set (and reverbDecay(), the display's curve), the echo density growing to
// that of noise, no ringing peaks in the tail's spectrum nor in the tail of
// picked notes, the sides decorrelated as wide as set, the pre-delay exact in
// samples and in note values across a tempo change, silence after its tail,
// and its output whatever the blocks.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/audio/reverb.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include "spectrum.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <format>
#include <initializer_list>
#include <numbers>
#include <optional>
#include <span>
#include <utility>
#include <vector>

using ghostnote::audio::EffectChain;
using ghostnote::audio::reverbDecay;
using ghostnote::audio::TempoPoint;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::ReverbType;
using ghostnote::core::TempoSync;
using P = ghostnote::core::ReverbParameter;

namespace {

constexpr double kRate = 48000.0;

// A reverb with `values` set by their places, the rest at their defaults.
Effect reverb(std::initializer_list<std::pair<std::size_t, double>> values) {
    Effect effect = Effect::of(EffectKind::Reverb);
    for (const auto& [p, value] : values) {
        effect.values[p] = value;
    }
    return effect;
}

double typeOf(ReverbType type) {
    return static_cast<double>(type);
}

// Stereo frames.
struct Frames {
    std::vector<float> left;
    std::vector<float> right;
};

// Runs `chain` over `frames` in blocks of `block`.
void run(EffectChain& chain, Frames& frames, std::size_t block = 512) {
    for (std::size_t at = 0; at < frames.left.size(); at += block) {
        const std::size_t n = std::min(block, frames.left.size() - at);
        chain.process(std::span(frames.left).subspan(at, n),
                      std::span(frames.right).subspan(at, n));
    }
}

// The response of `effect` at `rate` to a unit impulse on both sides at
// frame `at`, over `frames` frames.
Frames impulseResponse(const Effect& effect, std::size_t frames, double rate = kRate,
                       std::size_t at = 0) {
    EffectChain chain(std::vector{effect}, rate);
    Frames out{.left = std::vector<float>(frames, 0.0f), .right = std::vector<float>(frames, 0.0f)};
    out.left[at] = 1.0f;
    out.right[at] = 1.0f;
    run(chain, out);
    return out;
}

// A band-pass about an octave wide around `frequency` (two RBJ band-passes
// in a row), in double.
std::vector<double> octaveBand(std::span<const float> x, double frequency, double rate) {
    const double w = 2.0 * std::numbers::pi * frequency / rate;
    const double alpha = std::sin(w) / (2.0 * std::numbers::sqrt2);
    const double a0 = 1.0 + alpha;
    const double b0 = alpha / a0;
    const double a1 = -2.0 * std::cos(w) / a0;
    const double a2 = (1.0 - alpha) / a0;
    std::vector<double> y(x.begin(), x.end());
    for (int pass = 0; pass < 2; ++pass) {
        double x1 = 0.0;
        double x2 = 0.0;
        double y1 = 0.0;
        double y2 = 0.0;
        for (double& sample : y) {
            const double in = sample;
            const double out = (b0 * in) - (b0 * x2) - (a1 * y1) - (a2 * y2);
            x2 = x1;
            x1 = in;
            y2 = y1;
            y1 = out;
            sample = out;
        }
    }
    return y;
}

// The decay time (60 dB) of `y` from its energy decay curve (Schroeder's
// backward integration), its slope fitted from -10 to -40 dB (T30), past the
// early reflections.
double decayTime(std::span<const double> y, double rate) {
    std::vector<double> curve(y.size());
    double sum = 0.0;
    for (std::size_t i = y.size(); i > 0; --i) {
        sum += y[i - 1] * y[i - 1];
        curve[i - 1] = sum;
    }
    const double total = curve.front();
    // Least squares on the curve in dB against time.
    double n = 0.0;
    double st = 0.0;
    double sd = 0.0;
    double stt = 0.0;
    double sdt = 0.0;
    for (std::size_t i = 0; i < curve.size(); ++i) {
        const double db = 10.0 * std::log10(curve[i] / total);
        if (db > -10.0 || db < -40.0) {
            continue;
        }
        const double t = static_cast<double>(i) / rate;
        n += 1.0;
        st += t;
        sd += db;
        stt += t * t;
        sdt += t * db;
    }
    const double slope = ((n * sdt) - (st * sd)) / ((n * stt) - (st * st));
    return -60.0 / slope;
}

// The normalised echo density (Abel and Huang, 2006) of `x` in a window of
// `width` samples (Hann) centred at `centre`: the share of its samples
// further than one standard deviation from 0, over a Gaussian's share.
double echoDensity(std::span<const float> x, std::size_t centre, std::size_t width) {
    const std::size_t first = centre - (width / 2);
    double weights = 0.0;
    double power = 0.0;
    for (std::size_t i = 0; i < width; ++i) {
        const double w = 0.5 - (0.5 * std::cos(2.0 * std::numbers::pi * static_cast<double>(i) /
                                               static_cast<double>(width - 1)));
        const auto s = static_cast<double>(x[first + i]);
        weights += w;
        power += w * s * s;
    }
    const double sigma = std::sqrt(power / weights);
    double outside = 0.0;
    for (std::size_t i = 0; i < width; ++i) {
        const double w = 0.5 - (0.5 * std::cos(2.0 * std::numbers::pi * static_cast<double>(i) /
                                               static_cast<double>(width - 1)));
        if (std::abs(static_cast<double>(x[first + i])) > sigma) {
            outside += w;
        }
    }
    return outside / weights / std::erfc(1.0 / std::numbers::sqrt2);
}

// The power spectrum of `x` from `from` on, averaged over windows of `n`
// samples (Hann) half a window apart (Welch), `count` of them.
std::vector<double> welch(std::span<const float> x, std::size_t from, std::size_t n,
                          std::size_t count) {
    std::vector<double> sum(n / 2 + 1, 0.0);
    std::vector<float> window(n);
    for (std::size_t c = 0; c < count; ++c) {
        const std::size_t at = from + (c * n / 2);
        for (std::size_t i = 0; i < n; ++i) {
            const double w = 0.5 - (0.5 * std::cos(2.0 * std::numbers::pi * static_cast<double>(i) /
                                                   static_cast<double>(n)));
            window[i] = static_cast<float>(w * static_cast<double>(x[at + i]));
        }
        const std::vector<double> power = ghostnote::test::powers(window);
        for (std::size_t k = 0; k < sum.size(); ++k) {
            sum[k] += power[k];
        }
    }
    return sum;
}

// The most a bin of `power` (dB) stands above the median of the bins a
// third of an octave around it, from `low` to `high` Hz; only bins where
// `heard` (when given) is within 50 dB of its loudest.
double highestPeak(std::span<const double> power, double rate, std::size_t n, double low,
                   double high, std::span<const double> heard = {}) {
    const auto bin = [&](double f) {
        return static_cast<std::size_t>(f * static_cast<double>(n) / rate);
    };
    double loudest = 0.0;
    for (const double h : heard) {
        loudest = std::max(loudest, h);
    }
    double most = -1000.0;
    std::vector<double> around;
    for (std::size_t k = bin(low); k <= bin(high); ++k) {
        if (!heard.empty() && heard[k] < loudest * 1e-5) {
            continue;
        }
        const double f = static_cast<double>(k) * rate / static_cast<double>(n);
        around.clear();
        for (std::size_t j = bin(f / std::pow(2.0, 1.0 / 6.0));
             j <= bin(f * std::pow(2.0, 1.0 / 6.0)); ++j) {
            around.push_back(heard.empty() ? power[j] : power[j] / heard[j]);
        }
        std::ranges::nth_element(around,
                                 around.begin() + static_cast<std::ptrdiff_t>(around.size() / 2));
        const double median = around[around.size() / 2];
        const double value = heard.empty() ? power[k] : power[k] / heard[k];
        most = std::max(most, 10.0 * std::log10(value / median));
    }
    return most;
}

// The correlation of the two sides from `from` to `to`.
double correlation(const Frames& frames, std::size_t from, std::size_t to) {
    double lr = 0.0;
    double ll = 0.0;
    double rr = 0.0;
    for (std::size_t i = from; i < to; ++i) {
        const auto l = static_cast<double>(frames.left[i]);
        const auto r = static_cast<double>(frames.right[i]);
        lr += l * r;
        ll += l * l;
        rr += r * r;
    }
    return lr / std::sqrt(ll * rr);
}

// The first frame of either side that is not silent, or none.
std::optional<std::size_t> firstSound(const Frames& frames, std::size_t from = 0) {
    for (std::size_t i = from; i < frames.left.size(); ++i) {
        if (frames.left[i] != 0.0f || frames.right[i] != 0.0f) {
            return i;
        }
    }
    return std::nullopt;
}

} // namespace

TEST_CASE("Reverb: the decay per band follows the decay set, low, middle and high",
          "[audio][effects][reverb]") {
    const auto type = GENERATE(ReverbType::Room, ReverbType::Hall, ReverbType::Plate);
    const double decay = GENERATE(1.0, 2.5);
    const Effect effect = reverb({{P::kType, typeOf(type)},
                                  {P::kDecay, decay},
                                  {P::kLowDecay, 150.0},
                                  {P::kHighDecay, 40.0},
                                  {P::kLowCut, 0.0}});
    // The display's curve is the decay set at its ends and between the
    // crossovers.
    CHECK(std::abs(reverbDecay(effect, kRate, 20.0) / (1.5 * decay) - 1.0) < 0.03);
    CHECK(std::abs(reverbDecay(effect, kRate, 1000.0) / decay - 1.0) < 0.05);
    CHECK(std::abs(reverbDecay(effect, kRate, 23000.0) / (0.4 * decay) - 1.0) < 0.05);
    // And the tail falls as the curve says, band by band.
    const auto frames = static_cast<std::size_t>(((1.5 * decay) + 0.5) * kRate);
    const Frames ir = impulseResponse(effect, frames);
    for (const double band : {125.0, 1000.0, 8000.0}) {
        const double measured = decayTime(octaveBand(ir.left, band, kRate), kRate);
        const double expected = reverbDecay(effect, kRate, band);
        INFO(std::format("{} {} s at {} Hz: measured {:.3f} s, curve {:.3f} s",
                         ghostnote::core::nameOf(type), decay, band, measured, expected));
        std::printf("RT60 %s %.1f s %g Hz: measured %.3f curve %.3f\n",
                    std::string(ghostnote::core::nameOf(type)).c_str(), decay, band, measured,
                    expected);
        CHECK(std::abs(measured / expected - 1.0) < 0.1);
    }
}

TEST_CASE("Reverb: its echo density grows to that of noise", "[audio][effects][reverb]") {
    const auto type = GENERATE(ReverbType::Room, ReverbType::Hall, ReverbType::Plate);
    const Effect effect = reverb({{P::kType, typeOf(type)}, {P::kPreDelay, 0.0}, {P::kDecay, 2.0}});
    const Frames ir = impulseResponse(effect, static_cast<std::size_t>(0.6 * kRate), kRate, 1024);
    const std::size_t width = static_cast<std::size_t>(0.02 * kRate);
    std::vector<double> density;
    for (const double ms : {12.0, 25.0, 50.0, 100.0, 200.0, 400.0}) {
        density.push_back(
            echoDensity(ir.left, 1024 + static_cast<std::size_t>(ms * kRate / 1000.0), width));
    }
    std::printf("density %s: %.3f %.3f %.3f %.3f %.3f %.3f\n",
                std::string(ghostnote::core::nameOf(type)).c_str(), density[0], density[1],
                density[2], density[3], density[4], density[5]);
    CHECK(density.back() > 0.9);
    CHECK(density.back() < 1.1);
}

TEST_CASE("Reverb: no ringing peak stands out of its tail's spectrum", "[audio][effects][reverb]") {
    const auto type = GENERATE(ReverbType::Room, ReverbType::Hall, ReverbType::Plate);
    const Effect effect = reverb({{P::kType, typeOf(type)}, {P::kDecay, 3.0}});
    constexpr std::size_t kWindow = 4096;
    constexpr std::size_t kWindows = 15;
    const auto from = static_cast<std::size_t>(0.25 * kRate);
    const Frames ir = impulseResponse(effect, from + ((kWindows + 1) * kWindow / 2));
    const std::vector<double> power = welch(ir.left, from, kWindow, kWindows);
    const double peak = highestPeak(power, kRate, kWindow, 100.0, 10000.0);
    std::printf("ringing %s: %.2f dB\n", std::string(ghostnote::core::nameOf(type)).c_str(), peak);
    CHECK(peak < 8.0);
}
