// SPDX-License-Identifier: AGPL-3.0-or-later
// One decibel scale for every display and meter of the effects (ADR-0413).
#include "decibel_scale.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

namespace ghostnote::app {

namespace {

constexpr auto kTicks = std::to_array<DecibelTick>({
    {.decibels = 6.0, .labelled = true},
    {.decibels = 3.0, .labelled = false},
    {.decibels = 0.0, .labelled = true},
    {.decibels = -3.0, .labelled = false},
    {.decibels = -6.0, .labelled = true},
    {.decibels = -9.0, .labelled = false},
    {.decibels = -12.0, .labelled = true},
    {.decibels = -15.0, .labelled = false},
    {.decibels = -18.0, .labelled = true},
    {.decibels = -21.0, .labelled = false},
    {.decibels = -24.0, .labelled = true},
    {.decibels = -30.0, .labelled = true},
    {.decibels = -36.0, .labelled = true},
    {.decibels = -48.0, .labelled = true},
    {.decibels = -60.0, .labelled = true},
});
static_assert(kTicks.front().decibels == DecibelScale::kTop);
static_assert(kTicks.back().decibels == DecibelScale::kBottom);

// `x` on the middle of the device pixel it falls in, at `ratio`, so that a
// line one pixel wide is sharp.
float onPixel(double x, double ratio) {
    return static_cast<float>((std::floor(x * ratio) + 0.5) / ratio);
}

} // namespace

std::span<const DecibelTick> DecibelScale::ticks() noexcept {
    return kTicks;
}

double DecibelScale::share(double decibels) noexcept {
    if (std::isnan(decibels)) {
        return 0.0;
    }
    return std::clamp((decibels - kBottom) / (kTop - kBottom), 0.0, 1.0);
}

double DecibelScale::decibelsAt(double share) noexcept {
    const double clamped = std::isnan(share) ? 0.0 : std::clamp(share, 0.0, 1.0);
    return kBottom + (clamped * (kTop - kBottom));
}

QString DecibelScale::label(double decibels) {
    const auto whole = static_cast<long long>(std::llround(decibels));
    return whole > 0 ? QStringLiteral("+%1").arg(whole) : QString::number(whole);
}

std::vector<float> DecibelScale::tickLines(double length, double across, bool vertical,
                                           double ratio) {
    std::vector<float> lines;
    if (!(length >= 2.0) || !(across > 0.0) || !(ratio > 0.0)) {
        return lines;
    }
    lines.reserve(kTicks.size() * 4);
    // The first and last ticks inside the ends, half a pixel in.
    const double usable = length - 1.0;
    for (const DecibelTick& tick : kTicks) {
        const double along = vertical ? 1.0 - share(tick.decibels) : share(tick.decibels);
        const float at = onPixel(along * usable, ratio);
        const auto reach = static_cast<float>(tick.labelled ? across : across / 2.0);
        if (vertical) {
            lines.insert(lines.end(), {0.0f, at, reach, at});
        } else {
            lines.insert(lines.end(), {at, 0.0f, at, reach});
        }
    }
    return lines;
}

} // namespace ghostnote::app
