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
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo.hpp>

#include "spectrum.hpp"
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <initializer_list>
#include <numbers>
#include <optional>
#include <span>
#include <utility>
#include <vector>

using ghostnote::audio::EffectChain;
using ghostnote::audio::reverbDecay;
using ghostnote::audio::Sequence;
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

// The decay time (60 dB) of both sides from their energy decay curve (Schroeder's
// backward integration), its slope fitted from -10 to -40 dB (T30), past the
// early reflections.
double decayTime(std::span<const double> left, std::span<const double> right, double rate) {
    std::vector<double> curve(left.size());
    double sum = 0.0;
    for (std::size_t i = left.size(); i > 0; --i) {
        sum += (left[i - 1] * left[i - 1]) + (right[i - 1] * right[i - 1]);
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
                          std::size_t count,
                          const std::function<double(std::size_t)>& weight = {}) {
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
        const double w = weight ? weight(at + (n / 2)) : 1.0;
        for (std::size_t k = 0; k < sum.size(); ++k) {
            sum[k] += w * power[k];
        }
    }
    return sum;
}

// How far (dB) bin `k` of `power` stands above the median of the bins a
// third of an octave around it.
double standsOut(std::span<const double> power, double rate, std::size_t n, std::size_t k) {
    const auto bin = [&](double f) {
        return static_cast<std::size_t>(f * static_cast<double>(n) / rate);
    };
    const double f = static_cast<double>(k) * rate / static_cast<double>(n);
    std::vector<double> around(
        power.begin() + static_cast<std::ptrdiff_t>(bin(f / std::pow(2.0, 1.0 / 6.0))),
        power.begin() + static_cast<std::ptrdiff_t>(bin(f * std::pow(2.0, 1.0 / 6.0)) + 1));
    std::ranges::nth_element(around,
                             around.begin() + static_cast<std::ptrdiff_t>(around.size() / 2));
    return 10.0 * std::log10(power[k] / around[around.size() / 2]);
}

// The most a bin of `power` stands out (as above), from `low` to `high` Hz;
// when `heard` is given, less what the input's own spectrum stood out there
// (within two bins), so that only peaks of the reverb's own count.
double highestPeak(std::span<const double> power, double rate, std::size_t n, double low,
                   double high, std::span<const double> heard = {}) {
    const auto bin = [&](double f) {
        return static_cast<std::size_t>(f * static_cast<double>(n) / rate);
    };
    double most = -1000.0;
    for (std::size_t k = bin(low); k <= bin(high); ++k) {
        double input = 0.0;
        if (!heard.empty()) {
            for (std::size_t j = k - 2; j <= k + 2; ++j) {
                input = std::max(input, standsOut(heard, rate, n, j));
            }
        }
        most = std::max(most, standsOut(power, rate, n, k) - input);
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
    // The plate's tank loops through 0.7 s at the middle space: a band whose
    // decay is shorter than that is its first pass spread out, not a decay,
    // so it is measured from 2.5 s on, and its allpasses' delays, which
    // vary with the frequency, leave it a little further from its curve.
    const auto [type, decay, tolerance] =
        GENERATE(table<ReverbType, double, double>({{ReverbType::Room, 1.0, 0.1},
                                                    {ReverbType::Room, 2.5, 0.1},
                                                    {ReverbType::Hall, 1.0, 0.1},
                                                    {ReverbType::Hall, 2.5, 0.1},
                                                    {ReverbType::Plate, 2.5, 0.12},
                                                    {ReverbType::Plate, 5.0, 0.12}}));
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
        const double measured =
            decayTime(octaveBand(ir.left, band, kRate), octaveBand(ir.right, band, kRate), kRate);
        const double expected = reverbDecay(effect, kRate, band);
        INFO(std::format("{} {} s at {} Hz: measured {:.3f} s, curve {:.3f} s",
                         ghostnote::core::nameOf(type), decay, band, measured, expected));
        CHECK(std::abs(measured / expected - 1.0) < tolerance);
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
    INFO(std::format("{}: {:.3f} {:.3f} {:.3f} {:.3f} {:.3f} {:.3f}", ghostnote::core::nameOf(type),
                     density[0], density[1], density[2], density[3], density[4], density[5]));
    CHECK(density.back() > 0.9);
    CHECK(density.back() < 1.1);
}

TEST_CASE("Reverb: its level hardly changes with its type and decay", "[audio][effects][reverb]") {
    // The energy of its response to an impulse, against the impulse's: so
    // that switching type or decay does not jump in level.
    const auto energy = [](ReverbType type, double decay) {
        const Frames ir = impulseResponse(reverb({{P::kType, typeOf(type)}, {P::kDecay, decay}}),
                                          static_cast<std::size_t>(((2.0 * decay) + 1.0) * kRate));
        double sum = 0.0;
        for (std::size_t i = 0; i < ir.left.size(); ++i) {
            sum += (static_cast<double>(ir.left[i]) * static_cast<double>(ir.left[i])) +
                   (static_cast<double>(ir.right[i]) * static_cast<double>(ir.right[i]));
        }
        return 10.0 * std::log10(sum / 2.0);
    };
    std::vector<double> atDefault;
    for (const ReverbType type : {ReverbType::Room, ReverbType::Hall, ReverbType::Plate}) {
        for (const double decay : {0.5, 1.8, 5.0}) {
            const double db = energy(type, decay);
            INFO(std::format("{} {} s: {:.2f} dB", ghostnote::core::nameOf(type), decay, db));
            CHECK(db > -8.0);
            CHECK(db < -1.0);
            if (decay == 1.8) {
                atDefault.push_back(db);
            }
        }
    }
    CHECK(std::ranges::max(atDefault) - std::ranges::min(atDefault) < 1.0);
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
    INFO(std::format("{}: {:.2f} dB", ghostnote::core::nameOf(type), peak));
    CHECK(peak < 8.0);
}

TEST_CASE("Reverb: its sides are as decorrelated as its width asks", "[audio][effects][reverb]") {
    const auto type = GENERATE(ReverbType::Room, ReverbType::Hall, ReverbType::Plate);
    const auto tail = [&](double width) {
        return impulseResponse(reverb({{P::kType, typeOf(type)}, {P::kWidth, width}}),
                               static_cast<std::size_t>(1.2 * kRate));
    };
    const auto from = static_cast<std::size_t>(0.05 * kRate);
    const auto to = static_cast<std::size_t>(1.2 * kRate);
    // Fed the same on both sides, it answers each side its own way.
    const double wide = correlation(tail(100.0), from, to);
    const double half = correlation(tail(50.0), from, to);
    const Frames mono = tail(0.0);
    INFO(std::format("{}: {:.3f} wide, {:.3f} half", ghostnote::core::nameOf(type), wide, half));
    CHECK(std::abs(wide) < 0.15);
    // Half as wide: (1 - w^2) / (1 + w^2) of two decorrelated sides, 0.6.
    CHECK(half > 0.45);
    CHECK(half < 0.75);
    CHECK(mono.left == mono.right);
}

TEST_CASE("Reverb: its pre-delay is exact in samples", "[audio][effects][reverb]") {
    const double rate = GENERATE(44100.0, 48000.0);
    const auto type = GENERATE(ReverbType::Room, ReverbType::Hall, ReverbType::Plate);
    for (const double ms : {0.0, 7.0, 23.5, 250.0, 500.0}) {
        const Frames ir = impulseResponse(reverb({{P::kType, typeOf(type)}, {P::kPreDelay, ms}}),
                                          static_cast<std::size_t>(0.6 * rate), rate, 100);
        INFO(std::format("{} ms at {} Hz", ms, rate));
        // Nothing before it, the first early reflection on it.
        CHECK(firstSound(ir) == 100 + static_cast<std::size_t>(std::llround(ms * rate / 1000.0)));
    }
}

TEST_CASE("Reverb: a pre-delay in note values follows the tempo, across a change",
          "[audio][effects][reverb]") {
    // Two measures of 4/4 at quarter = 120, then quarter = 60.
    ghostnote::core::Song song;
    song.appendMeasures(4);
    song.measureHeader(2).tempoChanges.push_back(
        ghostnote::core::TempoChange{.tempo = ghostnote::core::Tempo(60.0)});
    const Sequence sequence(song);
    REQUIRE_FALSE(sequence.tempi().empty());
    const auto note = GENERATE(TempoSync::Sixteenth, TempoSync::EighthTriplet,
                               TempoSync::DottedEighth, TempoSync::Quarter);
    const double wholes = ghostnote::core::tempoSyncLength(note)->toDouble();
    // A short decay, so that it sleeps between the two hits.
    const Effect effect = reverb(
        {{P::kPreDelayNote, static_cast<double>(note)}, {P::kPreDelay, 77.0}, {P::kDecay, 0.2}});
    EffectChain chain(std::vector{effect}, kRate, {}, sequence.tempi());
    REQUIRE(chain.moves());
    const auto frames = static_cast<std::size_t>(8.0 * kRate);
    Frames out{.left = std::vector<float>(frames, 0.0f), .right = std::vector<float>(frames, 0.0f)};
    const auto before = static_cast<std::size_t>(1.0 * kRate); // a whole note: 2 s
    const auto after = static_cast<std::size_t>(5.0 * kRate);  // a whole note: 4 s
    out.left[before] = 1.0f;
    out.left[after] = 1.0f;
    for (std::size_t at = 0; at < frames; at += 333) {
        const std::size_t n = std::min<std::size_t>(333, frames - at);
        chain.process(std::span(out.left).subspan(at, n), std::span(out.right).subspan(at, n),
                      static_cast<std::int64_t>(at), false);
    }
    const auto delay = [&](double perWhole) {
        return static_cast<std::size_t>(std::llround(std::min(wholes * perWhole, 0.5) * kRate));
    };
    CHECK(firstSound(out) == before + delay(2.0));
    CHECK(firstSound(out, before + delay(2.0) + 1) < after);
    CHECK(firstSound(out, (before + after) / 2) == after + delay(4.0));
}

TEST_CASE("Reverb: silence in is silence out, and it sleeps once its tail has run",
          "[audio][effects][reverb]") {
    const auto type = GENERATE(ReverbType::Room, ReverbType::Hall, ReverbType::Plate);
    const double decay = GENERATE(0.5, 2.0);
    const Effect effect = reverb({{P::kType, typeOf(type)}, {P::kDecay, decay}});
    EffectChain chain(std::vector{effect}, kRate);
    Frames silence{.left = std::vector<float>(4096, 0.0f), .right = std::vector<float>(4096, 0.0f)};
    run(chain, silence);
    CHECK(std::ranges::all_of(silence.left, [](float x) { return x == 0.0f; }));
    CHECK_FALSE(chain.awake());
    // A hit, then silence: it rings no longer than the tail it worked out,
    // and that tail holds all but 100 dB of it.
    const auto frames = static_cast<std::size_t>(((2.0 * decay) + 1.0) * kRate);
    Frames hit{.left = std::vector<float>(frames, 0.0f), .right = std::vector<float>(frames, 0.0f)};
    hit.left[0] = 1.0f;
    run(chain, hit, 256);
    CHECK_FALSE(chain.awake());
    std::size_t last = 0;
    float peak = 0.0f;
    for (std::size_t i = 0; i < frames; ++i) {
        const float magnitude = std::max(std::abs(hit.left[i]), std::abs(hit.right[i]));
        peak = std::max(peak, magnitude);
        if (magnitude != 0.0f) {
            last = i;
        }
    }
    CHECK(last + 1 < frames);
    // The last tenth of a second it ran is under 100 dB below its peak.
    float end = 0.0f;
    for (std::size_t i = last - std::min<std::size_t>(last, 4800); i <= last; ++i) {
        end = std::max({end, std::abs(hit.left[i]), std::abs(hit.right[i])});
    }
    INFO(std::format("{} {} s: ran {:.3f} s, end {:.1f} dB", ghostnote::core::nameOf(type), decay,
                     static_cast<double>(last) / kRate,
                     20.0 * std::log10(static_cast<double>(end / peak))));
    CHECK(end < peak * 1e-4f);
}

TEST_CASE("Reverb: its output does not depend on how the frames are split into blocks",
          "[audio][effects][reverb]") {
    const auto type = GENERATE(ReverbType::Room, ReverbType::Hall, ReverbType::Plate);
    const Effect effect = reverb({{P::kType, typeOf(type)},
                                  {P::kDecay, 0.4},
                                  {P::kPreDelayNote, static_cast<double>(TempoSync::Sixteenth)},
                                  {P::kSpace, 80.0},
                                  {P::kLowCut, 200.0},
                                  {P::kHighCut, 9000.0},
                                  {P::kBrightness, 40.0},
                                  {P::kMix, 60.0}});
    // Two bursts of noise far enough apart that it sleeps between them.
    const auto frames = static_cast<std::size_t>(2.2 * kRate);
    Frames in{.left = std::vector<float>(frames, 0.0f), .right = std::vector<float>(frames, 0.0f)};
    std::uint32_t state = 12345;
    for (const std::size_t start : {std::size_t{1000}, static_cast<std::size_t>(1.5 * kRate)}) {
        for (std::size_t i = start; i < start + 4000; ++i) {
            state = (state * 1664525U) + 1013904223U;
            in.left[i] = (static_cast<float>(state >> 8U) / 16777216.0f) - 0.5f;
            in.right[i] = 0.5f * in.left[i];
        }
    }
    const auto through = [&](std::size_t block) {
        Frames out = in;
        EffectChain chain(std::vector{effect}, kRate);
        run(chain, out, block);
        return out;
    };
    const Frames whole = through(frames);
    for (const std::size_t block :
         {std::size_t{7}, std::size_t{37}, std::size_t{512}, std::size_t{2048}}) {
        const Frames split = through(block);
        CHECK(split.left == whole.left);
        CHECK(split.right == whole.right);
    }
}

TEST_CASE("Reverb: on a mono chain it gives mono frames, both sides' sum",
          "[audio][effects][reverb]") {
    const Effect effect = reverb({{P::kType, typeOf(ReverbType::Room)}});
    EffectChain mono(std::vector{effect}, kRate);
    EffectChain stereo(std::vector{effect}, kRate);
    std::vector<float> left(24000, 0.0f);
    left[10] = 1.0f;
    Frames both{.left = left, .right = left};
    mono.process(left, {});
    stereo.process(both.left, both.right);
    double most = 0.0;
    for (std::size_t i = 0; i < left.size(); ++i) {
        const double mid =
            0.5 * (static_cast<double>(both.left[i]) + static_cast<double>(both.right[i]));
        most = std::max(most, std::abs(static_cast<double>(left[i]) - mid));
    }
    CHECK(most < 1e-6);
}

TEST_CASE("Reverb: a picked phrase leaves no tonal ringing in its tail",
          "[audio][effects][reverb]") {
    // Clean picked notes (plucked strings, Karplus and Strong), muted after
    // 0.3 s each: the tail after them, over what they played, has no narrow
    // peak of the reverb's own.
    const auto type = GENERATE(ReverbType::Room, ReverbType::Hall, ReverbType::Plate);
    const std::vector<double> notes{82.41, 110.0, 146.83, 196.0, 246.94, 329.63, 246.94, 196.0};
    const auto length = static_cast<std::size_t>(0.3 * kRate);
    const std::size_t played = notes.size() * length;
    constexpr std::size_t kWindow = 4096;
    constexpr std::size_t kWindows = 15;
    const std::size_t frames = played + ((kWindows + 1) * kWindow / 2) + 4800;
    Frames phrase{.left = std::vector<float>(frames, 0.0f),
                  .right = std::vector<float>(frames, 0.0f)};
    std::uint32_t state = 777;
    for (std::size_t n = 0; n < notes.size(); ++n) {
        const auto period = static_cast<std::size_t>(std::lround(kRate / notes[n]));
        std::vector<float> string(period);
        for (float& x : string) {
            state = (state * 1664525U) + 1013904223U;
            x = (static_cast<float>(state >> 8U) / 16777216.0f) - 0.5f;
        }
        for (std::size_t i = 0; i < length; ++i) {
            const std::size_t k = i % period;
            const float next = string[(k + 1) % period];
            const float out = string[k];
            string[k] = 0.498f * (out + next);
            // A short fade at the mute, so that it does not click.
            const float fade = std::min(1.0f, static_cast<float>(length - i) / 240.0f);
            phrase.left[(n * length) + i] = out * fade;
            phrase.right[(n * length) + i] = out * fade;
        }
    }
    // What the tail still holds of each moment of the phrase: its power,
    // decayed by 60 dB a decay time from then to the end of the phrase.
    constexpr double kDecay = 2.5;
    const std::vector<double> heard =
        welch(phrase.left, 0, kWindow, (2 * played / kWindow) - 1, [&](std::size_t at) {
            const double ago = static_cast<double>(played - std::min(at, played)) / kRate;
            return std::pow(10.0, -6.0 * ago / kDecay);
        });
    Frames out = phrase;
    EffectChain chain(std::vector{reverb({{P::kType, typeOf(type)}, {P::kDecay, kDecay}})}, kRate);
    run(chain, out);
    const std::vector<double> tail = welch(out.left, played + 2400, kWindow, kWindows);
    const double peak = highestPeak(tail, kRate, kWindow, 80.0, 5000.0, heard);
    INFO(std::format("{}: {:.2f} dB", ghostnote::core::nameOf(type), peak));
    CHECK(peak < 8.0);
}
