// SPDX-License-Identifier: AGPL-3.0-or-later
#include "recording_controller.hpp"

#include <ghostnote/audio/audio_files.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/files/external_recording.hpp>
#include <ghostnote/files/file_name.hpp>
#include <ghostnote/io/gp_recording.hpp>

#include "failure_text.hpp"
#include "recording_lane_item.hpp"
#include "score_common.hpp"
#include "score_document.hpp"
#include <QFileInfo>
#include <QTemporaryDir>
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
    std::uint64_t generation = 0;
    bool cancelled = false;
    bool ok = false;
    bool missing = false;
    std::filesystem::path savedPath{};
    std::filesystem::path sourcePath{};
    std::filesystem::path resolvedPath{};
    std::shared_ptr<QTemporaryDir> tempDir{};
    bool relocated = false;
    std::array<std::uint8_t, 32> sha256{};
    std::shared_ptr<const audio::RecordingPeaks> peaks{};
    std::vector<double> attacks{};
    std::string errorDetail{};
};

struct GpRecordingLoadResult {
    std::uint64_t generation = 0;
    bool cancelled = false;
    bool ok = true;
    bool hasRecording = false;
    audio::RecordingSettings settings{};
    std::vector<std::filesystem::path> searchDirs{};
    std::filesystem::path embeddedAudioPath{};
    std::shared_ptr<QTemporaryDir> tempDir{};
    std::string errorDetail{};
};

namespace {

constexpr double kDefaultVolume = 0.8;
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

double clampVolume(double volume) noexcept {
    if (!std::isfinite(volume)) {
        return kDefaultVolume;
    }
    return std::clamp(volume, core::kMinRecordingVolume, core::kMaxRecordingVolume);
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

class ScopedBool {
public:
    explicit ScopedBool(bool& target) noexcept : target_(target), previous_(target) {
        target_ = true;
    }
    ~ScopedBool() { target_ = previous_; }
    ScopedBool(const ScopedBool&) = delete;
    ScopedBool& operator=(const ScopedBool&) = delete;

private:
    bool& target_;
    bool previous_;
};

bool isGpArchivePath(const QString& filePath) {
    return filePath.endsWith(QStringLiteral(".gp"), Qt::CaseInsensitive);
}

std::vector<audio::RecordingSyncPoint>
extractGpSyncPoints(const io::GpRecordingInfo& info, std::optional<std::size_t> measureCount) {
    audio::RecordingSettings settings;
    for (const io::GpSyncPoint& pt : info.syncPoints) {
        const bool inside = !measureCount || pt.measure < *measureCount ||
                            (pt.measure == *measureCount && pt.position == 0.0);
        if (inside && std::isfinite(pt.position) && pt.position >= 0.0 && pt.position < 1.0 &&
            std::isfinite(pt.recordingSeconds) && pt.recordingSeconds >= 0.0) {
            settings.syncPoints.push_back({.measure = pt.measure,
                                           .recordingSeconds = pt.recordingSeconds,
                                           .position = pt.position});
        }
    }
    if (settings.syncPoints.empty() && std::isfinite(info.framePaddingSeconds) &&
        info.framePaddingSeconds > 0.0) {
        settings.syncPoints.push_back({.measure = 0, .recordingSeconds = info.framePaddingSeconds});
    }
    settings.normalizeSyncPoints();
    return std::move(settings.syncPoints);
}

RecordingLoadResult runLoadWorker(const std::filesystem::path& savedPath,
                                  const std::array<std::uint8_t, 32>& expectedSha256,
                                  const std::vector<std::filesystem::path>& searchDirs,
                                  const std::filesystem::path& cacheDir, std::uint64_t jobGen,
                                  const std::shared_ptr<std::atomic<std::uint64_t>>& activeGen,
                                  std::filesystem::path embeddedAudioPath,
                                  std::shared_ptr<QTemporaryDir> tempDir) {
    const auto isCancelled = [&activeGen, jobGen]() noexcept {
        return activeGen->load(std::memory_order_acquire) != jobGen;
    };

    RecordingLoadResult result;
    result.generation = jobGen;
    result.savedPath = savedPath;
    if (isCancelled()) {
        result.cancelled = true;
        return result;
    }

    const bool archive = isGpArchivePath(pathToQString(savedPath));
    const std::array<std::uint8_t, 32> noHash{};
    const auto source =
        tempDir
            ? std::optional(savedPath)
            : audio::findRecordingFile(savedPath, archive ? noHash : expectedSha256, searchDirs);
    if (isCancelled()) {
        result.cancelled = true;
        return result;
    }
    if (!source) {
        result.missing = true;
        return result;
    }
    result.sourcePath = *source;
    result.relocated = !pathsMatch(savedPath, *source);

    if (archive && !tempDir) {
        const auto info = io::importGpRecordingFile(*source);
        if (!info || !*info || (*info)->embeddedAudioBytes.empty()) {
            result.errorDetail =
                (info ? RecordingController::tr("The Guitar Pro file has no embedded recording")
                      : failureText(info.error()))
                    .toStdString();
            return result;
        }
        tempDir = std::make_shared<QTemporaryDir>();
        if (!tempDir->isValid()) {
            result.errorDetail =
                RecordingController::tr(
                    "Could not create temporary directory for Guitar Pro recording")
                    .toStdString();
            return result;
        }
        auto written = io::writeGpRecordingAudioFile(**info, pathFromQString(tempDir->path()));
        if (!written) {
            result.errorDetail = failureText(written.error()).toStdString();
            return result;
        }
        embeddedAudioPath = std::move(*written);
    }
    result.tempDir = std::move(tempDir);
    result.resolvedPath = archive ? std::move(embeddedAudioPath) : *source;
    const auto& resolved = result.resolvedPath;

    // The fingerprint is that of the recording, even when it lives in an archive.
    const auto sha = audio::recordingFileSha256(resolved);
    if (isCancelled()) {
        result.cancelled = true;
        return result;
    }
    if (!sha) {
        result.errorDetail = sha.error();
        return result;
    }
    if (archive && hasNonZeroSha(expectedSha256) && *sha != expectedSha256) {
        result.errorDetail =
            RecordingController::tr("The embedded recording in the Guitar Pro file has changed")
                .toStdString();
        return result;
    }
    result.sha256 = *sha;

    // 3. Try sidecar peak cache; otherwise compute peaks via streaming reader and write atomically.
    const std::filesystem::path primaryCache =
        RecordingController::peakCachePath(resolved, cacheDir, *sha);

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
            audio::openRecordingStream(resolved);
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
            audio::openRecordingStream(resolved);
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

GpRecordingLoadResult
runGpLoadWorker(const std::filesystem::path& gpPath, std::vector<std::filesystem::path> searchDirs,
                std::optional<std::size_t> measureCount, std::uint64_t jobGen,
                const std::shared_ptr<std::atomic<std::uint64_t>>& activeGen) {
    const auto isCancelled = [&activeGen, jobGen]() noexcept {
        return activeGen->load(std::memory_order_acquire) != jobGen;
    };

    GpRecordingLoadResult result;
    result.generation = jobGen;
    if (isCancelled()) {
        result.cancelled = true;
        return result;
    }

    const std::expected<std::optional<io::GpRecordingInfo>, io::FormatError> imported =
        io::importGpRecordingFile(gpPath);
    if (isCancelled()) {
        result.cancelled = true;
        return result;
    }
    if (!imported) {
        result.ok = false;
        result.errorDetail = failureText(imported.error()).toStdString();
        return result;
    }
    if (!*imported || !(*imported)->enabled) {
        return result;
    }

    const io::GpRecordingInfo& info = **imported;
    if (gpPath.has_parent_path()) {
        addSearchDir(searchDirs, gpPath.parent_path());
    }

    audio::RecordingSettings settings;
    settings.volume = clampVolume(info.volume);
    settings.muted = info.muted;
    settings.referenceA4Hz = core::kDefaultRecordingReferenceA4Hz;
    settings.syncPoints = extractGpSyncPoints(info, measureCount);

    if (!info.embeddedAudioBytes.empty()) {
        auto tempDir = std::make_shared<QTemporaryDir>();
        if (!tempDir->isValid()) {
            result.ok = false;
            result.errorDetail =
                RecordingController::tr(
                    "Could not create temporary directory for Guitar Pro recording")
                    .toStdString();
            return result;
        }
        const std::expected<std::filesystem::path, io::FormatError> written =
            io::writeGpRecordingAudioFile(info, pathFromQString(tempDir->path()));
        if (isCancelled()) {
            result.cancelled = true;
            return result;
        }
        if (!written) {
            result.ok = false;
            result.errorDetail = failureText(written.error()).toStdString();
            return result;
        }
        settings.path = files::utf8(gpPath);
        result.embeddedAudioPath = *written;
        result.tempDir = std::move(tempDir);
    } else if (!info.originalFilePath.empty()) {
        const files::ExternalRecordingPath parsed =
            files::parseExternalRecordingPath(info.originalFilePath);
        const std::filesystem::path baseDir = gpPath.parent_path();
        const std::optional<std::filesystem::path> found = files::findExternalRecordingFile(
            info.originalFilePath, info.suggestedFilename, baseDir, searchDirs);
        if (found) {
            settings.path = files::utf8(*found);
        } else {
            const std::filesystem::path fallbackPath = (parsed.relative && !baseDir.empty())
                                                           ? (baseDir / parsed.portablePath)
                                                           : parsed.portablePath;
            settings.path =
                fallbackPath.empty() ? info.originalFilePath : files::utf8(fallbackPath);
            if (parsed.explicitFolder) {
                searchDirs.clear();
            }
        }
    } else {
        return result;
    }

    if (isCancelled()) {
        result.cancelled = true;
        return result;
    }

    result.hasRecording = true;
    result.settings = std::move(settings);
    result.searchDirs = std::move(searchDirs);
    return result;
}

} // namespace

RecordingController::RecordingController(QObject* parent)
    : QObject(parent), activeGeneration_(std::make_shared<std::atomic<std::uint64_t>>(0)),
      loadLane_(
          std::make_unique<JobLane<RecordingLoadResult>>(this, [this] { updateLoadingState(); })),
      gpLoadLane_(std::make_unique<JobLane<GpRecordingLoadResult>>(
          this, [this] { updateLoadingState(); })) {}

RecordingController::~RecordingController() {
    activeGeneration_->fetch_add(1, std::memory_order_acq_rel);
    if (loadLane_) {
        loadLane_->drop();
    }
    if (gpLoadLane_) {
        gpLoadLane_->drop();
    }
    gpTempDir_.reset();
}

void RecordingController::setDocument(ScoreDocument* document) {
    if (document_ == document) {
        return;
    }
    if (document_) {
        disconnect(document_, nullptr, this, nullptr);
    }
    document_ = document;
    if (document_) {
        connect(document_, &ScoreDocument::songReplaced, this,
                &RecordingController::handleDocumentReplaced);
        connect(document_, &ScoreDocument::recordingAttachmentChanged, this,
                &RecordingController::syncFromDocument);
        connect(document_, &QObject::destroyed, this, [this] {
            document_.clear();
            emit documentChanged();
        });
    }
    emit documentChanged();
    if (document_) {
        handleDocumentReplaced();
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
    pendingUserAttach_ = false;
    gpBaseline_.reset();
    gpTempDir_.reset();
    startLoadSettings(settings, std::move(searchDirs));
}

void RecordingController::startLoadSettings(const audio::RecordingSettings& settings,
                                            std::vector<std::filesystem::path> searchDirs,
                                            std::filesystem::path embeddedAudioPath,
                                            std::shared_ptr<QTemporaryDir> tempDir) {
    audio::RecordingSettings nextSettings = normalizeSettings(settings);
    const std::filesystem::path savedPath = files::pathFromUtf8(nextSettings.path);
    const QString nextSavedPath = pathToQString(savedPath);

    const bool syncChanged = nextSettings.syncPoints != settings_.syncPoints;
    const bool settingsDiffer = nextSettings != settings_ || nextSavedPath != savedPath_;
    const bool replacing = pendingUserAttach_ && document_ && hasRecording();
    pendingReplacement_.reset();
    const std::uint64_t jobGen = activeGeneration_->fetch_add(1, std::memory_order_acq_rel) + 1;
    pendingGpDelivery_ = false;
    gpLoadLane_->drop();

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
        updateLoadingState();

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

    const auto expectedSha = nextSettings.sha256;
    bool recChanged = false;
    if (replacing) {
        pendingReplacement_ = std::move(nextSettings);
    } else {
        recChanged = clearLoadedState();
        settings_ = std::move(nextSettings);
        savedPath_ = nextSavedPath;
        if (laneView_) {
            laneView_->setReferenceA4Hz(settings_.referenceA4Hz);
        }
    }

    setErrorText({});
    pendingDelivery_ = true;
    updateLoadingState();
    if (recChanged) {
        emit recordingChanged();
    }
    if (!replacing && settingsDiffer) {
        emit settingsChanged();
    }
    if (!replacing && syncChanged) {
        emit syncPointsChanged();
    }

    const std::filesystem::path cacheDir = cacheDir_;
    const std::shared_ptr<std::atomic<std::uint64_t>> activeGen = activeGeneration_;

    loadLane_->request(
        [savedPath, expectedSha, dirs = std::move(searchDirs), cacheDir, jobGen, activeGen,
         embeddedAudioPath = std::move(embeddedAudioPath), tempDir = std::move(tempDir)]() {
            return runLoadWorker(savedPath, expectedSha, dirs, cacheDir, jobGen, activeGen,
                                 embeddedAudioPath, tempDir);
        },
        [this](const RecordingLoadResult& result) { handleLoadCompleted(result); },
        [this](const std::exception_ptr& failure) { handleLoadFailed(failure); });
}

void RecordingController::loadFromGuitarPro(const QString& gpFilePath) {
    const QString localGp = localPath(gpFilePath);
    pendingUserAttach_ = false;
    gpBaseline_.reset();
    gpTempDir_.reset();

    if (localGp.trimmed().isEmpty()) {
        clearRecordingInternal(false);
        setErrorText(tr("No Guitar Pro file was specified."));
        updateLoadingState();
        return;
    }

    clearRecordingInternal(true);
    const std::uint64_t jobGen = activeGeneration_->fetch_add(1, std::memory_order_acq_rel) + 1;
    pendingGpDelivery_ = true;
    updateLoadingState();

    const std::filesystem::path gpPath = pathFromQString(localGp);
    std::vector<std::filesystem::path> searchDirs = songSearchDirs();
    const std::optional<std::size_t> measureCount =
        (document_ && document_->editedSong())
            ? std::optional<std::size_t>(document_->editedSong()->measureCount())
            : std::nullopt;
    const std::shared_ptr<std::atomic<std::uint64_t>> activeGen = activeGeneration_;

    gpLoadLane_->request(
        [gpPath, dirs = std::move(searchDirs), measureCount, jobGen, activeGen]() mutable {
            return runGpLoadWorker(gpPath, std::move(dirs), measureCount, jobGen, activeGen);
        },
        [this](const GpRecordingLoadResult& result) { handleGpLoadCompleted(result); },
        [this](const std::exception_ptr& failure) { handleGpLoadFailed(failure); });
}

void RecordingController::attachFile(const QString& filePath, const QString& songFolder,
                                     bool preserveMixOptions) {
    pendingUserAttach_ = false;
    pendingReplacement_.reset();
    const bool replacing = document_ && hasRecording();
    if (!replacing) {
        gpBaseline_.reset();
        gpTempDir_.reset();
    }
    pendingGpDelivery_ = false;
    gpLoadLane_->drop();
    const QString localFile = localPath(filePath);
    if (localFile.trimmed().isEmpty()) {
        activeGeneration_->fetch_add(1, std::memory_order_acq_rel);
        pendingDelivery_ = false;
        loadLane_->drop();
        if (replacing) {
            setErrorText(tr("No recording file was specified."));
            updateLoadingState();
            return;
        }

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
    nextSettings.path = files::utf8(fileFsPath);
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
    } else {
        for (const std::filesystem::path& dir : songSearchDirs()) {
            addSearchDir(searchDirs, dir);
        }
    }

    pendingUserAttach_ = !syncingDocument_;
    startLoadSettings(nextSettings, std::move(searchDirs));
}

void RecordingController::clearRecordingInternal(bool clearError) {
    pendingReplacement_.reset();
    activeGeneration_->fetch_add(1, std::memory_order_acq_rel);
    pendingDelivery_ = false;
    pendingGpDelivery_ = false;
    loadLane_->drop();
    gpLoadLane_->drop();

    const bool syncChanged = !settings_.syncPoints.empty();
    const audio::RecordingSettings defaults{};
    const bool settingsDiffer = settings_ != defaults || !savedPath_.isEmpty();
    const bool recChanged = clearLoadedState();

    savedPath_.clear();
    settings_ = defaults;
    if (clearError) {
        setErrorText({});
    }

    if (laneView_) {
        laneView_->setReferenceA4Hz(settings_.referenceA4Hz);
    }
    updateLoadingState();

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

void RecordingController::clearRecording() {
    pendingUserAttach_ = false;
    gpBaseline_.reset();
    gpTempDir_.reset();
    clearRecordingInternal(true);
    if (!syncingDocument_) {
        commitClearToDocument(QStringLiteral("Remove recording"));
    }
}

void RecordingController::setFirstDownbeat(double recordingSeconds) {
    setSyncPointInternal(0, recordingSeconds, QStringLiteral("Set first downbeat"));
}

void RecordingController::setSyncPoint(int measure, double recordingSeconds) {
    setSyncPointInternal(measure, recordingSeconds, QStringLiteral("Move recording sync point"));
}

void RecordingController::setSyncPointInternal(int measure, double recordingSeconds,
                                               const QString& undoName) {
    if (measure < 0 || !std::isfinite(recordingSeconds) || recordingSeconds < 0.0) {
        return;
    }
    if (document_ && document_->editedSong() &&
        static_cast<std::size_t>(measure) > document_->editedSong()->measureCount()) {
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
    if (!syncingDocument_ && !settings_.path.empty() && !pendingUserAttach_) {
        commitToDocument(undoName);
    }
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
    if (!syncingDocument_ && !settings_.path.empty() && !pendingUserAttach_) {
        commitToDocument(QStringLiteral("Remove recording sync point"));
    }
}

void RecordingController::previewVolume(double volume) {
    if (!std::isfinite(volume)) {
        return;
    }
    const double clamped = std::clamp(volume, core::kMinRecordingVolume, core::kMaxRecordingVolume);
    if (clamped == settings_.volume) {
        return;
    }
    settings_.volume = clamped;
    emit settingsChanged();
}

void RecordingController::setVolume(double volume) {
    if (!std::isfinite(volume)) {
        return;
    }
    const double clamped = std::clamp(volume, core::kMinRecordingVolume, core::kMaxRecordingVolume);
    if (clamped != settings_.volume) {
        settings_.volume = clamped;
        emit settingsChanged();
    }
    if (!syncingDocument_ && !settings_.path.empty() && !pendingUserAttach_) {
        commitToDocument(QStringLiteral("Change recording volume"));
    }
}

void RecordingController::setMuted(bool muted) {
    if (muted == settings_.muted) {
        return;
    }
    settings_.muted = muted;
    emit settingsChanged();
    if (!syncingDocument_ && !settings_.path.empty() && !pendingUserAttach_) {
        commitToDocument(muted ? QStringLiteral("Mute recording")
                               : QStringLiteral("Unmute recording"));
    }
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
    if (!syncingDocument_ && !settings_.path.empty() && !pendingUserAttach_) {
        commitToDocument(QStringLiteral("Change recording tuning"));
    }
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

void RecordingController::updateLoadingState() {
    const bool busy = (loadLane_ && loadLane_->busy()) || pendingDelivery_ ||
                      (gpLoadLane_ && gpLoadLane_->busy()) || pendingGpDelivery_;
    setLoading(busy);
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

std::vector<std::filesystem::path> RecordingController::songSearchDirs() const {
    std::vector<std::filesystem::path> dirs;
    if (document_ && document_->source().isLocalFile()) {
        const QFileInfo info(document_->source().toLocalFile());
        addSearchDir(dirs, pathFromQString(info.absolutePath()));
    }
    return dirs;
}

void RecordingController::applyInPlaceSettings(const audio::RecordingSettings& next) {
    const audio::RecordingSettings normalized = normalizeSettings(next);
    const bool syncChanged = normalized.syncPoints != settings_.syncPoints;
    const bool settingsDiffer = normalized.volume != settings_.volume ||
                                normalized.muted != settings_.muted ||
                                normalized.referenceA4Hz != settings_.referenceA4Hz || syncChanged;

    settings_.volume = normalized.volume;
    settings_.muted = normalized.muted;
    settings_.referenceA4Hz = normalized.referenceA4Hz;
    settings_.syncPoints = normalized.syncPoints;

    if (laneView_) {
        laneView_->setReferenceA4Hz(settings_.referenceA4Hz);
        if (hasRecording() && syncChanged) {
            laneView_->setSyncPoints(settings_.syncPoints);
        }
    }
    if (syncChanged) {
        emit syncPointsChanged();
    }
    if (settingsDiffer) {
        emit settingsChanged();
    }
}

void RecordingController::handleDocumentReplaced() {
    if (!document_) {
        return;
    }
    const ScopedBool syncing(syncingDocument_);
    pendingUserAttach_ = false;
    gpBaseline_.reset();

    if (const std::optional<audio::RecordingSettings> docRec = document_->songRecording()) {
        gpTempDir_.reset();
        startLoadSettings(*docRec, songSearchDirs());
        return;
    }

    gpTempDir_.reset();
    clearRecordingInternal(true);
}

void RecordingController::syncFromDocument() {
    if (committingToDocument_ || syncingDocument_ || !document_) {
        return;
    }
    const ScopedBool syncing(syncingDocument_);
    pendingUserAttach_ = false;

    std::optional<audio::RecordingSettings> target = document_->songRecording();
    if (!target) {
        if (!gpBaseline_) {
            clearRecordingInternal(true);
            return;
        }
        target = *gpBaseline_;
    }

    const audio::RecordingSettings normalized = normalizeSettings(*target);
    const QString targetPathQ = pathToQString(files::pathFromUtf8(normalized.path));
    const bool samePath =
        !targetPathQ.isEmpty() && (targetPathQ == savedPath_ || targetPathQ == resolvedPath_);
    const bool sameHash = !normalized.hasSha256() || normalized.sha256 == settings_.sha256;

    if (hasRecording() && samePath && sameHash) {
        applyInPlaceSettings(normalized);
        return;
    }

    if (gpTempDir_ && !targetPathQ.startsWith(gpTempDir_->path())) {
        gpTempDir_.reset();
    }
    startLoadSettings(normalized, songSearchDirs());
}

void RecordingController::commitToDocument(const QString& undoName) {
    if (!document_ || settings_.path.empty()) {
        return;
    }
    const ScopedBool committing(committingToDocument_);
    document_->setSongRecording(settings_, undoName);
}

void RecordingController::commitClearToDocument(const QString& undoName) {
    if (!document_ || !document_->songRecording()) {
        return;
    }
    const ScopedBool committing(committingToDocument_);
    document_->setSongRecording(std::nullopt, undoName);
}

void RecordingController::handleLoadCompleted(const RecordingLoadResult& result) {
    pendingDelivery_ = false;
    if (result.cancelled ||
        result.generation != activeGeneration_->load(std::memory_order_acquire)) {
        updateLoadingState();
        return;
    }

    auto replacement = std::exchange(pendingReplacement_, std::nullopt);
    if (!result.ok) {
        pendingUserAttach_ = false;
        const bool recChanged = !replacement && clearLoadedState();

        const QString errMsg =
            result.missing
                ? (result.savedPath.empty() ? tr("The recording file could not be found.")
                                            : tr("The recording file could not be found: %1")
                                                  .arg(pathToQString(result.savedPath)))
                : tr("The recording could not be loaded: %1").arg(qstring(result.errorDetail));
        setErrorText(errMsg);

        updateLoadingState();
        if (recChanged) {
            emit recordingChanged();
        }
        return;
    }

    const std::string resolvedUtf8 = files::utf8(result.sourcePath);
    const bool settingsDiffer = replacement.has_value() || settings_.path != resolvedUtf8 ||
                                settings_.sha256 != result.sha256;
    const bool syncChanged = replacement && replacement->syncPoints != settings_.syncPoints;
    if (replacement) {
        settings_ = std::move(*replacement);
        savedPath_ = pathToQString(result.savedPath);
        gpBaseline_.reset();
    }

    // Keep an old extracted file available until listeners switch playback sources.
    const auto previousExtraction = std::exchange(gpTempDir_, result.tempDir);
    peaks_ = result.peaks;
    attacks_ = result.attacks;
    resolvedPath_ = pathToQString(result.resolvedPath);
    recordingName_ = pathToQString(result.resolvedPath.filename());
    relocated_ = result.relocated;
    settings_.path = resolvedUtf8;
    settings_.sha256 = result.sha256;
    if (gpBaseline_) {
        gpBaseline_->path = resolvedUtf8;
        gpBaseline_->sha256 = result.sha256;
    }

    if (laneView_) {
        laneView_->setReferenceA4Hz(settings_.referenceA4Hz);
        laneView_->setRecordingData(peaks_, settings_.syncPoints, attacks_, recordingName_);
    }

    if (!pendingUserAttach_ && document_ && result.relocated) {
        document_->rememberRecordingLocation(files::utf8(result.savedPath), resolvedUtf8,
                                             result.sha256);
    }

    setErrorText({});
    updateLoadingState();

    emit recordingChanged();
    if (settingsDiffer) {
        emit settingsChanged();
    }
    if (syncChanged) {
        emit syncPointsChanged();
    }
    emit recordingLoaded();

    if (pendingUserAttach_) {
        pendingUserAttach_ = false;
        if (!syncingDocument_) {
            commitToDocument(QStringLiteral("Attach recording"));
        }
    }
}

void RecordingController::handleLoadFailed(const std::exception_ptr& failure) {
    pendingDelivery_ = false;
    pendingUserAttach_ = false;
    const bool retain = std::exchange(pendingReplacement_, std::nullopt).has_value();
    const bool recChanged = !retain && clearLoadedState();

    setErrorText(tr("The recording could not be loaded: %1").arg(workerError(failure)));
    updateLoadingState();
    if (recChanged) {
        emit recordingChanged();
    }
}

void RecordingController::handleGpLoadCompleted(const GpRecordingLoadResult& result) {
    pendingGpDelivery_ = false;
    if (result.cancelled ||
        result.generation != activeGeneration_->load(std::memory_order_acquire)) {
        updateLoadingState();
        return;
    }

    if (!result.ok) {
        gpTempDir_.reset();
        gpBaseline_.reset();
        clearRecordingInternal(false);
        setErrorText(tr("The recording could not be loaded: %1").arg(qstring(result.errorDetail)));
        updateLoadingState();
        return;
    }

    if (!result.hasRecording) {
        gpTempDir_.reset();
        gpBaseline_.reset();
        clearRecordingInternal(true);
        return;
    }

    gpBaseline_ = result.settings;
    startLoadSettings(result.settings, result.searchDirs, result.embeddedAudioPath, result.tempDir);
}

void RecordingController::handleGpLoadFailed(const std::exception_ptr& failure) {
    pendingGpDelivery_ = false;
    gpTempDir_.reset();
    gpBaseline_.reset();
    clearRecordingInternal(false);

    setErrorText(tr("The recording could not be loaded: %1").arg(workerError(failure)));
    updateLoadingState();
}

} // namespace ghostnote::app
