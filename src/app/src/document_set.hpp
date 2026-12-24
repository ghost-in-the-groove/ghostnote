// SPDX-License-Identifier: AGPL-3.0-or-later
// The songs open in the window, one of them shown (ADR-0160).
#pragma once

#include <ghostnote/core/clipboard.hpp>

#include "score_document.hpp"
#include "song_template_chooser.hpp"
#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QList>
#include <QPointer>
#include <QString>
#include <QUrl>
#include <QVariant>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <memory>
#include <vector>

namespace ghostnote::app {

/// The songs open in the window, each a ScoreDocument of its own, and the one
/// shown (ADR-0160). It always holds one song at least: an empty one while no
/// song is open, which the next song opened or made goes into.
///
/// Files opened together each start loading at once, so they load in
/// parallel on the worker threads; the first is shown while it loads. A file
/// already open is shown instead of opened again, and one that does not open
/// closes again, saying why through failed(). Every song's editing session
/// copies into and pastes from clipboard(), so measures copied in one song
/// are pasted in any other.
///
/// As a list model it has a row per song, in the order of the tabs, with the
/// roles `document`, `title`, `modified` (unsaved changes) and `busy`.
class DocumentSet : public QAbstractListModel {
    Q_OBJECT
    QML_ELEMENT
    /// The song shown.
    Q_PROPERTY(ghostnote::app::ScoreDocument* current READ current NOTIFY currentChanged)
    Q_PROPERTY(int currentIndex READ currentIndex WRITE setCurrentIndex NOTIFY currentChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    /// Whether a song has changes no file holds, or a save being written.
    Q_PROPERTY(bool unsaved READ unsaved NOTIFY unsavedChanged)
    /// The song whose audio export is rendered or waits to be, shown or not;
    /// null when none is (ADR-0250).
    Q_PROPERTY(
        ghostnote::app::ScoreDocument* audioExporter READ audioExporter NOTIFY audioExporterChanged)
    /// Where the songs are copied while they have unsaved changes (ADR-0106).
    Q_PROPERTY(QString recoveryFolder READ recoveryFolder WRITE setRecoveryFolder NOTIFY
                   recoveryFolderChanged)

public:
    enum Role : int {
        DocumentRole = Qt::UserRole + 1,
        TitleRole,
        ModifiedRole,
        BusyRole,
    };

    explicit DocumentSet(QObject* parent = nullptr);

    [[nodiscard]] int rowCount(const QModelIndex& parent = {}) const override;
    [[nodiscard]] QVariant data(const QModelIndex& index, int role) const override;
    [[nodiscard]] QHash<int, QByteArray> roleNames() const override;

    [[nodiscard]] ScoreDocument* current() const { return entries_[current_].document; }
    [[nodiscard]] int currentIndex() const { return static_cast<int>(current_); }
    /// Shows song `index`; one out of range changes nothing.
    void setCurrentIndex(int index);
    [[nodiscard]] int count() const { return static_cast<int>(entries_.size()); }
    [[nodiscard]] bool unsaved() const;
    [[nodiscard]] ScoreDocument* audioExporter() const;

    /// Song `index`, in the order of the tabs; null out of range.
    Q_INVOKABLE [[nodiscard]] ghostnote::app::ScoreDocument* at(int index) const;
    /// Where `document` is among the songs; -1 when it is not one of them.
    Q_INVOKABLE [[nodiscard]] int indexOf(const QObject* document) const;
    /// The song read from `file`, or being opened from it; -1 when none is.
    Q_INVOKABLE [[nodiscard]] int indexOfFile(const QUrl& file) const;
    /// The first song with unsaved changes or a save being written, from the
    /// one shown on round to the one before it; -1 when none has.
    Q_INVOKABLE [[nodiscard]] int nextUnsaved() const;

    /// Opens each of `files` (file: URLs) in a song of its own, all at once,
    /// and shows the first: a file already open is shown again, not opened
    /// twice, and the first one new goes into the song shown when that one is
    /// empty. Each song is shown loading until its pages are laid out.
    Q_INVOKABLE void open(const QList<QUrl>& files);
    /// Starts a new song of the instrument preset `presetId`
    /// (ScoreDocument::newSong()) and shows it: in the song shown when that
    /// one is empty, else in one of its own after the others.
    Q_INVOKABLE void newSong(const QString& presetId);
    /// Starts a new song from the template `templateId` of `chooser`, built in
    /// or personal (ADR-0439), and shows it, as newSong() does. A template that
    /// is not there opens nothing and says so through failed().
    Q_INVOKABLE void newSongFromTemplate(ghostnote::app::SongTemplateChooser* chooser,
                                         const QString& templateId);
    /// Gives `chooser` a copy of the song shown, which it can save as a
    /// template; none while no song is open.
    Q_INVOKABLE void offerAsTemplate(ghostnote::app::SongTemplateChooser* chooser) const;
    /// Opens the text the system clipboard holds as text tablature
    /// (openTablature()); an empty clipboard opens nothing and says so
    /// through failed().
    Q_INVOKABLE void pasteTablature();
    /// Reads `text` as text tablature in a song of its own
    /// (ScoreDocument::openText()) and shows it: in the song shown when that
    /// one is empty, else after the others. Text without a staff closes its
    /// song again, saying why through failed().
    Q_INVOKABLE void openTablature(const QString& text);
    /// The copies an earlier run left in recoveryFolder()
    /// (ScoreDocument::recoverable()).
    Q_INVOKABLE QVariantList recoverable();
    /// Opens a copy recoverable() offered in a song of its own, shown, as the
    /// song it was (ScoreDocument::recover()).
    Q_INVOKABLE bool recover(const QString& file);
    /// Removes a copy recoverable() offered.
    Q_INVOKABLE bool discardRecovery(const QString& file);
    /// Closes song `index` as it is, unsaved changes and all: the window asks
    /// first. Its recovery copy goes with it. The song after it is shown when
    /// it was (the one before, for the last), and closing the only song leaves
    /// an empty one in its place.
    Q_INVOKABLE void close(int index);
    /// Asks to close song `index`, prompting when modified or waiting when a
    /// save is in flight.
    Q_INVOKABLE void requestClose(int index);
    /// Asks to close every unsaved song in turn before quitting, emitting
    /// readyToQuit() once none remain unsaved or saving.
    Q_INVOKABLE void requestCloseAll();
    /// Saves the document currently prompted by promptUnsaved(), or emits
    /// savePathRequested() if it has no file yet.
    Q_INVOKABLE void saveClosing();
    /// Discards unsaved changes on the document currently prompted and closes it.
    Q_INVOKABLE void discardClosing();
    /// Cancels the active unsaved-changes prompt without closing.
    Q_INVOKABLE void cancelClosing();
    /// Saves `document` to `file`, closing it afterwards when `document` was
    /// awaiting a path for a pending close or quit.
    Q_INVOKABLE void saveTo(ghostnote::app::ScoreDocument* document, const QUrl& file);
    /// Cancels a pending save-as request for `document`.
    Q_INVOKABLE void cancelSavePath(ghostnote::app::ScoreDocument* document);
    /// Shows the next song, after the last the first; and the previous one.
    Q_INVOKABLE void showNext();
    Q_INVOKABLE void showPrevious();

    [[nodiscard]] QString recoveryFolder() const { return recoveryFolder_; }
    void setRecoveryFolder(const QString& folder);

    /// What every song's editing session copies into and pastes from.
    [[nodiscard]] const std::shared_ptr<core::Clipboard>& clipboard() const noexcept {
        return clipboard_;
    }

signals:
    /// Just before currentChanged(), while what shows the song still reads the
    /// one before: what will not show the next one can go.
    void currentLeaving();
    void currentChanged();
    void countChanged();
    void unsavedChanged();
    void audioExporterChanged();
    void recoveryFolderChanged();
    void recoveryFinished(const QString& file, bool recovered);
    /// Requests the UI to ask the user whether to save, discard, or cancel
    /// closing `document`.
    void promptUnsaved(ghostnote::app::ScoreDocument* document);
    /// Requests the UI to choose a save destination for `document` before
    /// closing it.
    void savePathRequested(ghostnote::app::ScoreDocument* document);
    /// Emitted by requestCloseAll() once every document is saved or closed.
    void readyToQuit();
    /// Something a song could not do, with the reason to show: a file that
    /// did not open ("missing.gp: The file could not be read."), its song
    /// closed again, or a score that could not be laid out.
    void failed(const QString& message);

private:
    /// A song and the file it is being opened from, if any, or whether it is
    /// being read from text pasted.
    struct Entry {
        ScoreDocument* document = nullptr; // a child of this set
        QUrl opening{};
        QUrl recoveringSource{};
        std::vector<QUrl> saveDestinations{};
        bool pasting = false;
        bool closeAfterSave = false;
        bool quitAfterClose = false;
    };

    /// A new empty song, its signals followed, at the end of the tabs.
    ScoreDocument* add();
    /// The song shown when it is empty, else a new one after the others.
    ScoreDocument* emptyOrNew();
    /// Whether `document` holds no song and none is on its way.
    [[nodiscard]] static bool isEmpty(const ScoreDocument* document);
    /// Tells the views that `document`'s row changed in `roles`.
    void rowChanged(const ScoreDocument* document, const QList<int>& roles);
    /// A song's status changed: a file opened, or failed to.
    void statusChanged(ScoreDocument* document);
    /// Continues or prompts closing `entry`; emits promptUnsaved() if modified.
    void proceedClose(Entry& entry, bool quitAfter);
    /// Handles save completion for a document with a deferred close.
    void onSaveFinished(ScoreDocument* document, const QUrl& file, bool saved);
    /// Tells unsavedChanged() when unsaved() is no longer what it was.
    void updateUnsaved();

    std::vector<Entry> entries_; ///< in the order of the tabs, never empty
    std::size_t current_ = 0;
    QString recoveryFolder_;
    std::shared_ptr<RecoveryStore> recoveryListing_;
    std::shared_ptr<core::Clipboard> clipboard_ = std::make_shared<core::Clipboard>();
    /// The song that exported as audio last, told to every song.
    std::shared_ptr<QPointer<ScoreDocument>> audioExporter_ =
        std::make_shared<QPointer<ScoreDocument>>();
    QPointer<ScoreDocument> prompting_;
    bool promptingQuit_ = false;
    QPointer<ScoreDocument> awaitingPath_;
    bool awaitingPathQuit_ = false;
    bool unsaved_ = false;  ///< unsaved() as last told
    bool relaying_ = false; ///< telling the songs that the clipboard changed
};

} // namespace ghostnote::app
