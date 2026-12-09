// SPDX-License-Identifier: AGPL-3.0-or-later
#include "recording_controller.hpp"

#include <ghostnote/audio/audio_files.hpp>

#include "recording_lane_item.hpp"
#include "score_common.hpp"
#include "score_document.hpp"
#include <QUrl>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <expected>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace ghostnote::app {

struct RecordingLoadResult {
    bool cancelled = false;
    bool ok = false;
    bool missing = false;
    std::filesystem::path savedPath{};
    std::filesystem::path resolvedPath{};
    bool relocated = false;
    std::array<std::uint8_t, 32> sha256{};
    std::shared_ptr<const audio::RecordingPeaks> peaks{};
    std::vector<double> attacks{};
    std::string errorDetail{};
};

namespace {

constexpr double kDefaultVolume = 0.8;
constexpr double kMaxVolume = 2.0;
constexpr std::size_t kCacheHexPrefixBytes = 16;

QString localPath(const QString& file) {
    const QUrl url(file);
    return url.isLocalFile() ? url.toLocalFile() : file;
}

std::filesystem::path pathFromQString(const QString& text) {
    return text.isEmpty() ? std::filesystem::path{} : std::filesystem::path(text.toStdU16String());
}

QString pathToQString(const std::filesystem::path& path) {
    return path.empty() ? QString{} : QString::fromStdU16String(path.u16string());
}

std::string pathToUtf8(const std::filesystem::path& path) {
    return pathToQString(path).toUtf8().toStdString();
}

std::filesystem::path pathFromUtf8(std::string_view text) {
    return text.empty() ? std::filesystem::path{} : pathFromQString(qstring(text));
}

double clampVolume(double volume) noexcept {
    if (!std::isfinite(volume)) {
        return kDefaultVolume;
    }
    return std::clamp(volume, 0.0, kMaxVolume);
}

audio::RecordingSettings normalizeSettings(audio::RecordingSettings settings) {
    settings.volume = clampVolume(settings.volume);
    settings.referenceA4Hz = settings.clampedReferenceA4Hz();
    settings.normalizeSyncPoints();
    return settings;
}

bool pathsMatch(const std::filesystem::path& a, const std::filesystem::path& b) {
    if (a.empty() || b.empty()) {
        return false;
    }
    std::error_code ec;
    if (std::filesystem::equivalent(a, b, ec) && !ec) {
        return true;
    }
    return a.lexically_normal() == b.lexically_normal();
}

bool hasNonZeroSha(std::span<const std::uint8_t> sha) noexcept {
    return std::ranges::any_of(sha, [](std::uint8_t b) { return b != 0; });
}

std::string shaPrefixHex(std::span<const std::uint8_t> sha256) {
    const std::size_t count = std::min(kCacheHexPrefixBytes, sha256.size());
    std::string hex;
    hex.reserve(count * 2U);
    for (std::size_t i = 0; i < count; ++i) {
        hex += std::format("{:02x}", sha256[i]);
    }
    return hex;
}

std::string pathFallbackHex(const std::filesystem::path& path) {
    const std::u8string u8 = path.lexically_normal().generic_u8string();
    std::uint64_t hash = 14695981039346656037ULL;
    for (const char8_t ch : u8) {
        hash ^= static_cast<std::uint64_t>(static_cast<std::uint8_t>(ch));
        hash *= 1099511628211ULL;
    }
    return std::format("{:016x}", hash);
}

void addSearchDir(std::vector<std::filesystem::path>& dirs, const std::filesystem::path& dir) {
    if (dir.empty()) {
        return;
    }
    const auto already = std::ranges::find(dirs, dir);
    if (already == dirs.end()) {
        dirs.push_back(dir);
    }
}

RecordingLoadResult runLoadWorker(const std::filesystem::path& savedPath,
                                  const std::array<std::uint8_t, 32>& expectedSha256,
                                  const std::vector<std::filesystem::path>& searchDirs,
                                  const std::filesystem::path& cacheDir, std::uint64_t jobGen,
                                  const std::shared_ptr<std::atomic<std::uint64_t>>& activeGen) {
    const auto isCancelled = [&activeGen, jobGen]() noexcept {
        return activeGen->load(std::memory_order_acquire) != jobGen;
    };

    RecordingLoadResult result;
    result.savedPath = savedPath;
    if (isCancelled()) {
        result.cancelled = true;
        return result;
    }

    // 1. Resolve file on disk (exact savedPath, searchDirs by filename, or searchDirs by SHA-256).
    const std::optional<std::filesystem::path> resolved =
        audio::findRecordingFile(savedPath, expectedSha256, searchDirs);
    if (isCancelled()) {
        result.cancelled = true;
        return result;
    }
    if (!resolved) {
        result.missing = true;
        return result;
    }
    result.resolvedPath = *resolved;
    result.relocated = !pathsMatch(savedPath, *resolved);

    // 2. Stream SHA-256 content hash.
    const std::expected<std::array<std::uint8_t, 32>, std::string> sha =
        audio::recordingFileSha256(*resolved);
    if (isCancelled()) {
        result.cancelled = true;
        return result;
    }
    if (!sha) {
        result.errorDetail = sha.error();
        return result;
    }
    result.sha256 = *sha;

    // 3. Try sidecar peak cache; otherwise compute peaks via streaming reader and write atomically.
    const std::filesystem::path primaryCache =
        RecordingController::peakCachePath(*resolved, cacheDir, *sha);

    std::shared_ptr<audio::RecordingPeaks> peaks;
    if (!primaryCache.empty()) {
        if (std::expected<audio::RecordingPeaks, std::string> cached =
                audio::readRecordingPeaks(primaryCache);
            cached && cached->sampleRate > 0 && cached->framesPerBucket > 0 &&
            cached->sha256 == *sha) {
            peaks = std::make_shared<audio::RecordingPeaks>(std::move(*cached));
        }
    }
    if (isCancelled()) {
        result.cancelled = true;
        return result;
    }

    std::unique_ptr<audio::RecordingReader> reader;
    if (!peaks) {
        std::expected<std::unique_ptr<audio::RecordingReader>, std::string> opened =
            audio::openRecordingStream(*resolved);
        if (isCancelled()) {
            result.cancelled = true;
            return result;
        }
        if (!opened) {
            result.errorDetail = opened.error();
            return result;
        }
        reader = std::move(*opened);

        std::expected<audio::RecordingPeaks, std::string> computed =
            audio::computeRecordingPeaks(*reader, *sha);
        if (isCancelled()) {
            result.cancelled = true;
            return result;
        }
        if (!computed) {
            result.errorDetail = computed.error();
            return result;
        }
        peaks = std::make_shared<audio::RecordingPeaks>(std::move(*computed));

        if (!primaryCache.empty()) {
            // Best-effort atomic write; an unwritable audio folder never fails loading.
            std::error_code ec;
            if (!primaryCache.parent_path().empty()) {
                std::filesystem::create_directories(primaryCache.parent_path(), ec);
            }
            (void)audio::writeRecordingPeaks(primaryCache, *peaks);
        }
        if (isCancelled()) {
            result.cancelled = true;
            return result;
        }
    }

    // 4. Stream onset / attack detection (reusing open reader when available).
    if (!reader) {
        std::expected<std::unique_ptr<audio::RecordingReader>, std::string> opened =
            audio::openRecordingStream(*resolved);
        if (isCancelled()) {
            result.cancelled = true;
            return result;
        }
        if (!opened) {
            result.errorDetail = opened.error();
            return result;
        }
        reader = std::move(*opened);
    }

    std::expected<std::vector<double>, std::string> detected =
        audio::detectRecordingAttacks(*reader);
    if (isCancelled()) {
        result.cancelled = true;
        return result;
    }
    if (!detected) {
        result.errorDetail = detected.error();
        return result;
    }

    result.ok = true;
    result.peaks = std::move(peaks);
    result.attacks = std::move(*detected);
    return result;
}

} // namespace

RecordingController::RecordingController(QObject* parent)
    : QObject(parent), activeGeneration_(std::make_shared<std::atomic<std::uint64_t>>(0)),
      loadLane_(std::make_unique<JobLane<RecordingLoadResult>>(this, [this] {
          if (!loadLane_->busy() && !pendingDelivery_) {
              setLoading(false);
          }
      })) {}

RecordingController::~RecordingController() {
    activeGeneration_->fetch_add(1, std::memory_order_acq_rel);
    if (loadLane_) {
        loadLane_->drop();
    }
}

void RecordingController::setCacheDirectory(const std::filesystem::path& dir) {
    cacheDir_ = dir;
}

void RecordingController::setCacheDirectory(const QString& dir) {
    setCacheDirectory(pathFromQString(localPath(dir)));
}

std::filesystem::path RecordingController::peakCachePath(const std::filesystem::path& resolvedPath,
                                                         const std::filesystem::path& cacheDir,
                                                         std::span<const std::uint8_t> sha256) {
    if (cacheDir.empty()) {
        if (resolvedPath.empty()) {
            return {};
        }
        std::filesystem::path sidecar = resolvedPath;
        sidecar += ".gnpk";
        return sidecar;
    }

    std::string stem;
    if (sha256.size() >= kCacheHexPrefixBytes && hasNonZeroSha(sha256)) {
        stem = shaPrefixHex(sha256);
    } else if (!resolvedPath.empty()) {
        if (const auto hashed = audio::recordingFileSha256(resolvedPath);
            hashed && hasNonZeroSha(*hashed)) {
            stem = shaPrefixHex(*hashed);
        } else {
            stem = pathFallbackHex(resolvedPath);
        }
    } else {
        return {};
    }
    return cacheDir / (stem + ".gnpk");
}

void RecordingController::loadSettings(const audio::RecordingSettings& settings,
                                       std::vector<std::filesystem::path> searchDirs) {
    audio::RecordingSettings nextSettings = normalizeSettings(settings);
    const std::filesystem::path savedPath = pathFromUtf8(nextSettings.path);
    const QString nextSavedPath = pathToQString(savedPath);

    const bool syncChanged = nextSettings.syncPoints != settings_.syncPoints;
    const bool settingsDiffer = nextSettings != settings_ || nextSavedPath != savedPath_;
    const std::uint64_t jobGen = activeGeneration_->fetch_add(1, std::memory_order_acq_rel) + 1;

    if (savedPath.empty() && !nextSettings.hasSha256()) {
        pendingDelivery_ = false;
        loadLane_->drop();
        const bool recChanged = clearLoadedState();
        settings_ = std::move(nextSettings);
        savedPath_ = nextSavedPath;
        setErrorText({});

        if (laneView_) {
            laneView_->setReferenceA4Hz(settings_.referenceA4Hz);
        }
        if (!loadLane_->busy()) {
            setLoading(false);
        }

        if (recChanged) {
            emit recordingChanged();
        }
        if (settingsDiffer) {
            emit settingsChanged();
        }
        if (syncChanged) {
            emit syncPointsChanged();
        }
        return;
    }

    const bool recChanged = clearLoadedState();
    settings_ = std::move(nextSettings);
    savedPath_ = nextSavedPath;
    setErrorText({});

    if (laneView_) {
        laneView_->setReferenceA4Hz(settings_.referenceA4Hz);
    }

    pendingDelivery_ = true;
    setLoading(true);

    if (recChanged) {
        emit recordingChanged();
    }
    if (settingsDiffer) {
        emit settingsChanged();
    }
    if (syncChanged) {
        emit syncPointsChanged();
    }

    const std::array<std::uint8_t, 32> expectedSha = settings_.sha256;
    const std::filesystem::path cacheDir = cacheDir_;
    const std::shared_ptr<std::atomic<std::uint64_t>> activeGen = activeGeneration_;

    loadLane_->request(
        [savedPath, expectedSha, dirs = std::move(searchDirs), cacheDir, jobGen, activeGen]() {
            return runLoadWorker(savedPath, expectedSha, dirs, cacheDir, jobGen, activeGen);
        },
        [this](const RecordingLoadResult& result) { handleLoadCompleted(result); },
        [this](const std::exception_ptr& failure) { handleLoadFailed(failure); });
}

void RecordingController::attachFile(const QString& filePath, const QString& songFolder,
                                     bool preserveMixOptions) {
    const QString localFile = localPath(filePath);
    if (localFile.trimmed().isEmpty()) {
        activeGeneration_->fetch_add(1, std::memory_order_acq_rel);
        pendingDelivery_ = false;
        loadLane_->drop();

        audio::RecordingSettings nextSettings;
        if (preserveMixOptions) {
            nextSettings.volume = settings_.volume;
            nextSettings.muted = settings_.muted;
            nextSettings.referenceA4Hz = settings_.referenceA4Hz;
        }
        nextSettings = normalizeSettings(std::move(nextSettings));
        const bool syncChanged = !settings_.syncPoints.empty();
        const bool settingsDiffer = nextSettings != settings_ || !savedPath_.isEmpty();
        const bool recChanged = clearLoadedState();

        settings_ = std::move(nextSettings);
        savedPath_.clear();

        if (laneView_) {
            laneView_->setReferenceA4Hz(settings_.referenceA4Hz);
        }
        if (!loadLane_->busy()) {
            setLoading(false);
        }
        setErrorText(tr("No recording file was specified."));

        if (recChanged) {
            emit recordingChanged();
        }
        if (settingsDiffer) {
            emit settingsChanged();
        }
        if (syncChanged) {
            emit syncPointsChanged();
        }
        return;
    }

    const std::filesystem::path fileFsPath = pathFromQString(localFile);
    audio::RecordingSettings nextSettings;
    nextSettings.path = pathToUtf8(fileFsPath);
    if (preserveMixOptions) {
        nextSettings.volume = settings_.volume;
        nextSettings.muted = settings_.muted;
        nextSettings.referenceA4Hz = settings_.referenceA4Hz;
    }

    std::vector<std::filesystem::path> searchDirs;
    const QString localSongFolder = localPath(songFolder);
    if (!localSongFolder.trimmed().isEmpty()) {
        const std::filesystem::path songDir = pathFromQString(localSongFolder);
        addSearchDir(searchDirs, songDir);
        if (fileFsPath.is_relative() && fileFsPath.has_parent_path()) {
            addSearchDir(searchDirs, (songDir / fileFsPath).parent_path());
        }
    }

    loadSettings(nextSettings, std::move(searchDirs));
}

void RecordingController::clearRecording() {
    activeGeneration_->fetch_add(1, std::memory_order_acq_rel);
    pendingDelivery_ = false;
    loadLane_->drop();

    const bool syncChanged = !settings_.syncPoints.empty();
    const audio::RecordingSettings defaults{};
    const bool settingsDiffer = settings_ != defaults || !savedPath_.isEmpty();
    const bool recChanged = clearLoadedState();

    savedPath_.clear();
    settings_ = defaults;
    setErrorText({});

    if (laneView_) {
        laneView_->setReferenceA4Hz(settings_.referenceA4Hz);
    }
    if (!loadLane_->busy()) {
        setLoading(false);
    }

    if (recChanged) {
        emit recordingChanged();
    }
    if (settingsDiffer) {
        emit settingsChanged();
    }
    if (syncChanged) {
        emit syncPointsChanged();
    }
}

void RecordingController::setFirstDownbeat(double recordingSeconds) {
    setSyncPoint(0, recordingSeconds);
}

void RecordingController::setSyncPoint(int measure, double recordingSeconds) {
    if (measure < 0 || !std::isfinite(recordingSeconds) || recordingSeconds < 0.0) {
        return;
    }
    audio::RecordingSettings updated = settings_;
    updated.syncPoints.push_back(audio::RecordingSyncPoint{
        .measure = static_cast<std::size_t>(measure),
        .recordingSeconds = recordingSeconds,
    });
    updated.normalizeSyncPoints();
    if (updated.syncPoints == settings_.syncPoints) {
        return;
    }
    settings_.syncPoints = std::move(updated.syncPoints);
    if (laneView_ && hasRecording()) {
        laneView_->setSyncPoints(settings_.syncPoints);
    }
    emit syncPointsChanged();
    emit settingsChanged();
}

void RecordingController::removeSyncPoint(int measure) {
    if (measure < 0) {
        return;
    }
    const auto targetMeasure = static_cast<std::size_t>(measure);
    const std::size_t erased = std::erase_if(
        settings_.syncPoints, [targetMeasure](const audio::RecordingSyncPoint& point) {
            return point.measure == targetMeasure;
        });
    if (erased == 0) {
        return;
    }
    if (laneView_ && hasRecording()) {
        laneView_->setSyncPoints(settings_.syncPoints);
    }
    emit syncPointsChanged();
    emit settingsChanged();
}

void RecordingController::setVolume(double volume) {
    if (!std::isfinite(volume)) {
        return;
    }
    const double clamped = std::clamp(volume, 0.0, kMaxVolume);
    if (clamped == settings_.volume) {
        return;
    }
    settings_.volume = clamped;
    emit settingsChanged();
}

void RecordingController::setMuted(bool muted) {
    if (muted == settings_.muted) {
        return;
    }
    settings_.muted = muted;
    emit settingsChanged();
}

void RecordingController::setReferenceA4Hz(double hz) {
    if (!std::isfinite(hz)) {
        return;
    }
    const double clamped = std::clamp(hz, audio::kMinReferenceA4Hz, audio::kMaxReferenceA4Hz);
    if (clamped == settings_.referenceA4Hz) {
        return;
    }
    settings_.referenceA4Hz = clamped;
    if (laneView_) {
        laneView_->setReferenceA4Hz(clamped);
    }
    emit settingsChanged();
}

void RecordingController::bindLaneView(QObject* laneViewObj) {
    RecordingLaneView* view = qobject_cast<RecordingLaneView*>(laneViewObj);
    if (view == laneView_) {
        return;
    }
    if (laneView_) {
        disconnect(laneView_, nullptr, this, nullptr);
    }
    laneView_ = view;
    if (laneView_) {
        connect(laneView_, &RecordingLaneView::syncPointDragged, this,
                [this](int measure, double recordingSeconds, bool /*snappedToAttack*/) {
                    setSyncPoint(measure, recordingSeconds);
                });
        connect(laneView_, &RecordingLaneView::syncPointPinned, this,
                &RecordingController::setSyncPoint);
        connect(laneView_, &RecordingLaneView::syncPointRemoved, this,
                &RecordingController::removeSyncPoint);
        connect(laneView_, &RecordingLaneView::firstDownbeatRequested, this,
                &RecordingController::setFirstDownbeat);

        laneView_->setReferenceA4Hz(settings_.referenceA4Hz);
        if (hasRecording()) {
            laneView_->setRecordingData(peaks_, settings_.syncPoints, attacks_, recordingName_);
        } else {
            laneView_->clearRecording();
        }
    }
}

bool RecordingController::clearLoadedState() {
    const bool changed = hasRecording() || relocated_ || !recordingName_.isEmpty() ||
                         !resolvedPath_.isEmpty() || !attacks_.empty();
    peaks_.reset();
    attacks_.clear();
    resolvedPath_.clear();
    recordingName_.clear();
    relocated_ = false;
    if (laneView_) {
        laneView_->clearRecording();
    }
    return changed;
}

void RecordingController::setLoading(bool loading) {
    if (loading == loading_) {
        return;
    }
    loading_ = loading;
    emit loadingChanged();
}

void RecordingController::setErrorText(const QString& message) {
    if (message == error_) {
        return;
    }
    error_ = message;
    emit errorChanged();
}

void RecordingController::handleLoadCompleted(const RecordingLoadResult& result) {
    pendingDelivery_ = false;
    if (result.cancelled) {
        if (!loadLane_->busy()) {
            setLoading(false);
        }
        return;
    }

    if (!result.ok) {
        const bool recChanged = clearLoadedState();

        const QString errMsg =
            result.missing
                ? (result.savedPath.empty() ? tr("The recording file could not be found.")
                                            : tr("The recording file could not be found: %1")
                                                  .arg(pathToQString(result.savedPath)))
                : tr("The recording could not be loaded: %1").arg(qstring(result.errorDetail));
        setErrorText(errMsg);

        if (!loadLane_->busy()) {
            setLoading(false);
        }
        if (recChanged) {
            emit recordingChanged();
        }
        return;
    }

    const std::string resolvedUtf8 = pathToUtf8(result.resolvedPath);
    const bool settingsDiffer = settings_.path != resolvedUtf8 || settings_.sha256 != result.sha256;

    peaks_ = result.peaks;
    attacks_ = result.attacks;
    resolvedPath_ = pathToQString(result.resolvedPath);
    recordingName_ = pathToQString(result.resolvedPath.filename());
    relocated_ = result.relocated;
    settings_.path = resolvedUtf8;
    settings_.sha256 = result.sha256;

    if (laneView_) {
        laneView_->setReferenceA4Hz(settings_.referenceA4Hz);
        laneView_->setRecordingData(peaks_, settings_.syncPoints, attacks_, recordingName_);
    }

    setErrorText({});
    if (!loadLane_->busy()) {
        setLoading(false);
    }

    emit recordingChanged();
    if (settingsDiffer) {
        emit settingsChanged();
    }
    emit recordingLoaded();
}

void RecordingController::handleLoadFailed(const std::exception_ptr& failure) {
    pendingDelivery_ = false;
    const bool recChanged = clearLoadedState();

    setErrorText(tr("The recording could not be loaded: %1").arg(workerError(failure)));
    if (!loadLane_->busy()) {
        setLoading(false);
    }
    if (recChanged) {
        emit recordingChanged();
    }
}

} // namespace ghostnote::app
