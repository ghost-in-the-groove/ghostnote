// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/audio/recording_stream.hpp>
#include <ghostnote/audio/recording_sync.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo.hpp>
#include <ghostnote/core/tempo_map.hpp>
#include <ghostnote/files/file_name.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <utility>
#include <vector>

namespace ghostnote::audio {

namespace {

constexpr double kReferenceA4Hz = core::kDefaultRecordingReferenceA4Hz;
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

bool validPosition(double position) noexcept {
    return position >= 0.0 && position < 1.0;
}

bool earlierPoint(const RecordingSyncPoint& left, const RecordingSyncPoint& right) noexcept {
    return std::tie(left.measure, left.position) < std::tie(right.measure, right.position);
}

void normalizeSyncPointList(std::vector<RecordingSyncPoint>& points,
                            std::optional<std::size_t> maxMeasure) {
    std::erase_if(points, [&](const RecordingSyncPoint& point) {
        if (!validPosition(point.position) || !std::isfinite(point.recordingSeconds) ||
            point.recordingSeconds < 0.0) {
            return true;
        }
        return maxMeasure && (point.measure > *maxMeasure ||
                              (point.measure == *maxMeasure && point.position > 0.0));
    });
    for (RecordingSyncPoint& point : points) {
        if (point.recordingSeconds == 0.0) {
            point.recordingSeconds = 0.0; // avoid -0.0
        }
    }
    std::ranges::stable_sort(points, earlierPoint);

    std::size_t uniqueCount = 0;
    for (std::size_t i = 0; i < points.size(); ++i) {
        if (uniqueCount > 0 && !earlierPoint(points[uniqueCount - 1], points[i])) {
            points[uniqueCount - 1] = points[i]; // preserve latest entry at the same position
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

bool isUsableFilename(const std::filesystem::path& filename) {
    return !filename.empty() && filename != "." && filename != "..";
}

std::optional<std::filesystem::path>
findFilenameInSearchDirs(const std::filesystem::path& filename, bool hasExpected,
                         std::span<const std::uint8_t, 32> expectedSha256,
                         std::span<const std::filesystem::path> searchDirs,
                         const RecordingHashFn& hashFn) {
    if (!isUsableFilename(filename)) {
        return std::nullopt;
    }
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
    return std::nullopt;
}

} // namespace

double RecordingSettings::clampedVolume() const noexcept {
    if (!std::isfinite(volume)) {
        return core::kMinRecordingVolume;
    }
    return std::clamp(volume, core::kMinRecordingVolume, core::kMaxRecordingVolume);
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
    if (!std::isfinite(volume) || volume < core::kMinRecordingVolume ||
        volume > core::kMaxRecordingVolume) {
        return false;
    }
    if (!std::isfinite(referenceA4Hz) || referenceA4Hz < core::kMinRecordingReferenceA4Hz ||
        referenceA4Hz > core::kMaxRecordingReferenceA4Hz) {
        return false;
    }
    for (std::size_t i = 0; i < syncPoints.size(); ++i) {
        const RecordingSyncPoint& point = syncPoints[i];
        if (!validPosition(point.position) || !std::isfinite(point.recordingSeconds) ||
            point.recordingSeconds < 0.0) {
            return false;
        }
        if (i > 0) {
            const RecordingSyncPoint& prev = syncPoints[i - 1];
            if (!earlierPoint(prev, point) || point.recordingSeconds <= prev.recordingSeconds) {
                return false;
            }
        }
    }
    return true;
}

void RecordingSettings::normalizeSyncPoints() {
    normalizeSyncPointList(syncPoints, std::nullopt);
}

RecordingSyncMap::RecordingSyncMap(const core::Song& song,
                                   std::span<const RecordingSyncPoint> syncPoints,
                                   double referenceA4Hz)
    : pitchSemitones_(semitonesForReferenceA4Hz(referenceA4Hz)) {
    const std::size_t measureCount = song.measureCount();
    const std::vector<std::size_t> order = song.playOrder();
    if (measureCount == 0 || order.empty()) {
        return;
    }

    // At the written tempo: the speed is applied when the map is asked.
    const core::TempoMap tempo(song);
    const std::vector<double> written = tempo.measureStarts(song);
    std::vector<RecordingSyncPoint> anchors(syncPoints.begin(), syncPoints.end());
    normalizeSyncPointList(anchors, measureCount);

    if (std::ranges::any_of(anchors, [](const auto& point) { return point.position > 0.0; })) {
        // Keep the slopes on either side of an intra-measure anchor. Project
        // the same pieces each time a written measure is played.
        struct TimedAnchor {
            double score;
            double recording;
        };
        std::vector<TimedAnchor> timed;
        timed.reserve(anchors.size());
        for (const RecordingSyncPoint& point : anchors) {
            double at = written[point.measure];
            if (point.position > 0.0) {
                const auto& time = song.measureHeader(point.measure).timeSignature;
                at += tempo.secondsInto(point.measure,
                                        time.measureLength().toDouble() * point.position);
            }
            if (timed.empty() || timed.back().score < at) {
                timed.push_back({.score = at, .recording = point.recordingSeconds});
            }
        }
        segments_.reserve(order.size());
        firstSegmentOfPass_.reserve(order.size());
        tempo.forEachPlayedMeasure(song, order, [&](std::size_t m, double start, double end) {
            firstSegmentOfPass_.push_back(segments_.size());
            const double writtenStart = written[m];
            const double writtenEnd = written[m + 1];
            auto next = std::ranges::upper_bound(timed, writtenStart, {}, &TimedAnchor::score);
            double pieceStart = writtenStart;
            double playStart = start;
            while (playStart < end) {
                const double cut =
                    next == timed.end() ? writtenEnd : std::min(writtenEnd, next->score);
                const double playEnd = cut == writtenEnd ? end : start + (cut - writtenStart);
                const auto& base = next == timed.begin() ? timed.front() : *std::prev(next);
                const double rate =
                    next == timed.begin() || next == timed.end()
                        ? 1.0
                        : (next->recording - base.recording) / (next->score - base.score);
                segments_.push_back({.seqStart = playStart,
                                     .seqEnd = playEnd,
                                     .recStart = base.recording + (pieceStart - base.score) * rate,
                                     .recDuration = (cut - pieceStart) * rate,
                                     .baseRate = rate});
                pieceStart = cut;
                playStart = playEnd;
                if (next != timed.end()) {
                    ++next;
                }
            }
        });
        return;
    }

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

    // The played measures, in play order: their starts never go back, so a
    // segment's index is its pass.
    segments_.reserve(order.size());
    const auto project = [&](std::size_t m, double start, double end) {
        const double seqDuration = end - start;
        const double recDuration = (written[m + 1] - written[m]) * scaleOfMeasure[m];
        const double baseRate = seqDuration > 0.0 ? (recDuration / seqDuration) : 1.0;
        segments_.push_back(Segment{.seqStart = start,
                                    .seqEnd = end,
                                    .recStart = recordingBoundaries[m],
                                    .recDuration = recDuration,
                                    .baseRate = baseRate});
    };
    tempo.forEachPlayedMeasure(song, order, project);
}

RecordingPosition RecordingSyncMap::at(double seconds, double speed,
                                       double recordingDurationSeconds) const noexcept {
    const double speedMul = std::isnan(speed) ? 1.0 : speed;
    if (segments_.empty() || !std::isfinite(seconds)) {
        return RecordingPosition{.recordingSeconds = 0.0,
                                 .stretchRate = clampStretchRate(speedMul),
                                 .pitchSemitones = pitchSemitones_,
                                 .active = false};
    }

    const Segment& first = segments_.front();
    if (seconds < first.seqStart) {
        const double recSeconds = first.recStart + (seconds - first.seqStart) * first.baseRate;
        const double stretchRate = clampStretchRate(first.baseRate * speedMul);
        return RecordingPosition{
            .recordingSeconds = recSeconds,
            .stretchRate = stretchRate,
            .pitchSemitones = pitchSemitones_,
            .active = isWithinRecordingDuration(recSeconds, recordingDurationSeconds)};
    }

    const Segment& last = segments_.back();
    if (seconds >= last.seqEnd) {
        const double stretchRate = clampStretchRate(last.baseRate * speedMul);
        return RecordingPosition{.recordingSeconds = last.recStart + last.recDuration,
                                 .stretchRate = stretchRate,
                                 .pitchSemitones = pitchSemitones_,
                                 .active = false};
    }

    const auto it = std::ranges::upper_bound(segments_, seconds, {}, &Segment::seqStart);
    const std::size_t idx =
        it == segments_.begin() ? 0 : static_cast<std::size_t>(it - segments_.begin()) - 1;
    const Segment& seg = segments_[idx];
    const double seqDuration = seg.seqEnd - seg.seqStart;
    const double fraction =
        seqDuration > 0.0 ? std::clamp((seconds - seg.seqStart) / seqDuration, 0.0, 1.0) : 0.0;
    const double recSeconds = seg.recStart + fraction * seg.recDuration;
    const double stretchRate = clampStretchRate(seg.baseRate * speedMul);
    return RecordingPosition{.recordingSeconds = recSeconds,
                             .stretchRate = stretchRate,
                             .pitchSemitones = pitchSemitones_,
                             .active =
                                 isWithinRecordingDuration(recSeconds, recordingDurationSeconds)};
}

std::optional<double> RecordingSyncMap::secondsFor(double recordingSeconds) const noexcept {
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

RecordingMeasure RecordingSyncMap::measure(std::size_t pass) const noexcept {
    if (segments_.empty()) {
        return RecordingMeasure{};
    }
    pass = std::min(pass, segmentCount() - 1);
    if (firstSegmentOfPass_.empty()) {
        const Segment& seg = segments_[pass];
        return {.start = seg.recStart,
                .end = seg.recStart + seg.recDuration,
                .stretchRate = clampStretchRate(seg.baseRate)};
    }
    const Segment& first = segments_[firstSegmentOfPass_[pass]];
    const std::size_t after = pass + 1;
    const Segment& last = after < firstSegmentOfPass_.size()
                              ? segments_[firstSegmentOfPass_[after] - 1]
                              : segments_.back();
    const double end = last.recStart + last.recDuration;
    const double rate = (end - first.recStart) / (last.seqEnd - first.seqStart);
    return {.start = first.recStart, .end = end, .stretchRate = clampStretchRate(rate)};
}

double RecordingSyncMap::nextPiece(double seconds) const noexcept {
    const auto next = std::ranges::upper_bound(segments_, seconds, {}, &Segment::seqStart);
    return next == segments_.end() ? std::numeric_limits<double>::infinity() : next->seqStart;
}

std::optional<std::filesystem::path> findRecordingFile(
    const std::filesystem::path& savedPath, std::span<const std::uint8_t, 32> expectedSha256,
    std::span<const std::filesystem::path> searchDirs, const RecordingHashFn& hashFn) {
    const bool hasExpected = hasNonZeroHash(expectedSha256);

    if (matchesCandidate(savedPath, hasExpected, expectedSha256, hashFn)) {
        return savedPath;
    }

    const std::filesystem::path filename = savedPath.filename();
    const bool usableFilename = isUsableFilename(filename);
    if (auto found =
            findFilenameInSearchDirs(filename, hasExpected, expectedSha256, searchDirs, hashFn)) {
        return found;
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

std::string_view crossPlatformBasename(std::string_view rawPath) noexcept {
    const std::size_t sep = rawPath.find_last_of("/\\");
    if (sep != std::string_view::npos) {
        return rawPath.substr(sep + 1);
    }
    if (rawPath.size() >= 2 && std::isalpha(static_cast<unsigned char>(rawPath[0])) != 0 &&
        rawPath[1] == ':') {
        return rawPath.substr(2);
    }
    return rawPath;
}

ExternalRecordingPath parseExternalRecordingPath(std::string_view rawPath) {
    ExternalRecordingPath parsed;
    if (rawPath.empty()) {
        return parsed;
    }
    std::string portable(rawPath);
    std::ranges::replace(portable, '\\', '/');
    parsed.portablePath = files::pathFromUtf8(portable);
    const bool drivePath = portable.size() >= 2 && portable[1] == ':' &&
                           std::isalpha(static_cast<unsigned char>(portable.front())) != 0;
    parsed.relative = !parsed.portablePath.has_root_path() && !drivePath;
    parsed.explicitFolder = parsed.relative && parsed.portablePath.has_parent_path();
    parsed.basename = std::string(crossPlatformBasename(rawPath));
    return parsed;
}

std::optional<std::filesystem::path>
findExternalRecordingFile(std::string_view originalPath, std::string_view suggestedFilename,
                          const std::filesystem::path& baseDir,
                          std::span<const std::filesystem::path> searchDirs) {
    const std::array<std::uint8_t, 32> noSha256{};
    const ExternalRecordingPath parsed = parseExternalRecordingPath(originalPath);
    if (!parsed.portablePath.empty()) {
        const std::filesystem::path candidate = (parsed.relative && !baseDir.empty())
                                                    ? (baseDir / parsed.portablePath)
                                                    : parsed.portablePath;
        if (matchesCandidate(candidate, false, noSha256, {})) {
            return candidate;
        }
    }

    if (parsed.explicitFolder) {
        return std::nullopt;
    }

    if (!parsed.basename.empty()) {
        const std::filesystem::path basePath = files::pathFromUtf8(parsed.basename);
        if (auto found = findFilenameInSearchDirs(basePath, false, noSha256, searchDirs, {})) {
            return found;
        }
    }

    if (!suggestedFilename.empty() && suggestedFilename != "recording.audio") {
        const std::filesystem::path suggestedPath = files::pathFromUtf8(suggestedFilename);
        if (auto found = findFilenameInSearchDirs(suggestedPath, false, noSha256, searchDirs, {})) {
            return found;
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
