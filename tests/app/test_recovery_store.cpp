// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QTemporaryDir>
#include <QThread>
#include <QUrl>
#include <catch2/catch_test_macros.hpp>
#include <recovery_store.hpp>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <limits>
#include <string>
#include <vector>

using ghostnote::app::RecoveryStore;

namespace {

ghostnote::core::Song songTitled(const std::string& title) {
    ghostnote::core::Song song;
    song.info().title = title;
    return song;
}

// The title of the song a copy holds, as the copy reads back.
std::string titleIn(const RecoveryStore::Copy& copy) {
    const auto song = ghostnote::io::loadNative(std::filesystem::path(copy.file.toStdU16String()));
    REQUIRE(song.has_value());
    return song->info().title;
}

// Leaves `file` as a run that ends without releasing its lock does: naming,
// as its owner, a process that is gone.
void leaveStaleLock(const QString& file) {
    QByteArray contents;
    {
        QLockFile lock(file);
        REQUIRE(lock.tryLock(0));
        QFile held(file);
        REQUIRE(held.open(QIODevice::ReadOnly));
        contents = held.readAll();
    }
    const qsizetype pidEnd = contents.indexOf('\n');
    REQUIRE(pidEnd > 0);
    contents.replace(0, pidEnd, "999999996"); // no process has this id
    QFile left(file);
    REQUIRE(left.open(QIODevice::WriteOnly));
    REQUIRE(left.write(contents) == contents.size());
}

} // namespace

TEST_CASE("Recovery copies: offered at another start once their writer is gone",
          "[app][recovery]") {
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QUrl source = QUrl::fromLocalFile(dir.filePath(QStringLiteral("riff.gp")));
    RecoveryStore next(dir.path());
    {
        RecoveryStore running(dir.path());
        REQUIRE(
            running.write(songTitled("Riff"), source, QStringLiteral("Riff"), running.removals()));
        CHECK(running.hasCopy());
        // Its writer still runs, so its copy is nobody's to recover...
        CHECK(next.left().empty());
        // ...and a store never offers its own.
        CHECK(running.left().empty());
    } // gone without removing its copy, as after a crash
    const std::vector<RecoveryStore::Copy> left = next.left();
    REQUIRE(left.size() == 1);
    CHECK(left[0].source == source);
    CHECK(left[0].title == QStringLiteral("Riff"));
    CHECK(left[0].written.secsTo(QDateTime::currentDateTime()) < 60);
    CHECK(titleIn(left[0]) == "Riff");
    // Asked again, the store offers the same copy.
    CHECK(next.left().size() == 1);
}

TEST_CASE("Recovery copies: a later write replaces the copy", "[app][recovery]") {
    const QTemporaryDir dir;
    {
        RecoveryStore crashed(dir.path());
        REQUIRE(crashed.write(songTitled("First"), QUrl(), QStringLiteral("First"),
                              crashed.removals()));
        REQUIRE(crashed.write(songTitled("Second"), QUrl(), QStringLiteral("Second"),
                              crashed.removals()));
    }
    const auto left = RecoveryStore(dir.path()).left();
    REQUIRE(left.size() == 1);
    CHECK(left[0].title == QStringLiteral("Second"));
    CHECK(titleIn(left[0]) == "Second");
    CHECK(left[0].source.isEmpty());
}

TEST_CASE("Recovery copies: the previous generation is offered after interrupted publication",
          "[app][recovery]") {
    const QTemporaryDir dir;
    QString current;
    const auto source = QUrl::fromLocalFile(dir.filePath(QStringLiteral("source.ghost")));
    {
        RecoveryStore writer(dir.path());
        REQUIRE(writer.write(songTitled("Last acknowledged"), source,
                             QStringLiteral("Last acknowledged"), writer.removals()));
        current = writer.copyFile();
    }
    const QString base = dir.filePath(QFileInfo(current).baseName());
    // Simulate process loss after moving the prior copy aside, before its
    // replacement was published.
    REQUIRE(QFile::rename(current, base + QStringLiteral(".previous.ghost")));
    REQUIRE(QFile::rename(base + QStringLiteral(".json"), base + QStringLiteral(".previous.json")));

    RecoveryStore next(dir.path());
    const auto left = next.left();
    REQUIRE(left.size() == 1);
    CHECK(left.front().source == source);
    CHECK(titleIn(left.front()) == "Last acknowledged");
    CHECK(next.discard(left.front().file));
    CHECK(next.left().empty());
}

TEST_CASE("Recovery copies: a removed copy is not offered", "[app][recovery]") {
    const QTemporaryDir dir;
    {
        RecoveryStore saved(dir.path());
        REQUIRE(
            saved.write(songTitled("Saved"), QUrl(), QStringLiteral("Saved"), saved.removals()));
        saved.remove(); // the song saved, or its changes discarded
        CHECK_FALSE(saved.hasCopy());
    }
    CHECK(RecoveryStore(dir.path()).left().empty());
}

TEST_CASE("Recovery copies: a write prepared before a removal is dropped", "[app][recovery]") {
    // The song is copied on a worker; saving it meanwhile removes the copy,
    // which the worker must not then write back.
    const QTemporaryDir dir;
    RecoveryStore store(dir.path());
    const auto seen = store.removals();
    store.remove();
    CHECK_FALSE(store.write(songTitled("Stale"), QUrl(), QStringLiteral("Stale"), seen));
    CHECK_FALSE(store.hasCopy());
    CHECK(store.write(songTitled("Fresh"), QUrl(), QStringLiteral("Fresh"), store.removals()));
    CHECK(store.hasCopy());
}

TEST_CASE("Recovery copies: newest first; a discarded one is gone", "[app][recovery]") {
    const QTemporaryDir dir;
    for (const char* title : {"Older", "Newer"}) {
        RecoveryStore crashed(dir.path());
        REQUIRE(crashed.write(songTitled(title), QUrl(), QString::fromLatin1(title),
                              crashed.removals()));
        QThread::msleep(20); // apart in time
    }
    RecoveryStore next(dir.path());
    auto left = next.left();
    REQUIRE(left.size() == 2);
    CHECK(left[0].title == QStringLiteral("Newer"));
    CHECK(left[1].title == QStringLiteral("Older"));

    CHECK(next.discard(left[0].file));
    left = next.left();
    REQUIRE(left.size() == 1);
    CHECK(left[0].title == QStringLiteral("Older"));
    // A file that is no copy on offer is left alone.
    CHECK_FALSE(next.discard(dir.filePath(QStringLiteral("riff.ghost"))));

    CHECK(next.discard(left[0].file));
    CHECK(next.left().empty());
    // Nothing remains of either copy.
    CHECK(QDir(dir.path()).isEmpty(QDir::Files | QDir::NoDotAndDotDot));
}

TEST_CASE("Recovery copies: a store in a folder that does not exist yet makes it",
          "[app][recovery]") {
    const QTemporaryDir dir;
    const QString folder = dir.filePath(QStringLiteral("recovery/copies"));
    RecoveryStore store(folder);
    CHECK(store.left().empty());
    CHECK(store.write(songTitled("Deep"), QUrl(), QStringLiteral("Deep"), store.removals()));
    CHECK(QDir(folder).exists());
}

TEST_CASE("Recovery copies: what a run left besides a copy is cleared away", "[app][recovery]") {
    const QTemporaryDir dir;
    const QDir folder(dir.path());
    // A run that ended while writing its first copy, and one that ended after
    // its copy was removed but before its lock was.
    const QString halfWritten = QStringLiteral("0b6e2f4a-3c1d-4e5f-8a9b-0c1d2e3f4a5b");
    const QString emptied = QStringLiteral("9f8e7d6c-5b4a-4321-8fed-cba987654321");
    for (const QString& name : {halfWritten + QStringLiteral(".json"),
                                halfWritten + QStringLiteral(".ghost.part.saving")}) {
        QFile file(folder.filePath(name));
        REQUIRE(file.open(QIODevice::WriteOnly));
    }
    leaveStaleLock(folder.filePath(emptied + QStringLiteral(".lock")));
    // A run still going on, its copy removed: its lock stays.
    RecoveryStore running(dir.path());
    REQUIRE(running.write(songTitled("Running"), QUrl(), QStringLiteral("Running"),
                          running.removals()));
    running.remove();

    CHECK(RecoveryStore(dir.path()).left().empty());
    const QString runningLock =
        QFileInfo(running.copyFile()).completeBaseName() + QStringLiteral(".lock");
    CHECK(folder.entryList(QDir::Files) == QStringList{runningLock});
}

TEST_CASE("Recovery copies: a copy let go of is offered by another store", "[app][recovery]") {
    // Two songs open in one run, each with a store (ADR-0160): the copy one
    // offered goes to the other once let go of, and stays on the disk.
    const QTemporaryDir dir;
    {
        RecoveryStore crashed(dir.path());
        REQUIRE(
            crashed.write(songTitled("Riff"), QUrl(), QStringLiteral("Riff"), crashed.removals()));
    }
    RecoveryStore listing(dir.path());
    RecoveryStore other(dir.path());
    const auto left = listing.left();
    REQUIRE(left.size() == 1);
    CHECK(other.left().empty()); // held by the store that offered it
    CHECK_FALSE(other.release(left[0].file));

    CHECK(listing.release(left[0].file));
    CHECK_FALSE(listing.release(left[0].file)); // once
    REQUIRE(other.left().size() == 1);
    CHECK(listing.left().empty());
    CHECK(other.discard(left[0].file));
}

TEST_CASE("Recovery discovery and discard leave unrelated files alone", "[app][recovery]") {
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString manual = dir.filePath(QStringLiteral("manual.ghost"));
    ghostnote::io::saveNative(songTitled("Manual project"),
                              std::filesystem::path(manual.toStdU16String()));
    QString sidecar;
    {
        RecoveryStore writer(dir.path());
        REQUIRE(writer.write(songTitled("Recovered project"), QUrl(),
                             QStringLiteral("Recovered project"), writer.removals()));
        sidecar = dir.filePath(QFileInfo(writer.copyFile()).baseName() + QStringLiteral(".notes"));
    }
    const QString notes = dir.filePath(QStringLiteral("notes.txt"));
    const auto writeNotes = [](const QString& name) {
        QFile file(name);
        REQUIRE(file.open(QIODevice::WriteOnly));
        REQUIRE(file.write("notes") == 5);
    };
    writeNotes(notes);
    writeNotes(sidecar);

    RecoveryStore recovery(dir.path());
    const auto copies = recovery.left();
    CHECK(copies.size() == 1);
    CHECK(QFileInfo::exists(notes));
    const auto recovered =
        std::ranges::find(copies, QStringLiteral("Recovered project"), &RecoveryStore::Copy::title);
    REQUIRE(recovered != copies.end());
    REQUIRE(recovery.discard(recovered->file));
    CHECK(QFileInfo::exists(manual));
    CHECK(QFileInfo::exists(sidecar));
}

TEST_CASE("Recovery copies: unchanged description is reused without leaving temporary files",
          "[app][recovery]") {
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QUrl source = QUrl::fromLocalFile(dir.filePath(QStringLiteral("riff.ghost")));
    const QUrl moved = QUrl::fromLocalFile(dir.filePath(QStringLiteral("moved.ghost")));
    const QDateTime earlier = QDateTime::currentDateTimeUtc().addSecs(-120);

    {
        RecoveryStore writer(dir.path());
        REQUIRE(
            writer.write(songTitled("First"), source, QStringLiteral("Riff"), writer.removals()));
        const QString base = dir.filePath(QFileInfo(writer.copyFile()).baseName());
        const QString sourceFile = base + QStringLiteral(".json");
        {
            QFile file(sourceFile);
            REQUIRE(file.open(QIODevice::ReadWrite));
            REQUIRE(file.setFileTime(earlier, QFileDevice::FileModificationTime));
        }
        const QDateTime backdated = QFileInfo(sourceFile).lastModified();
        REQUIRE(backdated.toUTC() < QDateTime::currentDateTimeUtc().addSecs(-60));

        // Same source and title: description file is left untouched, song is replaced.
        REQUIRE(
            writer.write(songTitled("Second"), source, QStringLiteral("Riff"), writer.removals()));
        CHECK(QFileInfo(sourceFile).lastModified() == backdated);
        CHECK(QDir(dir.path()).entryList(QDir::Files | QDir::NoDotAndDotDot).size() == 3);

        // updateSource() with identical metadata is also a no-op on disk.
        REQUIRE(writer.updateSource(source, QStringLiteral("Riff"), writer.removals()));
        CHECK(QFileInfo(sourceFile).lastModified() == backdated);

        // External removal of the description file forces it to be written again.
        REQUIRE(QFile::remove(sourceFile));
        REQUIRE(
            writer.write(songTitled("Third"), source, QStringLiteral("Riff"), writer.removals()));
        CHECK(QFileInfo(sourceFile).isFile());

        // Changing source or title rewrites the description file.
        {
            QFile file(sourceFile);
            REQUIRE(file.open(QIODevice::ReadWrite));
            REQUIRE(file.setFileTime(earlier, QFileDevice::FileModificationTime));
        }
        REQUIRE(
            writer.write(songTitled("Fourth"), moved, QStringLiteral("Riff"), writer.removals()));
        CHECK(QFileInfo(sourceFile).lastModified() > backdated);
        CHECK(QDir(dir.path()).entryList(QDir::Files | QDir::NoDotAndDotDot).size() == 3);

        // remove() clears the cached description so a later write recreates it.
        writer.remove();
        REQUIRE(
            writer.write(songTitled("Fifth"), moved, QStringLiteral("Riff"), writer.removals()));
        CHECK(QFileInfo(sourceFile).isFile());
    }

    const auto left = RecoveryStore(dir.path()).left();
    REQUIRE(left.size() == 1);
    CHECK(left[0].source == moved);
    CHECK(left[0].title == QStringLiteral("Riff"));
    CHECK(titleIn(left[0]) == "Fifth");
}

TEST_CASE("Recovery copies: previous generation stays recoverable when description is reused",
          "[app][recovery]") {
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QUrl source = QUrl::fromLocalFile(dir.filePath(QStringLiteral("song.ghost")));
    QString current;
    {
        RecoveryStore writer(dir.path());
        REQUIRE(
            writer.write(songTitled("First"), source, QStringLiteral("Song"), writer.removals()));
        REQUIRE(
            writer.write(songTitled("Second"), source, QStringLiteral("Song"), writer.removals()));
        current = writer.copyFile();
    }
    const QString base = dir.filePath(QFileInfo(current).baseName());
    // Simulate a crash after moving the song to .previous.ghost while leaving
    // the reused .json description in place with no .previous.json.
    REQUIRE(QFile::rename(current, base + QStringLiteral(".previous.ghost")));
    REQUIRE_FALSE(QFileInfo::exists(base + QStringLiteral(".previous.json")));

    RecoveryStore next(dir.path());
    const auto left = next.left();
    REQUIRE(left.size() == 1);
    CHECK(left.front().source == source);
    CHECK(left.front().title == QStringLiteral("Song"));
    CHECK(titleIn(left.front()) == "Second");
}

TEST_CASE("Recovery copies: failed description preparation preserves the previous generation",
          "[app][recovery]") {
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QUrl source = QUrl::fromLocalFile(dir.filePath(QStringLiteral("source.ghost")));
    const QUrl nextSource = QUrl::fromLocalFile(dir.filePath(QStringLiteral("next.ghost")));
    QString base;
    {
        RecoveryStore writer(dir.path());
        REQUIRE(
            writer.write(songTitled("First"), source, QStringLiteral("First"), writer.removals()));
        base = dir.filePath(QFileInfo(writer.copyFile()).baseName());

        // Block preparation of the replacement description file.
        const QString sourcePart = base + QStringLiteral(".json.part");
        REQUIRE(QDir().mkdir(sourcePart));

        CHECK_FALSE(writer.write(songTitled("Second"), nextSource, QStringLiteral("Second"),
                                 writer.removals()));
        CHECK_FALSE(QFileInfo::exists(base + QStringLiteral(".ghost.part")));
        CHECK_FALSE(writer.updateSource(nextSource, QStringLiteral("Second"), writer.removals()));

        REQUIRE(QDir().rmdir(sourcePart));
    }

    RecoveryStore next(dir.path());
    const auto left = next.left();
    REQUIRE(left.size() == 1);
    CHECK(left.front().source == source);
    CHECK(left.front().title == QStringLiteral("First"));
    CHECK(titleIn(left.front()) == "First");
}

TEST_CASE("Recovery copies: write duration and adaptive delay calculation", "[app][recovery]") {
    using namespace std::chrono_literals;
    CHECK(RecoveryStore::nextWriteDelay(-10ms) == 5000ms);
    CHECK(RecoveryStore::nextWriteDelay(0ms) == 5000ms);
    CHECK(RecoveryStore::nextWriteDelay(250ms) == 5000ms);
    CHECK(RecoveryStore::nextWriteDelay(251ms) == 5020ms);
    CHECK(RecoveryStore::nextWriteDelay(300ms) == 6000ms);
    CHECK(RecoveryStore::nextWriteDelay(1000ms) == 20000ms);
    CHECK(RecoveryStore::nextWriteDelay(std::chrono::milliseconds::max()) ==
          std::chrono::milliseconds::max());

    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    RecoveryStore store(dir.path());
    CHECK(store.lastWriteDuration() == 0ms);

    const auto stale = store.removals();
    store.remove();
    CHECK_FALSE(store.write(songTitled("Dropped"), QUrl(), QStringLiteral("Dropped"), stale));
    CHECK(store.lastWriteDuration() == 0ms);

    REQUIRE(store.write(songTitled("Saved"), QUrl(), QStringLiteral("Saved"), store.removals()));
    CHECK(store.lastWriteDuration() >= 0ms);
    CHECK(RecoveryStore::nextWriteDelay(store.lastWriteDuration()) >=
          RecoveryStore::kMinWriteDelay);
}
