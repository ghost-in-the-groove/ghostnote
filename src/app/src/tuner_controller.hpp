// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/core/tuning.hpp>

#include <QFuture>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <array>
#include <expected>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace ghostnote::audio {
class MicrophoneSource;
class Tuner;
} // namespace ghostnote::audio

/// QML bridge to the tuner (ADR-0029): listens to the default audio input
/// while `active` and shows what ghostnote::audio::Tuner reads. The input is
/// opened only when the tuner is shown, so the app and its smoke test start
/// without touching audio hardware. It opens and closes on a worker, one job
/// at a time, so that the panel shows at once however long the device takes
/// (ADR-0122); `opening` says while it does. The reference A4 is kept in the settings
/// for the next start only while `remember` is on (off for checks and
/// screenshots), and read when it turns on.
class TunerController : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(bool active READ active WRITE setActive NOTIFY activeChanged)
    Q_PROPERTY(bool remember READ remember WRITE setRemember NOTIFY rememberChanged)
    Q_PROPERTY(bool listening READ listening NOTIFY listeningChanged)
    Q_PROPERTY(bool opening READ opening NOTIFY openingChanged)
    Q_PROPERTY(bool hasReading READ hasReading NOTIFY readingChanged)
    Q_PROPERTY(bool stable READ stable NOTIFY readingChanged)
    Q_PROPERTY(QString noteName READ noteName NOTIFY readingChanged)
    Q_PROPERTY(int octave READ octave NOTIFY readingChanged)
    Q_PROPERTY(double cents READ cents NOTIFY readingChanged)
    Q_PROPERTY(double frequency READ frequency NOTIFY readingChanged)
    Q_PROPERTY(int stringIndex READ stringIndex NOTIFY readingChanged)
    Q_PROPERTY(double stringCents READ stringCents NOTIFY readingChanged)
    Q_PROPERTY(double inTuneCents READ inTuneCents CONSTANT)
    Q_PROPERTY(double vibration READ vibration NOTIFY vibrationChanged)
    Q_PROPERTY(double level READ level NOTIFY levelChanged)
    Q_PROPERTY(QStringList tuningLabels READ tuningLabels NOTIFY tuningLabelsChanged)
    Q_PROPERTY(QStringList tuningIcons READ tuningIcons NOTIFY tuningLabelsChanged)
    Q_PROPERTY(int tuning READ tuning WRITE setTuning NOTIFY tuningChanged)
    Q_PROPERTY(QStringList stringNames READ stringNames NOTIFY tuningChanged)
    Q_PROPERTY(bool customized READ customized NOTIFY tuningChanged)
    Q_PROPERTY(
        int selectedString READ selectedString WRITE setSelectedString NOTIFY selectionChanged)
    Q_PROPERTY(double targetHz READ targetHz NOTIFY targetChanged)
    Q_PROPERTY(int a4 READ a4 WRITE setA4 NOTIFY a4Changed)
    Q_PROPERTY(QString deviceDescription READ deviceDescription NOTIFY listeningChanged)
    Q_PROPERTY(QString errorMessage READ errorMessage NOTIFY errorMessageChanged)

public:
    /// The cents within which a note counts as in tune.
    static constexpr double kInTuneCents = 5.0;

    /// Makes the input the tuner listens to, closed, on the interface thread:
    /// the tuner then opens and closes it on a worker. It is made the first
    /// time the tuner opens, and again after it failed or was lost.
    using InputMaker = std::function<std::unique_ptr<ghostnote::audio::MicrophoneSource>()>;

    /// Listens to the system's default input.
    explicit TunerController(QObject* parent = nullptr);
    /// Listens to the inputs `makeInput` makes.
    explicit TunerController(InputMaker makeInput, QObject* parent = nullptr);
    ~TunerController() override;
    TunerController(const TunerController&) = delete;
    TunerController& operator=(const TunerController&) = delete;
    TunerController(TunerController&&) = delete;
    TunerController& operator=(TunerController&&) = delete;

    [[nodiscard]] bool active() const { return active_; }
    void setActive(bool active);
    [[nodiscard]] bool listening() const noexcept { return tuner_ != nullptr; }
    /// True from when the tuner shows, or Retry, until the input has opened
    /// on a worker, or failed to.
    [[nodiscard]] bool opening() const noexcept { return opening_; }

    [[nodiscard]] bool remember() const noexcept { return remember_; }
    void setRemember(bool remember);
    /// Keeps the settings in this INI file instead of the app's (tests).
    void setSettingsFile(const QString& file);
    /// Replaces the input factory while closed and idle (tests).
    void setInputMaker(InputMaker makeInput);

    [[nodiscard]] bool hasReading() const { return hasReading_; }
    [[nodiscard]] bool stable() const { return stable_; }
    /// The note's letter and accidental ("A", "C♯"), and its octave.
    [[nodiscard]] QString noteName() const { return noteName_; }
    [[nodiscard]] int octave() const { return octave_; }
    [[nodiscard]] double cents() const { return cents_; }
    [[nodiscard]] double frequency() const { return frequency_; }
    /// The nearest open string as an index into stringNames(); -1 for none.
    [[nodiscard]] int stringIndex() const { return stringIndex_; }
    [[nodiscard]] double stringCents() const { return stringCents_; }
    /// kInTuneCents, for the panel's words and the green of its scale.
    [[nodiscard]] double inTuneCents() const { return kInTuneCents; }
    /// The input level, 0 (-60 dBFS or less) to 1 (full scale), falling slowly.
    [[nodiscard]] double level() const { return level_; }

    /// "Chromatic" first, then the tuning presets and, after showTuning()
    /// with a tuning no preset has, that track's.
    [[nodiscard]] QStringList tuningLabels() const;
    [[nodiscard]] QStringList tuningIcons() const;
    [[nodiscard]] int tuning() const { return tuning_; }
    void setTuning(int index);
    /// Tunes to `notes` (open strings from the lowest, as core::Tuning writes
    /// them), the tuning of the track `track`: its preset when one has these
    /// strings, otherwise an entry of the track's own after the presets.
    /// Ignored when `notes` is not a tuning.
    Q_INVOKABLE void showTuning(const QString& notes, const QString& track);
    /// The open strings of the tuning, lowest first; empty for chromatic.
    [[nodiscard]] QStringList stringNames() const { return stringNames_; }
    /// -1 follows the nearest string. A manual selection stays fixed even in silence.
    [[nodiscard]] int selectedString() const { return selectedString_; }
    void setSelectedString(int index);
    [[nodiscard]] double targetHz() const;
    [[nodiscard]] bool customized() const { return custom_.has_value(); }
    /// Override this preset locally, preserving string order and the track's tuning.
    Q_INVOKABLE bool setStringNotes(const QStringList& notes);
    Q_INVOKABLE double stringHz(int index) const;
    [[nodiscard]] double vibration() const { return vibration_; }
    using Partials = std::array<double, 6>;
    [[nodiscard]] const Partials& partials() const { return partials_; }

    [[nodiscard]] int a4() const { return a4_; }
    void setA4(int hz);

    [[nodiscard]] QString deviceDescription() const;
    /// Why the tuner does not listen while it is shown, in the system's
    /// words where it gave some; empty while it listens.
    [[nodiscard]] QString errorMessage() const { return errorMessage_; }
    /// Opens the input again after it did not open, as closing and showing
    /// the tuner again does. Nothing while the tuner is closed, listens or
    /// opens it.
    Q_INVOKABLE void retry();

signals:
    void activeChanged();
    void rememberChanged();
    void listeningChanged();
    void openingChanged();
    void readingChanged();
    void vibrationChanged();
    void levelChanged();
    void tuningChanged();
    void selectionChanged();
    void targetChanged();
    void tuningLabelsChanged();
    void a4Changed();
    void errorMessageChanged();

private:
    /// Starts the device job the state asks for, when none runs: closing an
    /// input open but not listened to, then opening one asked for.
    void settle();
    void openInput();
    void closeInput();
    void opened(const QString& error);
    /// Listens to the input just opened, or says why it cannot.
    void listen();
    /// Stops reading the input, at once; settle() closes it.
    void stopListening();
    void setOpening(bool opening);
    void poll();
    void measurePartials(std::span<const float> samples, double rate);
    Partials partials_{1.0};
    double vibration_ = 0.0;
    std::size_t retained_ = 0;
    void applyOptions();
    void showReading();
    void setErrorMessage(const QString& message);
    /// The tuning of entry `index` of tuningLabels(); none for chromatic.
    [[nodiscard]] std::optional<ghostnote::core::Tuning> tuningAt(int index) const;

    InputMaker makeInput_;
    // Made, used between jobs and destroyed on this thread; while job_ runs,
    // only the job uses it.
    std::unique_ptr<ghostnote::audio::MicrophoneSource> input_;
    QFuture<QString> job_; // the device job running: its error, empty if none
    bool busy_ = false;
    bool inputOpen_ = false;  // input_ opened by the last job, not closed since
    bool openWanted_ = false; // shown, or Retry, since the last open began
    bool dropInput_ = false;  // make the next input anew: this one failed or was lost
    bool opening_ = false;
    std::unique_ptr<ghostnote::audio::Tuner> tuner_;
    std::vector<float> block_;
    QTimer pollTimer_;
    bool active_ = false;
    bool hasReading_ = false;
    bool stable_ = false;
    QString noteName_;
    int octave_ = 0;
    double cents_ = 0.0;
    double frequency_ = 0.0;
    int stringIndex_ = -1;
    double stringCents_ = 0.0;
    double level_ = 0.0;
    int tuning_ = 1; // standard guitar
    // A track's tuning that no preset has, the entry after the presets.
    std::optional<ghostnote::core::Tuning> trackTuning_;
    QString trackName_;
    QStringList stringNames_;
    std::optional<ghostnote::core::Tuning> custom_;
    std::optional<ghostnote::core::Tuning> current_;
    int selectedString_ = -1;
    int a4_ = 440;
    bool remember_ = false;
    QString settingsFile_;
    QString errorMessage_;
};
