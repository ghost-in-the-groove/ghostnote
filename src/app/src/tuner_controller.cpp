// SPDX-License-Identifier: AGPL-3.0-or-later
#include "tuner_controller.hpp"

#include <ghostnote/audio/microphone_input.hpp>
#include <ghostnote/audio/pitch_detector.hpp>
#include <ghostnote/audio/tuner.hpp>
#include <ghostnote/core/pitch.hpp>
#include <ghostnote/core/tuning.hpp>

#include "score_common.hpp"
#include "when_done.hpp"
#include <QCoreApplication>
#include <QSettings>
#include <QtConcurrent/QtConcurrentRun>
#include <QtGlobal>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <exception>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace {

using ghostnote::core::Tuning;

struct TuningLabel {
    std::string_view preset;
    const char* label;
};

constexpr std::array kTuningLabels{
    TuningLabel{"guitar", QT_TRANSLATE_NOOP("TunerController", "Guitar, standard")},
    TuningLabel{"guitar-drop-d", QT_TRANSLATE_NOOP("TunerController", "Guitar, drop D")},
    TuningLabel{"guitar-half-step-down",
                QT_TRANSLATE_NOOP("TunerController", "Guitar, half step down")},
    TuningLabel{"guitar-dadgad", QT_TRANSLATE_NOOP("TunerController", "Guitar, DADGAD")},
    TuningLabel{"guitar-open-g", QT_TRANSLATE_NOOP("TunerController", "Guitar, open G")},
    TuningLabel{"guitar-open-d", QT_TRANSLATE_NOOP("TunerController", "Guitar, open D")},
    TuningLabel{"guitar-7", QT_TRANSLATE_NOOP("TunerController", "7-string guitar")},
    TuningLabel{"guitar-8", QT_TRANSLATE_NOOP("TunerController", "8-string guitar")},
    TuningLabel{"bass", QT_TRANSLATE_NOOP("TunerController", "Bass")},
    TuningLabel{"bass-drop-d", QT_TRANSLATE_NOOP("TunerController", "Bass, drop D")},
    TuningLabel{"bass-5", QT_TRANSLATE_NOOP("TunerController", "5-string bass")},
    TuningLabel{"bass-6", QT_TRANSLATE_NOOP("TunerController", "6-string bass")},
    TuningLabel{"ukulele", QT_TRANSLATE_NOOP("TunerController", "Ukulele")},
    TuningLabel{"mandolin", QT_TRANSLATE_NOOP("TunerController", "Mandolin")},
    TuningLabel{"banjo", QT_TRANSLATE_NOOP("TunerController", "Banjo")},
};

QString label(std::string_view preset) {
    const auto found = std::ranges::find(kTuningLabels, preset, &TuningLabel::preset);
    if (found == kTuningLabels.end()) {
        return QString::fromUtf8(preset.data(), static_cast<qsizetype>(preset.size()));
    }
    return QCoreApplication::translate("TunerController", found->label);
}

// A pitch's letter and accidentals with music signs: "C♯", "E♭".
QString spelled(const ghostnote::core::Pitch& pitch) {
    constexpr std::string_view kLetters = "CDEFGAB";
    QString text(QChar::fromLatin1(kLetters[static_cast<std::size_t>(pitch.step())]));
    for (int i = 0; i < pitch.alter(); ++i) {
        text += QChar(0x266F);
    }
    for (int i = 0; i > pitch.alter(); --i) {
        text += QChar(0x266D);
    }
    return text;
}

int presetCount() {
    return static_cast<int>(Tuning::presetNames().size());
}

const QString kA4Key = QStringLiteral("tuner/a4");

// The app's settings, or those of an INI file (tests).
std::unique_ptr<QSettings> openSettings(const QString& file) {
    return file.isEmpty() ? std::make_unique<QSettings>()
                          : std::make_unique<QSettings>(file, QSettings::IniFormat);
}

// The system's default input, closed.
std::unique_ptr<ghostnote::audio::MicrophoneSource> defaultInput() {
    return std::make_unique<ghostnote::audio::MicrophoneInput>();
}

} // namespace

TunerController::TunerController(QObject* parent) : TunerController(defaultInput, parent) {}

TunerController::TunerController(InputMaker makeInput, QObject* parent)
    : QObject(parent), makeInput_(std::move(makeInput)) {
    using namespace std::chrono_literals;
    pollTimer_.setInterval(30ms);
    connect(&pollTimer_, &QTimer::timeout, this, &TunerController::poll);
    applyOptions();
}

TunerController::~TunerController() {
    try {
        job_.waitForFinished(); // a device job uses input_ until it ends
    } catch (...) {
        // Qt rethrows a job's exception from waitForFinished(); here the
        // worker only needs to have stopped.
    }
    // input_ closes as it goes, on this thread: the app is closing.
}

void TunerController::setActive(bool active) {
    if (active_ == active) {
        return;
    }
    active_ = active;
    openWanted_ = active_;
    setOpening(active_); // from now on, even while a closing job ends first
    if (!active_) {
        stopListening();
    }
    settle();
    emit activeChanged();
}

void TunerController::setRemember(bool remember) {
    if (remember == remember_) {
        return;
    }
    remember_ = remember;
    if (remember_) {
        bool stored = false;
        const int hz = openSettings(settingsFile_)->value(kA4Key).toInt(&stored);
        if (stored) {
            setA4(hz);
        }
    }
    emit rememberChanged();
}

void TunerController::setSettingsFile(const QString& file) {
    settingsFile_ = file;
}

void TunerController::setInputMaker(InputMaker makeInput) {
    makeInput_ = std::move(makeInput);
    if (!active_ && !busy_) {
        input_.reset();
        inputOpen_ = false;
        dropInput_ = false;
    }
}

QStringList TunerController::tuningLabels() const {
    QStringList labels{tr("Chromatic")};
    for (const std::string_view preset : Tuning::presetNames()) {
        labels << label(preset);
    }
    if (trackTuning_) {
        labels << tr("Track: %1").arg(trackName_);
    }
    return labels;
}

std::optional<Tuning> TunerController::tuningAt(int index) const {
    const auto names = Tuning::presetNames();
    if (index >= 1 && index <= presetCount()) {
        return Tuning::preset(names[static_cast<std::size_t>(index - 1)]);
    }
    return index == presetCount() + 1 ? trackTuning_ : std::nullopt;
}

void TunerController::setTuning(int index) {
    const int last = presetCount() + (trackTuning_ ? 1 : 0);
    if (tuning_ == index || index < 0 || index > last) {
        return;
    }
    tuning_ = index;
    applyOptions();
    emit tuningChanged();
}

void TunerController::showTuning(const QString& notes, const QString& track) {
    const std::optional<Tuning> tuning = Tuning::parse(notes.simplified().toStdString());
    if (!tuning) {
        return;
    }
    const auto names = Tuning::presetNames();
    for (std::size_t i = 0; i < names.size(); ++i) {
        if (Tuning::preset(names[i]) == tuning) {
            setTuning(static_cast<int>(i) + 1);
            // The track's own entry goes with the tuning it stood for.
            if (trackTuning_) {
                trackTuning_.reset();
                trackName_.clear();
                emit tuningLabelsChanged();
            }
            return;
        }
    }
    if (trackTuning_ != tuning || trackName_ != track) {
        trackTuning_ = tuning;
        trackName_ = track;
        emit tuningLabelsChanged();
    }
    tuning_ = presetCount() + 1;
    applyOptions();
    emit tuningChanged();
}

void TunerController::setA4(int hz) {
    hz = std::clamp(hz, 400, 480);
    if (a4_ == hz) {
        return;
    }
    a4_ = hz;
    applyOptions();
    if (remember_) {
        openSettings(settingsFile_)->setValue(kA4Key, a4_);
    }
    emit a4Changed();
}

QString TunerController::deviceDescription() const {
    return listening() ? QString::fromStdString(input_->deviceDescription()) : QString();
}

void TunerController::retry() {
    if (active_ && !listening() && !opening_) {
        openWanted_ = true;
        setOpening(true);
        settle();
    }
}

void TunerController::settle() {
    if (busy_) {
        return; // settles again once the job ends
    }
    if (inputOpen_ && !listening()) {
        closeInput();
        return;
    }
    if (dropInput_) {
        dropInput_ = false;
        input_.reset(); // closed: cheap on this thread
    }
    if (active_ && openWanted_ && !listening()) {
        openInput();
    }
}

void TunerController::openInput() {
    openWanted_ = false;
    if (!input_) {
        input_ = makeInput_(); // on this thread, where the JUCE runtime lives
    }
    busy_ = true;
    setErrorMessage({});
    setOpening(true);
    ghostnote::audio::MicrophoneSource* input =
        input_.get(); // outlives the job: see ~TunerController()
    job_ = QtConcurrent::run([input] {
        auto result = input->open();
        return result ? QString() : QString::fromStdString(result.error());
    });
    ghostnote::app::whenDone(
        job_, this, [this](const QString& error) { opened(error); },
        [this](const std::exception_ptr& failure) {
            opened(ghostnote::app::workerError(failure));
        });
}

void TunerController::opened(const QString& error) {
    busy_ = false;
    job_ = {};
    if (error.isEmpty()) {
        inputOpen_ = true;
    } else {
        dropInput_ = true; // made anew for the next try, which scans the devices again
    }
    if (active_) {
        openWanted_ = false; // answered, even if the tuner closed and opened again meanwhile
        if (error.isEmpty()) {
            listen();
        } else {
            setErrorMessage(error);
        }
    }
    setOpening(false);
    settle();
}

void TunerController::closeInput() {
    busy_ = true;
    ghostnote::audio::MicrophoneSource* input = input_.get();
    job_ = QtConcurrent::run([input] {
        input->close();
        return QString();
    });
    const auto closed = [this] {
        busy_ = false;
        job_ = {};
        inputOpen_ = false;
        settle();
    };
    ghostnote::app::whenDone(
        job_, this, [closed](const QString&) { closed(); },
        [closed](const std::exception_ptr&) { closed(); });
}

void TunerController::listen() {
    if (!input_->isOpen()) {
        dropInput_ = true;
        setErrorMessage(tr("The audio input was disconnected."));
        return;
    }
    const double rate = input_->sampleRate();
    if (rate <= 2.0 * ghostnote::audio::PitchDetector::kMaxFrequency) {
        dropInput_ = true;
        setErrorMessage(tr("The audio input's sample rate is too low for the tuner."));
        return;
    }
    tuner_ = std::make_unique<ghostnote::audio::Tuner>(rate);
    block_.resize(8192);
    applyOptions();
    setErrorMessage({});
    pollTimer_.start();
    emit listeningChanged();
}

void TunerController::stopListening() {
    pollTimer_.stop();
    const bool wasListening = listening();
    tuner_.reset();
    stable_ = false;
    if (hasReading_) {
        hasReading_ = false;
        emit readingChanged();
    }
    if (level_ != 0.0) {
        level_ = 0.0;
        emit levelChanged();
    }
    if (wasListening) {
        emit listeningChanged();
    }
}

void TunerController::setOpening(bool opening) {
    if (opening_ != opening) {
        opening_ = opening;
        emit openingChanged();
    }
}

void TunerController::poll() {
    const double rate = input_->sampleRate();
    if (!input_->isOpen() || rate <= 0.0) {
        stopListening();
        dropInput_ = true;
        setErrorMessage(tr("The audio input was disconnected."));
        settle(); // closes it
        return;
    }
    if (rate != tuner_->sampleRate()) {
        if (rate <= 2.0 * ghostnote::audio::PitchDetector::kMaxFrequency) {
            stopListening();
            dropInput_ = true;
            setErrorMessage(tr("The audio input's sample rate is too low for the tuner."));
            settle();
            return;
        }
        tuner_ = std::make_unique<ghostnote::audio::Tuner>(rate);
        applyOptions();
    }
    bool changed = false;
    for (std::size_t got = input_->read(block_); got > 0; got = input_->read(block_)) {
        changed = tuner_->push(std::span(block_).first(got)) || changed;
    }
    if (changed) {
        showReading();
    }
    // A meter from -60 dBFS to full scale that falls back slowly.
    const double peak = std::max(1e-6, static_cast<double>(input_->takePeak()));
    const double heard = std::clamp((20.0 * std::log10(peak) + 60.0) / 60.0, 0.0, 1.0);
    const double level = std::max(heard, level_ - 0.04);
    if (std::abs(level - level_) > 1e-3) {
        level_ = level;
        emit levelChanged();
    }
}

void TunerController::applyOptions() {
    const std::optional<Tuning> tuning = tuningAt(tuning_);
    QStringList names;
    if (tuning) {
        for (int string = tuning->stringCount(); string >= 1; --string) {
            const auto open = tuning->openString(string);
            names << spelled(open) + QString::number(open.octave());
        }
    }
    stringNames_ = names;
    if (tuner_) {
        tuner_->setOptions({.a4 = static_cast<double>(a4_), .tuning = tuning});
        showReading();
    }
}

void TunerController::showReading() {
    const auto& reading = tuner_->reading();
    hasReading_ = reading.has_value();
    stable_ = hasReading_ && tuner_->stable();
    if (reading) {
        noteName_ = spelled(reading->note);
        octave_ = reading->note.octave();
        cents_ = reading->cents;
        frequency_ = reading->frequency;
        const auto count = static_cast<int>(stringNames_.size());
        stringIndex_ = reading->string > 0 ? count - reading->string : -1;
        stringCents_ = reading->stringCents;
    }
    emit readingChanged();
}

void TunerController::setErrorMessage(const QString& message) {
    if (errorMessage_ != message) {
        errorMessage_ = message;
        emit errorMessageChanged();
    }
}
