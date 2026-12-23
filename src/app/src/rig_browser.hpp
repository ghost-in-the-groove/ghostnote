// SPDX-License-Identifier: AGPL-3.0-or-later
// The browser of rigs as one session (ADR-0441, section 4): what the Rig tab
// does while it is open over the strip. Moving through the list puts the rig
// under the caret's track as an audition, choosing replaces the rig shown in one
// step, and every way out (Escape, another tab, track or song, an undo of the
// rig, closing the panel) gives the song's own rig back. It is made when the
// browser first opens and goes when it closes: until then nothing is listed,
// read or timed.
#pragma once

#include <ghostnote/audio/rig_cost.hpp>
#include <ghostnote/core/rig.hpp>

#include "audio_controller.hpp"
#include "rig_browser_list.hpp"
#include "rig_editor.hpp"
#include "rig_library.hpp"
#include "rig_timings.hpp"
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

#include <memory>
#include <optional>
#include <vector>

namespace ghostnote::app {

/// What the rig tab's browser holds while it is open: the list of rigs, the
/// row heard and the player's edits of their own. It acts through a RigEditor
/// (the rig shown, the step "Change rig") and the audio controller the editor
/// holds.
class RigBrowser : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::RigEditor* editor READ editor WRITE setEditor NOTIFY editorChanged)
    Q_PROPERTY(ghostnote::app::RigBrowserList* list READ list CONSTANT)
    /// The folder of the player's rigs; the rigs folder of the app's data
    /// folder until set.
    Q_PROPERTY(QString folder READ folder WRITE setFolder NOTIFY folderChanged)
    /// The row the list's current is on, -1 for none; moving it hears that rig.
    Q_PROPERTY(int current READ current WRITE setCurrent NOTIFY currentChanged)
    /// The name of the rig heard in place of the song's, empty for none.
    Q_PROPERTY(QString heard READ heard NOTIFY heardChanged)
    /// Whether the rig heard is playing (the song plays or Listen runs), and
    /// whether Listen can be asked now; `listenProblem` says why not.
    Q_PROPERTY(bool listening READ listening NOTIFY listenChanged)
    Q_PROPERTY(bool canListen READ canListen NOTIFY listenChanged)
    /// Whether the song plays: the rig moved to is heard as it plays.
    Q_PROPERTY(bool playing READ playing NOTIFY listenChanged)
    Q_PROPERTY(QString listenProblem READ listenProblem NOTIFY listenChanged)
    /// What the last action said the player should read: an error of the
    /// library or of a file, translated; empty for none.
    Q_PROPERTY(QString problem READ problem NOTIFY problemChanged)
    /// Whether the track has a rig to save into the player's own.
    Q_PROPERTY(bool canSave READ canSave NOTIFY listenChanged)

public:
    explicit RigBrowser(QObject* parent = nullptr);
    ~RigBrowser() override;

    [[nodiscard]] RigEditor* editor() const noexcept { return editor_; }
    void setEditor(RigEditor* editor);
    [[nodiscard]] RigBrowserList* list() noexcept { return &list_; }
    [[nodiscard]] QString folder() const { return library_.folder(); }
    void setFolder(const QString& folder);
    [[nodiscard]] int current() const noexcept { return current_; }
    void setCurrent(int row);
    [[nodiscard]] QString heard() const { return heard_; }
    [[nodiscard]] bool listening() const;
    [[nodiscard]] bool canListen() const;
    [[nodiscard]] bool playing() const;
    [[nodiscard]] QString listenProblem() const;
    [[nodiscard]] QString problem() const { return problem_; }
    [[nodiscard]] bool canSave() const;

    /// Lists the library and reads the timings; runs once, when the session
    /// begins (the event loop's next turn), or at once when asked.
    Q_INVOKABLE void start();

    /// Moves the current by `delta` rows, within the list.
    Q_INVOKABLE void step(int delta);
    /// Hears the current rig now, without the wait of a pause in the moving.
    Q_INVOKABLE void hearNow();
    /// Chooses row `row`: puts its rig in the place of the rig shown (one undo
    /// step, "Change rig"), notes it as recent and closes. Returns whether it
    /// did.
    Q_INVOKABLE bool choose(int row);
    /// The same, adding the rig as another one of the track.
    Q_INVOKABLE bool addAnother(int row);
    /// Plays the caret's measure and the three after it through the rig heard.
    Q_INVOKABLE bool listen();
    /// Gives the song's rig back and closes (Escape).
    Q_INVOKABLE void cancel();

    // ---- The player's own rigs ----------------------------------------------------
    Q_INVOKABLE bool toggleFavourite(int row);
    Q_INVOKABLE bool rename(int row, const QString& name);
    Q_INVOKABLE bool setTags(int row, const QString& style, const QString& gain);
    /// Takes the file of row `row` out of the library: its file goes.
    Q_INVOKABLE bool removeRow(int row);
    /// Saves the rig shown into the library under `name`, with the tags; the
    /// file's name, or "" with `problem` saying why.
    Q_INVOKABLE QString saveShown(const QString& name, const QString& style, const QString& gain);
    /// Chooses the rig of the file `path` (Open rig...) and closes.
    Q_INVOKABLE bool openFile(const QString& path);

    /// What kind of thing failed in the library, as the player reads it.
    [[nodiscard]] static QString translated(io::RigLibraryProblem problem);
    /// The library's last error in the player's words; empty for none.
    [[nodiscard]] QString lastFailure() const;

signals:
    void editorChanged();
    void folderChanged();
    void currentChanged();
    void heardChanged();
    void listenChanged();
    void problemChanged();
    /// The browser is to close: Escape, a choice, or a way out.
    void closeRequested();

private:
    void leave();
    void say(const QString& problem);
    void ask(int row);
    void giveBack();
    void checkPlace();
    /// Follows the timings of the editor's audio controller, and costs the list by them.
    void takeTimings();
    void useTimings();
    void checkSong();
    void rowsChanged();
    bool pick(int row, bool replace);
    [[nodiscard]] core::RigTags tagsOf(int row) const;

    QPointer<RigEditor> editor_;
    RigLibrary library_;
    RigBrowserList list_;
    /// The app's own timings, which the costs are worked out from; none while
    /// the browser has no editor with an audio controller.
    QPointer<RigTimings> timings_;
    bool started_ = false;
    bool listing_ = false;
    int current_ = -1;
    QString currentKey_;
    QString heard_;
    QString heardFile_; // its file, empty for one of the program's
    QString problem_;
    // This session asked for an audition and has not given it up.
    bool asked_ = false;
    // The rig and the track the browser opened on: a move of the caret to
    // another is a way out.
    int track_ = -1;
    int rigId_ = 0;
    // The rigs of the track as the song held them at opening: an edit that
    // changes them (an undo, another's change) is a way out; one of notes is not.
    std::vector<core::Rig> baseline_;
    bool choosing_ = false;
    // The way out was taken: closing is asked for once.
    bool left_ = false;
    QTimer pause_;
};

} // namespace ghostnote::app
