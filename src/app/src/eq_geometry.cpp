// SPDX-License-Identifier: AGPL-3.0-or-later
#include "eq_geometry.hpp"

#include <ghostnote/core/eq_response.hpp>

#include "decibel_scale.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

namespace ghostnote::app {

namespace {

// The feather each side of the curve's core, in pixels.
constexpr double kFeather = 1.0;
// How far past the display's edge a point far off it is held.
constexpr double kOver = 4.0;

constexpr auto kGridFrequencies = std::to_array<double>(
    {20.0, 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0, 20000.0});

const double kLogLowest = std::log(core::kEqLowest);
const double kLogSpan = std::log(core::kEqHighest) - kLogLowest;

void put(std::vector<ArcVertex>& out, double x, double y, float alpha) {
    out.push_back({.x = static_cast<float>(x), .y = static_cast<float>(y), .alpha = alpha});
}

// The point `i` of a curve on the display, held near it.
struct Point {
    double x = 0.0;
    double y = 0.0;
};

Point pointOf(std::span<const float> decibels, std::span<const double> frequencies,
              const EqAxes& axes, std::size_t i) {
    return {.x = axes.x(frequencies[i]),
            .y = std::clamp(axes.y(static_cast<double>(decibels[i])), -kOver, axes.height + kOver)};
}

} // namespace

double EqAxes::x(double frequency) const noexcept {
    if (frequency <= 0.0) {
        return 0.0;
    }
    return width * (std::log(frequency) - kLogLowest) / kLogSpan;
}

double EqAxes::frequencyAt(double at) const noexcept {
    const double share = width > 0.0 ? std::clamp(at / width, 0.0, 1.0) : 0.0;
    return std::clamp(std::exp(kLogLowest + (share * kLogSpan)), core::kEqLowest, core::kEqHighest);
}

double EqAxes::y(double decibels) const noexcept {
    return height * (0.5 - (decibels / (2.0 * range)));
}

double EqAxes::decibelsAt(double at) const noexcept {
    if (height <= 0.0) {
        return 0.0;
    }
    return std::clamp((0.5 - (at / height)) * 2.0 * range, -range, range);
}

double EqAxes::rangeFor(double decibels) noexcept {
    const double needed = std::abs(decibels) + 1.0;
    for (const double range : kRanges) {
        if (needed <= range) {
            return range;
        }
    }
    return kRanges.back();
}

std::span<const double> eqGridFrequencies() noexcept {
    return kGridFrequencies;
}

std::vector<double> eqGridGains(double range) {
    const double step = range <= 12.0 ? 3.0 : range <= 24.0 ? 6.0 : 10.0;
    std::vector<double> out;
    for (double gain = std::floor(range / step) * step; gain >= -range - 1e-9; gain -= step) {
        out.push_back(gain);
    }
    return out;
}

std::size_t appendEqCurve(std::vector<ArcVertex>& out, std::span<const float> decibels,
                          std::span<const double> frequencies, const EqAxes& axes,
                          double thickness) {
    const std::size_t n = std::min(decibels.size(), frequencies.size());
    if (n == 0) {
        return 0;
    }
    const std::size_t start = out.size();
    const double half = std::max(thickness, 0.5) / 2.0;
    // Each point's normal: across the chord between its neighbours (its
    // one segment's at the ends).
    const auto normalAt = [&](std::size_t i) {
        const Point before = pointOf(decibels, frequencies, axes, i == 0 ? 0 : i - 1);
        const Point after = pointOf(decibels, frequencies, axes, i + 1 < n ? i + 1 : i);
        const double dx = after.x - before.x;
        const double dy = after.y - before.y;
        const double length = std::hypot(dx, dy);
        return length > 0.0 ? Point{.x = -dy / length, .y = dx / length}
                            : Point{.x = 0.0, .y = 1.0};
    };
    // Three strips: the upper feather, the core, the lower feather, each
    // pair of vertices a point; the next strip joined by repeating the last
    // vertex of one and the first of the next.
    const std::array<std::array<double, 2>, 3> offsets{
        {{half + kFeather, half}, {half, -half}, {-half, -half - kFeather}}};
    const std::array<std::array<float, 2>, 3> alphas{{{0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}}};
    for (std::size_t strip = 0; strip < 3; ++strip) {
        for (std::size_t i = 0; i < n; ++i) {
            const Point p = pointOf(decibels, frequencies, axes, i);
            const Point normal = normalAt(i);
            for (std::size_t side = 0; side < 2; ++side) {
                const double d = offsets[strip][side];
                if (strip > 0 && i == 0 && side == 0) {
                    // The join: the first vertex twice.
                    put(out, p.x + (normal.x * d), p.y + (normal.y * d), alphas[strip][side]);
                }
                put(out, p.x + (normal.x * d), p.y + (normal.y * d), alphas[strip][side]);
            }
        }
        if (strip < 2) {
            out.push_back(out.back()); // the join: the last vertex twice
        }
    }
    return out.size() - start;
}

std::size_t appendEqArea(std::vector<ArcVertex>& out, std::span<const float> decibels,
                         std::span<const double> frequencies, const EqAxes& axes) {
    const std::size_t n = std::min(decibels.size(), frequencies.size());
    const double zero = axes.y(0.0);
    for (std::size_t i = 0; i < n; ++i) {
        const Point p = pointOf(decibels, frequencies, axes, i);
        put(out, p.x, p.y, 1.0f);
        put(out, p.x, zero, 1.0f);
    }
    return 2 * n;
}

std::size_t appendSpectrum(std::vector<ArcVertex>& out,
                           std::span<const float, audio::kSpectrumBands> levels,
                           const EqAxes& axes) {
    const auto yOf = [&](float level) {
        const double share =
            std::isfinite(level) ? DecibelScale::share(static_cast<double>(level)) : 0.0;
        return axes.height * (1.0 - share);
    };
    // From the left edge at the first band's level to the right edge at the
    // last's.
    put(out, 0.0, yOf(levels.front()), 1.0f);
    put(out, 0.0, axes.height, 1.0f);
    for (std::size_t b = 0; b < audio::kSpectrumBands; ++b) {
        const double x = std::clamp(axes.x(audio::spectrumCentre(b)), 0.0, axes.width);
        put(out, x, yOf(levels[b]), 1.0f);
        put(out, x, axes.height, 1.0f);
    }
    put(out, axes.width, yOf(levels.back()), 1.0f);
    put(out, axes.width, axes.height, 1.0f);
    return kSpectrumVertices;
}

std::size_t appendEqGrid(std::vector<ArcVertex>& out, const EqAxes& axes, double ratio) {
    const std::size_t start = out.size();
    const double r = ratio > 0.0 ? ratio : 1.0;
    // On the middle of a device pixel, so that a line is one pixel sharp.
    const auto snap = [r](double at) {
        return (std::floor(at * r) + 0.5) / r;
    };
    for (const double f : kGridFrequencies) {
        const double x = snap(std::clamp(axes.x(f), 0.0, axes.width - (1.0 / r)));
        const float alpha = f == 100.0 || f == 1000.0 || f == 10000.0 ? 1.0f : 0.5f;
        put(out, x, 0.0, alpha);
        put(out, x, axes.height, alpha);
    }
    for (const double gain : eqGridGains(axes.range)) {
        const double y = snap(std::clamp(axes.y(gain), 0.0, axes.height - (1.0 / r)));
        const float alpha = gain == 0.0 ? 1.0f : 0.5f;
        put(out, 0.0, y, alpha);
        put(out, axes.width, y, alpha);
    }
    return out.size() - start;
}

double noteFrequency(int key) noexcept {
    return 440.0 * std::pow(2.0, (key - 69) / 12.0);
}

std::size_t appendPianoKeys(std::vector<ArcVertex>& out, const EqAxes& axes, double top,
                            double height) {
    const std::size_t start = out.size();
    // The black keys among the twelve of an octave, from C.
    constexpr std::array<bool, 12> kBlack{false, true,  false, true,  false, false,
                                          true,  false, true,  false, true,  false};
    const double semitone = std::pow(2.0, 1.0 / 24.0); // half a semitone each way
    for (int key = 12; key < 136; ++key) {
        if (!kBlack[static_cast<std::size_t>(key % 12)]) {
            continue;
        }
        const double f = noteFrequency(key);
        const double left = axes.x(f / semitone);
        const double right = axes.x(f * semitone);
        if (right <= 0.0 || left >= axes.width) {
            continue;
        }
        const double l = std::max(left, 0.0);
        const double rr = std::min(right, axes.width);
        put(out, l, top, 1.0f);
        put(out, rr, top, 1.0f);
        put(out, l, top + height, 1.0f);
        put(out, rr, top, 1.0f);
        put(out, rr, top + height, 1.0f);
        put(out, l, top + height, 1.0f);
    }
    return out.size() - start;
}

} // namespace ghostnote::app
