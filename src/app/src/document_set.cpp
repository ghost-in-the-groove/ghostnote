// SPDX-License-Identifier: AGPL-3.0-or-later
#include "document_set.hpp"

#include <QClipboard>
#include <QFileInfo>
#include <QGuiApplication>
#include <QQmlEngine>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <utility>

namespace ghostnote::app {

namespace {

/// Whether `a` and `b` name the same file.
bool sameFile(const QUrl& a, const QUrl& b) {
    if (a.isEmpty() || b.isEmpty()) {
        return false;
    }
    if (a.isLocalFile() && b.isLocalFile()) {
        return QFileInfo(a.toLocalFile()) == QFileInfo(b.toLocalFile());
    }
    return a == b;
}

} // namespace

DocumentSet::DocumentSet(QObject* parent) : QAbstractListModel(parent) {
    add();
}

int DocumentSet::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : count();
}

QVariant DocumentSet::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= count()) {
        return {};
    }
    const Entry& entry = entries_[static_cast<std::size_t>(index.row())];
    ScoreDocument* document = entry.document;
    switch (role) {
    case DocumentRole:
        return QVariant::fromValue(document);
    case Qt::DisplayRole:
    case TitleRole: {
        // A song on its way has no title yet: its file's name stands for it.
        if (!document->song() && !entry.opening.isEmpty()) {
            return QFileInfo(entry.opening.toLocalFile()).completeBaseName();
        }
        if (!document->song() && entry.pasting) {
            return tr("Pasted tablature");
        }
        const QString title = document->title();
        return title.isEmpty() ? tr("Untitled") : title;
    }
    case ModifiedRole:
        return document->modified();
    case BusyRole:
        return document->busy() || document->status() == ScoreDocument::Status::Loading;
    default:
        return {};
    }
}

QHash<int, QByteArray> DocumentSet::roleNames() const {
    static const QHash<int, QByteArray> roles{{DocumentRole, "document"},
                                              {TitleRole, "title"},
                                              {ModifiedRole, "modified"},
                                              {BusyRole, "busy"}};
    return roles;
}

void DocumentSet::setCurrentIndex(int index) {
    if (index < 0 || index >= count() || static_cast<std::size_t>(index) == current_) {
        return;
    }
    current_ = static_cast<std::size_t>(index);
    emit currentLeaving();
    emit currentChanged();
}

bool DocumentSet::unsaved() const {
    return std::ranges::any_of(entries_, [](const Entry& entry) {
        return entry.document->modified() || entry.document->saving();
    });
}

ScoreDocument* DocumentSet::at(int index) const {
    return index >= 0 && index < count() ? entries_[static_cast<std::size_t>(index)].document
                                         : nullptr;
}

int DocumentSet::indexOf(const QObject* document) const {
    const auto found = std::ranges::find_if(
        entries_, [document](const Entry& entry) { return entry.document == document; });
    return found == entries_.end() ? -1 : static_cast<int>(found - entries_.begin());
}

int DocumentSet::indexOfFile(const QUrl& file) const {
    const auto found = std::ranges::find_if(entries_, [&file](const Entry& entry) {
        return sameFile(entry.opening, file) || sameFile(entry.recoveringSource, file) ||
               sameFile(entry.document->source(), file) ||
               std::ranges::any_of(entry.saveDestinations,
                                   [&file](const QUrl& target) { return sameFile(target, file); });
    });
    return found == entries_.end() ? -1 : static_cast<int>(found - entries_.begin());
}

int DocumentSet::nextUnsaved() const {
    for (std::size_t i = 0; i < entries_.size(); ++i) {
        const std::size_t index = (current_ + i) % entries_.size();
        const ScoreDocument* document = entries_[index].document;
        if (document->modified() || document->saving()) {
            return static_cast<int>(index);
        }
    }
    return -1;
}

void DocumentSet::open(const QList<QUrl>& files) {
    int shown = -1;
    for (const QUrl& file : files) {
        if (file.isEmpty()) {
            continue;
        }
        int index = indexOfFile(file);
        if (index < 0) {
            ScoreDocument* document = emptyOrNew();
            index = indexOf(document);
            entries_[static_cast<std::size_t>(index)].opening = file;
            // Its load starts now, on a worker: the next file's starts beside it.
            document->open(file);
            rowChanged(document, {TitleRole, BusyRole});
        }
        if (shown < 0) {
            shown = index;
        }
    }
    setCurrentIndex(shown);
}

void DocumentSet::newSong(const QString& presetId) {
    ScoreDocument* document = emptyOrNew();
    document->newSong(presetId);
    setCurrentIndex(indexOf(document));
}

void DocumentSet::newSongFromTemplate(SongTemplateChooser* chooser, const QString& templateId) {
    if (chooser == nullptr) {
        return;
    }
    std::optional<core::Song> song = chooser->createSong(templateId);
    if (!song) {
        emit failed(tr("That template is no longer there. Choose another one."));
        return;
    }
    ScoreDocument* document = emptyOrNew();
    document->startSong(std::move(*song));
    setCurrentIndex(indexOf(document));
}

void DocumentSet::offerAsTemplate(SongTemplateChooser* chooser) const {
    if (chooser == nullptr) {
        return;
    }
    if (const std::shared_ptr<const core::Song> song = current()->song()) {
        chooser->setSourceSong(*song);
    } else {
        chooser->clearSourceSong();
    }
}

void DocumentSet::pasteTablature() {
    const QString text = QGuiApplication::clipboard()->text();
    if (text.trimmed().isEmpty()) {
        emit failed(tr("Nothing was pasted. Copy tablature as text, then paste it here."));
        return;
    }
    openTablature(text);
}

void DocumentSet::openTablature(const QString& text) {
    ScoreDocument* document = emptyOrNew();
    const int index = indexOf(document);
    entries_[static_cast<std::size_t>(index)].pasting = true;
    document->openText(text);
    rowChanged(document, {TitleRole, BusyRole});
    setCurrentIndex(index);
}

QVariantList DocumentSet::recoverable() {
    if (!recoveryListing_) {
        recoveryListing_ = current()->recovery_;
    }
    return ScoreDocument::listRecovery(recoveryListing_.get());
}

bool DocumentSet::recover(const QString& file) {
    if (!recoveryListing_) {
        return false;
    }
    const auto copies = recoveryListing_->left();
    const auto copy = std::ranges::find(copies, file, &RecoveryStore::Copy::file);
    if (copy == copies.end()) {
        return false;
    }
    ScoreDocument* const shown = current();
    ScoreDocument* const document = emptyOrNew();
    const int row = indexOf(document);
    if (!document->recovery_ || !recoveryListing_->transfer(file, *document->recovery_)) {
        if (document != shown) {
            close(row);
        }
        return false;
    }

    auto recovered = *copy;
    if (indexOfFile(recovered.source) >= 0) {
        // Keep both versions editable, but give just one tab the original save path.
        recovered.source.clear();
    }
    entries_[static_cast<std::size_t>(row)].recoveringSource = recovered.source;
    document->load(QUrl::fromLocalFile(file), std::move(recovered));
    setCurrentIndex(row);
    return true;
}

bool DocumentSet::discardRecovery(const QString& file) {
    return recoveryListing_ && recoveryListing_->discard(file);
}

void DocumentSet::close(int index) {
    if (index < 0 || index >= count()) {
        return;
    }
    const auto at = static_cast<std::size_t>(index);
    ScoreDocument* closing = entries_[at].document;
    if (closing == prompting_) {
        prompting_.clear();
        promptingQuit_ = false;
    }
    if (closing == awaitingPath_) {
        awaitingPath_.clear();
        awaitingPathQuit_ = false;
    }
    if (entries_.size() == 1) {
        add(); // the empty song left in its place
    }
    // Closing a song stops its export (ADR-0250), which nothing shows from now.
    if (*audioExporter_ == closing) {
        closing->stopAudioExport();
        audioExporter_->clear();
        emit audioExporterChanged();
    }
    ScoreDocument* const shown = current();
    const std::size_t shownAt = current_;
    beginRemoveRows({}, index, index);
    entries_.erase(entries_.begin() + index);
    // The song shown stays; the one after it takes the place of a song
    // closed while shown, or the one before it at the end of the tabs.
    if (shown == closing) {
        current_ = std::min(at, entries_.size() - 1);
    } else if (current_ > at) {
        --current_;
    }
    endRemoveRows();
    if (current() != shown || current_ != shownAt) {
        emit currentLeaving();
        emit currentChanged();
    }
    emit countChanged();
    updateUnsaved();
    // It goes once the views have let go of it; its jobs end first.
    closing->disconnect(this);
    closing->deleteLater();
}

void DocumentSet::requestClose(int index) {
    if (index < 0 || index >= count()) {
        return;
    }
    setCurrentIndex(index);
    proceedClose(entries_[static_cast<std::size_t>(index)], false);
}

void DocumentSet::requestCloseAll() {
    const int index = nextUnsaved();
    if (index < 0) {
        emit readyToQuit();
        return;
    }
    setCurrentIndex(index);
    proceedClose(entries_[static_cast<std::size_t>(index)], true);
}

void DocumentSet::saveClosing() {
    ScoreDocument* const doc = prompting_.data();
    const bool quitAfter = promptingQuit_;
    prompting_.clear();
    promptingQuit_ = false;
    const int index = indexOf(doc);
    if (doc == nullptr || index < 0) {
        return;
    }
    awaitingPath_ = doc;
    awaitingPathQuit_ = quitAfter;
    if (doc->savesInPlace()) {
        saveTo(doc, doc->source());
        return;
    }
    emit savePathRequested(doc);
}

void DocumentSet::discardClosing() {
    ScoreDocument* const doc = prompting_.data();
    const bool quitAfter = promptingQuit_;
    prompting_.clear();
    promptingQuit_ = false;
    const int index = indexOf(doc);
    if (doc == nullptr || index < 0) {
        return;
    }
    close(index);
    if (quitAfter) {
        requestCloseAll();
    }
}

void DocumentSet::cancelClosing() {
    prompting_.clear();
    promptingQuit_ = false;
}

void DocumentSet::saveTo(ScoreDocument* document, const QUrl& file) {
    const int index = indexOf(document);
    if (document == nullptr || index < 0) {
        if (document == awaitingPath_) {
            awaitingPath_.clear();
            awaitingPathQuit_ = false;
        }
        return;
    }
    const QUrl destination = QUrl::fromLocalFile(ScoreDocument::nativeSavePath(file));
    const int other = indexOfFile(destination);
    if (other >= 0 && other != index) {
        cancelSavePath(document);
        emit failed(tr("This song was not saved. Another tab uses that file. Choose Save as and "
                       "pick a different name."));
        return;
    }
    Entry& entry = entries_[static_cast<std::size_t>(index)];
    if (document == awaitingPath_) {
        entry.closeAfterSave = true;
        entry.quitAfterClose = entry.quitAfterClose || awaitingPathQuit_;
        awaitingPath_.clear();
        awaitingPathQuit_ = false;
    }
    entry.saveDestinations.push_back(destination);
    document->save(destination);
}

void DocumentSet::cancelSavePath(ScoreDocument* document) {
    if (document == awaitingPath_) {
        awaitingPath_.clear();
        awaitingPathQuit_ = false;
    }
}

void DocumentSet::showNext() {
    setCurrentIndex(static_cast<int>((current_ + 1) % entries_.size()));
}

void DocumentSet::showPrevious() {
    setCurrentIndex(static_cast<int>((current_ + entries_.size() - 1) % entries_.size()));
}

void DocumentSet::setRecoveryFolder(const QString& folder) {
    if (folder == recoveryFolder_) {
        return;
    }
    recoveryFolder_ = folder;
    recoveryListing_.reset();
    for (const Entry& entry : entries_) {
        entry.document->setRecoveryFolder(folder);
    }
    emit recoveryFolderChanged();
}

ScoreDocument* DocumentSet::audioExporter() const {
    ScoreDocument* const exporter = audioExporter_->data();
    return exporter != nullptr && exporter->audioExporting() ? exporter : nullptr;
}

ScoreDocument* DocumentSet::add() {
    auto* document = new ScoreDocument(this);
    // Handed to QML by at() and current, and deleted by close() only.
    QQmlEngine::setObjectOwnership(document, QQmlEngine::CppOwnership);
    document->shareClipboard(clipboard_);
    document->shareAudioExport(audioExporter_);
    connect(document, &ScoreDocument::audioExportChanged, this, &DocumentSet::audioExporterChanged);
    document->setRecoveryFolder(recoveryFolder_);
    connect(document, &ScoreDocument::songChanged, this,
            [this, document] { rowChanged(document, {TitleRole}); });
    connect(document, &ScoreDocument::sourceChanged, this,
            [this, document] { rowChanged(document, {TitleRole}); });
    connect(document, &ScoreDocument::busyChanged, this,
            [this, document] { rowChanged(document, {BusyRole}); });
    connect(document, &ScoreDocument::statusChanged, this,
            [this, document] { statusChanged(document); });
    connect(document, &ScoreDocument::recoveryFinished, this,
            [this, document](const QString& file, bool recovered) {
                const int row = indexOf(document);
                if (row >= 0) {
                    entries_[static_cast<std::size_t>(row)].recoveringSource.clear();
                }
                if (!recovered && recoveryListing_ && document->recovery_) {
                    document->recovery_->transfer(file, *recoveryListing_);
                }
                emit recoveryFinished(file, recovered);
            });
    const auto savedChanged = [this, document] {
        rowChanged(document, {ModifiedRole});
        updateUnsaved();
    };
    connect(document, &ScoreDocument::historyChanged, this, savedChanged);
    connect(document, &ScoreDocument::savingChanged, this, savedChanged);
    connect(
        document, &ScoreDocument::saveFinished, this,
        [this, document](const QUrl& file, bool saved) { onSaveFinished(document, file, saved); });
    // What one song copies, the others can paste.
    connect(document, &ScoreDocument::clipboardChanged, this, [this, document] {
        if (relaying_) {
            return;
        }
        relaying_ = true;
        for (const Entry& entry : entries_) {
            if (entry.document != document) {
                emit entry.document->clipboardChanged();
            }
        }
        relaying_ = false;
    });
    const int row = count();
    beginInsertRows({}, row, row);
    entries_.push_back(Entry{.document = document});
    endInsertRows();
    emit countChanged();
    return document;
}

ScoreDocument* DocumentSet::emptyOrNew() {
    return isEmpty(current()) ? current() : add();
}

bool DocumentSet::isEmpty(const ScoreDocument* document) {
    return !document->song() && document->status() != ScoreDocument::Status::Loading;
}

void DocumentSet::rowChanged(const ScoreDocument* document, const QList<int>& roles) {
    const int row = indexOf(document);
    if (row >= 0) {
        const QModelIndex changed = index(row);
        emit dataChanged(changed, changed, roles);
    }
}

void DocumentSet::statusChanged(ScoreDocument* document) {
    const int row = indexOf(document);
    if (row < 0) {
        return;
    }
    Entry& entry = entries_[static_cast<std::size_t>(row)];
    const ScoreDocument::Status status = document->status();
    if (status == ScoreDocument::Status::Loading) {
        return;
    }
    const QUrl opening = std::exchange(entry.opening, QUrl());
    const bool pasting = std::exchange(entry.pasting, false);
    if (status != ScoreDocument::Status::Error) {
        rowChanged(document, {TitleRole, BusyRole});
        return;
    }
    if ((opening.isEmpty() && !pasting) || document->song()) {
        emit failed(document->errorMessage());
        return;
    }
    // A file that did not open, or text without tablature: its song goes again.
    // What went wrong is part of a sentence here, whose full stop is its own.
    QString why = document->errorMessage();
    if (why.endsWith(QLatin1Char('.')) && !why.endsWith(QStringLiteral(".."))) {
        why.chop(1);
    }
    emit failed(
        pasting ? tr("Pasted text: %1. Copy the full tablature, including the string lines, and "
                     "try again.")
                      .arg(why)
                : tr("%1: %2. Check the file and open it again. Other tabs are unchanged.")
                      .arg(QFileInfo(opening.toLocalFile()).fileName(), why));
    close(row);
}

void DocumentSet::proceedClose(Entry& entry, bool quitAfter) {
    ScoreDocument* const document = entry.document;
    if (document->saving()) {
        entry.closeAfterSave = true;
        entry.quitAfterClose = entry.quitAfterClose || quitAfter;
        return;
    }
    const int index = indexOf(document);
    if (!document->modified()) {
        close(index);
        if (quitAfter) {
            requestCloseAll();
        }
        return;
    }
    setCurrentIndex(index);
    prompting_ = document;
    promptingQuit_ = quitAfter;
    emit promptUnsaved(document);
}

void DocumentSet::onSaveFinished(ScoreDocument* document, const QUrl& file, bool saved) {
    const int index = indexOf(document);
    if (index < 0) {
        return;
    }
    Entry& entry = entries_[static_cast<std::size_t>(index)];
    const auto destination = std::ranges::find(entry.saveDestinations, file);
    if (destination != entry.saveDestinations.end()) {
        entry.saveDestinations.erase(destination);
    }
    if (!saved) {
        entry.closeAfterSave = false;
        entry.quitAfterClose = false;
        return;
    }
    if (document->saving() || !entry.closeAfterSave) {
        return;
    }
    const bool quitAfter = entry.quitAfterClose;
    entry.closeAfterSave = false;
    entry.quitAfterClose = false;
    proceedClose(entry, quitAfter);
}

void DocumentSet::updateUnsaved() {
    const bool now = unsaved();
    if (now != unsaved_) {
        unsaved_ = now;
        emit unsavedChanged();
    }
}

} // namespace ghostnote::app
