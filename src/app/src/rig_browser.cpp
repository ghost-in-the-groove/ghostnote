// SPDX-License-Identifier: AGPL-3.0-or-later
#include "rig_browser.hpp"

#include <ghostnote/core/names.hpp>
#include <ghostnote/core/rig_library.hpp>
#include <ghostnote/core/song.hpp>

#include "score_document.hpp"
#include <QCoreApplication>

#include <algorithm>
#include <utility>

namespace ghostnote::app {

namespace {

// How long a library rig waits, after the last move, to be read: moving down
// a list opens one file, not thirty. A built-in is asked for at once; the
// audio controller waits its own 120 ms after that.
constexpr int kReadPauseMs = 60;

} // namespace

RigBrowser::RigBrowser(QObject* parent) : QObject(parent) {
    list_.setLibrary(&library_);
    pause_.setSingleShot(true);
    pause_.setInterval(kReadPauseMs);
    connect(&pause_, &QTimer::timeout, this, [this] { ask(current_); });
    connect(&list_, &RigBrowserList::countChanged, this, &RigBrowser::rowsChanged);
    connect(&library_, &RigLibrary::problemChanged, this, [this] {
        if (!library_.problem().isEmpty()) {
            say(translated(library_.problemKind()));
        }
    });
    // The listing and the timings start on the event loop's next turn, once a
    // folder set by the caller is known.
    QMetaObject::invokeMethod(this, &RigBrowser::start, Qt::QueuedConnection);
}

RigBrowser::~RigBrowser() {
    giveBack();
}

void RigBrowser::setFolder(const QString& folder) {
    if (folder == library_.folder()) {
        return;
    }
    listing_ = true; // setting a folder lists it
    library_.setFolder(folder);
    emit folderChanged();
}

void RigBrowser::start() {
    if (started_) {
        return;
    }
    started_ = true;
    if (!listing_) {
        listing_ = true;
        library_.refresh();
    }
}

void RigBrowser::takeTimings() {
    AudioController* audio = editor_ ? editor_->audio() : nullptr;
    RigTimings* now = audio != nullptr ? audio->rigTimings() : nullptr;
    if (now == timings_) {
        return;
    }
    if (timings_) {
        disconnect(timings_, nullptr, this, nullptr);
    }
    timings_ = now;
    if (timings_) {
        connect(timings_, &RigTimings::changed, this, &RigBrowser::useTimings);
    }
    useTimings();
}

void RigBrowser::useTimings() {
    if (timings_) {
        list_.setCosts(timings_->store(), timings_->sampleRate());
    } else {
        list_.setCosts(nullptr);
    }
}

void RigBrowser::setEditor(RigEditor* editor) {
    if (editor_ == editor) {
        return;
    }
    giveBack();
    if (editor_) {
        disconnect(editor_, nullptr, this, nullptr);
    }
    editor_ = editor;
    track_ = -1;
    rigId_ = 0;
    baseline_.clear();
    if (editor_) {
        track_ = editor_->track();
        rigId_ = editor_->rigId();
        if (const core::Song* song =
                editor_->document() ? editor_->document()->editedSong() : nullptr;
            song != nullptr && track_ >= 0 &&
            static_cast<std::size_t>(track_) < song->trackCount()) {
            baseline_ = song->track(static_cast<std::size_t>(track_)).rigs();
        }
        // A rig heard on a snapshot's account gives way to the browser's.
        editor_->back();
        connect(editor_, &RigEditor::audioChanged, this, &RigBrowser::takeTimings);
        connect(editor_, &RigEditor::placeChanged, this, &RigBrowser::checkPlace);
        connect(editor_, &RigEditor::rigsChanged, this, &RigBrowser::listenChanged);
        if (ScoreDocument* document = editor_->document()) {
            connect(document, &ScoreDocument::songChanged, this, &RigBrowser::checkSong);
            connect(document, &ScoreDocument::songReplaced, this, &RigBrowser::leave);
            connect(document, &ScoreDocument::caretChanged, this, &RigBrowser::listenChanged);
        }
        if (AudioController* audio = editor_->audio()) {
            connect(audio, &AudioController::auditionChanged, this, [this] {
                AudioController* now = editor_ ? editor_->audio() : nullptr;
                if (asked_ && now != nullptr && !now->auditioning()) {
                    asked_ = false;
                    heard_.clear();
                    emit heardChanged();
                }
                emit listenChanged();
            });
            connect(audio, &AudioController::listeningChanged, this, &RigBrowser::listenChanged);
            connect(audio, &AudioController::playingSongChanged, this, &RigBrowser::listenChanged);
            connect(audio, &AudioController::auditionLost, this,
                    [this](const QString& why) { say(why); });
        }
    }
    takeTimings();
    emit editorChanged();
    emit listenChanged(); // canSave and the rest are the new editor's
}

bool RigBrowser::listening() const {
    const AudioController* audio = editor_ ? editor_->audio() : nullptr;
    return audio != nullptr && audio->listening();
}

QString RigBrowser::listenProblem() const {
    const AudioController* audio = editor_ ? editor_->audio() : nullptr;
    if (audio == nullptr || editor_ == nullptr || !editor_->ready()) {
        return tr("Put the caret on a track first.");
    }
    return audio->listenProblem(editor_->track());
}

bool RigBrowser::playing() const {
    const AudioController* audio = editor_ ? editor_->audio() : nullptr;
    return audio != nullptr && audio->playingSong();
}

bool RigBrowser::canListen() const {
    const AudioController* audio = editor_ ? editor_->audio() : nullptr;
    return audio != nullptr && current_ >= 0 && !audio->playingSong() && listenProblem().isEmpty();
}

bool RigBrowser::canSave() const {
    return editor_ != nullptr && editor_->hasRig();
}

void RigBrowser::say(const QString& problem) {
    if (problem != problem_) {
        problem_ = problem;
        emit problemChanged();
    }
}

void RigBrowser::setCurrent(int row) {
    row = row >= 0 && row < list_.count() ? row : -1;
    const QString key = list_.keyAt(row);
    if (row == current_ && key == currentKey_) {
        return;
    }
    current_ = row;
    currentKey_ = key;
    emit currentChanged();
    emit listenChanged();
    if (row < 0) {
        pause_.stop();
        giveBack();
        return;
    }
    // A built-in is asked for at once, a file after a pause in the moving.
    if (list_.builtinAt(row)) {
        pause_.stop();
        ask(row);
    } else {
        pause_.start();
    }
}

void RigBrowser::step(int delta) {
    if (list_.count() == 0) {
        return;
    }
    const int from = current_ < 0 ? (delta > 0 ? -1 : list_.count()) : current_;
    setCurrent(std::clamp(from + delta, 0, list_.count() - 1));
}

void RigBrowser::hearNow() {
    if (pause_.isActive()) {
        pause_.stop();
        ask(current_);
    }
}

void RigBrowser::ask(int row) {
    AudioController* audio = editor_ ? editor_->audio() : nullptr;
    if (audio == nullptr || editor_ == nullptr || !editor_->ready() || row < 0) {
        return;
    }
    QStringList warnings;
    std::optional<core::Rig> rig = list_.rigAt(row, &warnings);
    if (!rig) {
        say(lastFailure());
        return;
    }
    say(warnings.isEmpty()
            ? QString()
            : tr("The file opened with warnings; the first: %1").arg(warnings.front()));
    // The rig keeps the identifier the track's rig has, as choosing it would.
    rig->id = static_cast<core::RigId>(editor_->rigId());
    audio->auditionRig(editor_->track(), *rig);
    asked_ = true;
    heard_ = list_.data(list_.index(row), RigBrowserList::NameRole).toString();
    heardFile_ = list_.fileAt(row);
    emit heardChanged();
    emit listenChanged();
}

void RigBrowser::giveBack() {
    pause_.stop();
    if (asked_) {
        asked_ = false;
        if (AudioController* audio = editor_ ? editor_->audio() : nullptr) {
            audio->endAudition();
        }
        if (!heard_.isEmpty()) {
            heard_.clear();
            emit heardChanged();
        }
    }
}

bool RigBrowser::listen() {
    AudioController* audio = editor_ ? editor_->audio() : nullptr;
    if (audio == nullptr || !canListen()) {
        return false;
    }
    hearNow();
    return audio->listenToAudition();
}

void RigBrowser::leave() {
    if (choosing_ || left_) {
        return;
    }
    left_ = true;
    giveBack();
    if (editor_) {
        editor_->setBrowsing(false);
    }
    emit closeRequested();
}

void RigBrowser::cancel() {
    leave();
}

void RigBrowser::checkPlace() {
    if (choosing_ || editor_ == nullptr) {
        return;
    }
    if (!editor_->ready() || editor_->track() != track_ || editor_->rigId() != rigId_) {
        leave();
    }
}

void RigBrowser::checkSong() {
    if (choosing_ || editor_ == nullptr) {
        return;
    }
    const core::Song* song = editor_->document() ? editor_->document()->editedSong() : nullptr;
    if (song == nullptr || track_ < 0 || static_cast<std::size_t>(track_) >= song->trackCount()) {
        leave();
        return;
    }
    if (song->track(static_cast<std::size_t>(track_)).rigs() != baseline_) {
        leave();
    }
}

void RigBrowser::rowsChanged() {
    // The list changed (a filter, an edit, a listing): the current follows its rig.
    const int row = list_.rowOf(currentKey_);
    if (row == current_) {
        return;
    }
    current_ = row;
    if (row < 0) {
        currentKey_.clear();
        pause_.stop();
        giveBack();
    }
    emit currentChanged();
    emit listenChanged();
}

core::RigTags RigBrowser::tagsOf(int row) const {
    const QModelIndex at = list_.index(row);
    return core::RigTags{.style = core::parseName<core::RigStyle>(
                             list_.data(at, RigBrowserList::StyleRole).toString().toStdString()),
                         .gain = core::parseName<core::RigGain>(
                             list_.data(at, RigBrowserList::GainRole).toString().toStdString())};
}

bool RigBrowser::pick(int row, bool replace) {
    if (editor_ == nullptr || row < 0 || row >= list_.count()) {
        return false;
    }
    QStringList warnings;
    std::optional<core::Rig> rig = list_.rigAt(row, &warnings);
    if (!rig) {
        say(list_.usableAt(row) ? lastFailure() : tr("This file cannot be read as a rig."));
        return false;
    }
    const QString file = list_.fileAt(row);
    const QString message =
        warnings.isEmpty()
            ? QString()
            : tr("The file opened with warnings; the first: %1").arg(warnings.front());
    choosing_ = true;
    std::size_t lost = 0;
    bool done = false;
    if (replace) {
        lost = editor_->lanesLostBy(*rig);
        done = editor_->chooseRig(std::move(*rig)).has_value();
    } else {
        done = editor_->addRig(std::move(*rig));
    }
    choosing_ = false;
    if (!done) {
        return false;
    }
    if (!file.isEmpty()) {
        library_.noteRecent(file);
    }
    editor_->announceChange(lost, message);
    leave();
    return true;
}

bool RigBrowser::choose(int row) {
    return pick(row, true);
}

bool RigBrowser::addAnother(int row) {
    return pick(row, false);
}

bool RigBrowser::toggleFavourite(int row) {
    const QString file = list_.fileAt(row);
    if (file.isEmpty()) {
        return false;
    }
    const bool now = list_.data(list_.index(row), RigBrowserList::FavouriteRole).toBool();
    const bool ok = library_.setFavourite(file, !now);
    say(ok ? QString() : lastFailure());
    return ok;
}

bool RigBrowser::rename(int row, const QString& name) {
    const QString file = list_.fileAt(row);
    if (file.isEmpty()) {
        return false;
    }
    const bool ok = library_.rename(file, name);
    say(ok ? QString() : lastFailure());
    if (ok && !heard_.isEmpty() && heardFile_ == file) {
        heard_ = name;
        emit heardChanged();
    }
    return ok;
}

bool RigBrowser::setTags(int row, const QString& style, const QString& gain) {
    const QString file = list_.fileAt(row);
    if (file.isEmpty()) {
        return false;
    }
    const bool ok = library_.setTags(file, style, gain);
    say(ok ? QString() : lastFailure());
    return ok;
}

bool RigBrowser::removeRow(int row) {
    const QString file = list_.fileAt(row);
    if (file.isEmpty()) {
        return false;
    }
    const bool ok = library_.remove(file);
    say(ok ? QString() : lastFailure());
    return ok;
}

QString RigBrowser::saveShown(const QString& name, const QString& style, const QString& gain) {
    std::optional<core::Rig> rig = editor_ ? editor_->shownRig() : std::nullopt;
    if (!rig) {
        say(tr("The track has no rig to save."));
        return {};
    }
    const QString trimmed = name.trimmed();
    if (trimmed.isEmpty()) {
        say(tr("A rig needs a name."));
        return {};
    }
    rig->name = trimmed.toStdString();
    const core::RigTags tags{.style = core::parseName<core::RigStyle>(style.toStdString()),
                             .gain = core::parseName<core::RigGain>(gain.toStdString())};
    const QString file = library_.saveRig(*rig, tags);
    say(file.isEmpty() ? lastFailure() : QString());
    return file;
}

bool RigBrowser::openFile(const QString& path) {
    if (editor_ == nullptr) {
        return false;
    }
    choosing_ = true;
    const QVariantMap result = editor_->chooseRigFile(path);
    choosing_ = false;
    if (!result.value(QStringLiteral("ok")).toBool()) {
        say(result.value(QStringLiteral("message")).toString());
        return false;
    }
    leave();
    return true;
}

QString RigBrowser::translated(io::RigLibraryProblem problem) {
    using Kind = io::RigLibraryProblem;
    switch (problem) {
    case Kind::ReadFile:
        return tr("Could not read the size or date of a rig file.");
    case Kind::MakeFolder:
        return tr("Could not make the folder of your rigs.");
    case Kind::WriteIndex:
        return tr("Could not write the list of your rigs.");
    case Kind::NoSuchFile:
        return tr("That rig is no longer in your library.");
    case Kind::Open:
        return tr("Could not open the rig's file.");
    case Kind::Write:
        return tr("Could not write the rig's file.");
    case Kind::List:
        return tr("Could not list your rigs.");
    case Kind::Save:
        return tr("Could not save the rig.");
    case Kind::Delete:
        return tr("Could not delete the rig's file.");
    case Kind::NoName:
        return tr("A rig needs a name.");
    case Kind::BadTag:
        return tr("That is not a style or a gain of rigs.");
    case Kind::DamagedIndex:
        return tr("The list of your rigs was damaged and has been made again; your favourites "
                  "and recent rigs were lost.");
    case Kind::Other:
        break;
    }
    return tr("Something went wrong with your rigs.");
}

QString RigBrowser::lastFailure() const {
    return library_.lastError().isEmpty() ? QString() : translated(library_.lastErrorKind());
}

} // namespace ghostnote::app
