// SPDX-License-Identifier: AGPL-3.0-or-later
// Reactive per-string open-tuning editor model with numbered rows, keyboard
// navigation, audition request, staged edits and validated paste (IT-06).
#pragma once

#include <ghostnote/core/open_string_editor.hpp>

#include <QObject>
#include <QString>
#include <QVariantList>

namespace ghostnote::app {

/// Exposes core::OpenStringEditorSession as numbered physical rows 1..N while
/// keeping changes staged until apply() and rejecting invalid pastes cleanly.
class OpenStringEditorModel : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList rows READ rows NOTIFY rowsChanged)
    Q_PROPERTY(int stringCount READ stringCount NOTIFY rowsChanged)
    Q_PROPERTY(int focusedString READ focusedString NOTIFY focusChanged)
    Q_PROPERTY(bool hasStagedChanges READ hasStagedChanges NOTIFY rowsChanged)
    Q_PROPERTY(QString stagedTuningText READ stagedTuningText NOTIFY rowsChanged)
    Q_PROPERTY(QString originalTuningText READ originalTuningText NOTIFY rowsChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY errorChanged)
    Q_PROPERTY(int lastAuditionedString READ lastAuditionedString NOTIFY auditioned)
    Q_PROPERTY(int lastAuditionedMidi READ lastAuditionedMidi NOTIFY auditioned)

public:
    explicit OpenStringEditorModel(QObject* parent = nullptr);

    void load(const core::Tuning& tuning);

    [[nodiscard]] QVariantList rows() const;
    [[nodiscard]] int stringCount() const noexcept { return session_.stringCount(); }
    [[nodiscard]] int focusedString() const noexcept { return session_.focusedString(); }
    [[nodiscard]] bool hasStagedChanges() const noexcept { return session_.hasStagedChanges(); }
    [[nodiscard]] QString stagedTuningText() const;
    [[nodiscard]] QString originalTuningText() const;
    [[nodiscard]] QString lastError() const { return lastError_; }
    [[nodiscard]] int lastAuditionedString() const noexcept { return lastAuditionedString_; }
    [[nodiscard]] int lastAuditionedMidi() const noexcept { return lastAuditionedMidi_; }

    Q_INVOKABLE bool loadTuningText(const QString& tuningText);
    Q_INVOKABLE bool setRowStep(int stringNumber, int stepIndex);
    Q_INVOKABLE bool setRowAlter(int stringNumber, int alter);
    Q_INVOKABLE bool setRowOctave(int stringNumber, int octave);
    Q_INVOKABLE bool stepRowSemitones(int stringNumber, int delta);

    Q_INVOKABLE void setFocusedString(int stringNumber);
    Q_INVOKABLE void focusNext();
    Q_INVOKABLE void focusPrevious();

    Q_INVOKABLE bool auditionString(int stringNumber, int capo = 0);
    Q_INVOKABLE bool pasteTuningText(const QString& text,
                                     const QString& order = QStringLiteral("lowest-to-highest"));
    Q_INVOKABLE QString apply();
    Q_INVOKABLE void cancel();

signals:
    void rowsChanged();
    void focusChanged();
    void errorChanged();
    void auditioned();
    void auditionRequested(int stringNumber, int midiNumber, const QString& pitchText);

private:
    void setError(const QString& message);
    void clearError();

    core::OpenStringEditorSession session_{};
    QString lastError_{};
    int lastAuditionedString_ = 0;
    int lastAuditionedMidi_ = -1;
};

} // namespace ghostnote::app
