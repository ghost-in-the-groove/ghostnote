// SPDX-License-Identifier: AGPL-3.0-or-later
#include "compressor_geometry.hpp"

#include "decibel_scale.hpp"
#include "strip_geometry.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

using Levels = core::CompressorLevels;

void put(std::vector<ArcVertex>& out, double x, double y, float alpha) {
    out.push_back({.x = static_cast<float>(x), .y = static_cast<float>(y), .alpha = alpha});
}

// A line's place snapped to the middle of a device pixel, so that it is one
// pixel sharp.
double snapTo(double at, double ratio) {
    const double r = ratio > 0.0 ? ratio : 1.0;
    return (std::floor(at * r) + 0.5) / r;
}

// A series' value at the newest sample's edge: where sample `i` of `n` stands.
double xOf(std::size_t i, std::size_t n, double width) {
    const auto last = static_cast<double>(LevelHistory::kSamples - 1);
    return width * (static_cast<double>(LevelHistory::kSamples - n + i)) / last;
}

double levelY(float decibels, double height) {
    const double share =
        std::isfinite(decibels) ? DecibelScale::share(static_cast<double>(decibels)) : 0.0;
    return height * (1.0 - share);
}

double reductionY(float reduction, double height) {
    const double share =
        std::clamp(static_cast<double>(reduction) / LevelHistory::kReductionRange, 0.0, 1.0);
    return height * 0.5 * share;
}

float valueOf(const LevelSample& sample, LevelSeries series) {
    switch (series) {
    case LevelSeries::Input:
        return sample.input;
    case LevelSeries::Output:
        return sample.output;
    case LevelSeries::Reduction:
        return sample.reduction;
    }
    return 0.0f;
}

double yOfSample(const LevelSample& sample, LevelSeries series, double height) {
    return series == LevelSeries::Reduction ? reductionY(sample.reduction, height)
                                            : levelY(valueOf(sample, series), height);
}

} // namespace

double CompressorAxes::x(double inputDb) const noexcept {
    return width * (inputDb - Levels::kLowest) / (Levels::kHighest - Levels::kLowest);
}

double CompressorAxes::inputAt(double at) const noexcept {
    const double share = width > 0.0 ? std::clamp(at / width, 0.0, 1.0) : 0.0;
    return Levels::kLowest + (share * (Levels::kHighest - Levels::kLowest));
}

double CompressorAxes::y(double outputDb) const noexcept {
    return height * (top - outputDb) / (top - kBottom);
}

double CompressorAxes::outputAt(double at) const noexcept {
    if (height <= 0.0) {
        return kBottom;
    }
    return std::clamp(top - (at / height * (top - kBottom)), kBottom, top);
}

double CompressorAxes::topFor(double highest) noexcept {
    for (const double top : kTops) {
        if (highest <= top) {
            return top;
        }
    }
    return kTops.back();
}

std::vector<double> compressorGridLevels(double top) {
    std::vector<double> out;
    for (double level = -48.0; level <= top + 1e-9; level += 12.0) {
        out.push_back(level);
    }
    return out;
}

std::size_t appendCompressorGrid(std::vector<ArcVertex>& out, const CompressorAxes& axes,
                                 double ratio) {
    const std::size_t start = out.size();
    const double r = ratio > 0.0 ? ratio : 1.0;
    const double edge = 1.0 / r;
    for (const double level : compressorGridLevels(0.0)) {
        const double x = snapTo(std::clamp(axes.x(level), 0.0, axes.width - edge), ratio);
        const float alpha = level == 0.0 ? 1.0f : 0.5f;
        put(out, x, 0.0, alpha);
        put(out, x, axes.height, alpha);
    }
    for (const double level : compressorGridLevels(axes.top)) {
        const double y = snapTo(std::clamp(axes.y(level), 0.0, axes.height - edge), ratio);
        const float alpha = level == 0.0 ? 1.0f : 0.5f;
        put(out, 0.0, y, alpha);
        put(out, axes.width, y, alpha);
    }
    // Where the level out is the level in: the curve of no compression.
    put(out, axes.x(Levels::kLowest), axes.y(Levels::kLowest), 0.5f);
    put(out, axes.x(std::min(Levels::kHighest, axes.top)),
        axes.y(std::min(Levels::kHighest, axes.top)), 0.5f);
    return out.size() - start;
}

std::size_t appendTransferCurve(std::vector<ArcVertex>& out, std::span<const float> output,
                                const CompressorAxes& axes, double thickness) {
    return appendStrip(
        out, output.size(),
        [&](std::size_t i) {
            return StripPoint{
                .x = axes.x(Levels::at(i)),
                .y = std::clamp(axes.y(static_cast<double>(output[i])), -4.0, axes.height + 4.0)};
        },
        thickness);
}

std::size_t appendDisc(std::vector<ArcVertex>& out, double x, double y, double radius) {
    const std::size_t start = out.size();
    const double step = 2.0 * std::numbers::pi / static_cast<double>(kDiscSegments);
    for (std::size_t i = 0; i < kDiscSegments; ++i) {
        const double a = static_cast<double>(i) * step;
        const double b = a + step;
        const auto inner = [&](double angle) {
            return std::pair{x + (radius * std::cos(angle)), y + (radius * std::sin(angle))};
        };
        const auto outer = [&](double angle) {
            return std::pair{x + ((radius + 1.0) * std::cos(angle)),
                             y + ((radius + 1.0) * std::sin(angle))};
        };
        const auto [ax, ay] = inner(a);
        const auto [bx, by] = inner(b);
        const auto [cx, cy] = outer(a);
        const auto [dx, dy] = outer(b);
        // The inside, then the feather's two triangles.
        put(out, x, y, 1.0f);
        put(out, ax, ay, 1.0f);
        put(out, bx, by, 1.0f);
        put(out, ax, ay, 1.0f);
        put(out, cx, cy, 0.0f);
        put(out, bx, by, 1.0f);
        put(out, bx, by, 1.0f);
        put(out, cx, cy, 0.0f);
        put(out, dx, dy, 0.0f);
    }
    return out.size() - start;
}

std::size_t appendLevelGuides(std::vector<ArcVertex>& out, const CompressorAxes& axes, double x,
                              double y) {
    const std::size_t start = out.size();
    put(out, x, y, 0.6f);
    put(out, x, axes.height, 0.6f);
    put(out, x, y, 0.6f);
    put(out, 0.0, y, 0.6f);
    return out.size() - start;
}

void LevelHistory::push(const LevelSample& sample) noexcept {
    samples_[head_] = sample;
    head_ = (head_ + 1) % kSamples;
    size_ = std::min(size_ + 1, kSamples);
}

void LevelHistory::clear() noexcept {
    head_ = 0;
    size_ = 0;
}

const LevelSample& LevelHistory::at(std::size_t i) const noexcept {
    return samples_[(head_ + kSamples - size_ + i) % kSamples];
}

LevelHistory exampleHistory(const core::GainCurve& curve, double attackMs, double releaseMs,
                            double makeup, double mix) noexcept {
    struct Note {
        double at;    // s
        double level; // dB
    };
    constexpr std::array<Note, 4> kNotes{
        {{0.03, -6.0}, {0.45, -20.0}, {0.75, -12.0}, {1.05, -4.0}}};
    constexpr double kStep = 1.5 / static_cast<double>(LevelHistory::kSamples); // s
    constexpr double kDecay = 62.0;                                             // dB a second
    constexpr double kRise = 0.008; // s, from kRiseDb under its level
    constexpr double kRiseDb = 30.0;
    const auto share = [](double ms) {
        return 1.0 - std::exp(-kStep / std::max(0.0004, ms / 1000.0));
    };
    const auto gain = [](double decibels) {
        return std::pow(10.0, decibels / 20.0);
    };
    const double coming = share(attackMs);
    const double going = share(releaseMs);
    LevelHistory history;
    double off = 0.0;
    for (std::size_t i = 0; i < LevelHistory::kSamples; ++i) {
        const double now = static_cast<double>(i) * kStep;
        double in = -120.0;
        for (const Note& note : kNotes) {
            if (const double since = now - note.at; since >= 0.0) {
                in = std::max(in, note.level - (kDecay * since) -
                                      (kRiseDb * std::max(0.0, 1.0 - (since / kRise))));
            }
        }
        const double wanted = curve.reduction(in);
        off += (wanted - off) * (wanted > off ? coming : going);
        double out = in - off + makeup;
        if (mix < 1.0) {
            out = 20.0 * std::log10((mix * gain(out)) + ((1.0 - mix) * gain(in)));
        }
        history.push({.input = static_cast<float>(in),
                      .output = static_cast<float>(out),
                      .reduction = static_cast<float>(off)});
    }
    return history;
}

std::size_t appendHistoryArea(std::vector<ArcVertex>& out, const LevelHistory& history,
                              LevelSeries series, double width, double height) {
    const std::size_t n = history.size();
    const double from = series == LevelSeries::Reduction ? 0.0 : height;
    for (std::size_t i = 0; i < n; ++i) {
        const double x = xOf(i, n, width);
        put(out, x, yOfSample(history.at(i), series, height), 1.0f);
        put(out, x, from, 1.0f);
    }
    return 2 * n;
}

std::size_t appendHistoryLine(std::vector<ArcVertex>& out, const LevelHistory& history,
                              LevelSeries series, double width, double height, double thickness) {
    const std::size_t n = history.size();
    return appendStrip(
        out, n,
        [&](std::size_t i) {
            return StripPoint{.x = xOf(i, n, width), .y = yOfSample(history.at(i), series, height)};
        },
        thickness);
}

std::size_t appendLevelLine(std::vector<ArcVertex>& out, double decibels, double width,
                            double height, double ratio) {
    if (!std::isfinite(decibels) || decibels > DecibelScale::kTop ||
        decibels < DecibelScale::kBottom) {
        return 0;
    }
    const double y = snapTo(std::clamp(height * (1.0 - DecibelScale::share(decibels)), 0.0,
                                       std::max(0.0, height - (1.0 / ratio))),
                            ratio);
    put(out, 0.0, y, 1.0f);
    put(out, width, y, 1.0f);
    return 2;
}

} // namespace ghostnote::app
