// SPDX-License-Identifier: AGPL-3.0-or-later
// Owns the audio OutputDevice seam for the app: serializes worker open and
// list jobs, tracks desired choice and pending test-tone intent, and detects
// disconnect or sample-rate changes (ADR-0122, ADR-0304).
#pragma once

#include <ghostnote/audio/output_device.hpp>

#include <QFuture>
#include <QObject>
#include <QString>
#include <QVariantList>

#include <functional>
#include <memory>
#include <optional>
#include <utility>

namespace ghostnote::audio {
class AudioSource;
} // namespace ghostnote::audio

namespace ghostnote::app {

/// Owns the application's audio OutputDevice and its worker serialization
/// (ADR-0122, ADR-0304).
///
/// The device is created lazily on the owning thread and opened or listed one
/// job at a time on a worker thread. Callers interact with one small interface
/// instead of tracking worker flags and pending tone requests directly.
class OutputDeviceSession : public QObject {
    Q_OBJECT

public:
    using DeviceFactory = std::function<std::unique_ptr<audio::OutputDevice>()>;

    explicit OutputDeviceSession(DeviceFactory makeDevice, QObject* parent = nullptr);
    ~OutputDeviceSession() override;
    OutputDeviceSession(const OutputDeviceSession&) = delete;
    OutputDeviceSession& operator=(const OutputDeviceSession&) = delete;
    OutputDeviceSession(OutputDeviceSession&&) = delete;
    OutputDeviceSession& operator=(OutputDeviceSession&&) = delete;

    /// Waits for any running worker job and detaches any audio source before the
    /// caller destroys its Player. Safe to call more than once.
    void shutdown();

    [[nodiscard]] const audio::OutputDeviceChoice& choice() const noexcept { return choice_; }
    [[nodiscard]] QString deviceType() const;
    [[nodiscard]] QString deviceName() const;
    /// Sets the preferred device (`type` is cleared when `name` is empty).
    /// Returns true if the choice changed; reopens when already open or opening.
    bool setChoice(const QString& type, const QString& name);
    /// The samples the device is asked for at a time, 0 for its own; the same.
    bool setBufferFrames(int frames);

    /// True when the device is open and no worker job currently holds it.
    [[nodiscard]] bool isReady() const noexcept { return audio_ && open_ && !busy_; }
    [[nodiscard]] bool isBusy() const noexcept { return busy_; }
    [[nodiscard]] bool isOpen() const noexcept { return open_; }
    [[nodiscard]] bool isOpening() const noexcept { return opening_; }
    [[nodiscard]] bool isListing() const noexcept { return listWanted_ || listing_; }

    [[nodiscard]] QString description() const { return description_; }
    [[nodiscard]] QVariantList outputs() const { return outputs_; }
    /// Current sample rate in Hz when ready, or 0 otherwise.
    [[nodiscard]] double sampleRate() const;
    [[nodiscard]] bool isTonePlaying() const noexcept;
    [[nodiscard]] audio::BlockTiming blockTiming() const;

    /// Makes the device, which opening or listing makes otherwise, and opens
    /// nothing. False if it was made already.
    bool prepare();
    /// Queues an open of choice() on a worker thread.
    void open();
    /// Queues output-device enumeration on a worker thread.
    void listOutputs();
    /// Marks the session closed and emits disconnected() if a ready device
    /// stopped reporting a positive sample rate.
    bool checkDisconnected();
    /// Attaches or clears the audio source on the owned device if created.
    void setSource(audio::AudioSource* source);
    /// Plays a test tone immediately if ready, or queues it until open() settles.
    /// Returns true if the tone started immediately.
    bool playTone(double frequencyHz, double seconds);

signals:
    void choiceChanged();
    void descriptionChanged();
    void outputsChanged();
    void openingChanged();
    /// Emitted when an open job settles and no newer open supersedes it.
    void openSettled(const QString& error);
    /// Emitted when a queued test tone starts after an open settles.
    void toneStarted();
    /// Emitted when checkDisconnected() detects device loss.
    void disconnected();
    /// Emitted when listing output devices fails with an error.
    void listFailed(const QString& error);

private:
    struct JobResult {
        QString error;
        QString description;
        QVariantList outputs;
    };

    bool choose(audio::OutputDeviceChoice next);
    void nextJob();
    void handleOpenFinished(const JobResult& result);
    void handleListFinished(const JobResult& result);

    DeviceFactory makeDevice_;
    std::unique_ptr<audio::OutputDevice> audio_;
    QFuture<JobResult> job_;
    bool busy_ = false;
    bool open_ = false;
    bool opening_ = false;
    bool listing_ = false;
    bool openWanted_ = false;
    bool listWanted_ = false;
    std::optional<std::pair<double, double>> pendingTone_;
    audio::OutputDeviceChoice choice_;
    audio::OutputDeviceChoice openingDevice_;
    QVariantList outputs_;
    QString description_;
};

} // namespace ghostnote::app
