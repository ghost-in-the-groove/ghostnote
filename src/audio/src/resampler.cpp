// SPDX-License-Identifier: AGPL-3.0-or-later
#include "resampler.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>

namespace ghostnote::audio::detail {
namespace {

// Zero crossings of the sinc on each side of a sample, at the cutoff.
constexpr int kZeroCrossings = 48;
// Points of the kernel's table between two zero crossings.
constexpr int kTableSteps = 512;
constexpr std::size_t kTableSize = (kZeroCrossings * kTableSteps) + 2;
// Where the sinc cuts off, as a share of the lower Nyquist frequency: the
// window's transition (about 0.12 of it for 96 crossings and 90 dB) ends at
// the Nyquist frequency, so that nothing above it folds back.
constexpr double kCutoff = 0.94;
// Kaiser's beta for 90 dB of attenuation: 0.1102 × (90 - 8.7).
constexpr double kBeta = 8.96;

// The modified Bessel function of the first kind, order 0, by its series.
double besselI0(double x) {
    const double quarter = x * x / 4.0;
    double term = 1.0;
    double sum = 1.0;
    for (int k = 1; k < 64 && term > sum * 1e-17; ++k) {
        term *= quarter / (static_cast<double>(k) * static_cast<double>(k));
        sum += term;
    }
    return sum;
}

// The windowed sinc from 0 to kZeroCrossings zero crossings, kTableSteps
// points between two, and one past the end at zero for the interpolation.
struct Kernel {
    std::array<float, kTableSize> values{};

    Kernel() {
        const double norm = besselI0(kBeta);
        for (std::size_t i = 0; i + 1 < kTableSize; ++i) {
            const double u = static_cast<double>(i) / kTableSteps;
            const double x = u / kZeroCrossings;
            const double window =
                x >= 1.0 ? 0.0 : besselI0(kBeta * std::sqrt(1.0 - (x * x))) / norm;
            const double sinc =
                i == 0 ? 1.0 : std::sin(std::numbers::pi * u) / (std::numbers::pi * u);
            values[i] = static_cast<float>(sinc * window);
        }
        values[kTableSize - 1] = 0.0f;
    }

    // The kernel at `u` zero crossings from its centre (u >= 0).
    [[nodiscard]] double at(double u) const noexcept {
        const double position = u * kTableSteps;
        const auto index = static_cast<std::size_t>(position);
        if (index + 1 >= kTableSize) {
            return 0.0;
        }
        const double fraction = position - static_cast<double>(index);
        return static_cast<double>(values[index]) +
               (static_cast<double>(values[index + 1] - values[index]) * fraction);
    }
};

const Kernel& kernel() {
    static const Kernel table;
    return table;
}

} // namespace

std::vector<float> resample(std::span<const float> in, double fromRate, double toRate) {
    if (in.empty() || fromRate == toRate) {
        return {in.begin(), in.end()};
    }
    const Kernel& table = kernel();
    const double ratio = toRate / fromRate;
    const auto outSize =
        static_cast<std::size_t>(std::llround(static_cast<double>(in.size()) * ratio));
    // The cutoff in cycles per input sample, relative to the input's Nyquist
    // frequency; the kernel spreads over kZeroCrossings / cutoff input samples
    // on each side.
    const double cutoff = kCutoff * std::min(1.0, ratio);
    const double halfWidth = kZeroCrossings / cutoff;
    const double step = fromRate / toRate;
    const auto last = static_cast<std::ptrdiff_t>(in.size()) - 1;
    std::vector<float> out(outSize);
    for (std::size_t n = 0; n < outSize; ++n) {
        const double t = static_cast<double>(n) * step;
        const auto from =
            std::max<std::ptrdiff_t>(0, static_cast<std::ptrdiff_t>(std::ceil(t - halfWidth)));
        const auto to = std::min(last, static_cast<std::ptrdiff_t>(std::floor(t + halfWidth)));
        double sum = 0.0;
        for (std::ptrdiff_t k = from; k <= to; ++k) {
            sum += static_cast<double>(in[static_cast<std::size_t>(k)]) *
                   table.at(std::abs(t - static_cast<double>(k)) * cutoff);
        }
        out[n] = static_cast<float>(sum * cutoff);
    }
    return out;
}

} // namespace ghostnote::audio::detail
