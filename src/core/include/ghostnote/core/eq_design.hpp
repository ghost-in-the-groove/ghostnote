// SPDX-License-Identifier: AGPL-3.0-or-later
// The equaliser's filters (ADR-0341): second-order sections whose magnitude
// matches their analog prototype's up to the Nyquist frequency (Vicanek), as
// the coefficients of a trapezoidal state-variable filter (Simper). In core,
// so that the response the window draws (eq_response.hpp) is the one heard.
#pragma once

#include "mix_effects.hpp"

#include <array>
#include <cstddef>

namespace ghostnote::core {

/// A second-order section as a biquad: (b0 + b1/z + b2/z^2) / (1 + a1/z + a2/z^2).
struct Biquad {
    double b0 = 1.0;
    double b1 = 0.0;
    double b2 = 0.0;
    double a1 = 0.0;
    double a2 = 0.0;
};

/// A second-order section as a state-variable filter: its tuning `g` and
/// damping `k`, and its output as m0 times the input plus m1 times the band
/// and m2 times the low output. m0 = 1 and the others 0 pass the sound as it
/// is.
struct SvfCoefficients {
    double g = 1.0;
    double k = 1.0;
    double m0 = 1.0;
    double m1 = 0.0;
    double m2 = 0.0;

    [[nodiscard]] bool passes() const noexcept { return m0 == 1.0 && m1 == 0.0 && m2 == 0.0; }

    friend bool operator==(const SvfCoefficients&, const SvfCoefficients&) = default;
};

/// The state-variable filter with `biquad`'s response; its poles must lie
/// inside the unit circle.
[[nodiscard]] SvfCoefficients toSvf(const Biquad& biquad) noexcept;

// Each design takes its frequency in radians per sample, from 0 to below pi
// (or, for the shelves, any above 0), and its gain as a factor on amplitude.

/// A bell of gain `gain` and quality `q` around `w0` (Vicanek, 4.4).
[[nodiscard]] Biquad matchedBell(double w0, double q, double gain) noexcept;
/// A resonant low-pass (Vicanek, 4.1).
[[nodiscard]] Biquad matchedLowpass(double w0, double q) noexcept;
/// A resonant high-pass (Vicanek, 4.2).
[[nodiscard]] Biquad matchedHighpass(double w0, double q) noexcept;
/// A notch: its zeros on `w0` exactly, its poles matched, unity at DC.
[[nodiscard]] Biquad matchedNotch(double w0, double q) noexcept;
/// A second-order Butterworth high shelf, `gain` above `w0` (Vicanek, matched
/// two-pole shelving filters).
[[nodiscard]] Biquad matchedHighShelf(double w0, double gain) noexcept;
/// The same low shelf: `gain` below `w0`.
[[nodiscard]] Biquad matchedLowShelf(double w0, double gain) noexcept;

/// The most sections one band runs: a cut of 48 dB per octave.
inline constexpr std::size_t kMaxSections = 4;

/// One band's sections, from its values at `sampleRate`: as many as its slope
/// needs (one but for steeper cuts), each with the frames it rings for after
/// its input falls silent, until it is 100 dB down.
struct BandDesign {
    std::array<SvfCoefficients, kMaxSections> sections{};
    std::array<double, kMaxSections> tails{};
    std::size_t count = 0;
};

/// The sections of `band` at `sampleRate`; none for a band that changes nothing.
[[nodiscard]] BandDesign designBand(const EqBand& band, double sampleRate) noexcept;

/// The quality of each section of a Butterworth cut of `sections` sections,
/// the last scaled by `q` over that of a single section's (1/sqrt 2): `q` at
/// 0.707 leaves it a Butterworth filter, a higher `q` gives it a resonance.
[[nodiscard]] std::array<double, kMaxSections> cutQualities(std::size_t sections,
                                                            double q) noexcept;

} // namespace ghostnote::core
