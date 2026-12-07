// SPDX-License-Identifier: AGPL-3.0-or-later
#include "mix_lane.hpp"

#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/mix_changes.hpp>
#include <ghostnote/core/signature.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <ranges>
#include <span>
#include <vector>

namespace ghostnote::app {

namespace {

constexpr double kSnapStepMinPixels = 24.0;
constexpr std::int64_t kMinSnapDenominator = 16;

struct ResolvedChange {
    core::Fraction offset{};
    double value = 0.0;
    bool gradual = false;
};

struct BoundaryChange {
    double x = 0.0;
    double value = 0.0;
    bool gradual = false;
};

// Collects the effective changes of `parameter` in written measure `measure`
// in offset order into `out`, applying `drag` if present without copying the song.
void changesInMeasure(std::span<const core::MixChange> trackChanges, std::size_t measure,
                      core::MixParameter parameter, const MixLaneDrag* drag,
                      std::vector<ResolvedChange>& out) {
    out.clear();
    for (const core::MixChange& change : core::changesIn(trackChanges, measure)) {
        if (change.parameter != parameter) {
            continue;
        }
        if (drag != nullptr) {
            if (drag->moving && measure == drag->fromMeasure && change.offset == drag->fromOffset) {
                continue;
            }
            if (measure == drag->toMeasure && change.offset == drag->toOffset) {
                continue;
            }
        }
        out.push_back({.offset = change.offset, .value = change.value, .gradual = change.gradual});
    }
    if (drag != nullptr && measure == drag->toMeasure) {
        const auto pos = std::ranges::lower_bound(out, drag->toOffset, {}, &ResolvedChange::offset);
        out.insert(pos, {.offset = drag->toOffset, .value = drag->value, .gradual = drag->gradual});
    }
}

double changeX(const TimeWindow& window, double speed, const audio::PlayedMeasure& played,
               const core::Fraction& offset, const core::Fraction& measureLength) {
    const double share =
        measureLength > core::Fraction{} ? (offset / measureLength).toDouble() : 0.0;
    const double seqSeconds = played.start + (played.end - played.start) * share;
    return window.x(seqSeconds * speed);
}

double interpolate(double x0, double v0, double x1, double v1, double x) noexcept {
    if (!(x1 > x0)) {
        return v1;
    }
    return v0 + (v1 - v0) * ((x - x0) / (x1 - x0));
}

} // namespace

double mixLaneY(core::MixParameter parameter, double value, double height) noexcept {
    if (!(height > 2.0 * kMixLanePad)) {
        return height * 0.5;
    }
    const double usable = height - 2.0 * kMixLanePad;
    if (parameter == core::MixParameter::Volume) {
        const double clamped = std::clamp(value, 0.0, 1.0);
        return kMixLanePad + (1.0 - clamped) * usable;
    }
    if (parameter == core::MixParameter::Pan) {
        const double clamped = std::clamp(value, -1.0, 1.0);
        return kMixLanePad + ((1.0 + clamped) * 0.5) * usable;
    }
    return height * 0.5;
}

double mixLaneValue(core::MixParameter parameter, double y, double height) noexcept {
    if (!(height > 2.0 * kMixLanePad)) {
        return parameter == core::MixParameter::Volume ? 0.5 : 0.0;
    }
    const double usable = height - 2.0 * kMixLanePad;
    const double share = std::clamp((y - kMixLanePad) / usable, 0.0, 1.0);
    if (parameter == core::MixParameter::Volume) {
        return 1.0 - share;
    }
    if (parameter == core::MixParameter::Pan) {
        return share * 2.0 - 1.0;
    }
    return 0.0;
}

std::optional<MixLanePlace> mixLanePlaceAt(const audio::Sequence& sequence, const core::Song& song,
                                           const TimeWindow& window, double x) {
    const std::span<const audio::PlayedMeasure> played = sequence.measures();
    if (played.empty() || song.measureCount() == 0 || !(window.pixelsPerSecond > 0.0) ||
        !std::isfinite(x) || x < 0.0) {
        return std::nullopt;
    }
    const double speed = sequence.speed();
    const double seqSeconds = window.seconds(x) / speed;
    if (seqSeconds < 0.0) {
        return std::nullopt;
    }
    const std::size_t idx = sequence.playedMeasureAt(seqSeconds);
    if (idx >= played.size()) {
        return std::nullopt;
    }
    const audio::PlayedMeasure& measure = played[idx];
    if (measure.measure >= song.measureCount()) {
        return std::nullopt;
    }
    const core::TimeSignature& sig = song.measureHeader(measure.measure).timeSignature;
    const core::Fraction measureLength = sig.measureLength();
    if (!(measureLength > core::Fraction{})) {
        return MixLanePlace{.measure = measure.measure, .offset = {}};
    }
    core::Fraction step = sig.pulseLength();
    const core::Fraction minStep(1, kMinSnapDenominator);
    const double measurePixels = (measure.end - measure.start) * speed * window.pixelsPerSecond;
    double stepPixels = measurePixels * (step / measureLength).toDouble();
    while (step / core::Fraction(2) >= minStep && stepPixels * 0.5 >= kSnapStepMinPixels) {
        step /= core::Fraction(2);
        stepPixels *= 0.5;
    }
    const double length = measure.end - measure.start;
    const double share =
        length > 0.0 ? std::clamp((seqSeconds - measure.start) / length, 0.0, 1.0) : 0.0;
    const core::Fraction ratio = measureLength / step;
    std::int64_t maxIndex = ratio.numerator() / ratio.denominator();
    if (core::Fraction(maxIndex) * step >= measureLength && maxIndex > 0) {
        --maxIndex;
    }
    const auto snapped =
        std::clamp<std::int64_t>(std::llround(share * ratio.toDouble()), 0, maxIndex);
    return MixLanePlace{.measure = measure.measure, .offset = core::Fraction(snapped) * step};
}

MixLaneGeometry mixLaneGeometry(const audio::Sequence& sequence, const core::Song& song,
                                std::size_t track, core::MixParameter parameter,
                                const TimeWindow& window, double height, const MixLaneDrag* drag) {
    MixLaneGeometry geometry;
    const std::span<const audio::PlayedMeasure> played = sequence.measures();
    if (played.empty() || track >= song.trackCount() || parameter == core::MixParameter::Program ||
        !(window.width > 0.0) || !(window.pixelsPerSecond > 0.0) || !(height > 0.0)) {
        return geometry;
    }
    const double speed = sequence.speed();
    const double leftX = std::max(0.0, window.x(played.front().start * speed));
    const double rightX = std::min(window.width, window.x(played.back().end * speed));
    if (!(rightX > leftX)) {
        return geometry;
    }

    const core::Track& of = song.track(track);
    const std::span<const core::MixChange> trackChanges = of.mixChanges();
    const double initialValue = core::startValue(of, parameter);
    if (trackChanges.empty() && drag == nullptr) {
        const double y = mixLaneY(parameter, initialValue, height);
        geometry.line.emplace_back(leftX, y);
        geometry.line.emplace_back(rightX, y);
        return geometry;
    }

    const double from = window.start / speed;
    const double to = window.end() / speed;
    const auto firstIt = std::ranges::partition_point(
        played, [from](const audio::PlayedMeasure& m) { return m.end <= from; });
    const auto lastIt =
        std::ranges::partition_point(std::ranges::subrange(firstIt, played.end()),
                                     [to](const audio::PlayedMeasure& m) { return m.start < to; });
    const auto firstIdx = static_cast<std::size_t>(firstIt - played.begin());
    const auto lastIdx = static_cast<std::size_t>(lastIt - played.begin());

    std::vector<ResolvedChange> scratch;
    // Scan backwards for the single incoming change before `leftX`.
    BoundaryChange incoming{.x = leftX, .value = initialValue, .gradual = false};
    if (firstIdx < played.size()) {
        for (std::size_t pass = firstIdx + 1; pass > 0; --pass) {
            const std::size_t idx = pass - 1;
            const audio::PlayedMeasure& pm = played[idx];
            const core::Fraction measureLength =
                song.measureHeader(pm.measure).timeSignature.measureLength();
            changesInMeasure(trackChanges, pm.measure, parameter, drag, scratch);
            bool found = false;
            for (auto it = scratch.rbegin(); it != scratch.rend(); ++it) {
                const double x = changeX(window, speed, pm, it->offset, measureLength);
                if (idx == firstIdx && x >= leftX) {
                    continue;
                }
                incoming = {.x = x, .value = it->value, .gradual = it->gradual};
                found = true;
                break;
            }
            if (found) {
                break;
            }
        }
    }

    // Collect visible points across [firstIdx, lastIdx), plus the first point past `rightX` if
    // encountered in the last visible measure.
    std::optional<BoundaryChange> outgoing;
    for (std::size_t pass = firstIdx; pass < lastIdx; ++pass) {
        const audio::PlayedMeasure& pm = played[pass];
        const core::Fraction measureLength =
            song.measureHeader(pm.measure).timeSignature.measureLength();
        changesInMeasure(trackChanges, pm.measure, parameter, drag, scratch);
        for (const ResolvedChange& change : scratch) {
            const double x = changeX(window, speed, pm, change.offset, measureLength);
            if (x < leftX) {
                continue;
            }
            if (x > rightX) {
                if (!outgoing) {
                    outgoing = {.x = x, .value = change.value, .gradual = change.gradual};
                }
                break;
            }
            geometry.points.push_back(
                {.measure = pm.measure,
                 .offset = change.offset,
                 .pass = pass,
                 .value = change.value,
                 .gradual = change.gradual,
                 .pos = QPointF(x, mixLaneY(parameter, change.value, height))});
        }
        if (outgoing) {
            break;
        }
    }

    // If the last active state is gradual and no outgoing point was found yet, scan forwards for
    // the single outgoing target.
    const bool tailGradual =
        geometry.points.empty() ? incoming.gradual : geometry.points.back().gradual;
    if (tailGradual && !outgoing) {
        for (std::size_t pass = lastIdx; pass < played.size(); ++pass) {
            const audio::PlayedMeasure& pm = played[pass];
            changesInMeasure(trackChanges, pm.measure, parameter, drag, scratch);
            if (!scratch.empty()) {
                const core::Fraction measureLength =
                    song.measureHeader(pm.measure).timeSignature.measureLength();
                const ResolvedChange& change = scratch.front();
                outgoing = {.x = changeX(window, speed, pm, change.offset, measureLength),
                            .value = change.value,
                            .gradual = change.gradual};
                break;
            }
        }
    }

    const auto yOf = [parameter, height](double value) {
        return mixLaneY(parameter, value, height);
    };

    // Start of the clipped line at `leftX`.
    if (incoming.gradual) {
        if (!geometry.points.empty()) {
            const MixLanePoint& first = geometry.points.front();
            const double startVal =
                interpolate(incoming.x, incoming.value, first.pos.x(), first.value, leftX);
            geometry.line.emplace_back(leftX, yOf(startVal));
        } else if (outgoing) {
            const double startVal =
                interpolate(incoming.x, incoming.value, outgoing->x, outgoing->value, leftX);
            geometry.line.emplace_back(leftX, yOf(startVal));
        } else {
            geometry.line.emplace_back(leftX, yOf(incoming.value));
        }
    } else {
        geometry.line.emplace_back(leftX, yOf(incoming.value));
    }

    double prevX = incoming.x;
    double prevValue = incoming.value;
    bool prevGradual = incoming.gradual;
    for (const MixLanePoint& point : geometry.points) {
        if (!prevGradual) {
            const QPointF held(point.pos.x(), yOf(prevValue));
            if (held != geometry.line.back()) {
                geometry.line.push_back(held);
            }
        }
        if (point.pos != geometry.line.back()) {
            geometry.line.push_back(point.pos);
        }
        prevX = point.pos.x();
        prevValue = point.value;
        prevGradual = point.gradual;
    }

    // End of the clipped line at `rightX`.
    if (prevGradual && outgoing && outgoing->x > prevX) {
        const double endVal = interpolate(prevX, prevValue, outgoing->x, outgoing->value, rightX);
        const QPointF endPoint(rightX, yOf(endVal));
        if (endPoint != geometry.line.back()) {
            geometry.line.push_back(endPoint);
        }
    } else {
        const QPointF endPoint(rightX, yOf(prevValue));
        if (endPoint != geometry.line.back()) {
            geometry.line.push_back(endPoint);
        }
    }

    return geometry;
}

std::optional<std::size_t> hitMixLanePoint(const MixLaneGeometry& geometry, double x, double y,
                                           double radius) noexcept {
    if (!std::isfinite(x) || !std::isfinite(y) || !(radius >= 0.0)) {
        return std::nullopt;
    }
    const double maxDistSq = radius * radius;
    double bestDistSq = std::numeric_limits<double>::infinity();
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < geometry.points.size(); ++i) {
        const double dx = geometry.points[i].pos.x() - x;
        const double dy = geometry.points[i].pos.y() - y;
        const double distSq = dx * dx + dy * dy;
        if (distSq <= maxDistSq && distSq < bestDistSq) {
            bestDistSq = distSq;
            best = i;
        }
    }
    return best;
}

} // namespace ghostnote::app
