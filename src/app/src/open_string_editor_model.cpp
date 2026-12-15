// SPDX-License-Identifier: AGPL-3.0-or-later
#include "open_string_editor_model.hpp"

#include <QVariantMap>

#include <array>

namespace ghostnote::app {

namespace {

std::optional<core::Step> stepFromIndex(int stepIndex) noexcept {
    constexpr std::array<core::Step, 7> kSteps{{
        core::Step::C,
        core::Step::D,
        core::Step::E,
        core::Step::F,
        core::Step::G,
        core::Step::A,
        core::Step::B,
    }};
    if (stepIndex < 0 || stepIndex >= static_cast<int>(kSteps.size())) {
        return std::nullopt;
    }
    return kSteps[static_cast<std::size_t>(stepIndex)];
}

} // namespace

OpenStringEditorModel::OpenStringEditorModel(QObject* parent) : QObject(parent) {}

void OpenStringEditorModel::load(const core::Tuning& tuning) {
    session_.open(tuning);
    clearError();
    emit rowsChanged();
    emit focusChanged();
}

QVariantList OpenStringEditorModel::rows() const {
    const auto rowList = session_.rows();
    QVariantList result;
    result.reserve(static_cast<qsizetype>(rowList.size()));
    for (const auto& row : rowList) {
        QVariantMap map;
        map.insert(QStringLiteral("stringNumber"), row.stringNumber);
        map.insert(QStringLiteral("pitch"), QString::fromStdString(row.pitch.toString()));
        map.insert(QStringLiteral("step"), static_cast<int>(row.pitch.step()));
        map.insert(QStringLiteral("alter"), row.pitch.alter());
        map.insert(QStringLiteral("octave"), row.pitch.octave());
        map.insert(QStringLiteral("midi"), row.pitch.midiNumber());
        map.insert(QStringLiteral("modified"), row.modified);
        map.insert(QStringLiteral("focused"), row.stringNumber == session_.focusedString());
        result.append(map);
    }
    return result;
}

QString OpenStringEditorModel::stagedTuningText() const {
    return QString::fromStdString(session_.stagedTuning().toString());
}

QString OpenStringEditorModel::originalTuningText() const {
    return QString::fromStdString(session_.originalTuning().toString());
}

bool OpenStringEditorModel::loadTuningText(const QString& tuningText) {
    const std::optional<core::Tuning> parsed =
        core::Tuning::parse(tuningText.toUtf8().toStdString());
    if (!parsed) {
        setError(QStringLiteral("Invalid tuning string: '%1'.").arg(tuningText));
        return false;
    }
    load(*parsed);
    return true;
}

bool OpenStringEditorModel::setRowStep(int stringNumber, int stepIndex) {
    const std::optional<core::Step> step = stepFromIndex(stepIndex);
    if (!step || !session_.setStringStep(stringNumber, *step)) {
        setError(QStringLiteral("Invalid step or string %1.").arg(stringNumber));
        return false;
    }
    clearError();
    emit rowsChanged();
    return true;
}

bool OpenStringEditorModel::setRowAlter(int stringNumber, int alter) {
    if (!session_.setStringAlter(stringNumber, alter)) {
        setError(
            QStringLiteral("Invalid accidental %1 on string %2.").arg(alter).arg(stringNumber));
        return false;
    }
    clearError();
    emit rowsChanged();
    return true;
}

bool OpenStringEditorModel::setRowOctave(int stringNumber, int octave) {
    if (!session_.setStringOctave(stringNumber, octave)) {
        setError(QStringLiteral("Invalid octave %1 on string %2.").arg(octave).arg(stringNumber));
        return false;
    }
    clearError();
    emit rowsChanged();
    return true;
}

bool OpenStringEditorModel::stepRowSemitones(int stringNumber, int delta) {
    if (!session_.stepSemitones(stringNumber, delta)) {
        setError(QStringLiteral("Pitch step moves string %1 out of range.").arg(stringNumber));
        return false;
    }
    clearError();
    emit rowsChanged();
    return true;
}

void OpenStringEditorModel::setFocusedString(int stringNumber) {
    const int before = session_.focusedString();
    if (session_.setFocusedString(stringNumber) && session_.focusedString() != before) {
        emit focusChanged();
        emit rowsChanged();
    }
}

void OpenStringEditorModel::focusNext() {
    const int before = session_.focusedString();
    if (session_.focusNextString() != before) {
        emit focusChanged();
        emit rowsChanged();
    }
}

void OpenStringEditorModel::focusPrevious() {
    const int before = session_.focusedString();
    if (session_.focusPreviousString() != before) {
        emit focusChanged();
        emit rowsChanged();
    }
}

bool OpenStringEditorModel::auditionString(int stringNumber, int capo) {
    const std::optional<core::Pitch> pitch = session_.auditionPitch(stringNumber);
    const std::optional<int> midi = session_.auditionMidi(stringNumber, capo);
    if (!pitch || !midi) {
        setError(QStringLiteral("Cannot audition string %1.").arg(stringNumber));
        return false;
    }
    clearError();
    lastAuditionedString_ = stringNumber;
    lastAuditionedMidi_ = *midi;
    emit auditioned();
    emit auditionRequested(stringNumber, *midi, QString::fromStdString(pitch->toString()));
    return true;
}

bool OpenStringEditorModel::pasteTuningText(const QString& text, const QString& order) {
    const std::optional<core::StringPasteOrder> pasteOrder =
        core::parseName<core::StringPasteOrder>(order.toUtf8().toStdString());
    if (!pasteOrder) {
        setError(QStringLiteral("Unknown string paste order '%1'.").arg(order));
        return false;
    }
    const core::OpenStringPasteResult res =
        session_.pasteText(text.toUtf8().toStdString(), *pasteOrder);
    if (!res.ok) {
        setError(QString::fromStdString(res.error));
        return false;
    }
    clearError();
    emit rowsChanged();
    return true;
}

QString OpenStringEditorModel::apply() {
    const core::Tuning committed = session_.apply();
    clearError();
    emit rowsChanged();
    return QString::fromStdString(committed.toString());
}

void OpenStringEditorModel::cancel() {
    session_.cancel();
    clearError();
    emit rowsChanged();
    emit focusChanged();
}

void OpenStringEditorModel::setError(const QString& message) {
    if (lastError_ == message) {
        return;
    }
    lastError_ = message;
    emit errorChanged();
}

void OpenStringEditorModel::clearError() {
    setError({});
}

} // namespace ghostnote::app
