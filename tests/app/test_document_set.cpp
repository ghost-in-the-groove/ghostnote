// SPDX-License-Identifier: AGPL-3.0-or-later
// The songs open in the window (ADR-0160): new ones and files go into tabs of
// their own, files opened together load in parallel, a file that does not open
// closes again, and measures copied in one song are pasted in another.
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>

#include "document_set.hpp"
#include "recovery_store.hpp"
#include "score_document.hpp"
#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QGuiApplication>
#include <QList>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <optional>

namespace {

using ghostnote::app::DocumentSet;
using ghostnote::app::RecoveryStore;
using ghostnote::app::ScoreDocument;
using Move = ScoreDocument::CaretMove;

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 10000) {
        QCoreApplication::processEvents();
    }
    return done();
}

QUrl corpus(const char* file) {
    return QUrl::fromLocalFile(QStringLiteral(GHOSTNOTE_CORPUS_DIR "/gp/") +
                               QString::fromLatin1(file));
}

/// Whether every song of `songs` is laid out.
bool allReady(const DocumentSet& songs) {
    for (int i = 0; i < songs.count(); ++i) {
        const ScoreDocument* song = songs.at(i);
        if (song->status() != ScoreDocument::Status::Ready || song->busy() ||
            song->pageCount() == 0) {
            return false;
        }
    }
    return true;
}

/// A song of one guitar and one measure, titled `title`.
ghostnote::core::Song songTitled(const char* title) {
    ghostnote::core::Song song;
    song.info().title = title;
    song.addTrack(ghostnote::core::Track::fromPreset(
        *ghostnote::core::findInstrumentPreset("electric-guitar")));
    song.appendMeasures(1);
    return song;
}

QString titleOf(const DocumentSet& songs, int index) {
    return songs.data(songs.index(index), DocumentSet::TitleRole).toString();
}

} // namespace

TEST_CASE("songs: one empty song at first, which the first new song goes into") {
    DocumentSet songs;
    REQUIRE(songs.count() == 1);
    ScoreDocument* first = songs.current();
    CHECK(first->song() == nullptr);
    CHECK_FALSE(songs.unsaved());

    songs.newSong(QStringLiteral("electric-guitar"));
    CHECK(songs.count() == 1);
    CHECK(songs.current() == first);
    REQUIRE(first->song() != nullptr);

    // The next one goes beside it, and is shown.
    int shown = 0;
    QObject::connect(&songs, &DocumentSet::currentChanged, [&] { ++shown; });
    songs.newSong(QStringLiteral("piano"));
    CHECK(songs.count() == 2);
    CHECK(songs.currentIndex() == 1);
    CHECK(songs.current() != first);
    CHECK(shown == 1);
    CHECK(songs.at(0) == first);
    CHECK(songs.at(2) == nullptr);
    CHECK(songs.indexOf(first) == 0);
    CHECK(songs.indexOf(&songs) == -1);

    songs.showNext();
    CHECK(songs.currentIndex() == 0);
    songs.showPrevious();
    CHECK(songs.currentIndex() == 1);
}

TEST_CASE("songs: files opened together load at once, each in a song of its own") {
    DocumentSet songs;
    songs.open({corpus("band.gp"), corpus("quartet.gp4"), corpus("piano.gp5")});
    REQUIRE(songs.count() == 3);
    // Each is on its way before any is done: they load side by side.
    for (int i = 0; i < 3; ++i) {
        CHECK(songs.at(i)->status() == ScoreDocument::Status::Loading);
        CHECK(songs.data(songs.index(i), DocumentSet::BusyRole).toBool());
    }
    CHECK(songs.currentIndex() == 0); // the first is shown while it loads
    CHECK(titleOf(songs, 1) == QStringLiteral("quartet"));

    REQUIRE(settle([&] { return allReady(songs); }));
    CHECK(songs.at(0)->source() == corpus("band.gp"));
    CHECK(songs.at(2)->source() == corpus("piano.gp5"));
    CHECK_FALSE(songs.data(songs.index(2), DocumentSet::BusyRole).toBool());

    // A file already open is shown, not opened again.
    songs.open({corpus("piano.gp5")});
    CHECK(songs.count() == 3);
    CHECK(songs.currentIndex() == 2);
    CHECK(songs.indexOfFile(corpus("quartet.gp4")) == 1);
    CHECK(songs.indexOfFile(corpus("melody.gp3")) == -1);
}

TEST_CASE("songs: a file that does not open closes again and says why") {
    DocumentSet songs;
    QStringList failures;
    QObject::connect(&songs, &DocumentSet::failed,
                     [&](const QString& message) { failures.append(message); });
    songs.newSong(QStringLiteral("electric-guitar"));
    ScoreDocument* song = songs.current();

    songs.open({corpus("missing.gp")});
    CHECK(songs.count() == 2);
    REQUIRE(settle([&] { return songs.count() == 1; }));
    CHECK(songs.current() == song);
    REQUIRE(failures.size() == 1);
    CHECK(failures.front().startsWith(QStringLiteral("missing.gp: ")));

    // What went wrong is one sentence of the message, with one full stop.
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString empty = dir.filePath(QStringLiteral("empty.musicxml"));
    {
        QFile file(empty);
        REQUIRE(file.open(QIODevice::WriteOnly));
        file.write("<score-partwise version=\"4.0\"></score-partwise>");
    }
    songs.open({QUrl::fromLocalFile(empty)});
    REQUIRE(settle([&] { return failures.size() == 2; }));
    CHECK_FALSE(failures.back().contains(QStringLiteral("..")));

    // The only song open: an empty one stays in its place.
    DocumentSet alone;
    alone.open({corpus("missing.gp")});
    REQUIRE(settle([&] { return alone.current()->status() != ScoreDocument::Status::Loading; }));
    CHECK(alone.count() == 1);
    CHECK(alone.current()->song() == nullptr);
}

TEST_CASE("songs: tablature pasted opens in a song of its own, saying what was guessed") {
    DocumentSet songs;
    QStringList failures;
    QObject::connect(&songs, &DocumentSet::failed,
                     [&](const QString& message) { failures.append(message); });
    QGuiApplication::clipboard()->setText(
        QStringLiteral("Title: Pasted Riff\n"
                       "e|--0---2---|\nB|-----------|\nG|-----------|\n"
                       "D|-----------|\nA|-----------|\nE|-----------|\n"));
    songs.pasteTablature();
    ScoreDocument* pasted = songs.current();
    CHECK(songs.count() == 1); // into the empty song
    CHECK(pasted->status() == ScoreDocument::Status::Loading);
    CHECK(titleOf(songs, 0) == QStringLiteral("Pasted tablature"));
    REQUIRE(settle([&] { return allReady(songs); }));
    REQUIRE(pasted->song() != nullptr);
    CHECK(pasted->title() == QStringLiteral("Pasted Riff"));
    CHECK(pasted->source().isEmpty());
    CHECK(pasted->importWarnings().contains(
        QStringLiteral("no time signature written: 4/4 assumed")));
    // No file holds it: closing asks first, and a recovery copy keeps it.
    CHECK(pasted->modified());
    CHECK(songs.unsaved());

    // The next goes beside it; text without a staff closes again and says why.
    songs.openTablature(QStringLiteral("Just words.\n"));
    CHECK(songs.count() == 2);
    REQUIRE(settle([&] { return songs.count() == 1; }));
    CHECK(songs.current() == pasted);
    REQUIRE(failures.size() == 1);
    CHECK(failures.front().startsWith(QStringLiteral("Pasted text: no tablature found")));

    // An empty clipboard says so and opens nothing.
    QGuiApplication::clipboard()->clear();
    songs.pasteTablature();
    CHECK(songs.count() == 1);
    REQUIRE(failures.size() == 2);
    CHECK(failures.back().contains(QStringLiteral("Copy tablature")));
}

TEST_CASE("songs: reading options read the tablature again, as one undo step") {
    DocumentSet songs;
    songs.openTablature(QStringLiteral("e|-0-2-3-5-|\nB|---------|\nG|---------|\n"
                                       "D|---------|\nA|---------|\nE|---------|\n"));
    ScoreDocument* score = songs.current();
    REQUIRE(settle([&] { return allReady(songs); }));
    REQUIRE(score->readable());
    const auto firstBeat = [score] {
        return score->song()->track(0).staff(0).measure(0).voices.front().beats.front();
    };
    const auto tuning = [score] {
        return score->tracks().front().toMap().value("tuning");
    };
    CHECK(firstBeat().duration.toString() == "4");

    // As read: every guess left to the reader, one tuning for each size of staff.
    QVariantMap options = score->readingOptions();
    CHECK(options.value(QStringLiteral("beatColumns")).toInt() == 0);
    CHECK(options.value(QStringLiteral("numerator")).toInt() == 0);
    const QVariantList tunings = options.value(QStringLiteral("tunings")).toList();
    REQUIRE(tunings.size() == 1);
    CHECK(tunings.front().toMap().value(QStringLiteral("strings")).toInt() == 6);
    CHECK(tunings.front().toMap().value(QStringLiteral("tuning")).toString().isEmpty());
    const QStringList guessed = score->importWarnings();
    CHECK(guessed.contains(QStringLiteral("Electric Guitar: rhythm guessed from the spacing "
                                          "(measure 1)")));

    options[QStringLiteral("beatColumns")] = 4;
    options[QStringLiteral("numerator")] = 3;
    options[QStringLiteral("denominator")] = 4;
    options[QStringLiteral("tunings")] =
        QVariantList{QVariantMap{{QStringLiteral("strings"), 6},
                                 {QStringLiteral("tuning"), QStringLiteral("guitar-drop-d")}}};
    score->readAgain(options);
    REQUIRE(settle([&] { return score->canUndo() && !score->busy(); }));
    CHECK(score->undoName() == QStringLiteral("Reading options"));
    CHECK(firstBeat().duration.toString() == "8");
    CHECK(score->timeNumerator() == 3);
    CHECK(tuning() == QStringLiteral("D2 A2 D3 G3 B3 E4"));
    CHECK(score->readingOptions().value(QStringLiteral("beatColumns")).toInt() == 4);
    CHECK_FALSE(score->importWarnings().join('\n').contains(QStringLiteral("guessed")));
    CHECK_FALSE(score->importWarnings().join('\n').contains(QStringLiteral("assumed")));

    // Undo gives back the song as first read, with what was guessed then.
    score->undo();
    REQUIRE(settle([&] { return !score->busy(); }));
    CHECK(firstBeat().duration.toString() == "4");
    CHECK(score->timeNumerator() == 4);
    CHECK(score->readingOptions().value(QStringLiteral("beatColumns")).toInt() == 0);
    CHECK(score->importWarnings() == guessed);
    score->redo();
    CHECK(firstBeat().duration.toString() == "8");
    CHECK(score->readingOptions().value(QStringLiteral("numerator")).toInt() == 3);

    // The same options again add no step: one undo goes back to the first reading.
    score->readAgain(score->readingOptions());
    REQUIRE(settle([&] { return !score->busy(); }));
    score->undo();
    CHECK(firstBeat().duration.toString() == "4");
    // A song of another kind has nothing to read again.
    ScoreDocument other;
    other.newSong(QStringLiteral("electric-guitar"));
    CHECK_FALSE(other.readable());
}

TEST_CASE("songs: a change of the reading options made while one is read builds on it") {
    DocumentSet songs;
    songs.openTablature(QStringLiteral("e|-0-2-3-5-|\nB|---------|\nG|---------|\n"
                                       "D|---------|\nA|---------|\nE|---------|\n"));
    ScoreDocument* score = songs.current();
    REQUIRE(settle([&] { return allReady(songs); }));
    REQUIRE(score->readable());
    const auto shown = [score](const char* name) {
        return score->readingOptions().value(QString::fromLatin1(name)).toInt();
    };

    QVariantMap options = score->readingOptions();
    options[QStringLiteral("beatColumns")] = 4;
    score->readAgain(options);
    // While it reads, the dialog shows what was asked and builds the next
    // change on it: both are read, as one step.
    CHECK(shown("beatColumns") == 4);
    QVariantMap next = score->readingOptions();
    next[QStringLiteral("numerator")] = 3;
    next[QStringLiteral("denominator")] = 4;
    score->readAgain(next);
    REQUIRE(settle([&] { return score->canUndo() && !score->busy(); }));
    CHECK(shown("beatColumns") == 4);
    CHECK(shown("numerator") == 3);
    CHECK(score->timeNumerator() == 3);
    score->undo();
    CHECK_FALSE(score->canUndo());
    CHECK(shown("beatColumns") == 0);

    // Asking back for the options the song was read with, while a read runs,
    // leaves the song as it is.
    options = score->readingOptions();
    options[QStringLiteral("beatColumns")] = 4;
    score->readAgain(options);
    options[QStringLiteral("beatColumns")] = 0;
    score->readAgain(options);
    CHECK(shown("beatColumns") == 0);
    REQUIRE(settle([&] { return !score->busy(); }));
    CHECK_FALSE(score->canUndo());
    CHECK(shown("beatColumns") == 0);
    CHECK(score->timeNumerator() == 4);
}

TEST_CASE("songs: a new song in place of tablature read has nothing to read again") {
    DocumentSet songs;
    songs.openTablature(QStringLiteral("e|-0-2-3-5-|\nB|---------|\nG|---------|\n"
                                       "D|---------|\nA|---------|\nE|---------|\n"));
    ScoreDocument* score = songs.current();
    REQUIRE(settle([&] { return allReady(songs); }));
    REQUIRE(score->readable());
    QVariantMap options = score->readingOptions();
    options[QStringLiteral("beatColumns")] = 4;

    score->newSong(QStringLiteral("electric-bass"));
    CHECK_FALSE(score->readable());
    // The options asked for then read no text in place of the new song.
    score->readAgain(options);
    REQUIRE(settle([&] { return !score->busy(); }));
    CHECK_FALSE(score->canUndo());
    CHECK(score->song()->measureCount() == 8);
    CHECK(score->song()->track(0).staff(0).tuning()->stringCount() == 4);
}

TEST_CASE("songs: a .txt file opened keeps its text, to read again") {
    ScoreDocument score;
    score.open(QUrl::fromLocalFile(QStringLiteral(GHOSTNOTE_CORPUS_DIR "/text/riff.txt")));
    REQUIRE(settle([&] { return score.status() != ScoreDocument::Status::Loading; }));
    REQUIRE(score.song() != nullptr);
    CHECK(score.readable());
    QVariantMap options = score.readingOptions();
    options[QStringLiteral("beatColumns")] = 4;
    score.readAgain(options);
    REQUIRE(settle([&] { return score.canUndo() && !score.busy(); }));
    CHECK_FALSE(score.importWarnings().join('\n').contains(QStringLiteral("rhythm guessed")));
    CHECK(score.modified());
    CHECK_FALSE(score.source().isEmpty());
}

TEST_CASE("songs: the Open dialog gives text tablature a line of its own") {
    const QStringList filters = ScoreDocument::nameFilters();
    CHECK(filters.front().contains(QStringLiteral("*.txt")));
    CHECK(filters.contains(QStringLiteral("Text tablature (*.txt)")));
    CHECK(filters.back() == QStringLiteral("All files (*)"));
}

TEST_CASE("songs: closing one shows the next, and the only one leaves an empty song") {
    DocumentSet songs;
    songs.newSong(QStringLiteral("electric-guitar"));
    songs.newSong(QStringLiteral("electric-bass"));
    songs.newSong(QStringLiteral("piano"));
    ScoreDocument* third = songs.at(2);

    songs.setCurrentIndex(1);
    songs.close(1);
    CHECK(songs.count() == 2);
    CHECK(songs.current() == third); // the one after it
    songs.close(1);
    CHECK(songs.currentIndex() == 0); // the one before the last
    // Closing one not shown keeps the one shown.
    songs.newSong(QStringLiteral("flute"));
    ScoreDocument* flute = songs.current();
    songs.close(0);
    CHECK(songs.current() == flute);
    CHECK(songs.currentIndex() == 0);

    songs.close(0);
    REQUIRE(songs.count() == 1);
    CHECK(songs.current() != flute);
    CHECK(songs.current()->song() == nullptr);
    songs.close(5); // out of range: nothing
    CHECK(songs.count() == 1);
}

TEST_CASE("songs: measures copied in one song are pasted in another") {
    DocumentSet songs;
    songs.newSong(QStringLiteral("electric-guitar"));
    ScoreDocument* from = songs.current();
    songs.newSong(QStringLiteral("electric-guitar"));
    ScoreDocument* to = songs.current();
    REQUIRE(settle([&] { return allReady(songs); }));
    CHECK_FALSE(to->canPaste());

    // A fret in the first song's first measure, copied there.
    songs.setCurrentIndex(0);
    from->typeDigit(5);
    int pasteable = 0;
    QObject::connect(to, &ScoreDocument::clipboardChanged, [&] { ++pasteable; });
    from->copy();
    CHECK(pasteable == 1);
    CHECK(to->canPaste());

    // Pasted over the second song's third measure.
    songs.setCurrentIndex(1);
    to->moveCaret(Move::NextMeasure);
    to->moveCaret(Move::NextMeasure);
    to->paste(false);
    const auto& measure = to->song()->track(0).staff(0).measure(2);
    CHECK(measure == from->song()->track(0).staff(0).measure(0));
    CHECK(to->modified());
    CHECK(songs.data(songs.index(1), DocumentSet::ModifiedRole).toBool());
    CHECK(songs.unsaved());
    CHECK(songs.nextUnsaved() == 1);
}

TEST_CASE("songs: unsaved changes are found from the song shown on") {
    DocumentSet songs;
    int unsaved = 0;
    QObject::connect(&songs, &DocumentSet::unsavedChanged, [&] { ++unsaved; });
    songs.newSong(QStringLiteral("electric-guitar"));
    songs.newSong(QStringLiteral("piano"));
    CHECK(songs.nextUnsaved() == -1);
    songs.at(0)->setSongTitle(QStringLiteral("Changed"));
    CHECK(songs.unsaved());
    CHECK(unsaved == 1);
    CHECK(songs.nextUnsaved() == 0);
    CHECK(songs.data(songs.index(0), DocumentSet::TitleRole).toString() ==
          QStringLiteral("Changed"));

    songs.close(0); // its changes discarded
    CHECK_FALSE(songs.unsaved());
    CHECK(unsaved == 2);
}

TEST_CASE("songs: copies left by a run that ended are recovered each in a song of its own") {
    const QTemporaryDir folder;
    {
        // What a run that ended with three unsaved songs left: their copies,
        // which the stores keep as they go.
        RecoveryStore riff(folder.path());
        RecoveryStore ballad(folder.path());
        RecoveryStore reel(folder.path());
        REQUIRE(riff.write(songTitled("Riff"), {}, QStringLiteral("Riff"), riff.removals()));
        REQUIRE(
            ballad.write(songTitled("Ballad"), {}, QStringLiteral("Ballad"), ballad.removals()));
        REQUIRE(reel.write(songTitled("Reel"), {}, QStringLiteral("Reel"), reel.removals()));
    }
    DocumentSet songs;
    songs.setRecoveryFolder(folder.path());
    const QVariantList left = songs.recoverable();
    REQUIRE(left.size() == 3);

    // The song shown listed them; each goes into a song of its own.
    for (const QVariant& copy : left) {
        songs.recover(copy.toMap().value(QStringLiteral("file")).toString());
    }
    REQUIRE(songs.count() == 3);
    CHECK(songs.currentIndex() == 2);
    REQUIRE(settle([&] { return allReady(songs); }));
    QStringList titles;
    for (int i = 0; i < songs.count(); ++i) {
        CHECK(songs.at(i)->modified());
        titles.append(songs.at(i)->songTitle());
    }
    titles.sort();
    CHECK(titles ==
          QStringList{QStringLiteral("Ballad"), QStringLiteral("Reel"), QStringLiteral("Riff")});
}

TEST_CASE("songs: a failed recovery stays offered and can still be discarded") {
    const QTemporaryDir folder;
    DocumentSet songs;
    songs.setRecoveryFolder(folder.path());
    songs.newSong(QStringLiteral("electric-guitar"));
    QString path;
    {
        RecoveryStore writer(folder.path());
        REQUIRE(writer.write(songTitled("Riff"), {}, QStringLiteral("Riff"), writer.removals()));
        path = writer.copyFile();
    }
    const QVariantList left = songs.recoverable();
    REQUIRE(left.size() == 1);
    {
        QFile damaged(path);
        REQUIRE(damaged.open(QIODevice::WriteOnly | QIODevice::Truncate));
        REQUIRE(damaged.write("not a song") == 10);
    }

    bool failed = false;
    QObject::connect(
        &songs, &DocumentSet::recoveryFinished,
        [&](const QString& file, bool recovered) { failed = file == path && !recovered; });
    REQUIRE(songs.recover(path));
    REQUIRE(settle([&] { return failed; }));
    CHECK(songs.recoverable().size() == 1);
    CHECK(songs.discardRecovery(path));
    CHECK(songs.recoverable().isEmpty());
}

TEST_CASE("songs: closing coordinates prompt, save-as, cancel, and discard") {
    const QTemporaryDir folder;
    DocumentSet songs;
    songs.newSong(QStringLiteral("electric-guitar"));
    ScoreDocument* first = songs.current();
    songs.newSong(QStringLiteral("piano"));
    ScoreDocument* second = songs.current();
    REQUIRE(settle([&] { return allReady(songs); }));

    QList<ScoreDocument*> prompted;
    QList<ScoreDocument*> pathsRequested;
    QObject::connect(&songs, &DocumentSet::promptUnsaved,
                     [&](ScoreDocument* doc) { prompted.append(doc); });
    QObject::connect(&songs, &DocumentSet::savePathRequested,
                     [&](ScoreDocument* doc) { pathsRequested.append(doc); });

    // Unmodified closes at once without prompting.
    songs.requestClose(1);
    CHECK(songs.count() == 1);
    CHECK(songs.current() == first);
    CHECK(prompted.isEmpty());

    // Modified switches to the tab and prompts; cancel leaves it open.
    first->setSongTitle(QStringLiteral("Draft"));
    songs.requestClose(0);
    REQUIRE(prompted.size() == 1);
    CHECK(prompted.front() == first);
    songs.cancelClosing();
    CHECK(songs.count() == 1);
    CHECK(songs.current() == first);

    // Save-as path cancelled keeps the tab open; accepted saves and closes it.
    songs.requestClose(0);
    REQUIRE(prompted.size() == 2);
    songs.saveClosing();
    REQUIRE(pathsRequested.size() == 1);
    CHECK(pathsRequested.front() == first);
    songs.cancelSavePath(first);
    CHECK(songs.current() == first);

    songs.requestClose(0);
    REQUIRE(prompted.size() == 3);
    songs.saveClosing();
    REQUIRE(pathsRequested.size() == 2);
    const QUrl target = QUrl::fromLocalFile(folder.filePath(QStringLiteral("draft.ghost")));
    songs.saveTo(first, target);
    REQUIRE(settle([&] { return songs.current() != first; }));
    CHECK(songs.count() == 1);
    CHECK(songs.current()->song() == nullptr);
    CHECK(QFile::exists(target.toLocalFile()));

    // File-backed document saves in place, and discard closes without saving.
    songs.open({target});
    ScoreDocument* reopened = songs.current();
    REQUIRE(settle([&] { return allReady(songs); }));
    reopened->setSongTitle(QStringLiteral("Saved in place"));
    songs.requestClose(0);
    REQUIRE(prompted.size() == 4);
    songs.saveClosing();
    REQUIRE(settle([&] { return songs.current() != reopened; }));
    CHECK(songs.count() == 1);

    songs.newSong(QStringLiteral("electric-bass"));
    ScoreDocument* third = songs.current();
    REQUIRE(settle([&] { return allReady(songs); }));
    third->setSongTitle(QStringLiteral("Discard me"));
    songs.requestClose(0);
    REQUIRE(prompted.size() == 5);
    songs.discardClosing();
    CHECK(songs.current() != third);
    CHECK(songs.current()->song() == nullptr);
    (void)second;
}

TEST_CASE("songs: edit during in-flight save re-prompts and failed save stays open across tabs") {
    const QTemporaryDir folder;
    DocumentSet songs;
    songs.newSong(QStringLiteral("electric-guitar"));
    ScoreDocument* first = songs.current();
    songs.newSong(QStringLiteral("piano"));
    ScoreDocument* second = songs.current();
    REQUIRE(settle([&] { return allReady(songs); }));

    QList<ScoreDocument*> prompted;
    QObject::connect(&songs, &DocumentSet::promptUnsaved,
                     [&](ScoreDocument* doc) { prompted.append(doc); });

    // Edit arriving while a deferred close waits on save re-prompts instead of closing.
    first->setSongTitle(QStringLiteral("V1"));
    const QUrl firstFile = QUrl::fromLocalFile(folder.filePath(QStringLiteral("first.ghost")));
    first->save(firstFile);
    REQUIRE(first->saving());
    songs.requestClose(0);
    first->setSongTitle(QStringLiteral("V2"));
    REQUIRE(settle([&] { return !first->saving(); }));
    REQUIRE(prompted.size() == 1);
    CHECK(prompted.front() == first);
    CHECK(songs.indexOf(first) == 0);
    songs.cancelClosing();

    // Concurrent saves across tabs: blocked save on tab 0 fails while tab 1 saves cleanly.
    const QString blocked = folder.filePath(QStringLiteral("blocked.ghost"));
    REQUIRE(QDir().mkpath(blocked));
    bool firstFailed = false;
    QObject::connect(first, &ScoreDocument::saveFinished,
                     [&](const QUrl&, bool saved) { firstFailed = !saved; });
    first->save(QUrl::fromLocalFile(blocked));
    songs.requestClose(0);
    songs.setCurrentIndex(1);
    second->setSongTitle(QStringLiteral("Other tab"));
    second->save(QUrl::fromLocalFile(folder.filePath(QStringLiteral("other.ghost"))));
    REQUIRE(settle([&] { return firstFailed && !first->saving() && !second->saving(); }));
    CHECK(songs.count() == 2);
    CHECK(songs.indexOf(first) == 0);
    CHECK(first->modified());
    CHECK_FALSE(second->modified());
}

TEST_CASE("songs: requestCloseAll walks unsaved tabs and stops on cancel or emits readyToQuit") {
    const QTemporaryDir folder;
    DocumentSet songs;
    songs.newSong(QStringLiteral("electric-guitar"));
    ScoreDocument* first = songs.current();
    songs.newSong(QStringLiteral("piano"));
    ScoreDocument* second = songs.current();
    REQUIRE(settle([&] { return allReady(songs); }));

    QList<ScoreDocument*> prompted;
    int quitReady = 0;
    QObject::connect(&songs, &DocumentSet::promptUnsaved,
                     [&](ScoreDocument* doc) { prompted.append(doc); });
    QObject::connect(&songs, &DocumentSet::readyToQuit, [&] { ++quitReady; });

    // Clean tabs quit immediately.
    songs.requestCloseAll();
    CHECK(quitReady == 1);
    CHECK(prompted.isEmpty());

    // Two modified tabs: cancelling the second stops the quit sequence.
    first->setSongTitle(QStringLiteral("One"));
    second->setSongTitle(QStringLiteral("Two"));
    songs.requestCloseAll();
    REQUIRE(prompted.size() == 1);
    CHECK(prompted.back() == second);
    songs.discardClosing();
    REQUIRE(prompted.size() == 2);
    CHECK(prompted.back() == first);
    songs.cancelClosing();
    CHECK(quitReady == 1);
    CHECK(songs.count() == 1);
    CHECK(songs.current() == first);

    // Saving the remaining tab completes requestCloseAll() and emits readyToQuit().
    songs.requestCloseAll();
    REQUIRE(prompted.size() == 3);
    songs.saveClosing();
    songs.saveTo(first, QUrl::fromLocalFile(folder.filePath(QStringLiteral("one.ghost"))));
    REQUIRE(settle([&] { return quitReady == 2; }));
    CHECK_FALSE(songs.unsaved());
}

TEST_CASE("songs: a recovered copy cannot save over the original open in another tab") {
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    const QString project = folder.filePath(QStringLiteral("project.ghost"));
    const std::filesystem::path path(project.toStdU16String());
    const QUrl source = QUrl::fromLocalFile(project);
    ghostnote::io::saveNative(songTitled("On disk"), path);
    {
        RecoveryStore earlier(folder.filePath(QStringLiteral("recovery")));
        REQUIRE(earlier.write(songTitled("Crash copy"), source, QStringLiteral("Crash copy"),
                              earlier.removals()));
    }

    DocumentSet songs;
    songs.setRecoveryFolder(folder.filePath(QStringLiteral("recovery")));
    songs.open({source});
    REQUIRE(settle([&] { return allReady(songs); }));
    const QVariantList left = songs.recoverable();
    REQUIRE(left.size() == 1);
    REQUIRE(songs.recover(left[0].toMap().value(QStringLiteral("file")).toString()));
    REQUIRE(settle([&] { return allReady(songs); }));
    REQUIRE(songs.count() == 2);
    ScoreDocument* const original = songs.at(0);
    ScoreDocument* const recovered = songs.at(1);
    REQUIRE(original->source() == source);
    CHECK(recovered->source().isEmpty());
    CHECK_FALSE(recovered->savesInPlace());
    CHECK(recovered->modified());
    CHECK(recovered->songTitle() == QStringLiteral("Crash copy"));

    original->setSongTitle(QStringLiteral("Latest saved edit"));
    original->save(source);
    REQUIRE(settle([&] { return !original->saving(); }));
    REQUIRE_FALSE(original->modified());

    // Save As also protects the original, including when the extension is omitted.
    songs.saveTo(recovered, QUrl::fromLocalFile(folder.filePath(QStringLiteral("project"))));
    REQUIRE(settle([&] { return !recovered->saving(); }));
    CHECK(recovered->modified());
    const auto onDisk = ghostnote::io::loadNative(path);
    REQUIRE(onDisk.has_value());
    CHECK(onDisk->info().title == "Latest saved edit");

    const QUrl destination =
        QUrl::fromLocalFile(folder.filePath(QStringLiteral("recovered.ghost")));
    songs.saveTo(recovered, destination);
    REQUIRE(settle([&] { return !recovered->saving(); }));
    CHECK_FALSE(recovered->modified());
    const auto separate = ghostnote::io::loadNative(
        std::filesystem::path(destination.toLocalFile().toStdU16String()));
    REQUIRE(separate.has_value());
    CHECK(separate->info().title == "Crash copy");
}

TEST_CASE("songs: opening the source while its recovered copy loads shows the same tab") {
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    const QUrl source = QUrl::fromLocalFile(folder.filePath(QStringLiteral("project.ghost")));
    ghostnote::io::saveNative(songTitled("On disk"),
                              std::filesystem::path(source.toLocalFile().toStdU16String()));
    {
        RecoveryStore earlier(folder.filePath(QStringLiteral("recovery")));
        REQUIRE(earlier.write(songTitled("Crash copy"), source, QStringLiteral("Crash copy"),
                              earlier.removals()));
    }

    DocumentSet songs;
    songs.setRecoveryFolder(folder.filePath(QStringLiteral("recovery")));
    const QVariantList left = songs.recoverable();
    REQUIRE(left.size() == 1);
    REQUIRE(songs.recover(left[0].toMap().value(QStringLiteral("file")).toString()));
    songs.open({source});
    REQUIRE(settle([&] { return allReady(songs); }));
    REQUIRE(songs.count() == 1);
    CHECK(songs.current()->songTitle() == QStringLiteral("Crash copy"));
    CHECK(songs.current()->savesInPlace());
}

TEST_CASE("songs: Save As reserves its destination while the write is pending") {
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    const QUrl destination = QUrl::fromLocalFile(folder.filePath(QStringLiteral("project.ghost")));

    DocumentSet songs;
    songs.newSong(QStringLiteral("electric-guitar"));
    songs.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(settle([&] { return allReady(songs); }));
    REQUIRE(songs.count() == 2);
    ScoreDocument* const first = songs.at(0);
    ScoreDocument* const second = songs.at(1);
    first->setSongTitle(QStringLiteral("First tab"));
    second->setSongTitle(QStringLiteral("Second tab"));

    QString refusal;
    QObject::connect(&songs, &DocumentSet::failed,
                     [&refusal](const QString& error) { refusal = error; });
    songs.saveTo(first, destination);
    REQUIRE(first->saving());
    songs.saveTo(second, destination);
    CHECK(refusal.contains(QStringLiteral("Save as")));
    CHECK_FALSE(second->saving());
    CHECK(second->modified());

    REQUIRE(settle([&] { return !first->saving() && !second->saving(); }));
    const auto written = ghostnote::io::loadNative(
        std::filesystem::path(destination.toLocalFile().toStdU16String()));
    REQUIRE(written.has_value());
    CHECK(written->info().title == "First tab");
}

TEST_CASE("songs: a new song asked for while a save is written opens beside the song saved") {
    const QTemporaryDir folder;
    DocumentSet songs;
    songs.newSong(QStringLiteral("electric-guitar"));
    ScoreDocument* saved = songs.current();
    REQUIRE(settle([&] { return allReady(songs); }));
    int prompted = 0;
    QObject::connect(&songs, &DocumentSet::promptUnsaved, [&](ScoreDocument*) { ++prompted; });
    std::optional<bool> written;
    QObject::connect(saved, &ScoreDocument::saveFinished,
                     [&written](const QUrl& /*file*/, bool ok) { written = ok; });

    saved->setSongTitle(QStringLiteral("Waiting"));
    saved->save(QUrl::fromLocalFile(folder.filePath(QStringLiteral("waiting"))));
    songs.newSong(QStringLiteral("electric-guitar"));

    // The new song is beside the one saved, shown and unchanged, and the one
    // saved is not asked to be saved: the write goes on.
    REQUIRE(songs.count() == 2);
    ScoreDocument* fresh = songs.current();
    CHECK(fresh != saved);
    REQUIRE(settle([&] { return written.has_value() && allReady(songs); }));
    CHECK(*written);
    CHECK(saved->songTitle() == QStringLiteral("Waiting"));
    CHECK_FALSE(saved->modified());
    CHECK(fresh->song() != nullptr);
    CHECK_FALSE(fresh->modified());
    CHECK(prompted == 0);

    // Unchanged, it closes without asking, and the song saved shows again.
    songs.requestClose(songs.indexOf(fresh));
    CHECK(prompted == 0);
    CHECK(songs.count() == 1);
    CHECK(songs.current() == saved);
}

TEST_CASE(
    "songs: a copy recovered is the song it was, unsaved and without a file, offered no more") {
    const QTemporaryDir folder;
    {
        RecoveryStore crashed(folder.path());
        REQUIRE(crashed.write(songTitled("Crashed"), {}, QStringLiteral("Crashed"),
                              crashed.removals()));
    }
    DocumentSet songs;
    songs.setRecoveryFolder(folder.path());
    const QVariantList left = songs.recoverable();
    REQUIRE(left.size() == 1);
    CHECK(left.front().toMap().value(QStringLiteral("title")).toString() ==
          QStringLiteral("Crashed"));

    // The song goes into the empty one shown, which writes a copy of its own.
    ScoreDocument* recovered = songs.current();
    bool written = false;
    QObject::connect(recovered, &ScoreDocument::recoveryWritten, [&written] { written = true; });
    REQUIRE(songs.recover(left.front().toMap().value(QStringLiteral("file")).toString()));
    REQUIRE(songs.current() == recovered);
    REQUIRE(settle([&] { return allReady(songs) && written; }));
    CHECK(recovered->songTitle() == QStringLiteral("Crashed"));
    CHECK(recovered->modified());
    CHECK(recovered->source().isEmpty());
    // The run's own copy holds the song now: the one left is offered no more.
    CHECK(recovered->recoverable().isEmpty());
}

TEST_CASE("songs: a new song from a template, and the song shown offered as one") {
    ghostnote::app::SongTemplateChooser chooser; // keeps nothing: the built-in ones
    DocumentSet songs;
    QStringList failures;
    QObject::connect(&songs, &DocumentSet::failed,
                     [&](const QString& message) { failures.append(message); });
    songs.offerAsTemplate(&chooser);
    CHECK_FALSE(chooser.hasSourceSong());

    songs.newSongFromTemplate(&chooser, QStringLiteral("rock-band"));
    REQUIRE(songs.count() == 1);
    ScoreDocument* band = songs.current();
    REQUIRE(band->song() != nullptr);
    CHECK(band->song()->trackCount() > 1);
    CHECK(band->source().isEmpty());
    CHECK_FALSE(band->modified());
    songs.offerAsTemplate(&chooser);
    CHECK(chooser.hasSourceSong());

    // The next one goes beside it; one that is not there opens nothing.
    songs.newSongFromTemplate(&chooser, QStringLiteral("blank-score"));
    CHECK(songs.count() == 2);
    CHECK(songs.currentIndex() == 1);
    songs.newSongFromTemplate(&chooser, QStringLiteral("no-such-template"));
    CHECK(songs.count() == 2);
    CHECK(failures.size() == 1);
    REQUIRE(settle([&] { return allReady(songs); }));
}

TEST_CASE("songs: one audio export at a time, whichever song is shown") {
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    DocumentSet songs;
    songs.newSong(QStringLiteral("electric-guitar"));
    songs.newSong(QStringLiteral("piano"));
    REQUIRE(songs.count() == 2);
    ScoreDocument* const first = songs.at(0);
    ScoreDocument* const second = songs.at(1);
    CHECK(songs.audioExporter() == nullptr);

    int finished = 0;
    QStringList refused;
    for (ScoreDocument* song : {first, second}) {
        QObject::connect(song, &ScoreDocument::exportFinished, [&finished] { ++finished; });
    }
    QObject::connect(second, &ScoreDocument::editFailed,
                     [&refused](const QString& message) { refused.append(message); });

    first->exportAudio(QUrl::fromLocalFile(folder.filePath(QStringLiteral("first.wav"))));
    songs.setCurrentIndex(1);
    CHECK(songs.audioExporter() == first);
    // The other song's export is refused, naming the file being written.
    second->exportAudio(QUrl::fromLocalFile(folder.filePath(QStringLiteral("second.wav"))));
    CHECK_FALSE(second->audioExporting());
    CHECK(songs.audioExporter() == first);

    REQUIRE(settle([&] { return finished == 2; }));
    REQUIRE(refused.size() == 1);
    CHECK(refused.front().contains(QStringLiteral("first.wav")));
    CHECK(songs.audioExporter() == nullptr);
    CHECK(QFile::exists(folder.filePath(QStringLiteral("first.wav"))));
    CHECK_FALSE(QFile::exists(folder.filePath(QStringLiteral("second.wav"))));

    // Once it is written, the other can, and closing its song leaves none.
    second->exportAudio(QUrl::fromLocalFile(folder.filePath(QStringLiteral("second.wav"))));
    CHECK(songs.audioExporter() == second);
    songs.close(1);
    CHECK(songs.audioExporter() == nullptr);
}
