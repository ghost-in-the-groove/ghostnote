// SPDX-License-Identifier: AGPL-3.0-or-later
// What the app does after its window loads, from the command line.
#pragma once

#include "accessible_controls.hpp"
#include "caret_editor.hpp"
#include "command_line.hpp"
#include "document_set.hpp"
#include "score_document.hpp"
#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QQuickWindow>
#include <QSGRendererInterface>
#include <QSize>
#include <QString>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>

#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <utility>

namespace ghostnote::app {

class QmlNetworkAccessManagerFactory;

/// The check of one scenario of the smoke test. Copy it into the scenario's
/// steps: the first check of the run that fails is kept, with the scenario's
/// name and the step it came in, so that a failure names where it happened.
class ScenarioCheck {
public:
    ScenarioCheck(QString* problem, QString scenario, const int* step)
        : problem_(problem), scenario_(std::move(scenario)), step_(step) {}

    void operator()(bool ok, const QString& what) const {
        if (!ok && problem_->isEmpty()) {
            *problem_ = QStringLiteral("%1 check failed at step %2: %3")
                            .arg(scenario_)
                            .arg(*step_)
                            .arg(what);
        }
    }
    void operator()(bool ok, const char* what) const { (*this)(ok, QString::fromUtf8(what)); }

private:
    QString* problem_; ///< the run's first failure, where it is kept
    QString scenario_;
    const int* step_; ///< the run's count of steps started
};

/// When a failed check ends the run.
enum class Report {
    AtEnd, ///< once every step has run (the run's `editProblem_`)
    Now,   ///< after the step that failed (the run's `failure_`)
};

/// Prints the outcome of `--smoke-test` ("smoke-test: ok" or "FAILED").
void reportSmokeTest(bool ok, const QString& detail);

/// Drives the window once it has loaded: waits for the file to be laid out
/// and painted, shows the track and view asked for and, for `--smoke-test`
/// and `--screenshot`, checks the outcome and quits. The smoke test also
/// shows the score in every view and with all its tracks, so that every
/// relayout path runs without a screen, moves the playback cursor halfway
/// through the song and clicks on it.
class Startup : public QObject {
public:
    Startup(QQuickWindow* window, StartupOptions options, const bool& qmlWarnings,
            const QmlNetworkAccessManagerFactory* networkFactory = nullptr);

    void start();

protected:
    /// Counts, in the smoke test, the signals QML takes from another thread.
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void tick();
    void queueSteps();
    /// The check of the scenario `name`: one for all its steps.
    [[nodiscard]] ScenarioCheck scenario(QString name, Report report = Report::AtEnd);
    /// A step's wait: false, and the step set to run again, until
    /// `milliseconds` have passed since the first call (`since` starts at -1).
    [[nodiscard]] bool settle(qint64& since, qint64 milliseconds);
    void queueMeasurePopup();
    void queueTuningFields();
    void queueReadingOptions();
    void queueLyricsPopup();
    void queueEffectsPalette();
    void queueMadeOnFirstUse();
    void queueLowerPanel();
    void queueLowerPanelEdges();
    void queuePanelPlaces();
    [[nodiscard]] QVariant lowerPanel(const char* name) const;
    void setLowerPanel(const char* name, const QVariant& value);
    [[nodiscard]] QString renderSignalHops();
    [[nodiscard]] QObject* made(const QString& name) const;
    void queueTrackRow();
    void queueSymbols();
    void queueSymbolClick();
    void queueNoteClick();
    void queueCommands();
    /// Presses and lets go of `key` as the system would, shortcuts included.
    void pressKey(int key, Qt::KeyboardModifiers modifiers = Qt::NoModifier,
                  const QString& text = {});
    /// Types `text` a key at a time.
    void typeText(const QString& text);
    void queueLayoutIssues();
    void queueLayoutSettings();
    void queueDialogMargins();
    void queueLayoutMenu();
    void queueChosenKeys();
    void queueTabOrder();
    void queueSymbolPanel();
    void queueTunerFollowsTrack();
    void queueTunerFits();
    void queueTunerWidens();
    void finish(bool ok, const QString& detail);
    /// What a measuring check does once the window is ready and before the
    /// hold: stops playback, types notes, runs the cycles or minimises the
    /// window, each once. True while one of them runs, the timer stopped.
    [[nodiscard]] bool measureFirst();
    [[nodiscard]] bool measureChat();
    void clickCursor();
    [[nodiscard]] bool uncoverScore();
    [[nodiscard]] bool ensureWindowFocus(qint64& waitStarted);
    void queueCursorAfterEdit();
    void queueHoldStill();
    void queueFollow();
    void queueLoopOnScore();
    void queueParking();
    void queueSoundFont();
    void queueSfz();
    void queueSave();
    void queueAudioExport();
    void queueCrashAfterRecoveryCopy();
    void queueRecover();
    void queueWindowState();
    void queueSongs();
    void queueUpdates();
    void queuePlainText();
    [[nodiscard]] QString overlappingBars() const;
    void drawAFrameIfWaiting(qint64 since);

    QPointer<QQuickWindow> window_;
    StartupOptions options_;
    const bool& qmlWarnings_;
    const QmlNetworkAccessManagerFactory* networkFactory_ = nullptr;
    QPointer<ScoreDocument> score_; ///< the song the window opens with, its first
    QPointer<CaretEditor> editor_;  ///< what is at the shown song's caret
    QPointer<DocumentSet> songs_;   ///< every song open (ADR-0160)
    QString openFailure_;           ///< why a file named did not open
    QTimer timer_;
    QElapsedTimer clock_;
    qint64 stepStarted_ = 0;
    std::deque<std::function<bool()>> steps_; ///< each returns whether it changed the score
    bool waiting_ = false;                    ///< for a layout and a paint
    bool again_ = false;     ///< set by a step that must run again on the next tick
    QString againWhy_;       ///< what a step running again waits for, if it says
    qint64 againSince_ = -1; ///< when that step first asked to run again
    qint64 drawnAt_ = -1;    ///< when the check last drew a frame itself
    int framesDrawn_ = 0;    ///< frames the check drew itself, for the report
    bool laidOut_ = false;
    int paintsBefore_ = 0;
    std::uint64_t layoutsAskedBefore_ = 0; ///< by the step that runs: one waits only for those
    int layouts_ = 0;
    int stepsRun_ = 0;    ///< steps started so far, retries not counted
    QString layoutSteps_; ///< the steps after which each layout came, for the report
    qint64 settledAt_ = -1;
    bool queued_ = false;
    bool played_ = false; ///< `--play` started playback
    bool held_ = false;   ///< `--hold` has held the window open
    QElapsedTimer chatClock_;
    double chatPanelMs_ = 0;
    std::uint64_t chatRevision_ = 0;
    bool chatSent_ = false;
    bool chatAnswered_ = false;
    bool chatDone_ = false;
    bool stopped_ = false;              ///< `--stop-after` has stopped playback
    bool typed_ = false;                ///< `--type-notes` has typed its notes
    bool cycled_ = false;               ///< `--cycles` has run its cycles
    bool minimised_ = false;            ///< `--minimised` has minimised the window
    QPointer<QObject> effectsPanel_;    ///< the note effects palette, watched for `--effects`
    bool effectsOpened_ = false;        ///< whether it has opened
    bool menuOpened_ = false;           ///< whether the menu `--menu` names has opened
    bool commandsOpened_ = false;       ///< whether `--commands` opened the command palette
    QString popupProblem_;              ///< a popup of the caret that left its view
    std::optional<QPointF> cursorRest_; ///< where the playback cursor stood a tick ago
    std::shared_ptr<const core::Song> gripSong_; ///< the song before a drag that Escape ends
    QString editProblem_;                        ///< the first edit check that failed
    QString failure_;                            ///< set by a step that went wrong
    bool recoveryWritten_ = false;               ///< ScoreDocument::recoveryWritten() came
    std::optional<QTemporaryDir> scratch_;       ///< where checks save, made once
    std::optional<bool> saved_;                  ///< what ScoreDocument::saveFinished() last said
    AccessibleControls controls_;                ///< the controls each step shows, held to ADR-0235
    int threadHops_ = 0; ///< signals QML took from another thread (ADR-0265)
    QString tabOrder_;   ///< how the Tab key went round the window, once it did
    std::atomic<QSGRendererInterface::GraphicsApi> graphicsApi_{
        QSGRendererInterface::Unknown}; ///< Qt Quick's chosen backend once initialized
};

} // namespace ghostnote::app
