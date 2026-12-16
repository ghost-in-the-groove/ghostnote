// SPDX-License-Identifier: AGPL-3.0-or-later
#include "transient_geometry.hpp"

#include "compressor_geometry.hpp"
#include "decibel_scale.hpp"
#include "strip_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace ghostnote::app {

namespace {

void put(std::vector<ArcVertex>& out, double x, double y, float alpha) {
    out.push_back({.x = static_cast<float>(x), .y = static_cast<float>(y), .alpha = alpha});
}

// A line's place snapped to the middle of a device pixel.
double snapTo(double at, double ratio) {
    const double r = ratio > 0.0 ? ratio : 1.0;
    return (std::floor(at * r) + 0.5) / r;
}

double xOf(std::size_t i, std::size_t n, double width) {
    const auto last = static_cast<double>(FollowerHistory::kSamples - 1);
    return width * (static_cast<double>(FollowerHistory::kSamples - n + i)) / last;
}

double levelY(float decibels, double levelHeight) {
    const double share =
        std::isfinite(decibels) ? DecibelScale::share(static_cast<double>(decibels)) : 0.0;
    return levelHeight * (1.0 - share);
}

float valueOf(const FollowerSample& sample, FollowerSeries series) {
    switch (series) {
    case FollowerSeries::Peak:
        return sample.peak;
    case FollowerSeries::Fast:
        return sample.fast;
    case FollowerSeries::Slow:
        return sample.slow;
    }
    return -120.0f;
}

} // namespace

void FollowerHistory::push(const FollowerSample& sample) noexcept {
    samples_[head_] = sample;
    head_ = (head_ + 1) % kSamples;
    size_ = std::min(size_ + 1, kSamples);
}

void FollowerHistory::clear() noexcept {
    head_ = 0;
    size_ = 0;
}

const FollowerSample& FollowerHistory::at(std::size_t i) const noexcept {
    return samples_[(head_ + kSamples - size_ + i) % kSamples];
}

double FollowerLayout::gainY(double decibels) const noexcept {
    const double share = std::clamp(decibels / kGainRange, -1.0, 1.0);
    return gainTop() + (gainHeight() * 0.5 * (1.0 - share));
}

std::size_t appendFollowerGrid(std::vector<ArcVertex>& out, double width, double height,
                               double ratio) {
    const std::size_t start = out.size();
    const FollowerLayout layout{.height = height};
    const double edge = 1.0 / (ratio > 0.0 ? ratio : 1.0);
    for (const double level : compressorGridLevels(0.0)) {
        const double y =
            snapTo(std::clamp(layout.levelHeight() * (1.0 - DecibelScale::share(level)), 0.0,
                              layout.levelHeight() - edge),
                   ratio);
        const float alpha = level == 0.0 ? 1.0f : 0.5f;
        put(out, 0.0, y, alpha);
        put(out, width, y, alpha);
    }
    for (const double gain : {-12.0, 0.0, 12.0}) {
        const double y = snapTo(std::clamp(layout.gainY(gain), 0.0, height - edge), ratio);
        const float alpha = gain == 0.0 ? 1.0f : 0.5f;
        put(out, 0.0, y, alpha);
        put(out, width, y, alpha);
    }
    return out.size() - start;
}

std::size_t appendPeakArea(std::vector<ArcVertex>& out, const FollowerHistory& history,
                           double width, double height) {
    const FollowerLayout layout{.height = height};
    const std::size_t n = history.size();
    for (std::size_t i = 0; i < n; ++i) {
        const double x = xOf(i, n, width);
        put(out, x, levelY(history.at(i).peak, layout.levelHeight()), 1.0f);
        put(out, x, layout.levelHeight(), 1.0f);
    }
    return 2 * n;
}

std::size_t appendFollowerLine(std::vector<ArcVertex>& out, const FollowerHistory& history,
                               FollowerSeries series, double width, double height,
                               double thickness) {
    const FollowerLayout layout{.height = height};
    const std::size_t n = history.size();
    return appendStrip(
        out, n,
        [&](std::size_t i) {
            return StripPoint{.x = xOf(i, n, width),
                              .y = levelY(valueOf(history.at(i), series), layout.levelHeight())};
        },
        thickness);
}

std::size_t appendActingArea(std::vector<ArcVertex>& out, const FollowerHistory& history,
                             bool attack, double width, double height) {
    const FollowerLayout layout{.height = height};
    const std::size_t n = history.size();
    for (std::size_t i = 0; i < n; ++i) {
        const FollowerSample& s = history.at(i);
        const double x = xOf(i, n, width);
        const double fast = levelY(s.fast, layout.levelHeight());
        const double slow = levelY(s.slow, layout.levelHeight());
        // The followers' own levels apart, in dB.
        const double apart = static_cast<double>(s.fast) - static_cast<double>(s.slow);
        const bool acts = attack ? apart > core::kTransientDeadDb : -apart > core::kTransientDeadDb;
        put(out, x, fast, 1.0f);
        put(out, x, acts ? slow : fast, 1.0f);
    }
    return 2 * n;
}

std::size_t appendGainArea(std::vector<ArcVertex>& out, const FollowerHistory& history,
                           double width, double height) {
    const FollowerLayout layout{.height = height};
    const std::size_t n = history.size();
    for (std::size_t i = 0; i < n; ++i) {
        const double x = xOf(i, n, width);
        put(out, x, layout.gainY(static_cast<double>(history.at(i).gain)), 1.0f);
        put(out, x, layout.gainY(0.0), 1.0f);
    }
    return 2 * n;
}

double ResponseAxes::x(double differenceDb) const noexcept {
    return width * (differenceDb + kRange) / (2.0 * kRange);
}

double ResponseAxes::y(double gainDb) const noexcept {
    return height * (kGainRange - gainDb) / (2.0 * kGainRange);
}

std::size_t appendResponseGrid(std::vector<ArcVertex>& out, const ResponseAxes& axes,
                               double ratio) {
    const std::size_t start = out.size();
    const double edge = 1.0 / (ratio > 0.0 ? ratio : 1.0);
    for (const double gain : {-12.0, 0.0, 12.0}) {
        const double y = snapTo(std::clamp(axes.y(gain), 0.0, axes.height - edge), ratio);
        const float alpha = gain == 0.0 ? 1.0f : 0.5f;
        put(out, 0.0, y, alpha);
        put(out, axes.width, y, alpha);
    }
    for (const double difference : {-core::kTransientDeadDb, 0.0, core::kTransientDeadDb}) {
        const double x = snapTo(std::clamp(axes.x(difference), 0.0, axes.width - edge), ratio);
        const float alpha = difference == 0.0 ? 1.0f : 0.5f;
        put(out, x, 0.0, alpha);
        put(out, x, axes.height, alpha);
    }
    return out.size() - start;
}

double responseDifference(std::size_t i) noexcept {
    return -ResponseAxes::kRange + (2.0 * ResponseAxes::kRange * static_cast<double>(i) /
                                    static_cast<double>(kResponsePoints - 1));
}

std::size_t appendResponseCurve(std::vector<ArcVertex>& out, double attackDb, double sustainDb,
                                const ResponseAxes& axes, double thickness) {
    return appendStrip(
        out, kResponsePoints,
        [&](std::size_t i) {
            const double difference = responseDifference(i);
            return StripPoint{.x = axes.x(difference),
                              .y = axes.y(core::transientGainDb(difference, attackDb, sustainDb))};
        },
        thickness);
}

} // namespace ghostnote::app
