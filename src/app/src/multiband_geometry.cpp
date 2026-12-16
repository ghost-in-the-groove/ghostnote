// SPDX-License-Identifier: AGPL-3.0-or-later
#include "multiband_geometry.hpp"

#include <algorithm>
#include <cstddef>
#include <span>
#include <vector>

namespace ghostnote::app {

namespace {

void rect(std::vector<ArcVertex>& out, double left, double top, double right, double bottom) {
    const auto put = [&out](double x, double y) {
        out.push_back({.x = static_cast<float>(x), .y = static_cast<float>(y), .alpha = 1.0f});
    };
    put(left, top);
    put(right, top);
    put(left, bottom);
    put(right, top);
    put(right, bottom);
    put(left, bottom);
}

} // namespace

std::size_t BandSpans::bandAt(double x) const noexcept {
    std::size_t band = 0;
    for (std::size_t b = 1; b < count; ++b) {
        if (x >= span[b].left) {
            band = b;
        }
    }
    return band;
}

BandSpans bandSpans(double lowCrossover, double highCrossover, std::size_t bands) noexcept {
    const EqAxes axes{.width = 1.0, .height = 1.0};
    const double low = std::clamp(axes.x(lowCrossover), 0.0, 1.0);
    BandSpans out;
    if (bands < 3) {
        out.count = 2;
        out.span[0] = {.left = 0.0, .right = low};
        out.span[1] = {.left = low, .right = 1.0};
        return out;
    }
    const double high = std::clamp(axes.x(highCrossover), low, 1.0);
    out.count = 3;
    out.span[0] = {.left = 0.0, .right = low};
    out.span[1] = {.left = low, .right = high};
    out.span[2] = {.left = high, .right = 1.0};
    return out;
}

std::size_t appendBandColumns(std::vector<ArcVertex>& out, const BandSpans& spans,
                              const EqAxes& axes, unsigned mask) {
    const std::size_t start = out.size();
    for (std::size_t b = 0; b < spans.count; ++b) {
        if ((mask & (1U << b)) != 0U) {
            rect(out, spans.span[b].left * axes.width, 0.0, spans.span[b].right * axes.width,
                 axes.height);
        }
    }
    return out.size() - start;
}

std::size_t appendBandGains(std::vector<ArcVertex>& out, const BandSpans& spans,
                            std::span<const double> gains, const EqAxes& axes, double thickness,
                            unsigned mask) {
    const std::size_t start = out.size();
    for (std::size_t b = 0; b < spans.count && b < gains.size(); ++b) {
        if ((mask & (1U << b)) != 0U) {
            const double y = axes.y(gains[b]);
            rect(out, spans.span[b].left * axes.width, y - (thickness / 2.0),
                 spans.span[b].right * axes.width, y + (thickness / 2.0));
        }
    }
    return out.size() - start;
}

std::size_t appendBandReductions(std::vector<ArcVertex>& out, const BandSpans& spans,
                                 std::span<const double> gains, std::span<const float> reductions,
                                 const EqAxes& axes) {
    const std::size_t start = out.size();
    const double perDb = axes.height / kBandReductionSpan;
    for (std::size_t b = 0; b < spans.count && b < gains.size() && b < reductions.size(); ++b) {
        const double taken = static_cast<double>(reductions[b]);
        if (taken <= 0.0) {
            continue;
        }
        const double top = std::clamp(axes.y(gains[b]), 0.0, axes.height);
        const double bottom = std::min(top + (taken * perDb), axes.height);
        if (bottom > top) {
            rect(out, spans.span[b].left * axes.width, top, spans.span[b].right * axes.width,
                 bottom);
        }
    }
    return out.size() - start;
}

std::size_t appendCrossoverLines(std::vector<ArcVertex>& out, const BandSpans& spans,
                                 const EqAxes& axes, double thickness) {
    const std::size_t start = out.size();
    for (std::size_t b = 0; b + 1 < spans.count; ++b) {
        const double x = spans.span[b].right * axes.width;
        rect(out, x - (thickness / 2.0), 0.0, x + (thickness / 2.0), axes.height);
    }
    return out.size() - start;
}

} // namespace ghostnote::app
