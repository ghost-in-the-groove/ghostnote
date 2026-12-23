// SPDX-License-Identifier: AGPL-3.0-or-later
#include "delay_geometry.hpp"

#include "decibel_scale.hpp"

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

double snapTo(double at, double ratio) {
    const double r = ratio > 0.0 ? ratio : 1.0;
    return (std::floor(at * r) + 0.5) / r;
}

// Whether a repeat shows: it is heard and comes within the display.
bool shows(const core::DelayRepeat& repeat, const RepeatAxes& axes) {
    return std::isfinite(repeat.levelDb) && repeat.seconds <= axes.span * (1.0 + 1e-9);
}

} // namespace

double RepeatAxes::beatsFor(double last, double seconds, double beat) noexcept {
    if (!(beat > 0.0)) {
        return kLeastBeats;
    }
    const double needed = std::max(last, 2.0 * seconds) * 1.08;
    return std::clamp(std::ceil(needed / beat), kLeastBeats, kMostBeats);
}

double RepeatAxes::yShare(double decibels) noexcept {
    return 1.0 - DecibelScale::share(decibels);
}

double RepeatAxes::bar() const noexcept {
    // A third of the room a beat has, or less when the repeats come close.
    return std::clamp(x(beat) / 3.0, 2.0, kMostBar);
}

std::size_t appendRepeatGrid(std::vector<ArcVertex>& out, const RepeatAxes& axes, double ratio) {
    const std::size_t start = out.size();
    const double edge = 1.0 / (ratio > 0.0 ? ratio : 1.0);
    for (const double level : RepeatAxes::kGridDb) {
        const double y = snapTo(std::clamp(axes.y(level), 0.0, axes.height - edge), ratio);
        put(out, 0.0, y, level == DecibelScale::kBottom ? 1.0f : 0.5f);
        put(out, axes.width, y, level == DecibelScale::kBottom ? 1.0f : 0.5f);
    }
    if (!(axes.beat > 0.0) || !(axes.span > 0.0)) {
        return out.size() - start;
    }
    const bool fine = axes.sixteenths();
    const double step = fine ? axes.beat / 4.0 : axes.beat;
    // The count is held to the span's: never more lines than beats shown.
    const auto lines = static_cast<std::size_t>(std::floor((axes.span / step) + 1e-9));
    for (std::size_t i = 0; i <= lines; ++i) {
        const double x = snapTo(
            std::clamp(axes.x(static_cast<double>(i) * step), 0.0, axes.width - edge), ratio);
        const bool onBeat = !fine || i % 4 == 0;
        put(out, x, 0.0, onBeat ? 0.6f : 0.25f);
        put(out, x, axes.height, onBeat ? 0.6f : 0.25f);
    }
    return out.size() - start;
}

std::size_t appendRepeatBars(std::vector<ArcVertex>& out,
                             std::span<const core::DelayRepeat> repeats, const RepeatAxes& axes,
                             bool right) {
    const std::size_t start = out.size();
    const double half = axes.bar() / 2.0;
    for (const core::DelayRepeat& repeat : repeats) {
        if (repeat.right != right || !shows(repeat, axes)) {
            continue;
        }
        const double centre = axes.x(repeat.seconds);
        const double left = std::max(0.0, centre - half);
        const double edge = std::min(axes.width, centre + half);
        const double top = axes.y(repeat.levelDb);
        put(out, left, top, 1.0f);
        put(out, left, axes.height, 1.0f);
        put(out, edge, top, 1.0f);
        put(out, edge, top, 1.0f);
        put(out, left, axes.height, 1.0f);
        put(out, edge, axes.height, 1.0f);
    }
    return out.size() - start;
}

std::size_t appendRepeatTicks(std::vector<ArcVertex>& out,
                              std::span<const core::DelayRepeat> repeats, const RepeatAxes& axes,
                              bool highs) {
    const std::size_t start = out.size();
    const double half = axes.bar() / 2.0 + 2.0;
    for (const core::DelayRepeat& repeat : repeats) {
        const double level = highs ? repeat.highsDb : repeat.lowsDb;
        if (!shows(repeat, axes) || !std::isfinite(level) ||
            std::abs(level - repeat.levelDb) < 0.25) {
            continue;
        }
        const double centre = axes.x(repeat.seconds);
        const double y = axes.y(level);
        put(out, centre - half, y - 1.0, 1.0f);
        put(out, centre - half, y + 1.0, 1.0f);
        put(out, centre + half, y - 1.0, 1.0f);
        put(out, centre + half, y - 1.0, 1.0f);
        put(out, centre - half, y + 1.0, 1.0f);
        put(out, centre + half, y + 1.0, 1.0f);
    }
    return out.size() - start;
}

} // namespace ghostnote::app
