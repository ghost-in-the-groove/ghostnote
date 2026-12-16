// SPDX-License-Identifier: AGPL-3.0-or-later
#include "reverb_geometry.hpp"

#include "strip_geometry.hpp"

#include <algorithm>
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

double DecayAxes::decadesAcross() noexcept {
    return std::log10(kHighestHz / kLowestHz);
}

double DecayAxes::decadesUp() noexcept {
    return std::log10(kTop / kBottom);
}

double DecayAxes::xShare(double hz) noexcept {
    if (!(hz > kLowestHz)) {
        return 0.0;
    }
    return std::min(1.0, std::log10(hz / kLowestHz) / decadesAcross());
}

double DecayAxes::hzAt(double share) noexcept {
    return kLowestHz * std::pow(10.0, std::clamp(share, 0.0, 1.0) * decadesAcross());
}

double DecayAxes::yShare(double seconds) noexcept {
    if (!(seconds > kBottom)) {
        return 1.0;
    }
    return std::max(0.0, 1.0 - (std::log10(seconds / kBottom) / decadesUp()));
}

double DecayAxes::secondsAt(double share) noexcept {
    return kBottom * std::pow(10.0, (1.0 - std::clamp(share, 0.0, 1.0)) * decadesUp());
}

double decayPointHz(std::size_t i) noexcept {
    return DecayAxes::hzAt(static_cast<double>(i) / static_cast<double>(kDecayPoints - 1));
}

std::size_t appendDecayGrid(std::vector<ArcVertex>& out, const DecayAxes& axes, double ratio) {
    const std::size_t start = out.size();
    const double edge = 1.0 / (ratio > 0.0 ? ratio : 1.0);
    for (const double hz : DecayAxes::kGridHz) {
        const double x = snapTo(std::clamp(axes.x(hz), 0.0, axes.width - edge), ratio);
        put(out, x, 0.0, 0.5f);
        put(out, x, axes.height, 0.5f);
    }
    for (const double seconds : DecayAxes::kGridSeconds) {
        const double y = snapTo(std::clamp(axes.y(seconds), 0.0, axes.height - edge), ratio);
        put(out, 0.0, y, seconds == 1.0 ? 1.0f : 0.5f);
        put(out, axes.width, y, seconds == 1.0 ? 1.0f : 0.5f);
    }
    return out.size() - start;
}

std::size_t appendDecayCurve(std::vector<ArcVertex>& out, std::span<const float> seconds,
                             const DecayAxes& axes, double thickness) {
    return appendStrip(
        out, seconds.size(),
        [&](std::size_t i) {
            return StripPoint{
                .x = axes.x(decayPointHz(i)),
                .y = std::clamp(axes.y(static_cast<double>(seconds[i])), -4.0, axes.height + 4.0)};
        },
        thickness);
}

std::size_t appendCrossovers(std::vector<ArcVertex>& out, const DecayAxes& axes,
                             std::span<const double> frequencies, double ratio) {
    const std::size_t start = out.size();
    const double edge = 1.0 / (ratio > 0.0 ? ratio : 1.0);
    for (const double hz : frequencies) {
        const double x = snapTo(std::clamp(axes.x(hz), 0.0, axes.width - edge), ratio);
        put(out, x, 0.0, 0.7f);
        put(out, x, axes.height, 0.7f);
    }
    return out.size() - start;
}

double TailAxes::spanFor(double seconds) noexcept {
    for (const double span : kSpans) {
        if (seconds <= span) {
            return span;
        }
    }
    return kSpans.back();
}

double TailAxes::yShare(double decibels) noexcept {
    return std::clamp(decibels / kBottom, 0.0, 1.0);
}

std::size_t appendTailGrid(std::vector<ArcVertex>& out, const TailAxes& axes, double ratio) {
    const std::size_t start = out.size();
    const double edge = 1.0 / (ratio > 0.0 ? ratio : 1.0);
    for (const double level : TailAxes::kGridDb) {
        const double y = snapTo(std::clamp(axes.y(level), 0.0, axes.height - edge), ratio);
        put(out, 0.0, y, level == TailAxes::kBottom ? 1.0f : 0.5f);
        put(out, axes.width, y, level == TailAxes::kBottom ? 1.0f : 0.5f);
    }
    for (int fifth = 1; fifth < 5; ++fifth) {
        const double x = snapTo(axes.width * fifth / 5.0, ratio);
        put(out, x, 0.0, 0.35f);
        put(out, x, axes.height, 0.35f);
    }
    return out.size() - start;
}

std::size_t appendTailGap(std::vector<ArcVertex>& out, const TailAxes& axes, double preDelay) {
    if (!(preDelay > 0.0)) {
        return 0;
    }
    const double right = std::min(axes.x(preDelay), axes.width);
    put(out, 0.0, 0.0, 1.0f);
    put(out, 0.0, axes.height, 1.0f);
    put(out, right, 0.0, 1.0f);
    put(out, right, 0.0, 1.0f);
    put(out, 0.0, axes.height, 1.0f);
    put(out, right, axes.height, 1.0f);
    return 6;
}

std::size_t appendTailLine(std::vector<ArcVertex>& out, const TailAxes& axes, double preDelay,
                           double decay, double thickness) {
    if (!(decay > 0.0)) {
        return 0;
    }
    // Down 60 dB over `decay`; where the display ends, the line is cut.
    const double start = std::min(preDelay, axes.span);
    const double end = std::min(preDelay + decay, axes.span);
    const double level = TailAxes::kBottom * (end - preDelay) / decay;
    const std::array<StripPoint, 2> points{StripPoint{.x = axes.x(start), .y = axes.y(0.0)},
                                           StripPoint{.x = axes.x(end), .y = axes.y(level)}};
    return appendStrip(out, points.size(), [&](std::size_t i) { return points[i]; }, thickness);
}

} // namespace ghostnote::app
