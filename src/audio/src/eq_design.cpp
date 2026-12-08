// SPDX-License-Identifier: AGPL-3.0-or-later
// The equaliser's filters (ADR-0341). The poles of a bell, a cut and a notch
// come from impulse invariance and their zeros from matching the analog
// magnitude at chosen frequencies (M. Vicanek, "Matched Second Order Digital
// Filters", 2016); the shelves are Vicanek's matched two-pole Butterworth
// shelves (2024). The coefficients are worked out in double precision, as
// the papers ask, and handed to a state-variable filter, whose state stays
// meaningful while it is retuned.
#include "eq_design.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace ghostnote::audio::detail {

namespace {

using core::EqShape;

// The highest frequency a section is tuned to, as a share of the sample
// rate: just below the Nyquist frequency, where impulse invariance folds.
constexpr double kTopShare = 0.495;
// 100 dB down, as a factor on amplitude: where a tail ends (ADR-0340).
const double kTailDepth = std::log(1e5);

// The poles of an analog section of quality `q` at `w0`, mapped by impulse
// invariance (Vicanek, eq. 12).
void matchedPoles(double w0, double q, Biquad& out) noexcept {
    const double damping = 1.0 / (2.0 * q);
    const double decay = std::exp(-damping * w0);
    out.a2 = decay * decay;
    out.a1 = damping <= 1.0 ? -2.0 * decay * std::cos(std::sqrt(1.0 - (damping * damping)) * w0)
                            : -2.0 * decay * std::cosh(std::sqrt((damping * damping) - 1.0) * w0);
}

// The magnitude terms of a section's denominator and the phi of `w`
// (Vicanek, eqs. 25 to 27).
struct Terms {
    double a0 = 0.0; // A0
    double a1 = 0.0; // A1
    double a2 = 0.0; // A2
    double phi0 = 0.0;
    double phi1 = 0.0;
    double phi2 = 0.0;

    // |A|^2 at w.
    [[nodiscard]] double denominator() const noexcept {
        return (a0 * phi0) + (a1 * phi1) + (a2 * phi2);
    }
};

Terms termsOf(const Biquad& poles, double w) noexcept {
    const double s = std::sin(w / 2.0);
    Terms t;
    t.a0 = (1.0 + poles.a1 + poles.a2) * (1.0 + poles.a1 + poles.a2);
    t.a1 = (1.0 - poles.a1 + poles.a2) * (1.0 - poles.a1 + poles.a2);
    t.a2 = -4.0 * poles.a2;
    t.phi1 = s * s;
    t.phi0 = 1.0 - t.phi1;
    t.phi2 = 4.0 * t.phi0 * t.phi1;
    return t;
}

// The minimum-phase numerator with magnitude terms B0, B1 and B2 (Vicanek,
// eq. 29); a term the matching leaves just out of reach is brought back.
void numerator(double big0, double big1, double big2, Biquad& out) noexcept {
    const double root0 = std::sqrt(std::max(big0, 0.0));
    const double root1 = std::sqrt(std::max(big1, 0.0));
    const double w = 0.5 * (root0 + root1);
    out.b0 = 0.5 * (w + std::sqrt(std::max((w * w) + big2, 0.0)));
    out.b1 = 0.5 * (root0 - root1);
    out.b2 = out.b0 != 0.0 ? -big2 / (4.0 * out.b0) : 0.0;
}

// The frames a section with poles `poles` rings for, to kTailDepth below
// the loudest it may sound (`peak`, a factor on amplitude).
double tailOf(const Biquad& poles, double peak) noexcept {
    const double discriminant = (poles.a1 * poles.a1) - (4.0 * poles.a2);
    double radius = 0.0;
    if (discriminant < 0.0) {
        radius = std::sqrt(poles.a2);
    } else {
        const double root = std::sqrt(discriminant);
        radius = std::max(std::abs(-poles.a1 + root), std::abs(-poles.a1 - root)) / 2.0;
    }
    radius = std::clamp(radius, 0.0, 1.0 - 1e-12);
    if (radius <= 0.0) {
        return 2.0;
    }
    return std::ceil((kTailDepth + std::log(std::max(peak, 1.0))) / -std::log(radius)) + 2.0;
}

// Vicanek's matched Butterworth high shelf: unity at DC, `gain` far above
// `fc` (a share of the Nyquist frequency). The low shelf is the high shelf
// of the inverse gain, its numerator scaled by the gain.
Biquad matchedShelf(double fc, double gain, bool low) noexcept {
    double g = low ? 1.0 / gain : gain;
    if (std::abs(1.0 - g) < 1e-6) {
        g = 1.00001; // flat: a shelf so slight it changes nothing
    }
    const double invg = 1.0 / g;
    const double halfPi = std::numbers::pi / 2.0;
    const double fc4 = std::pow(fc, 4.0);
    const double hny = (fc4 + g) / (fc4 + invg);
    const double f1 = fc / std::sqrt(0.160 + (1.543 * fc * fc));
    const double f14 = std::pow(f1, 4.0);
    const double h1 = (fc4 + (f14 * g)) / (fc4 + (f14 * invg));
    const double phi1 = std::pow(std::sin(halfPi * f1), 2.0);
    const double f2 = fc / std::sqrt(0.947 + (3.806 * fc * fc));
    const double f24 = std::pow(f2, 4.0);
    const double h2 = (fc4 + (f24 * g)) / (fc4 + (f24 * invg));
    const double phi2 = std::pow(std::sin(halfPi * f2), 2.0);
    const double d1 = (h1 - 1.0) * (1.0 - phi1);
    const double c11 = -phi1 * d1;
    const double c12 = phi1 * phi1 * (hny - h1);
    const double d2 = (h2 - 1.0) * (1.0 - phi2);
    const double c21 = -phi2 * d2;
    const double c22 = phi2 * phi2 * (hny - h2);
    const double alfa1 = ((c22 * d1) - (c12 * d2)) / ((c11 * c22) - (c12 * c21));
    const double aa1 = (d1 - (c11 * alfa1)) / c12;
    const double bb1 = hny * aa1;
    const double aa2 = 0.25 * (alfa1 - aa1);
    const double bb2 = 0.25 * (alfa1 - bb1);
    const double v = 0.5 * (1.0 + std::sqrt(std::max(aa1, 0.0)));
    const double w = 0.5 * (1.0 + std::sqrt(std::max(bb1, 0.0)));
    const double a0 = 0.5 * (v + std::sqrt(std::max((v * v) + aa2, 0.0)));
    const double inva0 = 1.0 / a0;
    Biquad out;
    out.a1 = (1.0 - v) * inva0;
    out.a2 = -0.25 * aa2 * inva0 * inva0;
    const double b0 = 0.5 * (w + std::sqrt(std::max((w * w) + bb2, 0.0)));
    const double scale = low ? invg * inva0 : inva0;
    out.b0 = b0 * scale;
    out.b1 = (1.0 - w) * scale;
    out.b2 = (-0.25 * bb2 / b0) * scale;
    return out;
}

constexpr SvfCoefficients kPass{};

} // namespace

SvfCoefficients toSvf(const Biquad& biquad) noexcept {
    // The state-variable filter's denominator under the trapezoidal rule is
    // (1 + kg + g^2) z^2 + 2 (g^2 - 1) z + (1 - kg + g^2); its low, band and
    // high outputs' numerators are g^2 (z + 1)^2, g (z^2 - 1) and (z - 1)^2,
    // which span every numerator of second order.
    const double sum = 1.0 + biquad.a1 + biquad.a2;
    const double difference = 1.0 - biquad.a1 + biquad.a2;
    const double g2 = sum / difference;
    const double g = std::sqrt(g2);
    const double d = 2.0 * (1.0 + g2) / (1.0 + biquad.a2);
    SvfCoefficients out;
    out.g = g;
    out.k = d * (1.0 - biquad.a2) / (2.0 * g);
    const double high = d * (biquad.b0 - biquad.b1 + biquad.b2) / 4.0;
    const double low = d * (biquad.b0 + biquad.b1 + biquad.b2) / (4.0 * g2);
    const double band = ((d * biquad.b0) - high - (low * g2)) / g;
    // The high output is the input less k times the band and the low.
    out.m0 = high;
    out.m1 = band - (out.k * high);
    out.m2 = low - high;
    return out;
}

Biquad matchedBell(double w0, double q, double gain) noexcept {
    if (gain < 1.0) {
        // A cut is the inverse of the boost by the inverse gain: designed as
        // that boost, whose poles are resonant where the cut's would be
        // overdamped, and turned over, it keeps to the prototype twice as
        // closely near the Nyquist frequency. The boost's zeros lie inside the
        // unit circle, so the cut's poles do.
        const Biquad boost = matchedBell(w0, q, 1.0 / gain);
        return {.b0 = 1.0 / boost.b0,
                .b1 = boost.a1 / boost.b0,
                .b2 = boost.a2 / boost.b0,
                .a1 = boost.b1 / boost.b0,
                .a2 = boost.b2 / boost.b0};
    }
    Biquad out;
    // The prototype (s^2 + s sqrt(G)/Q + 1) / (s^2 + s/(sqrt(G) Q) + 1).
    matchedPoles(w0, std::sqrt(gain) * q, out);
    const Terms t = termsOf(out, w0);
    const double g2 = gain * gain;
    const double big0 = t.a0;
    const double r1 = t.denominator() * g2;
    const double r2 = (-t.a0 + t.a1 + (4.0 * (t.phi0 - t.phi1) * t.a2)) * g2;
    const double big2 = (r1 - (r2 * t.phi1) - big0) / (4.0 * t.phi1 * t.phi1);
    const double big1 = r2 + big0 + (4.0 * (t.phi1 - t.phi0) * big2);
    numerator(big0, big1, big2, out);
    return out;
}

Biquad matchedLowpass(double w0, double q) noexcept {
    Biquad out;
    matchedPoles(w0, q, out);
    const Terms t = termsOf(out, w0);
    const double big0 = t.a0;
    const double r1 = t.denominator() * q * q;
    const double big1 = std::max((r1 - (big0 * t.phi0)) / t.phi1, 0.0);
    const double root0 = 1.0 + out.a1 + out.a2;
    out.b0 = 0.5 * (root0 + std::sqrt(big1));
    out.b1 = root0 - out.b0;
    out.b2 = 0.0;
    return out;
}

Biquad matchedHighpass(double w0, double q) noexcept {
    Biquad out;
    matchedPoles(w0, q, out);
    const Terms t = termsOf(out, w0);
    out.b0 = std::sqrt(t.denominator()) / (4.0 * t.phi1) * q;
    out.b1 = -2.0 * out.b0;
    out.b2 = out.b0;
    return out;
}

Biquad matchedNotch(double w0, double q) noexcept {
    Biquad out;
    matchedPoles(w0, q, out);
    // Zeros on w0: 1 - 2 cos(w0)/z + 1/z^2, scaled for unity at DC; its sum
    // is 2 - 2 cos(w0), that is 4 sin^2(w0 / 2).
    const double s = std::sin(w0 / 2.0);
    const double scale = (1.0 + out.a1 + out.a2) / (4.0 * s * s);
    out.b0 = scale;
    out.b1 = -2.0 * std::cos(w0) * scale;
    out.b2 = scale;
    return out;
}

Biquad matchedHighShelf(double w0, double gain) noexcept {
    return matchedShelf(w0 / std::numbers::pi, gain, false);
}

Biquad matchedLowShelf(double w0, double gain) noexcept {
    return matchedShelf(w0 / std::numbers::pi, gain, true);
}

std::array<double, kMaxSections> cutQualities(std::size_t sections, double q) noexcept {
    std::array<double, kMaxSections> out{};
    const auto n = static_cast<double>(sections);
    for (std::size_t i = 0; i < sections; ++i) {
        // A Butterworth filter of order 2n: its poles at angles
        // (2i + 1) pi / 4n from the negative real axis.
        const double angle = (2.0 * static_cast<double>(i) + 1.0) * std::numbers::pi / (4.0 * n);
        out[i] = 1.0 / (2.0 * std::cos(angle));
    }
    // The last is the sharpest: the resonance goes there.
    out[sections - 1] *= q * std::numbers::sqrt2;
    return out;
}

BandDesign designBand(const core::EqBand& band, double sampleRate) noexcept {
    BandDesign design;
    if (!band.changesSound()) {
        return design;
    }
    const double frequency = std::min(band.frequency, kTopShare * sampleRate);
    const double w0 = 2.0 * std::numbers::pi * frequency / sampleRate;
    const double gain = std::pow(10.0, band.gain / 20.0);
    const auto one = [&](const Biquad& biquad, double peak) {
        design.sections[design.count] = toSvf(biquad);
        design.tails[design.count] = tailOf(biquad, peak);
        ++design.count;
    };
    switch (band.shape) {
    case EqShape::None:
        break;
    case EqShape::Bell:
        one(matchedBell(w0, band.q, gain), std::max(gain, 1.0 / gain));
        break;
    case EqShape::LowShelf:
        one(matchedLowShelf(2.0 * std::numbers::pi * band.frequency / sampleRate, gain),
            std::max(gain, 1.0 / gain));
        break;
    case EqShape::HighShelf:
        one(matchedHighShelf(2.0 * std::numbers::pi * band.frequency / sampleRate, gain),
            std::max(gain, 1.0 / gain));
        break;
    case EqShape::LowCut:
    case EqShape::HighCut: {
        const std::size_t sections = static_cast<std::size_t>(band.slope) + 1;
        const std::array<double, kMaxSections> qualities = cutQualities(sections, band.q);
        for (std::size_t i = 0; i < sections; ++i) {
            one(band.shape == EqShape::LowCut ? matchedHighpass(w0, qualities[i])
                                              : matchedLowpass(w0, qualities[i]),
                std::max(qualities[i], 1.0));
        }
        break;
    }
    case EqShape::Notch:
        one(matchedNotch(w0, band.q), 1.0);
        break;
    }
    for (std::size_t i = design.count; i < kMaxSections; ++i) {
        design.sections[i] = kPass;
    }
    return design;
}

} // namespace ghostnote::audio::detail
