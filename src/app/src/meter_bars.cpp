// SPDX-License-Identifier: AGPL-3.0-or-later
#include "meter_bars.hpp"

#include "decibel_scale.hpp"

#include <algorithm>
#include <cmath>

namespace ghostnote::app {

namespace {

// `x` on the nearest edge of a device pixel at `ratio`, so that a bar's edges
// are sharp.
float edge(double x, double ratio) {
    return static_cast<float>(std::round(x * ratio) / ratio);
}

} // namespace

void MeterShapes::add(float left, float top, float right, float bottom, MeterInk ink) noexcept {
    if (right <= left || bottom <= top || count >= kMost) {
        return;
    }
    rects[count++] =
        MeterRect{.left = left, .top = top, .right = right, .bottom = bottom, .ink = ink};
}

double MeterBars::fall(double shown, double reading, double seconds) noexcept {
    const double heard = std::isnan(reading) ? LevelValues::kNothing : reading;
    const double next = std::max(heard, shown - (kFall * std::max(seconds, 0.0)));
    return next > DecibelScale::kBottom ? next : LevelValues::kNothing;
}

MeterShapes MeterBars::level(const LevelValues& values, double width, double height, double ratio,
                             bool correlation) noexcept {
    MeterShapes shapes;
    if (width < 4.0 || height < 4.0 || !(ratio > 0.0)) {
        return shapes;
    }
    const bool withCorrelation = correlation && height - kCorrelation - kCorrelationGap >= 4.0;
    const double bars = withCorrelation ? height - kCorrelation - kCorrelationGap : height;
    const float bottom = edge(bars, ratio);
    const double column = (width - kGap) / 2.0;
    const float levelLeft = 0.0f;
    const float levelRight = edge(column, ratio);
    const float loudLeft = edge(column + kGap, ratio);
    const float loudRight = edge(width, ratio);
    const auto at = [bars, ratio](double decibels) {
        return edge((1.0 - DecibelScale::share(decibels)) * bars, ratio);
    };
    const float zero = at(0.0);
    // A bar from the bottom up to `decibels`, hot over 0 dBFS.
    const auto bar = [&shapes, &at, bottom, zero](float left, float right, double decibels,
                                                  MeterInk ink) {
        if (DecibelScale::share(decibels) <= 0.0) {
            return;
        }
        const float top = at(decibels);
        if (decibels <= 0.0) {
            shapes.add(left, top, right, bottom, ink);
            return;
        }
        shapes.add(left, zero, right, bottom, ink);
        shapes.add(left, top, right, zero, MeterInk::Hot);
    };

    shapes.add(levelLeft, 0.0f, levelRight, bottom, MeterInk::Track);
    shapes.add(loudLeft, 0.0f, loudRight, bottom, MeterInk::Track);
    bar(levelLeft, levelRight, values.peak, MeterInk::Level);
    if (DecibelScale::share(values.truePeakHeld) > 0.0) {
        const auto thickness = static_cast<float>(2.0 / ratio);
        const float top = std::clamp(at(values.truePeakHeld), 0.0f, bottom - thickness);
        shapes.add(levelLeft, top, levelRight, top + thickness,
                   values.truePeakHeld > 0.0 ? MeterInk::Hot : MeterInk::Hold);
    }
    bar(loudLeft, loudRight, values.momentary, MeterInk::Loudness);

    if (withCorrelation) {
        const float top = edge(height - kCorrelation, ratio);
        const float under = edge(height, ratio);
        const float middle = edge(width / 2.0, ratio);
        const double correlation01 = std::isnan(values.correlation)
                                         ? 0.5
                                         : (std::clamp(values.correlation, -1.0, 1.0) + 1.0) / 2.0;
        const float x = edge(correlation01 * width, ratio);
        shapes.add(0.0f, top, loudRight, under, MeterInk::Track);
        if (x > middle) {
            shapes.add(middle, top, x, under, MeterInk::Level);
        } else {
            shapes.add(x, top, middle, under, MeterInk::Hot);
        }
        shapes.add(middle, top, middle + static_cast<float>(1.0 / ratio), under, MeterInk::Hold);
    }
    return shapes;
}

MeterShapes MeterBars::reduction(std::span<const float> bands, double width, double height,
                                 double ratio) noexcept {
    MeterShapes shapes;
    const std::size_t rows = std::min(bands.size(), MeterShapes::kMost / 2);
    if (rows == 0 || width < 2.0 || height < 2.0 || !(ratio > 0.0)) {
        return shapes;
    }
    const double between = 1.0 / ratio;
    const double row =
        (height - (static_cast<double>(rows - 1) * between)) / static_cast<double>(rows);
    const float zero = edge(DecibelScale::share(0.0) * width, ratio);
    for (std::size_t b = 0; b < rows; ++b) {
        const double from = static_cast<double>(b) * (row + between);
        const float top = edge(from, ratio);
        const float bottom = std::max(edge(from + row, ratio), top + static_cast<float>(between));
        shapes.add(0.0f, top, edge(width, ratio), bottom, MeterInk::Track);
        const float taken = std::isnan(bands[b]) ? 0.0f : bands[b];
        if (taken > 0.0f) {
            const float left =
                edge(DecibelScale::share(-static_cast<double>(taken)) * width, ratio);
            shapes.add(left, top, zero, bottom, MeterInk::Reduction);
        }
    }
    return shapes;
}

MeterShapes MeterBars::reductionLine(std::span<const float> bands, double width, double height,
                                     double ratio) noexcept {
    MeterShapes shapes;
    if (width < 2.0 || height <= 0.0 || !(ratio > 0.0)) {
        return shapes;
    }
    float deepest = 0.0f;
    for (const float taken : bands) {
        deepest = std::isnan(taken) ? deepest : std::max(deepest, taken);
    }
    const double share = std::min(1.0, static_cast<double>(deepest) / kReductionLine);
    const float right = edge(width, ratio);
    const float left = edge(width * (1.0 - share), ratio);
    if (left < right) {
        shapes.add(left, 0.0f, right, edge(height, ratio), MeterInk::Reduction);
    }
    return shapes;
}

void ChannelPeak::take(double sample, double seconds) noexcept {
    level = MeterBars::fall(level, sample, seconds);
    held = std::max(held, sample);
}

void ChannelPeak::append(MeterShapes& bars, double width, double top, double bottom, double ratio,
                         double inset) const noexcept {
    if (width < 2 || bottom <= top + 2 * inset || ratio <= 0) {
        return;
    }
    const auto x = [width, ratio](double db) {
        return edge(width * DecibelScale::share(db), ratio);
    };
    const float y = edge(top + inset, ratio);
    const float end = edge(bottom - inset, ratio);
    const float right = edge(width, ratio);
    const float fill = x(level);
    bars.add(0, y, right, end, MeterInk::Track);
    bars.add(0, y, std::min(fill, x(-6)), end, MeterInk::Level);
    bars.add(x(-6), y, std::min(fill, x(0)), end, MeterInk::Loudness);
    bars.add(x(0), y, fill, end, MeterInk::Hot);
    if (held > DecibelScale::kBottom) {
        const float thickness = edge(2, ratio);
        const float at = std::min(x(held), right - thickness);
        bars.add(at, edge(top, ratio), at + thickness, edge(bottom, ratio), MeterInk::Hold);
    }
}

} // namespace ghostnote::app
