// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/recording_stream.hpp>
#include <ghostnote/audio/recording_sync.hpp>
#include <ghostnote/audio/sequence.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <utility>
#include <vector>

namespace ghostnote::audio {

namespace {

constexpr double kReferenceA4Hz = 440.0;
constexpr std::size_t kMaxRelocationScanEntries = 1024;

double clampReferenceA4Hz(double referenceA4Hz) noexcept {
    if (std::isnan(referenceA4Hz)) {
        return kReferenceA4Hz;
    }
    return std::clamp(referenceA4Hz, kMinReferenceA4Hz, kMaxReferenceA4Hz);
}

double semitonesForReferenceA4Hz(double referenceA4Hz) noexcept {
    return 12.0 * std::log2(clampReferenceA4Hz(referenceA4Hz) / kReferenceA4Hz);
}

bool hasNonZeroHash(std::span<const std::uint8_t, 32> digest) noexcept {
    return std::ranges::any_of(digest, [](std::uint8_t byte) { return byte != 0; });
}

void normalizeSyncPointList(std::vector<RecordingSyncPoint>& points,
                            std::optional<std::size_t> maxMeasure) {
    std::erase_if(points, [&](const RecordingSyncPoint& point) {
        if (!std::isfinite(point.recordingSeconds) || point.recordingSeconds < 0.0) {
            return true;
        }
        return maxMeasure.has_value() && point.measure > *maxMeasure;
    });
    for (RecordingSyncPoint& point : points) {
        if (point.recordingSeconds == 0.0) {
            point.recordingSeconds = 0.0; // avoid -0.0
        }
    }
    std::ranges::stable_sort(points, {}, &RecordingSyncPoint::measure);

    std::size_t uniqueCount = 0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (uniqueCount > 0 && points[uniqueCount - 1].measure == points[i].measure) {
            points[uniqueCount - 1] = points[i]; // preserve latest entry on duplicate measure
        } else {
            points[uniqueCount++] = points[i];
        }
    }
    points.resize(uniqueCount);

    std::size_t monotonicCount = 0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (monotonicCount == 0 ||
            points[i].recordingSeconds > points[monotonicCount - 1].recordingSeconds) {
            points[monotonicCount++] = points[i];
        }
    }
    points.resize(monotonicCount);
}

// Computes written-measure boundary times W[0..song.measureCount()] at 100 %
// speed using the same gradual-tempo ramp and fermata-hold semantics as
// Sequence, independent of Speed Trainer practice speed.
std::vector<double> computeWrittenMeasureBoundaries(const core::Song& song) {
    const std::size_t measureCount = song.measureCount();
    std::vector<double> boundaries(measureCount + 1, 0.0);
    if (measureCount == 0) {
        return boundaries;
    }

    struct Change {
        std::size_t measure = 0;
        double offset = 0.0;
        double at = 0.0;
        double speed = 0.0;
        bool gradual = false;
        double slope = 0.0;
    };
    struct Segment {
        double offset = 0.0;
        double seconds = 0.0;
        double speed = 0.0;
        double slope = 0.0;
    };

    std::vector<Change> changes;
    std::vector<double> starts;
    std::vector<double> lengths;
    starts.reserve(measureCount);
    lengths.reserve(measureCount);

    core::Fraction position;
    for (std::size_t m = 0; m < measureCount; ++m) {
        const core::MeasureHeader& header = song.measureHeader(m);
        starts.push_back(position.toDouble());
        const core::Fraction length = header.timeSignature.measureLength();
        lengths.push_back(length.toDouble());
        for (const core::TempoChange& change : header.tempoChanges) {
            changes.push_back({.measure = m,
                               .offset = change.offset.toDouble(),
                               .at = (position + change.offset).toDouble(),
                               .speed = change.tempo.wholesPerSecond(),
                               .gradual = change.gradual});
        }
        position += length;
    }
    for (std::size_t c = 0; c < changes.size(); ++c) {
        Change& change = changes[c];
        if (change.gradual && c + 1 < changes.size() && changes[c + 1].at > change.at) {
            change.slope = (changes[c + 1].speed - change.speed) / (changes[c + 1].at - change.at);
        }
    }

    double current = song.startTempo().wholesPerSecond();
    double slope = 0.0;
    double from = 0.0;
    std::size_t changeIdx = 0;

    std::vector<Segment> segments;
    std::vector<Segment> written;
    std::vector<double> cuts;

    for (std::size_t m = 0; m < measureCount; ++m) {
        segments.clear();
        segments.push_back({.offset = 0.0,
                            .seconds = 0.0,
                            .speed = current + slope * (starts[m] - from),
                            .slope = slope});
        for (; changeIdx < changes.size() && changes[changeIdx].measure == m; ++changeIdx) {
            const Segment& before = segments.back();
            segments.push_back(
                {.offset = changes[changeIdx].offset,
                 .seconds =
                     before.seconds + core::rampSeconds(before.speed, before.slope,
                                                        changes[changeIdx].offset - before.offset),
                 .speed = changes[changeIdx].speed,
                 .slope = changes[changeIdx].slope});
            current = changes[changeIdx].speed;
            slope = changes[changeIdx].slope;
            from = changes[changeIdx].at;
        }

        if (const std::vector<core::FermataHold> holds = song.fermataHolds(m); !holds.empty()) {
            written = segments;
            cuts.clear();
            for (const Segment& seg : written) {
                cuts.push_back(seg.offset);
            }
            for (const core::FermataHold& held : holds) {
                cuts.push_back(held.start.toDouble());
                cuts.push_back(held.end.toDouble());
            }
            std::ranges::sort(cuts);
            cuts.erase(std::ranges::unique(cuts).begin(), cuts.end());
            segments.clear();

            std::size_t s = 0;
            std::size_t h = 0;
            for (const double cut : cuts) {
                while (s + 1 < written.size() && written[s + 1].offset <= cut) {
                    ++s;
                }
                while (h < holds.size() && holds[h].end.toDouble() <= cut) {
                    ++h;
                }
                const double stretch =
                    h < holds.size() && holds[h].start.toDouble() <= cut ? holds[h].stretch : 1.0;
                const Segment& at = written[s];
                Segment next{.offset = cut,
                             .seconds = 0.0,
                             .speed = (at.speed + at.slope * (cut - at.offset)) / stretch,
                             .slope = at.slope / stretch};
                if (!segments.empty()) {
                    const Segment& before = segments.back();
                    next.seconds = before.seconds + core::rampSeconds(before.speed, before.slope,
                                                                      cut - before.offset);
                }
                segments.push_back(next);
            }
        }

        const double measureLength = lengths[m];
        std::size_t s = 0;
        while (s + 1 < segments.size() && segments[s + 1].offset < measureLength) {
            ++s;
        }
        const Segment& tail = segments[s];
        const double duration =
            tail.seconds + core::rampSeconds(tail.speed, tail.slope, measureLength - tail.offset);
        boundaries[m + 1] = boundaries[m] + std::max(0.0, duration);
    }

    return boundaries;
}

double clampStretchRate(double rate) noexcept {
    if (std::isnan(rate)) {
        return kMinRecordingStretchRate;
    }
    return std::clamp(rate, kMinRecordingStretchRate, kMaxRecordingStretchRate);
}

bool isWithinRecordingDuration(double recordingSeconds, double recordingDurationSeconds) noexcept {
    if (!std::isfinite(recordingSeconds) || recordingSeconds < 0.0) {
        return false;
    }
    if (!std::isfinite(recordingDurationSeconds) || recordingDurationSeconds <= 0.0) {
        return true;
    }
    return recordingSeconds < recordingDurationSeconds;
}

bool isSupportedAudioExtension(const std::filesystem::path& path) {
    const std::u8string ext = path.extension().u8string();
    std::string lower;
    lower.reserve(ext.size());
    for (const char8_t ch : ext) {
        if (ch > u8'\x7f') {
            return false;
        }
        lower.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(ch))));
    }
    return lower == ".wav" || lower == ".flac" || lower == ".mp3" || lower == ".ogg" ||
           lower == ".opus";
}

std::optional<std::array<std::uint8_t, 32>> computeHash(const std::filesystem::path& path,
                                                        const RecordingHashFn& hashFn) {
    if (hashFn) {
        return hashFn(path);
    }
    auto digest = recordingFileSha256(path);
    if (!digest) {
        return std::nullopt;
    }
    return *digest;
}

bool matchesCandidate(const std::filesystem::path& candidate, bool hasExpected,
                      std::span<const std::uint8_t, 32> expectedSha256,
                      const RecordingHashFn& hashFn) {
    if (candidate.empty()) {
        return false;
    }
    std::error_code ec;
    if (!std::filesystem::is_regular_file(candidate, ec) || ec) {
        return false;
    }
    if (!hasExpected) {
        return true;
    }
    const auto actual = computeHash(candidate, hashFn);
    return actual.has_value() && std::ranges::equal(*actual, expectedSha256);
}

} // namespace

double RecordingSettings::clampedVolume() const noexcept {
    if (std::isnan(volume)) {
        return 0.0;
    }
    return std::clamp(volume, 0.0, 1.0);
}

double RecordingSettings::clampedReferenceA4Hz() const noexcept {
    return clampReferenceA4Hz(referenceA4Hz);
}

double RecordingSettings::tuningSemitones() const noexcept {
    return semitonesForReferenceA4Hz(referenceA4Hz);
}

bool RecordingSettings::hasSha256() const noexcept {
    return hasNonZeroHash(sha256);
}

bool RecordingSettings::isValid() const noexcept {
    if (!std::isfinite(volume) || volume < 0.0 || volume > 1.0) {
        return false;
    }
    if (!std::isfinite(referenceA4Hz) || referenceA4Hz < kMinReferenceA4Hz ||
        referenceA4Hz > kMaxReferenceA4Hz) {
        return false;
    }
    for (std::size_t i = 0; i < syncPoints.size(); ++i) {
        const RecordingSyncPoint& point = syncPoints[i];
        if (!std::isfinite(point.recordingSeconds) || point.recordingSeconds < 0.0) {
            return false;
        }
        if (i > 0) {
            const RecordingSyncPoint& prev = syncPoints[i - 1];
            if (point.measure <= prev.measure || point.recordingSeconds <= prev.recordingSeconds) {
                return false;
            }
        }
    }
    return true;
}

void RecordingSettings::normalizeSyncPoints() {
    normalizeSyncPointList(syncPoints, std::nullopt);
}

RecordingSyncMap::RecordingSyncMap(const core::Song& song, const Sequence& sequence,
                                   std::span<const RecordingSyncPoint> syncPoints,
                                   double referenceA4Hz)
    : pitchSemitones_(semitonesForReferenceA4Hz(referenceA4Hz)) {
    const std::size_t measureCount = song.measureCount();
    const std::vector<PlayedMeasure>& playedMeasures = sequence.measures();
    if (measureCount == 0 || playedMeasures.empty()) {
        return;
    }

    const std::vector<double> written = computeWrittenMeasureBoundaries(song);
    std::vector<RecordingSyncPoint> anchors(syncPoints.begin(), syncPoints.end());
    normalizeSyncPointList(anchors, measureCount);

    std::vector<double> recordingBoundaries(measureCount + 1, 0.0);
    std::vector<double> scaleOfMeasure(measureCount, 1.0);

    if (anchors.empty()) {
        recordingBoundaries = written;
    } else if (anchors.size() == 1) {
        const RecordingSyncPoint& anchor = anchors.front();
        const double anchorWritten = written[anchor.measure];
        for (std::size_t m = 0; m <= measureCount; ++m) {
            recordingBoundaries[m] = anchor.recordingSeconds + (written[m] - anchorWritten);
        }
    } else {
        const RecordingSyncPoint& first = anchors.front();
        for (std::size_t m = 0; m < first.measure; ++m) {
            recordingBoundaries[m] = first.recordingSeconds + (written[m] - written[first.measure]);
            scaleOfMeasure[m] = 1.0;
        }
        recordingBoundaries[first.measure] = first.recordingSeconds;

        for (std::size_t k = 0; k + 1 < anchors.size(); ++k) {
            const RecordingSyncPoint& a = anchors[k];
            const RecordingSyncPoint& b = anchors[k + 1];
            const double writtenSpan = written[b.measure] - written[a.measure];
            const double recSpan = b.recordingSeconds - a.recordingSeconds;
            const double localScale = writtenSpan > 0.0 ? (recSpan / writtenSpan) : 1.0;

            for (std::size_t m = a.measure; m < b.measure; ++m) {
                scaleOfMeasure[m] = localScale;
                recordingBoundaries[m + 1] =
                    a.recordingSeconds + (written[m + 1] - written[a.measure]) * localScale;
            }
            recordingBoundaries[b.measure] = b.recordingSeconds;
        }

        const RecordingSyncPoint& last = anchors.back();
        for (std::size_t m = last.measure; m < measureCount; ++m) {
            scaleOfMeasure[m] = 1.0;
            recordingBoundaries[m + 1] =
                last.recordingSeconds + (written[m + 1] - written[last.measure]);
        }
    }

    segments_.reserve(playedMeasures.size());
    for (const PlayedMeasure& pm : playedMeasures) {
        if (pm.measure >= measureCount) {
            continue;
        }
        const double seqDuration = pm.end - pm.start;
        const double writtenDuration = written[pm.measure + 1] - written[pm.measure];
        const double recDuration = writtenDuration * scaleOfMeasure[pm.measure];
        const double baseRate = seqDuration > 0.0 ? (recDuration / seqDuration) : 1.0;
        segments_.push_back(Segment{.seqStart = pm.start,
                                    .seqEnd = pm.end,
                                    .recStart = recordingBoundaries[pm.measure],
                                    .recDuration = recDuration,
                                    .baseRate = baseRate});
    }
    std::ranges::stable_sort(segments_, {}, &Segment::seqStart);
}

RecordingPosition RecordingSyncMap::at(double sequenceSeconds, double playbackSpeed,
                                       double recordingDurationSeconds) const noexcept {
    const double speedMul = std::isnan(playbackSpeed) ? 1.0 : playbackSpeed;
    if (segments_.empty() || !std::isfinite(sequenceSeconds)) {
        return RecordingPosition{.recordingSeconds = 0.0,
                                 .stretchRate = clampStretchRate(speedMul),
                                 .pitchSemitones = pitchSemitones_,
                                 .active = false};
    }

    const Segment& first = segments_.front();
    if (sequenceSeconds < first.seqStart) {
        const double recSeconds =
            first.recStart + (sequenceSeconds - first.seqStart) * first.baseRate;
        const double stretchRate = clampStretchRate(first.baseRate * speedMul);
        return RecordingPosition{
            .recordingSeconds = recSeconds,
            .stretchRate = stretchRate,
            .pitchSemitones = pitchSemitones_,
            .active = isWithinRecordingDuration(recSeconds, recordingDurationSeconds)};
    }

    const Segment& last = segments_.back();
    if (sequenceSeconds >= last.seqEnd) {
        const double stretchRate = clampStretchRate(last.baseRate * speedMul);
        return RecordingPosition{.recordingSeconds = last.recStart + last.recDuration,
                                 .stretchRate = stretchRate,
                                 .pitchSemitones = pitchSemitones_,
                                 .active = false};
    }

    const auto it = std::ranges::upper_bound(segments_, sequenceSeconds, {}, &Segment::seqStart);
    const std::size_t idx =
        it == segments_.begin() ? 0 : static_cast<std::size_t>(it - segments_.begin()) - 1;
    const Segment& seg = segments_[idx];
    const double seqDuration = seg.seqEnd - seg.seqStart;
    const double fraction =
        seqDuration > 0.0 ? std::clamp((sequenceSeconds - seg.seqStart) / seqDuration, 0.0, 1.0)
                          : 0.0;
    const double recSeconds = seg.recStart + fraction * seg.recDuration;
    const double stretchRate = clampStretchRate(seg.baseRate * speedMul);
    return RecordingPosition{.recordingSeconds = recSeconds,
                             .stretchRate = stretchRate,
                             .pitchSemitones = pitchSemitones_,
                             .active =
                                 isWithinRecordingDuration(recSeconds, recordingDurationSeconds)};
}

std::optional<double> RecordingSyncMap::sequenceSecondsFor(double recordingSeconds) const noexcept {
    if (!std::isfinite(recordingSeconds) || recordingSeconds < 0.0 || segments_.empty()) {
        return std::nullopt;
    }
    for (const Segment& seg : segments_) {
        if (seg.recDuration <= 0.0) {
            continue;
        }
        const double recEnd = seg.recStart + seg.recDuration;
        if (recordingSeconds >= seg.recStart && recordingSeconds <= recEnd) {
            const double seqDuration = seg.seqEnd - seg.seqStart;
            const double fraction =
                std::clamp((recordingSeconds - seg.recStart) / seg.recDuration, 0.0, 1.0);
            return seg.seqStart + fraction * seqDuration;
        }
    }
    return std::nullopt;
}

std::optional<std::filesystem::path> findRecordingFile(
    const std::filesystem::path& savedPath, std::span<const std::uint8_t, 32> expectedSha256,
    std::span<const std::filesystem::path> searchDirs, const RecordingHashFn& hashFn) {
    const bool hasExpected = hasNonZeroHash(expectedSha256);

    if (matchesCandidate(savedPath, hasExpected, expectedSha256, hashFn)) {
        return savedPath;
    }

    const std::filesystem::path filename = savedPath.filename();
    const bool usableFilename = !filename.empty() && filename != "." && filename != "..";
    if (usableFilename) {
        for (const std::filesystem::path& dir : searchDirs) {
            if (dir.empty()) {
                continue;
            }
            std::error_code ec;
            if (!std::filesystem::is_directory(dir, ec) || ec) {
                continue;
            }
            const std::filesystem::path candidate = dir / filename;
            if (matchesCandidate(candidate, hasExpected, expectedSha256, hashFn)) {
                return candidate;
            }
        }
    }

    if (!hasExpected) {
        return std::nullopt;
    }

    constexpr auto dirOptions = std::filesystem::directory_options::skip_permission_denied;
    for (const std::filesystem::path& dir : searchDirs) {
        if (dir.empty()) {
            continue;
        }
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec) || ec) {
            continue;
        }
        std::size_t scanned = 0;
        for (auto it = std::filesystem::directory_iterator(dir, dirOptions, ec);
             !ec && it != std::filesystem::directory_iterator() &&
             scanned < kMaxRelocationScanEntries;
             it.increment(ec)) {
            ++scanned;
            const std::filesystem::path& candidate = it->path();
            if (usableFilename && candidate.filename() == filename) {
                continue; // already checked and rejected in stage 2
            }
            if (!isSupportedAudioExtension(candidate)) {
                continue;
            }
            std::error_code fileEc;
            if (!it->is_regular_file(fileEc) || fileEc) {
                continue;
            }
            const auto actual = computeHash(candidate, hashFn);
            if (actual.has_value() && std::ranges::equal(*actual, expectedSha256)) {
                return candidate;
            }
        }
    }

    return std::nullopt;
}

std::optional<double> suggestSyncPointNear(std::span<const double> attacks, double recordingSeconds,
                                           double maxDistanceSeconds) noexcept {
    if (attacks.empty() || !std::isfinite(recordingSeconds) || !std::isfinite(maxDistanceSeconds) ||
        maxDistanceSeconds < 0.0) {
        return std::nullopt;
    }

    const auto it = std::ranges::lower_bound(attacks, recordingSeconds);
    std::optional<double> best;
    double bestDistance = maxDistanceSeconds;

    const auto consider = [&](double candidate) noexcept {
        if (!std::isfinite(candidate)) {
            return;
        }
        const double distance = std::abs(candidate - recordingSeconds);
        if (!best.has_value() ? (distance <= bestDistance) : (distance < bestDistance)) {
            best = candidate;
            bestDistance = distance;
        }
    };

    if (it != attacks.begin()) {
        consider(*std::prev(it));
    }
    if (it != attacks.end()) {
        consider(*it);
    }
    return best;
}

} // namespace ghostnote::audio
