// SPDX-License-Identifier: AGPL-3.0-or-later
// The equaliser (ADR-0341): each filter's magnitude, measured from the
// impulse response the chain renders, against its analog prototype up to
// 20 kHz at 44.1 and 48 kHz; no zipper noise while a band moves; stable at
// its extremes; nothing computed for a band that changes nothing.
#include <ghostnote/audio/effect_chain.hpp>
#include <ghostnote/core/eq_response.hpp>
#include <ghostnote/core/mix_effects.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <numbers>
#include <span>
#include <string>
#include <utility>
#include <vector>

using ghostnote::audio::EffectChain;
using ghostnote::core::Effect;
using ghostnote::core::EffectKind;
using ghostnote::core::EqBand;
using ghostnote::core::EqShape;
using ghostnote::core::EqSlope;
using EqP = ghostnote::core::EqParameter;

namespace {

Effect equalizer(std::span<const EqBand> bands, double output = 0.0) {
    Effect effect = Effect::of(EffectKind::Equalizer);
    effect.values[EqP::kOutput] = output;
    for (std::size_t b = 0; b < bands.size(); ++b) {
        ghostnote::core::setEqBand(effect.values, b, bands[b]);
    }
    return effect;
}

Effect equalizer(const EqBand& band) {
    return equalizer(std::span<const EqBand>(&band, 1));
}

// ---- The analog prototypes ---------------------------------------------------

// |H|^2 of a second-order section at x = f / f0, from its numerator's and
// denominator's terms in s: (n2 s^2 + n1 s + n0) / (s^2 + d1 s + 1).
double section2(double x, double n2, double n1, double n0, double d1) {
    const double numerator = ((n0 - (n2 * x * x)) * (n0 - (n2 * x * x))) + (n1 * n1 * x * x);
    const double denominator = ((1.0 - (x * x)) * (1.0 - (x * x))) + (d1 * d1 * x * x);
    return numerator / denominator;
}

// The Butterworth sections' qualities of a cut of `sections` sections, its
// last scaled by q over 1/sqrt 2.
std::vector<double> cutQualities(std::size_t sections, double q) {
    std::vector<double> out;
    const auto n = static_cast<double>(sections);
    for (std::size_t i = 0; i < sections; ++i) {
        const double angle = (2.0 * static_cast<double>(i) + 1.0) * std::numbers::pi / (4.0 * n);
        out.push_back(1.0 / (2.0 * std::cos(angle)));
    }
    out.back() *= q * std::numbers::sqrt2;
    return out;
}

// The analog band's magnitude in dB at `f`.
double analogDb(const EqBand& band, double f) {
    const double x = f / band.frequency;
    const double gain = std::pow(10.0, band.gain / 20.0);
    double power = 1.0;
    switch (band.shape) {
    case EqShape::None:
        break;
    case EqShape::Bell: {
        const double root = std::sqrt(gain);
        power = section2(x, 1.0, root / band.q, 1.0, 1.0 / (root * band.q));
        break;
    }
    case EqShape::HighShelf:
    case EqShape::LowShelf: {
        // Butterworth: (1 + sqrt2 g s + g^2 s^2) / (1 + sqrt2 s / g + s^2 / g^2),
        // g the fourth root of the high gain; a low shelf is the high shelf
        // of the inverse gain, times the gain.
        const bool low = band.shape == EqShape::LowShelf;
        const double g = std::pow(low ? 1.0 / gain : gain, 0.25);
        const std::complex<double> s(0.0, x);
        const std::complex<double> h = (1.0 + (std::numbers::sqrt2 * g * s) + (g * g * s * s)) /
                                       (1.0 + (std::numbers::sqrt2 * s / g) + (s * s / (g * g)));
        power = std::norm(h) * (low ? gain * gain : 1.0);
        break;
    }
    case EqShape::LowCut:
    case EqShape::HighCut:
        for (const double q : cutQualities(static_cast<std::size_t>(band.slope) + 1, band.q)) {
            power *= band.shape == EqShape::LowCut ? section2(x, 1.0, 0.0, 0.0, 1.0 / q)
                                                   : section2(x, 0.0, 0.0, 1.0, 1.0 / q);
        }
        break;
    case EqShape::Notch:
        power = section2(x, 1.0, 0.0, 1.0, 1.0 / band.q);
        break;
    }
    return 10.0 * std::log10(std::max(power, 1e-30));
}

// ---- The digital response, measured -------------------------------------------

// The impulse response of `effect` at `rate`, rendered by a chain in blocks
// of 512 frames, until the chain falls asleep or `most` frames.
std::vector<float> impulseResponse(const Effect& effect, double rate, std::size_t most = 1 << 18) {
    const std::vector<Effect> effects{effect};
    EffectChain chain(effects, rate);
    std::vector<float> out;
    std::vector<float> block(512);
    while (out.size() < most) {
        std::ranges::fill(block, 0.0f);
        if (out.empty()) {
            block[0] = 1.0f;
        }
        chain.process(block, {});
        out.insert(out.end(), block.begin(), block.end());
        if (!chain.awake()) {
            break;
        }
    }
    return out;
}

// The magnitude in dB at `f` of the response `h` at `rate`.
double digitalDb(std::span<const float> h, double f, double rate) {
    const double w = 2.0 * std::numbers::pi * f / rate;
    // The sum of h[n] e^{-iwn}, its phasor turned by a rotation each frame.
    const std::complex<double> turn = std::polar(1.0, -w);
    std::complex<double> phasor(1.0, 0.0);
    std::complex<double> sum(0.0, 0.0);
    for (std::size_t n = 0; n < h.size(); ++n) {
        sum += static_cast<double>(h[n]) * phasor;
        phasor *= turn;
        if ((n & 1023U) == 1023U) {
            phasor /= std::abs(phasor); // kept on the unit circle
        }
    }
    return 20.0 * std::log10(std::max(std::abs(sum), 1e-15));
}

// Probe frequencies from 20 Hz to 20 kHz, `count` a decade apart evenly.
std::vector<double> probes() {
    std::vector<double> out;
    for (double f = 20.0; f <= 20000.0 * 1.0001; f *= std::pow(10.0, 1.0 / 24.0)) {
        out.push_back(f);
    }
    return out;
}

struct Fit {
    double worst = 0.0; // dB, the largest difference
    double at = 0.0;    // Hz, where
};

// The largest difference in dB between `band` as the equaliser renders it at
// `rate` and its analog prototype, over the probes from 20 Hz to `top`, each
// level floored at `floor` dB (deep in a cut's stop band, or at a notch, the
// level is too low to tell).
Fit fit(const EqBand& band, double rate, double top = 20000.0, double floor = -60.0) {
    const std::vector<float> h = impulseResponse(equalizer(band), rate);
    Fit out;
    for (const double f : probes()) {
        if (f > top) {
            break;
        }
        const double digital = std::max(digitalDb(h, f, rate), floor);
        const double analog = std::max(analogDb(band, f), floor);
        const double difference = std::abs(digital - analog);
        if (difference > out.worst) {
            out = {.worst = difference, .at = f};
        }
    }
    return out;
}

std::string describe(const EqBand& band, double rate) {
    return std::format("{} {} Hz {} dB q {} slope {} at {} Hz", ghostnote::core::nameOf(band.shape),
                       band.frequency, band.gain, band.q, ghostnote::core::nameOf(band.slope),
                       rate);
}

std::vector<EqBand> bells() {
    std::vector<EqBand> out;
    for (const double f : {30.0, 200.0, 1000.0, 5000.0, 10000.0, 16000.0, 20000.0}) {
        for (const double gain : {-24.0, -6.0, 6.0, 18.0}) {
            for (const double q : {0.5, 2.0, 8.0}) {
                out.push_back({.shape = EqShape::Bell, .frequency = f, .gain = gain, .q = q});
            }
        }
    }
    return out;
}

std::vector<EqBand> shelves() {
    std::vector<EqBand> out;
    for (const EqShape shape : {EqShape::LowShelf, EqShape::HighShelf}) {
        for (const double f : {30.0, 200.0, 1000.0, 5000.0, 10000.0, 16000.0, 20000.0}) {
            for (const double gain : {-24.0, -6.0, 6.0, 18.0}) {
                out.push_back({.shape = shape, .frequency = f, .gain = gain});
            }
        }
    }
    return out;
}

std::vector<EqBand> cuts() {
    std::vector<EqBand> out;
    for (const EqShape shape : {EqShape::LowCut, EqShape::HighCut}) {
        for (const double f : {30.0, 200.0, 1000.0, 5000.0, 10000.0, 16000.0, 20000.0}) {
            for (const EqSlope slope : ghostnote::core::enumValues<EqSlope>()) {
                for (const double q : {0.707, 2.0}) {
                    out.push_back({.shape = shape, .frequency = f, .q = q, .slope = slope});
                }
            }
        }
    }
    return out;
}

std::vector<EqBand> notches() {
    std::vector<EqBand> out;
    for (const double f : {30.0, 200.0, 1000.0, 5000.0, 10000.0, 16000.0, 20000.0}) {
        for (const double q : {0.5, 2.0, 8.0}) {
            out.push_back({.shape = EqShape::Notch, .frequency = f, .q = q});
        }
    }
    return out;
}

} // namespace

TEST_CASE("Equalizer: the analog fits, as a table", "[.eqreport]") {
    // Not run by default: prints the worst difference of each design by the
    // band's frequency, for the figures in the ADR.
    for (const double rate : {44100.0, 48000.0}) {
        for (const auto& [name, bands] :
             {std::pair<std::string, std::vector<EqBand>>{"bells", bells()},
              {"shelves", shelves()},
              {"cuts", cuts()},
              {"notches", notches()}}) {
            std::string line = std::format("{} at {}:", name, rate);
            for (const double f0 : {200.0, 1000.0, 5000.0, 10000.0, 16000.0, 20000.0}) {
                double worst = 0.0;
                for (const EqBand& band : bands) {
                    if (band.frequency == f0) {
                        worst = std::max(worst, fit(band, rate, 20000.0, -24.0).worst);
                    }
                }
                line += std::format(" {:.0f}k:{:.2f}", f0 / 1000.0, worst);
            }
            WARN(line);
        }
    }
}

namespace {

// The most a band of `shape` may differ from its prototype, in dB, where the
// prototype stands above -24 dB, by its frequency: the matched designs keep
// close to it up to the top octave, where a second-order section cannot
// follow a wide band whose prototype goes on above the Nyquist frequency.
double tolerance(EqShape shape, double frequency) {
    struct Row {
        double upTo; // Hz
        double bell;
        double shelf;
        double cut;
        double notch;
    };
    constexpr std::array<Row, 5> kRows{{
        {.upTo = 1000.0, .bell = 0.25, .shelf = 0.05, .cut = 0.05, .notch = 0.05},
        {.upTo = 5000.0, .bell = 1.0, .shelf = 0.15, .cut = 1.2, .notch = 0.5},
        {.upTo = 10000.0, .bell = 1.0, .shelf = 0.5, .cut = 2.0, .notch = 1.6},
        {.upTo = 16000.0, .bell = 1.0, .shelf = 0.5, .cut = 2.0, .notch = 4.5},
        {.upTo = 20000.0, .bell = 2.8, .shelf = 0.5, .cut = 3.7, .notch = 6.0},
    }};
    const Row& row =
        *std::ranges::find_if(kRows, [&](const Row& r) { return frequency <= r.upTo; });
    switch (shape) {
    case EqShape::Bell:
        return row.bell;
    case EqShape::LowShelf:
    case EqShape::HighShelf:
        return row.shelf;
    case EqShape::LowCut:
    case EqShape::HighCut:
        return row.cut;
    case EqShape::Notch:
    case EqShape::None:
        break;
    }
    return row.notch;
}

void checkFits(const std::vector<EqBand>& bands, double rate) {
    for (const EqBand& band : bands) {
        const Fit found = fit(band, rate, 20000.0, -24.0);
        INFO(describe(band, rate) << ": " << found.worst << " dB off at " << found.at << " Hz");
        CHECK(found.worst <= tolerance(band.shape, band.frequency));
    }
}

} // namespace

TEST_CASE("Equalizer: bells keep to their analog prototype up to 20 kHz", "[audio][effects][eq]") {
    const double rate = GENERATE(44100.0, 48000.0);
    checkFits(bells(), rate);
}

TEST_CASE("Equalizer: shelves keep to their analog prototype up to 20 kHz",
          "[audio][effects][eq]") {
    const double rate = GENERATE(44100.0, 48000.0);
    checkFits(shelves(), rate);
}

TEST_CASE("Equalizer: cuts keep to their analog prototype up to 20 kHz, 12 to 48 dB/oct",
          "[audio][effects][eq]") {
    const double rate = GENERATE(44100.0, 48000.0);
    checkFits(cuts(), rate);
    // The slope one and two octaves below the cutoff: 12 dB an octave a
    // section, as the prototype falls there.
    for (const EqSlope slope : ghostnote::core::enumValues<EqSlope>()) {
        const EqBand band{.shape = EqShape::LowCut, .frequency = 2000.0, .slope = slope};
        const std::vector<float> h = impulseResponse(equalizer(band), rate);
        const double fall = digitalDb(h, 1000.0, rate) - digitalDb(h, 500.0, rate);
        const double expected = analogDb(band, 1000.0) - analogDb(band, 500.0);
        INFO(ghostnote::core::nameOf(slope) << " dB/oct: " << fall << " dB an octave");
        CHECK(std::abs(fall - expected) < 0.05);
        CHECK(std::abs(fall - (12.0 * (static_cast<double>(slope) + 1.0))) < 0.5);
    }
}

TEST_CASE("Equalizer: notches keep to their analog prototype and take their frequency away",
          "[audio][effects][eq]") {
    const double rate = GENERATE(44100.0, 48000.0);
    checkFits(notches(), rate);
    for (const double f : {100.0, 3000.0, 18000.0}) {
        const EqBand band{.shape = EqShape::Notch, .frequency = f, .q = 4.0};
        const std::vector<float> h = impulseResponse(equalizer(band), rate);
        INFO(f << " Hz");
        CHECK(digitalDb(h, f, rate) < -60.0);
    }
}

TEST_CASE("Equalizer: a sine through a bell at its centre comes out at the bell's gain",
          "[audio][effects][eq]") {
    // The same, measured as a level rather than from the impulse response.
    const double rate = 48000.0;
    const std::vector<Effect> effects{
        equalizer(EqBand{.shape = EqShape::Bell, .frequency = 1000.0, .gain = 12.0, .q = 1.0})};
    EffectChain chain(effects, rate);
    std::vector<float> left(512);
    std::vector<float> right(512);
    double peak = 0.0;
    for (std::size_t block = 0; block < 100; ++block) {
        for (std::size_t i = 0; i < left.size(); ++i) {
            const double t = static_cast<double>((block * left.size()) + i) / rate;
            left[i] = static_cast<float>(0.1 * std::sin(2.0 * std::numbers::pi * 1000.0 * t));
            right[i] = -left[i];
        }
        chain.process(left, right);
        if (block >= 50) {
            for (std::size_t i = 0; i < left.size(); ++i) {
                peak = std::max(peak, static_cast<double>(std::abs(left[i])));
                CHECK(right[i] == -left[i]); // both sides alike
            }
        }
    }
    CHECK(std::abs((20.0 * std::log10(peak / 0.1)) - 12.0) < 0.05);
}

namespace {

// A sine of `amplitude` at `f` Hz through an equaliser whose only band is
// `band(t)` at t seconds, set before each block of `block` frames as the
// player sets values, for `frames` frames at 48 kHz.
std::vector<float> through(double f, double amplitude, const std::function<EqBand(double)>& band,
                           std::size_t frames, std::size_t block = 64) {
    const double rate = 48000.0;
    std::vector<Effect> effects{equalizer(band(0.0))};
    EffectChain chain(effects, rate);
    std::vector<float> out(frames);
    for (std::size_t start = 0; start < frames; start += block) {
        const std::size_t n = std::min(block, frames - start);
        effects[0] = equalizer(band(static_cast<double>(start) / rate));
        REQUIRE(chain.update(effects));
        for (std::size_t i = 0; i < n; ++i) {
            const double t = static_cast<double>(start + i) / rate;
            out[start + i] =
                static_cast<float>(amplitude * std::sin(2.0 * std::numbers::pi * f * t));
        }
        chain.process(std::span<float>(out).subspan(start, n), {});
    }
    return out;
}

// What a step leaves in `y`, from `from`, which carries a sine at `f` Hz: the
// largest part of a frame the two before it do not predict. Any steady sine
// at `f`, whatever its level and phase, gives exactly y[n] = 2 cos(w) y[n-1]
// - y[n-2], so only what changes it shows: a level that glides shows as much
// as it moves in a frame, a step all of it.
double roughest(std::span<const float> y, std::size_t from, double f) {
    const double twoCos = 2.0 * std::cos(2.0 * std::numbers::pi * f / 48000.0);
    double most = 0.0;
    for (std::size_t i = std::max<std::size_t>(from, 2); i < y.size(); ++i) {
        const double unpredicted = static_cast<double>(y[i]) -
                                   (twoCos * static_cast<double>(y[i - 1])) +
                                   static_cast<double>(y[i - 2]);
        most = std::max(most, std::abs(unpredicted));
    }
    return most;
}

// The most a change may leave unpredicted in `y` from `from`: `share` of the
// sine's peak level.
double smooth(std::span<const float> y, std::size_t from, double share) {
    float peak = 0.0f;
    for (const float x : y.subspan(from)) {
        peak = std::max(peak, std::abs(x));
    }
    return share * static_cast<double>(peak);
}

} // namespace

TEST_CASE("Equalizer: a band that moves leaves no step in the sound", "[audio][effects][eq]") {
    const std::size_t frames = 48000;
    const std::size_t change = 24000;
    const double f = 1000.0;
    const double amplitude = 0.1;
    struct Move {
        std::string name;
        EqBand from;
        EqBand to;
    };
    const EqBand bell{.shape = EqShape::Bell, .frequency = 1000.0, .gain = 0.0, .q = 1.0};
    EqBand boosted = bell;
    boosted.gain = 18.0;
    EqBand low = bell;
    low.frequency = 200.0;
    low.gain = 12.0;
    EqBand high = low;
    high.frequency = 5000.0;
    const EqBand cut{.shape = EqShape::LowCut, .frequency = 2000.0, .slope = EqSlope::FortyEight};
    const EqBand shelf{.shape = EqShape::HighShelf, .frequency = 300.0, .gain = 15.0};
    EqBand bypassed = boosted;
    bypassed.bypassed = true;
    const std::vector<Move> moves{
        {.name = "gain 0 to 18 dB", .from = bell, .to = boosted},
        {.name = "frequency 200 to 5000 Hz", .from = low, .to = high},
        {.name = "a bell becomes a 48 dB/oct cut", .from = boosted, .to = cut},
        {.name = "a cut becomes a shelf", .from = cut, .to = shelf},
        {.name = "bypassed", .from = boosted, .to = bypassed},
        {.name = "taken away", .from = shelf, .to = EqBand{}},
    };
    for (const Move& move : moves) {
        INFO(move.name);
        const auto at = [&](double t) {
            return t * 48000.0 < static_cast<double>(change) ? move.from : move.to;
        };
        const std::vector<float> glided = through(f, amplitude, at, frames);
        // A glide leaves no more than its level moves in a few frames.
        const double limit = smooth(glided, 4096, 0.02);
        CHECK(roughest(glided, 4096, f) < limit);

        // A jump from one to the other, spliced where the change comes,
        // leaves a step the test sees.
        const auto fixed = [](const EqBand& held) {
            return [held](double) {
                return held;
            };
        };
        std::vector<float> spliced = through(f, amplitude, fixed(move.from), frames);
        const std::vector<float> after = through(f, amplitude, fixed(move.to), frames);
        std::copy(after.begin() + static_cast<std::ptrdiff_t>(change), after.end(),
                  spliced.begin() + static_cast<std::ptrdiff_t>(change));
        CHECK(roughest(spliced, 4096, f) > 5.0 * limit);
    }
}

TEST_CASE("Equalizer: bands swept while a sine plays leave no step in the sound",
          "[audio][effects][eq]") {
    const std::size_t frames = 96000;
    const double f = 1000.0;
    const double amplitude = 0.1;
    // Frequency from 100 Hz to 10 kHz over two seconds, a boost of 12 dB.
    const auto sweep = [](double t) {
        return EqBand{.shape = EqShape::Bell,
                      .frequency = 100.0 * std::pow(100.0, t / 2.0),
                      .gain = 12.0,
                      .q = 4.0};
    };
    const std::vector<float> swept = through(f, amplitude, sweep, frames);
    CHECK(roughest(swept, 4096, f) < smooth(swept, 4096, 0.001));
    // Gain from -24 to +24 dB and back each second.
    const auto wobble = [](double t) {
        return EqBand{.shape = EqShape::Bell,
                      .frequency = 1000.0,
                      .gain = 24.0 * std::sin(2.0 * std::numbers::pi * t),
                      .q = 2.0};
    };
    const std::vector<float> wobbled = through(f, amplitude, wobble, frames);
    CHECK(roughest(wobbled, 4096, f) < smooth(wobbled, 4096, 0.001));
    // A resonant cut's frequency swept down through the sine, set every 256
    // frames.
    const auto cutting = [](double t) {
        return EqBand{.shape = EqShape::HighCut,
                      .frequency = 20000.0 * std::pow(0.01, t / 2.0),
                      .q = 3.0,
                      .slope = EqSlope::TwentyFour};
    };
    const std::vector<float> cut = through(f, amplitude, cutting, frames, 256);
    CHECK(roughest(cut, 4096, f) < smooth(cut, 4096, 0.001));
}

namespace {

// A number from 0 to 1, the same each run.
class Noise {
public:
    double next() {
        state_ = (state_ * 6364136223846793005ULL) + 1442695040888963407ULL;
        return static_cast<double>(state_ >> 11U) / static_cast<double>(1ULL << 53U);
    }

private:
    std::uint64_t state_ = 12345;
};

} // namespace

TEST_CASE("Equalizer: stable at its extremes, while they move", "[audio][effects][eq]") {
    const double rate = GENERATE(44100.0, 48000.0, 96000.0);
    Noise noise;
    const auto pick = [&noise](std::span<const double> values) {
        const auto i = static_cast<std::size_t>(noise.next() * static_cast<double>(values.size()));
        return values[std::min(i, values.size() - 1)];
    };
    const auto randomBand = [&noise, &pick]() {
        constexpr std::array<double, 4> kFrequencies{10.0, 40.0, 15000.0, 22000.0};
        constexpr std::array<double, 3> kQualities{0.1, 1.0, 40.0};
        constexpr std::array<double, 3> kGains{-30.0, 0.5, 30.0};
        const int shape = 1 + std::min(static_cast<int>(noise.next() * 6.0), 5);
        const int slope = std::min(static_cast<int>(noise.next() * 4.0), 3);
        return EqBand{.shape = static_cast<EqShape>(shape),
                      .frequency = pick(kFrequencies),
                      .gain = pick(kGains),
                      .q = pick(kQualities),
                      .slope = static_cast<EqSlope>(slope)};
    };
    std::vector<EqBand> bands(EqP::kBands);
    std::vector<Effect> effects{equalizer(bands)};
    EffectChain chain(effects, rate);
    std::vector<float> left(256);
    std::vector<float> right(256);
    for (std::size_t block = 0; block < 800; ++block) {
        // Every few blocks a band jumps to another extreme.
        if (block % 4 == 0) {
            const auto which =
                std::min(static_cast<std::size_t>(noise.next() * 24.0), std::size_t{23});
            bands[which] = randomBand();
            effects[0] = equalizer(bands, -24.0);
            REQUIRE(chain.update(effects));
        }
        for (std::size_t i = 0; i < left.size(); ++i) {
            left[i] = static_cast<float>(noise.next() - 0.5) * 0.5f;
            right[i] = static_cast<float>(noise.next() - 0.5) * 0.5f;
        }
        chain.process(left, right);
        for (std::size_t i = 0; i < left.size(); ++i) {
            REQUIRE(std::isfinite(left[i]));
            REQUIRE(std::isfinite(right[i]));
            REQUIRE(std::abs(left[i]) < 1e9f);
        }
    }
    // Each extreme alone rings out: its impulse response dies away (a bell
    // of Q 40 at 10 Hz boosted 30 dB rings for over a minute to -100 dB, so
    // it is followed for a while rather than to its end).
    for (const EqShape shape : {EqShape::Bell, EqShape::LowShelf, EqShape::HighShelf,
                                EqShape::LowCut, EqShape::HighCut, EqShape::Notch}) {
        for (const double f : {10.0, 22000.0}) {
            for (const double q : {0.1, 40.0}) {
                for (const double gain : {-30.0, 30.0}) {
                    const EqBand band{.shape = shape,
                                      .frequency = f,
                                      .gain = gain,
                                      .q = q,
                                      .slope = EqSlope::FortyEight};
                    const std::size_t most = 1U << 19U;
                    const std::vector<float> h = impulseResponse(equalizer(band), rate, most);
                    INFO(describe(band, rate) << ", " << h.size() << " frames");
                    REQUIRE(std::ranges::all_of(h, [](float x) { return std::isfinite(x); }));
                    const auto loudest = [](std::span<const float> part) {
                        float peak = 0.0f;
                        for (const float x : part) {
                            peak = std::max(peak, std::abs(x));
                        }
                        return peak;
                    };
                    const std::span<const float> all(h);
                    const std::size_t quarter = h.size() / 4;
                    CHECK(loudest(all.last(quarter)) < 0.5f * loudest(all.first(quarter)));
                }
            }
        }
    }
}

TEST_CASE("Equalizer: bands that change nothing are skipped", "[audio][effects][eq]") {
    std::vector<EqBand> bands;
    for (std::size_t b = 0; b < EqP::kBands; ++b) {
        bands.push_back({.shape = b % 2 == 0 ? EqShape::Bell : EqShape::HighShelf,
                         .frequency = 50.0 * static_cast<double>(b + 1)});
    }
    bands[3] = {.shape = EqShape::LowCut, .frequency = 300.0, .bypassed = true};
    bands[5] = {.shape = EqShape::Bell, .frequency = 300.0, .gain = 9.0, .bypassed = true};
    const Effect flat = equalizer(bands);
    CHECK_FALSE(ghostnote::core::changesSound(flat));
    const std::vector<Effect> effects{flat};
    EffectChain chain(effects, 48000.0);
    std::vector<float> left(512);
    std::vector<float> right(512);
    for (std::size_t i = 0; i < left.size(); ++i) {
        left[i] = std::sin(static_cast<float>(i) * 0.05f) * 0.3f;
        right[i] = std::cos(static_cast<float>(i) * 0.07f) * 0.2f;
    }
    const std::vector<float> dryLeft = left;
    const std::vector<float> dryRight = right;
    chain.process(left, right);
    CHECK(left == dryLeft); // not one bit changed: nothing ran
    CHECK(right == dryRight);
    CHECK_FALSE(chain.awake());

    // The output gain alone is a gain.
    const std::vector<Effect> louder{equalizer(bands, -6.0)};
    EffectChain gain(louder, 48000.0);
    gain.process(left, right);
    for (std::size_t i = 0; i < left.size(); ++i) {
        CHECK(std::abs(left[i] - (dryLeft[i] * 0.501187f)) < 1e-6f);
    }
}

TEST_CASE("Equalizer: silence in is silence out, and it sleeps once its tail rings out",
          "[audio][effects][eq]") {
    const std::vector<Effect> effects{
        equalizer(EqBand{.shape = EqShape::Bell, .frequency = 100.0, .gain = 12.0, .q = 4.0})};
    EffectChain chain(effects, 48000.0);
    std::vector<float> block(512, 0.0f);
    chain.process(block, {});
    CHECK(std::ranges::all_of(block, [](float x) { return x == 0.0f; }));
    CHECK_FALSE(chain.awake());
    block[10] = 1.0f;
    chain.process(block, {});
    CHECK(chain.awake());
    std::size_t blocks = 0;
    while (chain.awake() && blocks < 1000) {
        std::ranges::fill(block, 0.0f);
        chain.process(block, {});
        ++blocks;
    }
    // A 100 Hz bell of Q 4 boosted 12 dB rings for about a tenth of a second
    // to -100 dB: asleep after it, not long after.
    CHECK(blocks > 5);
    CHECK(blocks < 60);
}

// ---- Its warmth (ADR-0412) ---------------------------------------------------

namespace {

constexpr double kRate = 48000.0;

// An equaliser with no band, its warmth at `warmth` %.
Effect warmEq(double warmth) {
    Effect effect = Effect::of(EffectKind::Equalizer);
    effect.values[EqP::kWarmth] = warmth;
    return effect;
}

std::vector<float> sineOf(std::size_t frames, double frequency, double amplitude) {
    std::vector<float> out(frames);
    for (std::size_t i = 0; i < frames; ++i) {
        out[i] = static_cast<float>(amplitude * std::sin(2.0 * std::numbers::pi * frequency *
                                                         static_cast<double>(i) / kRate));
    }
    return out;
}

std::vector<float> noiseOf(std::size_t frames, double amplitude, std::uint32_t seed) {
    std::vector<float> out(frames);
    std::uint32_t state = seed;
    for (float& sample : out) {
        state = (state * 1664525U) + 1013904223U;
        const double unit = (static_cast<double>(state >> 8) / 8388608.0) - 1.0;
        sample = static_cast<float>(unit * amplitude);
    }
    return out;
}

// The amplitude of a sine at `frequency` in `frames`, from a Goertzel filter.
double amplitudeAt(std::span<const float> frames, double frequency) {
    const double c = 2.0 * std::cos(2.0 * std::numbers::pi * frequency / kRate);
    double s1 = 0.0;
    double s2 = 0.0;
    for (const float x : frames) {
        const double s = static_cast<double>(x) + (c * s1) - s2;
        s2 = s1;
        s1 = s;
    }
    return 2.0 * std::sqrt((s1 * s1) + (s2 * s2) - (c * s1 * s2)) /
           static_cast<double>(frames.size());
}

void runIn(EffectChain& chain, std::span<float> left, std::span<float> right,
           std::size_t block = 512) {
    for (std::size_t at = 0; at < left.size(); at += block) {
        const std::size_t n = std::min(block, left.size() - at);
        chain.process(left.subspan(at, n), right.empty() ? right : right.subspan(at, n));
    }
}

struct Warmed {
    double levelDb = 0.0;      // the fundamental's, against the sine's
    double distortionDb = 0.0; // harmonics 2 to 10 together, against the fundamental
};

// A sine at `f` Hz of `amplitude` through `effect`, over its last half second.
Warmed warmed(const Effect& effect, double f, double amplitude) {
    const std::vector<Effect> effects{effect};
    EffectChain chain(effects, kRate);
    std::vector<float> frames = sineOf(48000, f, amplitude);
    runIn(chain, frames, {});
    const std::span<const float> settled = std::span<const float>(frames).subspan(24000);
    const double fundamental = amplitudeAt(settled, f);
    double harmonics = 0.0;
    for (int h = 2; h <= 10; ++h) {
        const double a = amplitudeAt(settled, f * h);
        harmonics += a * a;
    }
    return {.levelDb = 20.0 * std::log10(fundamental / amplitude),
            .distortionDb = 20.0 * std::log10(std::sqrt(harmonics) / fundamental)};
}

} // namespace

TEST_CASE("Equalizer: its warmth bends the sound more as it grows, the lows most, its level kept",
          "[audio][effects][eq][colour]") {
    // A sine at the level the match is worked out for (ADR-0344).
    constexpr double kMatched = 0.25;
    const Warmed none = warmed(warmEq(0.0), 100.0, kMatched);
    const Warmed some = warmed(warmEq(25.0), 100.0, kMatched);
    const Warmed half = warmed(warmEq(50.0), 100.0, kMatched);
    const Warmed full = warmed(warmEq(100.0), 100.0, kMatched);
    const Warmed highs = warmed(warmEq(50.0), 2000.0, kMatched);
    INFO(std::format("distortion at 100 Hz: {} / {} / {} / {} dB; at 2 kHz {} dB; levels {} / {} "
                     "/ {} dB",
                     none.distortionDb, some.distortionDb, half.distortionDb, full.distortionDb,
                     highs.distortionDb, some.levelDb, half.levelDb, full.levelDb));
    CHECK(none.distortionDb < -100.0);
    CHECK(some.distortionDb > -80.0);
    CHECK(half.distortionDb > some.distortionDb + 3.0);
    CHECK(full.distortionDb > half.distortionDb + 3.0);
    CHECK(half.distortionDb > highs.distortionDb);
    CHECK(std::abs(none.levelDb) < 0.01);
    for (const Warmed& w : {some, half, full}) {
        CHECK(std::abs(w.levelDb) < 4.0);
    }
}

TEST_CASE("Equalizer: its warmth reports its latency and crosses in and out without a jump",
          "[audio][effects][eq][colour]") {
    {
        const std::vector<Effect> effects{warmEq(30.0)};
        EffectChain chain(effects, kRate);
        std::vector<float> frames = sineOf(4800, 100.0, 0.3);
        runIn(chain, frames, {});
        // The core's at 2x to the nearest frame (ADR-0412): 5 at 48 kHz.
        CHECK(chain.latency() == 5);
    }
    {
        // With no warmth, none, whatever the bands.
        const std::vector<Effect> effects{
            equalizer(EqBand{.shape = EqShape::Bell, .frequency = 300.0, .gain = 6.0, .q = 1.0})};
        EffectChain chain(effects, kRate);
        std::vector<float> frames = sineOf(4800, 100.0, 0.3);
        runIn(chain, frames, {});
        CHECK(chain.latency() == 0);
    }
    // Off, then on, then off again while a low sine plays: the largest step
    // from one frame to the next stays near the sine's own.
    std::vector<Effect> effects{warmEq(0.0), Effect::of(EffectKind::Utility)};
    effects[1].values[ghostnote::core::UtilityParameter::kGain] = 0.5; // keeps the chain awake
    EffectChain chain(effects, kRate);
    const std::vector<float> in = sineOf(14400, 100.0, 0.3);
    std::vector<float> out = in;
    const std::span<float> all(out);
    runIn(chain, all.first(4800), {});
    effects[0].values[EqP::kWarmth] = 20.0;
    REQUIRE(chain.update(effects));
    runIn(chain, all.subspan(4800, 4800), {});
    effects[0].values[EqP::kWarmth] = 0.0;
    REQUIRE(chain.update(effects));
    runIn(chain, all.subspan(9600), {});
    double largest = 0.0;
    double sineLargest = 0.0;
    for (std::size_t i = 1; i < out.size(); ++i) {
        largest = std::max(largest, std::abs(static_cast<double>(out[i] - out[i - 1])));
        sineLargest = std::max(sineLargest, std::abs(static_cast<double>(in[i] - in[i - 1])));
    }
    INFO(std::format("largest step {} against the sine's {}", largest, sineLargest));
    CHECK(largest < 2.0 * sineLargest * 1.06); // the utility's 0.5 dB on top
}

TEST_CASE("Equalizer: warm, its output does not depend on the blocks, and silence in is silence "
          "out",
          "[audio][effects][eq][colour]") {
    std::vector<EqBand> bands{
        EqBand{.shape = EqShape::LowCut, .frequency = 60.0, .slope = EqSlope::TwentyFour},
        EqBand{.shape = EqShape::Bell, .frequency = 900.0, .gain = 5.0, .q = 2.0}};
    Effect effect = equalizer(bands, -2.0);
    effect.values[EqP::kWarmth] = 60.0;
    std::vector<float> left = noiseOf(30000, 0.8, 31);
    std::vector<float> right = noiseOf(30000, 0.5, 37);
    for (std::size_t i = 8000; i < 20000; ++i) {
        left[i] = 0.0f;
        right[i] = 0.0f;
    }
    const auto split = [&](std::size_t block) {
        const std::vector<Effect> effects{effect};
        EffectChain chain(effects, kRate);
        std::vector<float> l = left;
        std::vector<float> r = right;
        runIn(chain, l, r, block);
        return std::pair{l, r};
    };
    const auto whole = split(30000);
    for (const std::size_t block : {1U, 37U, 512U}) {
        const auto pieces = split(block);
        CHECK(whole.first == pieces.first);
        CHECK(whole.second == pieces.second);
    }
    const std::vector<Effect> effects{warmEq(60.0)};
    EffectChain chain(effects, kRate);
    std::vector<float> silence(4800, 0.0f);
    std::vector<float> silenceRight(4800, 0.0f);
    runIn(chain, silence, silenceRight);
    CHECK(std::ranges::all_of(silence, [](float x) { return x == 0.0f; }));
    CHECK_FALSE(chain.awake());
}

TEST_CASE("Equalizer: the response drawn is the one heard", "[audio][effects][eq]") {
    // core::eqBandResponse() works the sections' own transfer function out:
    // it matches the impulse response the chain renders, at every shape.
    const double rate = 48000.0;
    std::vector<EqBand> bands = bells();
    for (const std::vector<EqBand>& more : {shelves(), cuts(), notches()}) {
        bands.insert(bands.end(), more.begin(), more.end());
    }
    for (std::size_t i = 0; i < bands.size(); i += 7) {
        const EqBand& band = bands[i];
        const std::vector<float> h = impulseResponse(equalizer(band), rate);
        const std::vector<double> frequencies = probes();
        std::vector<float> drawn(frequencies.size());
        ghostnote::core::eqBandResponse(band, rate, frequencies, drawn);
        for (std::size_t f = 0; f < frequencies.size(); ++f) {
            // Deeper than 50 dB down, the float frames are too coarse to tell.
            const double heard = std::max(digitalDb(h, frequencies[f], rate), -50.0);
            const double shown = std::max(static_cast<double>(drawn[f]), -50.0);
            INFO(describe(band, rate) << " at " << frequencies[f] << " Hz");
            CHECK(std::abs(heard - shown) < 0.1);
        }
    }
}

TEST_CASE("Equalizer: auto gain keeps the level a boost raises", "[audio][effects][eq]") {
    // A wide boost of 9 dB, its output brought back by the estimate (ADR-0424):
    // pink-ish noise through it comes out near its level going in.
    const double rate = 48000.0;
    Effect effect =
        equalizer(EqBand{.shape = EqShape::LowShelf, .frequency = 2000.0, .gain = 9.0});
    effect.values[EqP::kAutoGain] = 1.0;
    const double estimate = ghostnote::core::eqAutoGain(effect.values, rate);
    CHECK(estimate < -2.0);
    // A sine at 100 Hz is boosted 9 dB and brought down by the estimate.
    std::vector<Effect> effects{effect};
    EffectChain chain(effects, rate);
    std::vector<float> left(512);
    double peak = 0.0;
    for (std::size_t block = 0; block < 100; ++block) {
        for (std::size_t i = 0; i < left.size(); ++i) {
            const double t = static_cast<double>((block * left.size()) + i) / rate;
            left[i] = static_cast<float>(0.1 * std::sin(2.0 * std::numbers::pi * 100.0 * t));
        }
        chain.process(left, {});
        if (block >= 50) {
            for (const float x : left) {
                peak = std::max(peak, static_cast<double>(std::abs(x)));
            }
        }
    }
    const std::array<double, 1> at{100.0};
    std::array<float, 1> boost{};
    ghostnote::core::eqBandResponse(ghostnote::core::eqBand(effect.values, 0), rate, at, boost);
    CHECK(std::abs((20.0 * std::log10(peak / 0.1)) -
                   (static_cast<double>(boost[0]) + estimate)) < 0.05);
    // Turned off, the output is the bands' alone.
    effects[0].values[EqP::kAutoGain] = 0.0;
    REQUIRE(chain.update(effects));
    for (std::size_t block = 0; block < 40; ++block) {
        for (std::size_t i = 0; i < left.size(); ++i) {
            const double t = static_cast<double>(((block + 100) * left.size()) + i) / rate;
            left[i] = static_cast<float>(0.1 * std::sin(2.0 * std::numbers::pi * 100.0 * t));
        }
        chain.process(left, {});
    }
    peak = 0.0;
    for (const float x : left) {
        peak = std::max(peak, static_cast<double>(std::abs(x)));
    }
    CHECK(std::abs((20.0 * std::log10(peak / 0.1)) - static_cast<double>(boost[0])) < 0.05);
}
