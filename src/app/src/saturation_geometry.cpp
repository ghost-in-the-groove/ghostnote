// SPDX-License-Identifier: AGPL-3.0-or-later
#include "saturation_geometry.hpp"

#include "strip_geometry.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

namespace ghostnote::app {

namespace {

void put(std::vector<ArcVertex>& out, double x, double y, float alpha) {
    out.push_back({.x = static_cast<float>(x), .y = static_cast<float>(y), .alpha = alpha});
}

// A line's place snapped to the middle of a device pixel, so that it is one
// pixel sharp.
double snapTo(double at, double ratio) {
    const double r = ratio > 0.0 ? ratio : 1.0;
    return (std::floor(at * r) + 0.5) / r;
}

} // namespace

double SaturationAxes::x(double input) const noexcept {
    return width * (input + kInputTop) / (2.0 * kInputTop);
}

double SaturationAxes::inputAt(double at) const noexcept {
    const double share = width > 0.0 ? std::clamp(at / width, 0.0, 1.0) : 0.5;
    return (share * 2.0 * kInputTop) - kInputTop;
}

double SaturationAxes::y(double output) const noexcept {
    return height * (top - output) / (2.0 * top);
}

double SaturationAxes::outputAt(double at) const noexcept {
    const double share = height > 0.0 ? std::clamp(at / height, 0.0, 1.0) : 0.5;
    return top - (share * 2.0 * top);
}

double SaturationAxes::topFor(double highest) noexcept {
    for (const double top : kTops) {
        if (highest <= top) {
            return top;
        }
    }
    return kTops.back();
}

std::array<double, 5> saturationGridLevels(double top) noexcept {
    return {-top, -top / 2.0, 0.0, top / 2.0, top};
}

std::size_t appendSaturationGrid(std::vector<ArcVertex>& out, const SaturationAxes& axes,
                                 double ratio) {
    const std::size_t start = out.size();
    const double r = ratio > 0.0 ? ratio : 1.0;
    const double edge = 1.0 / r;
    for (const double level : saturationGridLevels(SaturationAxes::kInputTop)) {
        const double x = snapTo(std::clamp(axes.x(level), 0.0, axes.width - edge), ratio);
        const float alpha = level == 0.0 ? 1.0f : 0.5f;
        put(out, x, 0.0, alpha);
        put(out, x, axes.height, alpha);
    }
    for (const double level : saturationGridLevels(axes.top)) {
        const double y = snapTo(std::clamp(axes.y(level), 0.0, axes.height - edge), ratio);
        const float alpha = level == 0.0 ? 1.0f : 0.5f;
        put(out, 0.0, y, alpha);
        put(out, axes.width, y, alpha);
    }
    // Where the sample out is the sample in: the curve of no saturation.
    const double reach = std::min(SaturationAxes::kInputTop, axes.top);
    put(out, axes.x(-reach), axes.y(-reach), 0.5f);
    put(out, axes.x(reach), axes.y(reach), 0.5f);
    return out.size() - start;
}

std::size_t appendSaturationCurve(std::vector<ArcVertex>& out, std::span<const float> output,
                                  const SaturationAxes& axes, double thickness) {
    return appendStrip(
        out, output.size(),
        [&](std::size_t i) {
            return StripPoint{
                .x = axes.x(core::SaturationInputs::at(i)),
                .y = std::clamp(axes.y(static_cast<double>(output[i])), -4.0, axes.height + 4.0)};
        },
        thickness);
}

std::size_t appendSaturationGuides(std::vector<ArcVertex>& out, const SaturationAxes& axes,
                                   double x, double y) {
    const std::size_t start = out.size();
    put(out, x, y, 0.6f);
    put(out, x, axes.y(0.0), 0.6f);
    put(out, x, y, 0.6f);
    put(out, axes.x(0.0), y, 0.6f);
    return out.size() - start;
}

double HarmonicScale::share(double decibels) noexcept {
    if (!(decibels > kBottom)) {
        return 0.0;
    }
    return std::min(1.0, (decibels - kBottom) / (kTop - kBottom));
}

std::size_t appendHarmonicBars(std::vector<ArcVertex>& out, std::span<const float> levels,
                               std::size_t from, std::size_t to, double width, double height) {
    const std::size_t start = out.size();
    const std::size_t count = levels.size();
    if (count == 0) {
        return 0;
    }
    const double slot = width / static_cast<double>(count);
    const double bar = slot * 0.62;
    for (std::size_t i = from; i < std::min(to, count); ++i) {
        const double left = (static_cast<double>(i) * slot) + ((slot - bar) / 2.0);
        const double right = left + bar;
        const double topEdge =
            height * (1.0 - HarmonicScale::share(static_cast<double>(levels[i])));
        put(out, left, topEdge, 1.0f);
        put(out, left, height, 1.0f);
        put(out, right, topEdge, 1.0f);
        put(out, right, topEdge, 1.0f);
        put(out, left, height, 1.0f);
        put(out, right, height, 1.0f);
    }
    return out.size() - start;
}

std::size_t appendHarmonicGrid(std::vector<ArcVertex>& out, double width, double height,
                               double ratio) {
    const std::size_t start = out.size();
    const double edge = 1.0 / (ratio > 0.0 ? ratio : 1.0);
    for (const double level : HarmonicScale::kTicks) {
        const double y = snapTo(
            std::clamp(height * (1.0 - HarmonicScale::share(level)), 0.0, height - edge), ratio);
        put(out, 0.0, y, level == HarmonicScale::kBottom ? 1.0f : 0.5f);
        put(out, width, y, level == HarmonicScale::kBottom ? 1.0f : 0.5f);
    }
    return out.size() - start;
}

} // namespace ghostnote::app
