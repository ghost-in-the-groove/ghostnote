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

namespace ghostnote::app {

class QmlNetworkAccessManagerFactory;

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
    bool played_ = false;               ///< `--play` started playback
    bool held_ = false;                 ///< `--hold` has held the window open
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
    QPointer<QObject> commandPalette_;  ///< the command palette, for its steps
    bool commanding_ = false;           ///< whether the command palette steps run
    int commandMeasure_ = 0;            ///< the measure the palette was asked to go to
    QString popupProblem_;              ///< a popup of the caret that left its view
    std::optional<QPointF> cursorRest_; ///< where the playback cursor stood a tick ago
    int gripMeasure_ = 0;               ///< the measure whose grips are dragged
    LaneWork gripWork_{};               ///< the layout lane before a grip's drag
    std::shared_ptr<const core::Song> gripSong_; ///< the song before a drag that Escape ends
    QPointer<QObject> trackRow_;           ///< the song panel's Track tab, which a mix change keeps
    QString trackName_;                    ///< the first track's name before it was renamed
    int trackProgram_ = -1;                ///< the first track's program before it was changed
    QVariantMap tuningBefore_;             ///< the first track's tuning before it changed
    bool singing_ = false;                 ///< whether the lyrics popup steps run
    std::optional<QStringList> litBefore_; ///< the palette's tiles lit before its steps
    bool measuring_ = false;               ///< whether the measure popup steps run
    std::optional<int> capoBefore_;        ///< the capo the tuning fields showed first
    double heldY_ = 0.0;                   ///< the caret's height on screen before an edit
    double heldTop_ = 0.0;                 ///< its staff's, in staff spaces down the pages
    double heldScroll_ = 0.0;              ///< the view's scroll position before an edit
    double heldZoom_ = 0.0;                ///< and its zoom
    QString heldBy_;                       ///< what the document last held still, if anything
    double followSeconds_ = 0.0;           ///< where `--follow` moved playback to
    int followTicks_ = 0;                  ///< ticks it has moved playback since
    double followScroll_ = 0.0;            ///< the view's scroll once scrolled by hand
    qint64 followWheelAt_ = 0;             ///< when it was scrolled by hand
    int heldMeasure_ = 0;                  ///< the caret's measure before an edit
    int insertions_ = 0;                   ///< measures inserted to take the caret on
    QString editProblem_;                  ///< the first edit check that failed
    QString failure_;                      ///< set by a step that went wrong
    bool recoveryWritten_ = false;         ///< ScoreDocument::recoveryWritten() came
    std::optional<QTemporaryDir> scratch_; ///< where checks save, made once
    std::optional<bool> saved_;            ///< what ScoreDocument::saveFinished() last said
    AccessibleControls controls_;          ///< the controls each step shows, held to ADR-0235
    int threadHops_ = 0;                   ///< signals QML took from another thread (ADR-0265)
    QString tabOrder_;                     ///< how the Tab key went round the window, once it did
    std::atomic<QSGRendererInterface::GraphicsApi> graphicsApi_{
        QSGRendererInterface::Unknown}; ///< Qt Quick's chosen backend once initialized
};

} // namespace ghostnote::app
