// SPDX-License-Identifier: AGPL-3.0-or-later
#include "recording_lane.hpp"

#include <ghostnote/audio/sequence.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numeric>
#include <ranges>
#include <span>
#include <utility>
#include <vector>

namespace ghostnote::app {

namespace {

constexpr double kMaxWaveColumns = 4096.0;
constexpr double kBoundaryEps = 1e-9;
constexpr double kBucketFloorEps = 1e-12;
constexpr double kSuggestedMatchEpsSeconds = 1e-6;

std::vector<audio::RecordingSyncPoint>
buildNormalizedAnchors(std::span<const audio::RecordingSyncPoint> syncPoints,
                       const RecordingLaneDrag* drag, std::size_t measureCount) {
    std::vector<audio::RecordingSyncPoint> anchors;
    anchors.reserve(syncPoints.size() + (drag != nullptr ? std::size_t{1} : std::size_t{0}));
    for (const audio::RecordingSyncPoint& point : syncPoints) {
        if (drag != nullptr && point.measure == drag->measure) {
            continue;
        }
        anchors.push_back(point);
    }
    if (drag != nullptr) {
        anchors.push_back(audio::RecordingSyncPoint{
            .measure = drag->measure,
            .recordingSeconds = drag->targetRecordingSeconds,
        });
    }

    std::erase_if(anchors, [measureCount](const audio::RecordingSyncPoint& point) {
        return !std::isfinite(point.recordingSeconds) || point.recordingSeconds < 0.0 ||
               point.measure > measureCount;
    });
    for (audio::RecordingSyncPoint& point : anchors) {
        if (point.recordingSeconds == 0.0) {
            point.recordingSeconds = 0.0;
        }
    }
    std::ranges::stable_sort(anchors, {}, &audio::RecordingSyncPoint::measure);

    std::size_t uniqueCount = 0;
    for (std::size_t i = 0; i < anchors.size(); ++i) {
        if (uniqueCount > 0 && anchors[uniqueCount - 1].measure == anchors[i].measure) {
            anchors[uniqueCount - 1] = anchors[i];
        } else {
            anchors[uniqueCount++] = anchors[i];
        }
    }
    anchors.resize(uniqueCount);

    std::size_t monotonicCount = 0;
    for (std::size_t i = 0; i < anchors.size(); ++i) {
        if (monotonicCount == 0 ||
            anchors[i].recordingSeconds > anchors[monotonicCount - 1].recordingSeconds) {
            anchors[monotonicCount++] = anchors[i];
        }
    }
    anchors.resize(monotonicCount);
    return anchors;
}

bool isMeasurePinned(std::span<const audio::RecordingSyncPoint> anchors,
                     std::size_t measure) noexcept {
    const auto it =
        std::ranges::lower_bound(anchors, measure, {}, &audio::RecordingSyncPoint::measure);
    return it != anchors.end() && it->measure == measure;
}

double recordingDurationFromPeaks(const audio::RecordingPeaks& peaks) noexcept {
    if (peaks.sampleRate == 0) {
        return 0.0;
    }
    if (peaks.totalFrames > 0) {
        return static_cast<double>(peaks.totalFrames) / static_cast<double>(peaks.sampleRate);
    }
    if (!peaks.buckets.empty() && peaks.framesPerBucket > 0) {
        return (static_cast<double>(peaks.buckets.size()) *
                static_cast<double>(peaks.framesPerBucket)) /
               static_cast<double>(peaks.sampleRate);
    }
    return 0.0;
}

bool hasContiguousMeasures(const audio::Sequence& sequence, std::size_t playedCount,
                           std::size_t idx, std::size_t idxNext) noexcept {
    if (idx >= playedCount || idxNext > playedCount) {
        return false;
    }
    const std::size_t stop = std::min(idxNext, playedCount - 1);
    for (std::size_t m = idx; m < stop; ++m) {
        if (sequence.jumpAfter(m).has_value()) {
            return false;
        }
    }
    return true;
}

void appendAttacksInSegment(std::span<const double> attackSeconds, const TimeWindow& window,
                            double speed, double recordingDurationSeconds,
                            const RecordingLaneDrag* drag, double segSeqStart, double segSeqEnd,
                            double segRecStart, double segRecEnd, bool includeEnd,
                            std::vector<RecordingAttackTick>& out) {
    const double segSeqDuration = segSeqEnd - segSeqStart;
    const double segRecDuration = segRecEnd - segRecStart;
    if (!(segSeqDuration > 0.0) || !(segRecDuration > 0.0)) {
        return;
    }
    const double searchStart = std::max(0.0, segRecStart);
    auto it = std::ranges::lower_bound(attackSeconds, searchStart);
    for (; it != attackSeconds.end(); ++it) {
        const double recSec = *it;
        if (!std::isfinite(recSec) || recSec < 0.0) {
            continue;
        }
        if (includeEnd ? (recSec > segRecEnd) : (recSec >= segRecEnd)) {
            break;
        }
        if (recordingDurationSeconds > 0.0 && recSec >= recordingDurationSeconds) {
            break;
        }
        const double seqSec =
            segSeqStart + (((recSec - segRecStart) / segRecDuration) * segSeqDuration);
        const double tickX = window.x(seqSec * speed);
        if (tickX < -kBoundaryEps || tickX >= window.width) {
            continue;
        }
        const double clampedX = tickX < 0.0 ? 0.0 : tickX;
        const bool isSuggested =
            drag != nullptr && drag->snappedAttackSeconds.has_value() &&
            std::isfinite(*drag->snappedAttackSeconds) &&
            std::abs(recSec - *drag->snappedAttackSeconds) <= kSuggestedMatchEpsSeconds;
        out.push_back(RecordingAttackTick{
            .recordingSeconds = recSec,
            .x = clampedX,
            .suggested = isSuggested,
        });
    }
}

void appendWaveformColumns(const audio::Sequence& sequence, const audio::RecordingPeaks& peaks,
                           const audio::RecordingSyncMap& syncMap, const TimeWindow& window,
                           double speed, double height, double centerY,
                           double recordingDurationSeconds, std::vector<RecordingWaveColumn>& out) {
    if (peaks.buckets.empty() || peaks.sampleRate == 0 || peaks.framesPerBucket == 0) {
        return;
    }
    const std::span<const audio::PlayedMeasure> played = sequence.measures();
    const double bucketsPerSecond =
        static_cast<double>(peaks.sampleRate) / static_cast<double>(peaks.framesPerBucket);
    const auto lastBucket = static_cast<std::ptrdiff_t>(peaks.buckets.size() - 1U);
    const double step =
        window.width > kMaxWaveColumns ? std::ceil(window.width / kMaxWaveColumns) : 1.0;
    const auto columnCount = static_cast<std::size_t>(std::ceil(window.width / step));
    out.reserve(columnCount);

    const bool hasUsableHeight = height > 2.0 * kRecordingLanePad;
    const double halfSpan = hasUsableHeight ? (centerY - kRecordingLanePad) : 0.0;

    for (std::size_t col = 0; col < columnCount; ++col) {
        const double px = static_cast<double>(col) * step;
        const double seqSec = window.seconds(px) / speed;
        const audio::RecordingPosition pos = syncMap.at(seqSec, 1.0, recordingDurationSeconds);
        if (!pos.active) {
            continue;
        }

        const double nextPx = std::min(window.width, px + step);
        const double seqSecNext = window.seconds(nextPx) / speed;
        const audio::RecordingPosition posNext =
            syncMap.at(seqSecNext, 1.0, recordingDurationSeconds);

        const std::size_t idx = sequence.playedMeasureAt(seqSec);
        const std::size_t idxNext = sequence.playedMeasureAt(seqSecNext);
        const bool contiguous = hasContiguousMeasures(sequence, played.size(), idx, idxNext);

        double recEnd = pos.recordingSeconds;
        if (contiguous && posNext.recordingSeconds >= pos.recordingSeconds) {
            recEnd = posNext.recordingSeconds;
        } else {
            const double spanSeq = std::max(0.0, seqSecNext - seqSec);
            recEnd = pos.recordingSeconds + (spanSeq * pos.stretchRate);
        }
        if (recordingDurationSeconds > 0.0) {
            recEnd = std::min(recEnd, recordingDurationSeconds);
        }
        recEnd = std::max(pos.recordingSeconds, recEnd);

        const auto b0 = std::clamp<std::ptrdiff_t>(
            static_cast<std::ptrdiff_t>(
                std::floor((pos.recordingSeconds * bucketsPerSecond) + kBucketFloorEps)),
            0, lastBucket);
        const auto b1 = std::clamp<std::ptrdiff_t>(
            static_cast<std::ptrdiff_t>(std::floor((recEnd * bucketsPerSecond) - kBoundaryEps)), b0,
            lastBucket);

        std::int8_t minLow = 127;
        std::int8_t maxHigh = -127;
        for (std::ptrdiff_t b = b0; b <= b1; ++b) {
            const audio::PeakPair& bucket = peaks.buckets[static_cast<std::size_t>(b)];
            minLow = std::min(minLow, bucket.low);
            maxHigh = std::max(maxHigh, bucket.high);
        }

        double minPeak = std::clamp(static_cast<double>(minLow) / 127.0, -1.0, 1.0);
        double maxPeak = std::clamp(static_cast<double>(maxHigh) / 127.0, -1.0, 1.0);
        if (minPeak > maxPeak) {
            std::swap(minPeak, maxPeak);
        }

        auto topY = static_cast<float>(centerY);
        auto bottomY = static_cast<float>(centerY);
        if (hasUsableHeight) {
            topY = static_cast<float>(centerY - (maxPeak * halfSpan));
            bottomY = std::max(topY, static_cast<float>(centerY - (minPeak * halfSpan)));
        }

        out.push_back(RecordingWaveColumn{
            .x = static_cast<float>(px),
            .topY = topY,
            .bottomY = bottomY,
        });
    }
}

void appendMarkersAndAttacks(const core::Song& song, const audio::Sequence& sequence,
                             const audio::RecordingSyncMap& syncMap,
                             std::span<const audio::RecordingSyncPoint> anchors,
                             std::span<const double> attackSeconds, const TimeWindow& window,
                             double speed, double recordingDurationSeconds,
                             const RecordingLaneDrag* drag, RecordingLaneGeometry& geometry) {
    const std::span<const audio::PlayedMeasure> played = sequence.measures();
    const double from = window.start / speed;
    const double to = window.end() / speed;
    const auto firstIt = std::ranges::partition_point(
        played, [from](const audio::PlayedMeasure& m) { return m.end <= from; });
    const auto lastIt =
        std::ranges::partition_point(std::ranges::subrange(firstIt, played.end()),
                                     [to](const audio::PlayedMeasure& m) { return m.start < to; });
    const auto firstIdx = static_cast<std::size_t>(firstIt - played.begin());
    const auto lastIdx = static_cast<std::size_t>(lastIt - played.begin());

    if (!attackSeconds.empty() && firstIdx == 0 && from < played.front().start) {
        const double preSeqStart = from;
        const double preSeqEnd = played.front().start;
        const double preRecStart = syncMap.at(preSeqStart, 1.0, 0.0).recordingSeconds;
        const double preRecEnd = syncMap.at(preSeqEnd, 1.0, 0.0).recordingSeconds;
        if (preRecEnd > preRecStart) {
            appendAttacksInSegment(attackSeconds, window, speed, recordingDurationSeconds, drag,
                                   preSeqStart, preSeqEnd, preRecStart, preRecEnd, false,
                                   geometry.attacks);
        }
    }

    for (std::size_t pass = firstIdx; pass < lastIdx; ++pass) {
        const audio::PlayedMeasure& pm = played[pass];
        if (pm.measure >= song.measureCount()) {
            continue;
        }
        const double startRec = syncMap.at(pm.start, 1.0, 0.0).recordingSeconds;
        const double markerX = window.x(pm.start * speed);
        if (markerX >= -kBoundaryEps && markerX < window.width) {
            geometry.markers.push_back(RecordingSyncMarker{
                .measure = pm.measure,
                .pass = pass,
                .sequenceSeconds = pm.start,
                .recordingSeconds = startRec,
                .x = markerX < 0.0 ? 0.0 : markerX,
                .pinned = isMeasurePinned(anchors, pm.measure),
            });
        }

        if (!attackSeconds.empty() && pm.end > pm.start) {
            const double midSeq = std::midpoint(pm.start, pm.end);
            const double midRec = syncMap.at(midSeq, 1.0, 0.0).recordingSeconds;
            const double recDuration = 2.0 * (midRec - startRec);
            const double endRec = startRec + recDuration;
            bool seamlessNext = false;
            if (pass + 1 < played.size() && !sequence.jumpAfter(pass).has_value()) {
                const double nextRecStart =
                    syncMap.at(played[pass + 1].start, 1.0, 0.0).recordingSeconds;
                seamlessNext = std::abs(nextRecStart - endRec) <= kBoundaryEps;
            }
            appendAttacksInSegment(attackSeconds, window, speed, recordingDurationSeconds, drag,
                                   pm.start, pm.end, startRec, endRec, !seamlessNext,
                                   geometry.attacks);
        }
    }

    if (lastIdx == played.size() && isMeasurePinned(anchors, song.measureCount())) {
        const double endSeq = played.back().end;
        const double endX = window.x(endSeq * speed);
        if (endX >= -kBoundaryEps && endX <= window.width + kBoundaryEps) {
            geometry.markers.push_back(RecordingSyncMarker{
                .measure = song.measureCount(),
                .pass = played.size(),
                .sequenceSeconds = endSeq,
                .recordingSeconds = anchors.back().recordingSeconds,
                .x = std::clamp(endX, 0.0, window.width),
                .pinned = true,
            });
        }
    }
}

} // namespace

RecordingLaneGeometry recordingLaneGeometry(const core::Song& song, const audio::Sequence& sequence,
                                            const audio::RecordingPeaks& peaks,
                                            std::span<const audio::RecordingSyncPoint> syncPoints,
                                            std::span<const double> attackSeconds,
                                            const TimeWindow& window, double height,
                                            double referenceA4Hz, const RecordingLaneDrag* drag) {
    RecordingLaneGeometry geometry;
    if (!std::isfinite(height) || !(height > 0.0)) {
        return geometry;
    }
    geometry.centerY = height * 0.5;

    const std::span<const audio::PlayedMeasure> played = sequence.measures();
    if (played.empty() || song.measureCount() == 0 || !std::isfinite(window.width) ||
        !(window.width > 0.0) || !std::isfinite(window.pixelsPerSecond) ||
        !(window.pixelsPerSecond > 0.0) || !std::isfinite(window.start)) {
        return geometry;
    }

    const double speed =
        (sequence.speed() > 0.0 && std::isfinite(sequence.speed())) ? sequence.speed() : 1.0;
    const std::vector<audio::RecordingSyncPoint> anchors =
        buildNormalizedAnchors(syncPoints, drag, song.measureCount());
    const audio::RecordingSyncMap syncMap(song, sequence, anchors, referenceA4Hz);
    if (syncMap.segmentCount() == 0) {
        return geometry;
    }

    const double recordingDurationSeconds = recordingDurationFromPeaks(peaks);
    appendWaveformColumns(sequence, peaks, syncMap, window, speed, height, geometry.centerY,
                          recordingDurationSeconds, geometry.columns);
    appendMarkersAndAttacks(song, sequence, syncMap, anchors, attackSeconds, window, speed,
                            recordingDurationSeconds, drag, geometry);
    return geometry;
}

std::optional<std::size_t> hitRecordingSyncMarker(const RecordingLaneGeometry& geometry, double x,
                                                  double y, double radiusPx) noexcept {
    if (geometry.markers.empty() || !std::isfinite(x) || !std::isfinite(y) ||
        !std::isfinite(radiusPx) || radiusPx < 0.0) {
        return std::nullopt;
    }

    std::optional<std::size_t> best;
    double bestDist = std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < geometry.markers.size(); ++i) {
        const RecordingSyncMarker& marker = geometry.markers[i];
        if (!std::isfinite(marker.x)) {
            continue;
        }
        const double dist = std::abs(marker.x - x);
        if (dist <= radiusPx &&
            (!best.has_value() || dist < bestDist ||
             (dist == bestDist && marker.pinned && !geometry.markers[*best].pinned))) {
            best = i;
            bestDist = dist;
        }
    }
    return best;
}

std::optional<double>
snapRecordingTargetSeconds(const audio::Sequence& sequence, const audio::RecordingSyncMap& syncMap,
                           std::span<const double> attackSeconds, const TimeWindow& window,
                           double dragRecordingSeconds, double snapRadiusPx) noexcept {
    if (attackSeconds.empty() || sequence.measures().empty() || syncMap.segmentCount() == 0 ||
        !std::isfinite(dragRecordingSeconds) || !std::isfinite(snapRadiusPx) ||
        snapRadiusPx < 0.0 || !std::isfinite(window.pixelsPerSecond) ||
        !(window.pixelsPerSecond > 0.0)) {
        return std::nullopt;
    }

    const double speed =
        (sequence.speed() > 0.0 && std::isfinite(sequence.speed())) ? sequence.speed() : 1.0;
    const double invSpeed = 1.0 / speed;

    double localStretchRate = 1.0;
    if (const std::optional<double> seqSec = syncMap.sequenceSecondsFor(dragRecordingSeconds);
        seqSec.has_value()) {
        localStretchRate = syncMap.at(*seqSec, invSpeed).stretchRate;
    } else {
        const auto firstPos = syncMap.at(sequence.measures().front().start, invSpeed);
        if (dragRecordingSeconds <= firstPos.recordingSeconds) {
            localStretchRate = firstPos.stretchRate;
        } else {
            localStretchRate = syncMap.at(sequence.measures().back().start, invSpeed).stretchRate;
        }
    }

    const double maxDeltaSeconds = (snapRadiusPx / window.pixelsPerSecond) * localStretchRate;
    return audio::suggestSyncPointNear(attackSeconds, dragRecordingSeconds, maxDeltaSeconds);
}

double computeDraggedSyncSeconds(double anchorOriginalSeqSeconds, double anchorOriginalRecSeconds,
                                 double pointerSeqSeconds, double localStretchRate) noexcept {
    if (!std::isfinite(anchorOriginalRecSeconds)) {
        return 0.0;
    }
    if (!std::isfinite(anchorOriginalSeqSeconds) || !std::isfinite(pointerSeqSeconds) ||
        !std::isfinite(localStretchRate)) {
        const double clamped = std::max(0.0, anchorOriginalRecSeconds);
        return clamped == 0.0 ? 0.0 : clamped;
    }
    const double rate = std::max(0.0, localStretchRate);
    const double shifted =
        anchorOriginalRecSeconds + (pointerSeqSeconds - anchorOriginalSeqSeconds) * rate;
    const double clamped = std::max(0.0, shifted);
    return clamped == 0.0 ? 0.0 : clamped;
}

} // namespace ghostnote::app
