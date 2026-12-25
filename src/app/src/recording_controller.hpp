// SPDX-License-Identifier: AGPL-3.0-or-later
// Asynchronous controller coordinating external recording file resolution,
// SHA-256 content hashing, sidecar .gnpk peak caching, streaming attack
// detection, mix/sync settings, and RecordingLaneView binding
// (Milestone 6, ADR-0380, ADR-0381, ADR-0383).
#pragma once

#include <ghostnote/audio/recording_stream.hpp>
#include <ghostnote/audio/recording_sync.hpp>

#include "job_lane.hpp"
#include <QObject>
#include <QPointer>
#include <QString>
#include <QtQml/qqmlregistration.h>

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <vector>

class QTemporaryDir;

namespace ghostnote::app {

class RecordingLaneView;
class ScoreDocument;
struct GpRecordingLoadResult;
struct RecordingLoadResult;

/// Asynchronous controller managing external recording attachment,
/// hash-verified relocation, sidecar peak caching (`.gnpk`), streaming onset
/// detection, mix/sync parameters, and decoupled `RecordingLaneView` updates.
class RecordingController : public QObject {
    Q_OBJECT
    QML_NAMED_ELEMENT(RecordingController)
    Q_MOC_INCLUDE("score_document.hpp")
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    Q_PROPERTY(bool hasRecording READ hasRecording NOTIFY recordingChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(bool relocated READ relocated NOTIFY recordingChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(QString recordingName READ recordingName NOTIFY recordingChanged)
    Q_PROPERTY(QString resolvedPath READ resolvedPath NOTIFY recordingChanged)
    Q_PROPERTY(QString savedPath READ savedPath NOTIFY settingsChanged)
    Q_PROPERTY(double volume READ volume WRITE setVolume NOTIFY settingsChanged)
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY settingsChanged)
    Q_PROPERTY(
        double referenceA4Hz READ referenceA4Hz WRITE setReferenceA4Hz NOTIFY settingsChanged)
    Q_PROPERTY(int syncPointCount READ syncPointCount NOTIFY syncPointsChanged)
    Q_PROPERTY(int attackCount READ attackCount NOTIFY recordingChanged)
    Q_PROPERTY(int peakCount READ peakCount NOTIFY recordingChanged)

public:
    explicit RecordingController(QObject* parent = nullptr);
    ~RecordingController() override;

    RecordingController(const RecordingController&) = delete;
    RecordingController& operator=(const RecordingController&) = delete;
    RecordingController(RecordingController&&) = delete;
    RecordingController& operator=(RecordingController&&) = delete;

    [[nodiscard]] ScoreDocument* document() const noexcept { return document_.data(); }
    void setDocument(ScoreDocument* document);

    [[nodiscard]] bool hasRecording() const noexcept { return peaks_ != nullptr; }
    [[nodiscard]] bool loading() const noexcept { return loading_; }
    [[nodiscard]] bool relocated() const noexcept { return relocated_; }
    [[nodiscard]] QString error() const { return error_; }
    [[nodiscard]] QString recordingName() const { return recordingName_; }
    [[nodiscard]] QString resolvedPath() const { return resolvedPath_; }
    [[nodiscard]] QString savedPath() const { return savedPath_; }
    [[nodiscard]] double volume() const noexcept { return settings_.volume; }
    [[nodiscard]] bool muted() const noexcept { return settings_.muted; }
    [[nodiscard]] double referenceA4Hz() const noexcept { return settings_.referenceA4Hz; }
    [[nodiscard]] int syncPointCount() const noexcept {
        return static_cast<int>(settings_.syncPoints.size());
    }
    [[nodiscard]] int attackCount() const noexcept { return static_cast<int>(attacks_.size()); }
    [[nodiscard]] int peakCount() const noexcept {
        return peaks_ ? static_cast<int>(peaks_->buckets.size()) : 0;
    }

    [[nodiscard]] const audio::RecordingSettings& settings() const noexcept { return settings_; }
    [[nodiscard]] std::shared_ptr<const audio::RecordingPeaks> peaks() const noexcept {
        return peaks_;
    }
    [[nodiscard]] const std::vector<double>& attacks() const noexcept { return attacks_; }
    [[nodiscard]] RecordingLaneView* laneView() const noexcept { return laneView_.data(); }

    void setCacheDirectory(const std::filesystem::path& dir);
    Q_INVOKABLE void setCacheDirectory(const QString& dir);
    [[nodiscard]] const std::filesystem::path& cacheDirectory() const noexcept { return cacheDir_; }

    /// Returns the deterministic `.gnpk` peak cache path beside `resolvedPath`
    /// (`resolvedPath + ".gnpk"`), or inside `cacheDir` as
    /// `"<sha256_prefix>.gnpk"` when `cacheDir` is non-empty.
    [[nodiscard]] static std::filesystem::path
    peakCachePath(const std::filesystem::path& resolvedPath,
                  const std::filesystem::path& cacheDir = {},
                  std::span<const std::uint8_t> sha256 = {});

    void loadSettings(const audio::RecordingSettings& settings,
                      std::vector<std::filesystem::path> searchDirs = {});
    Q_INVOKABLE void loadFromGuitarPro(const QString& gpFilePath);
    Q_INVOKABLE void attachFile(const QString& filePath, const QString& songFolder = {},
                                bool preserveMixOptions = false);
    Q_INVOKABLE void clearRecording();

    Q_INVOKABLE void setFirstDownbeat(double recordingSeconds);
    /// `occurrence` is which time the measure is played, from 0, in a recording
    /// that follows the play order; otherwise every time is pinned as one.
    Q_INVOKABLE void setSyncPoint(int measure, double recordingSeconds, int occurrence = 0);
    /// Removes every pin of that measure, those inside it too.
    Q_INVOKABLE void removeSyncPoint(int measure, int occurrence = 0);
    Q_INVOKABLE void previewVolume(double volume);
    Q_INVOKABLE void setVolume(double volume);
    Q_INVOKABLE void setMuted(bool muted);
    Q_INVOKABLE void setReferenceA4Hz(double hz);

    Q_INVOKABLE void bindLaneView(QObject* laneView);

signals:
    void documentChanged();
    void recordingChanged();
    void loadingChanged();
    void errorChanged();
    void settingsChanged();
    void syncPointsChanged();
    void recordingLoaded();

private:
    bool clearLoadedState();
    void clearRecordingInternal(bool clearError);
    void updateLoadingState();
    void setLoading(bool loading);
    void setErrorText(const QString& message);
    [[nodiscard]] std::vector<std::filesystem::path> songSearchDirs() const;
    void startLoadSettings(const audio::RecordingSettings& settings,
                           std::vector<std::filesystem::path> searchDirs,
                           std::filesystem::path embeddedAudioPath = {},
                           std::shared_ptr<QTemporaryDir> tempDir = {});
    void setSyncPointInternal(int measure, double recordingSeconds, const QString& undoName,
                              int occurrence = 0);
    void applyInPlaceSettings(const audio::RecordingSettings& next);
    void handleDocumentReplaced();
    void syncFromDocument();
    void commitToDocument(const QString& undoName);
    void commitClearToDocument(const QString& undoName);
    void handleLoadCompleted(const RecordingLoadResult& result);
    void handleLoadFailed(const std::exception_ptr& failure);
    void handleGpLoadCompleted(const GpRecordingLoadResult& result);
    void handleGpLoadFailed(const std::exception_ptr& failure);

    QPointer<ScoreDocument> document_{};
    audio::RecordingSettings settings_{};
    std::shared_ptr<const audio::RecordingPeaks> peaks_{};
    std::vector<double> attacks_{};
    std::filesystem::path cacheDir_{};
    QPointer<RecordingLaneView> laneView_{};

    QString savedPath_{};
    QString resolvedPath_{};
    QString recordingName_{};
    QString error_{};
    bool relocated_ = false;
    bool loading_ = false;
    bool pendingDelivery_ = false;
    bool pendingGpDelivery_ = false;
    bool pendingUserAttach_ = false;
    std::optional<audio::RecordingSettings> pendingReplacement_{};
    bool syncingDocument_ = false;
    bool committingToDocument_ = false;
    std::optional<audio::RecordingSettings> gpBaseline_{};
    std::shared_ptr<QTemporaryDir> gpTempDir_{};

    std::shared_ptr<std::atomic<std::uint64_t>> activeGeneration_;
    std::unique_ptr<JobLane<RecordingLoadResult>> loadLane_;
    std::unique_ptr<JobLane<GpRecordingLoadResult>> gpLoadLane_;
};

} // namespace ghostnote::app
