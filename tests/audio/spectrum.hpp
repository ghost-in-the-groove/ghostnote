// SPDX-License-Identifier: AGPL-3.0-or-later
// A spectrum for the audio tests: the power of each bin, and what a sine's
// harmonics and everything else hold (the saturation's and the
// oversampling's tests, ADR-0344).
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>
#include <vector>

namespace ghostnote::test {

/// The power of each bin from 0 to n / 2 of `samples` (a power of 2 long),
/// scaled so that a full-scale sine centred on a bin gives 0.5 there. A
/// radix-2 FFT on plain arrays, quick enough in a debug build.
inline std::vector<double> powers(std::span<const float> samples) {
    const std::size_t n = samples.size();
    std::vector<double> re(n);
    std::vector<double> im(n, 0.0);
    for (std::size_t i = 0, j = 0; i < n; ++i) {
        re[j] = static_cast<double>(samples[i]);
        // The bit-reversed order.
        std::size_t bit = n >> 1;
        for (; (j & bit) != 0; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
    }
    std::vector<double> cosines(n / 2);
    std::vector<double> sines(n / 2);
    for (std::size_t k = 0; k < n / 2; ++k) {
        const double angle =
            -2.0 * std::numbers::pi * static_cast<double>(k) / static_cast<double>(n);
        cosines[k] = std::cos(angle);
        sines[k] = std::sin(angle);
    }
    for (std::size_t length = 2; length <= n; length <<= 1) {
        const std::size_t half = length / 2;
        const std::size_t stride = n / length;
        for (std::size_t start = 0; start < n; start += length) {
            for (std::size_t k = 0; k < half; ++k) {
                const double c = cosines[k * stride];
                const double si = sines[k * stride];
                const std::size_t a = start + k;
                const std::size_t b = a + half;
                const double br = (re[b] * c) - (im[b] * si);
                const double bi = (re[b] * si) + (im[b] * c);
                re[b] = re[a] - br;
                im[b] = im[a] - bi;
                re[a] += br;
                im[a] += bi;
            }
        }
    }
    std::vector<double> out(n / 2 + 1);
    const double scale = 2.0 / (static_cast<double>(n) * static_cast<double>(n));
    for (std::size_t k = 0; k <= n / 2; ++k) {
        out[k] = ((re[k] * re[k]) + (im[k] * im[k])) * scale;
    }
    out[0] /= 2.0;
    out[n / 2] /= 2.0;
    return out;
}

/// What a sine of bin `bin` (odd, so that no folded harmonic lands on
/// another) leaves in a spectrum of `n` samples: the power of each harmonic
/// below half the rate, and the power of everything else above 0 Hz and
/// below bin `heard` (none: up to half the rate), which is what folded back
/// from above half the rate (and the noise).
struct SineSpectrum {
    std::vector<double> harmonics; // [0] the fundamental
    double rest = 0.0;
};

inline SineSpectrum sineSpectrum(std::span<const double> power, std::size_t bin,
                                 std::size_t heard = 0) {
    SineSpectrum out;
    const std::size_t half = power.size() - 1;
    std::vector<bool> taken(power.size(), false);
    for (std::size_t h = bin; h < half; h += bin) {
        out.harmonics.push_back(power[h]);
        taken[h] = true;
    }
    taken[0] = true;
    const std::size_t last = heard == 0 ? half : std::min(heard, half);
    for (std::size_t k = 0; k <= last; ++k) {
        if (!taken[k]) {
            out.rest += power[k];
        }
    }
    return out;
}

/// `ratio` in decibels of power.
inline double powerDb(double ratio) {
    return 10.0 * std::log10(ratio + 1e-300);
}

/// A sine of amplitude `amplitude` at `bin` cycles over `n` samples, for
/// `frames` frames.
inline std::vector<float> binSine(std::size_t bin, std::size_t n, std::size_t frames,
                                  double amplitude) {
    std::vector<float> out(frames);
    const double w = 2.0 * std::numbers::pi * static_cast<double>(bin) / static_cast<double>(n);
    for (std::size_t i = 0; i < frames; ++i) {
        out[i] = static_cast<float>(amplitude * std::sin(w * static_cast<double>(i)));
    }
    return out;
}

} // namespace ghostnote::test
