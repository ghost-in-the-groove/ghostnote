// SPDX-License-Identifier: AGPL-3.0-or-later
// The reverb's design (ADR-0345): its lines' lengths and their absorbent
// filters, and the decay per frequency they make, for the display.
#include "reverb_design.hpp"

#include <ghostnote/audio/reverb.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <complex>
#include <cstddef>
#include <numbers>
#include <span>

namespace ghostnote::audio {

namespace detail {

namespace {

using RevP = core::ReverbParameter;

// The span of a room's and a hall's lines at size 1, in ms.
struct Span {
    double shortest = 0.0;
    double longest = 0.0;
};
constexpr Span kRoomLines{.shortest = 9.0, .longest = 31.0};
constexpr Span kHallLines{.shortest = 29.0, .longest = 97.0};

// The place of each line in the geometric spread: each group of four (one
// set of SIMD lanes) holds short and long lines.
constexpr std::array<std::size_t, kReverbLines> kSpread{0, 8, 4, 12, 2, 10, 6, 14,
                                                        1, 9, 5, 13, 3, 11, 7, 15};

} // namespace

double reverbLineMs(core::ReverbType type, std::size_t line) noexcept {
    const Span span = type == core::ReverbType::Room ? kRoomLines : kHallLines;
    const double step =
        static_cast<double>(kSpread[line % kReverbLines]) / static_cast<double>(kReverbLines - 1);
    return span.shortest * std::pow(span.longest / span.shortest, step);
}

ReverbDecays reverbDecays(std::span<const double> values) noexcept {
    const double mid = values[RevP::kDecay];
    return {.low = mid * values[RevP::kLowDecay] / 100.0,
            .mid = mid,
            .high = mid * values[RevP::kHighDecay] / 100.0,
            .lowFrequency = values[RevP::kLowCrossover],
            .highFrequency = values[RevP::kHighCrossover]};
}

Section absorbentFilter(double samples, const ReverbDecays& decays, double rate,
                        double scale) noexcept {
    // What `samples` lose in a decay of `seconds`: 60 dB over the time.
    const auto gain = [&](double seconds) {
        return std::pow(10.0, -3.0 * samples / (rate * seconds));
    };
    const double low = gain(decays.low);
    const double target = gain(decays.mid);
    const double high = gain(decays.high);
    // A first-order low shelf of gain g at 0 Hz and 1 at the top, through
    // sqrt(g) at its frequency, by the bilinear transform prewarped there:
    // H(s) = (s + w sqrt(g)) / (s + w / sqrt(g)).
    const auto lowShelf = [&](double g, double frequency) {
        const double w = std::tan(std::numbers::pi * std::min(frequency, 0.45 * rate) / rate);
        const double root = std::sqrt(g);
        const double a0 = (w / root) + 1.0;
        return std::array<double, 3>{((w * root) + 1.0) / a0, ((w * root) - 1.0) / a0,
                                     ((w / root) - 1.0) / a0};
    };
    // Between the shelves, at mid, `low` at 0 Hz and `high` at the top: a
    // high shelf of gain g at the top is g times the low shelf of 1/g.
    const auto design = [&](double mid) {
        const std::array<double, 3> lows = lowShelf(low / mid, decays.lowFrequency);
        std::array<double, 3> highs = lowShelf(mid / high, decays.highFrequency);
        const double over = high / mid;
        highs[0] *= over;
        highs[1] *= over;
        return Section{.b0 = mid * lows[0] * highs[0],
                       .b1 = mid * ((lows[0] * highs[1]) + (lows[1] * highs[0])),
                       .b2 = mid * lows[1] * highs[1],
                       .a1 = lows[2] + highs[2],
                       .a2 = lows[2] * highs[2]};
    };
    // First-order shelves reach into the middle: the middle's gain is moved
    // until the filter loses what the middle decay asks halfway (in octaves)
    // between the two frequencies; the ends stay where they are. When the
    // two frequencies meet the middle cannot move it, and stays in range.
    const double centre = std::sqrt(decays.lowFrequency * decays.highFrequency);
    const double lowest = std::min({low, target, high});
    const double highest = std::max({low, target, high});
    double mid = target;
    for (int step = 0; step < 4; ++step) {
        const double off = sectionDb(design(mid), centre, rate) - (20.0 * std::log10(target));
        mid = std::clamp(mid * std::pow(10.0, -off / 20.0), lowest, highest);
    }
    Section section = design(mid);
    section.b0 *= scale;
    section.b1 *= scale;
    section.b2 *= scale;
    return section;
}

double sectionDb(const Section& section, double frequency, double rate) noexcept {
    const std::complex<double> z1 =
        std::polar(1.0, -2.0 * std::numbers::pi * frequency / rate); // z^-1
    const std::complex<double> z2 = z1 * z1;
    const std::complex<double> h = (section.b0 + (section.b1 * z1) + (section.b2 * z2)) /
                                   (1.0 + (section.a1 * z1) + (section.a2 * z2));
    return 20.0 * std::log10(std::abs(h));
}

ReverbLoops reverbLoops(core::ReverbType type, double size, double rate) noexcept {
    ReverbLoops loops;
    if (type == core::ReverbType::Plate) {
        const double scale = rate / kPlateRate;
        for (const PlateHalf& half : kPlateHalves) {
            loops.samples[loops.count++] =
                ((half.modulated + half.allpass) + ((half.first + half.second) * size)) * scale;
        }
        return loops;
    }
    for (std::size_t line = 0; line < kReverbLines; ++line) {
        loops.samples[loops.count++] = reverbLineMs(type, line) * size * rate / 1000.0;
    }
    return loops;
}

} // namespace detail

double reverbDecay(const core::Effect& effect, double sampleRate, double frequency) noexcept {
    const std::span<const double> values = effect.values;
    const auto type = static_cast<core::ReverbType>(values[core::ReverbParameter::kType]);
    const detail::ReverbDecays decays = detail::reverbDecays(values);
    const detail::ReverbLoops loops = detail::reverbLoops(
        type, detail::reverbSize(values[core::ReverbParameter::kSpace]), sampleRate);
    // The loops lose energy side by side: their losses per second averaged.
    double perSecond = 0.0;
    for (std::size_t l = 0; l < loops.count; ++l) {
        const double samples = loops.samples[l];
        const detail::Section filter = detail::absorbentFilter(samples, decays, sampleRate, 1.0);
        perSecond += -detail::sectionDb(filter, frequency, sampleRate) * sampleRate / samples;
    }
    perSecond /= static_cast<double>(loops.count);
    return perSecond > 0.0 ? 60.0 / perSecond : 0.0;
}

} // namespace ghostnote::audio
