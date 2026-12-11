// SPDX-License-Identifier: AGPL-3.0-or-later
// Saving on a worker (ADR-0107) and the recovery copy (ADR-0106), through the
// document: a file holds the song as it was when its save started, an edit
// made meanwhile stays unsaved, and a copy holds the unsaved changes until
// they are undone. The copy is written a while after the first change, edits
// going on or not, and goes once the song is saved.
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>

#include "recovery_store.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <optional>
#include <string>

namespace {

using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 10000) {
        QCoreApplication::processEvents();
    }
    return done();
}

// Lets the events run for `time`.
void runFor(std::chrono::milliseconds time) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < time.count()) {
        QCoreApplication::processEvents();
    }
}

// How long after a change the tests' recovery copies are written.
constexpr std::chrono::milliseconds kDelay{200};

// The title a song file holds, empty if it does not read.
std::string titleIn(const QString& file) {
    const auto song = ghostnote::io::loadNative(std::filesystem::path(file.toStdU16String()));
    return song ? song->info().title : std::string();
}

// What the document last said of a save: whether it was written.
struct Saves {
    std::optional<bool> saved;

    explicit Saves(const ScoreDocument& score) {
        QObject::connect(&score, &ScoreDocument::saveFinished,
                         [this](const QUrl& /*file*/, bool ok) { saved = ok; });
    }
    [[nodiscard]] bool finished() {
        return settle([this] { return saved.has_value(); });
    }
};

// How many recovery copies the document said it wrote.
struct Copies {
    int written = 0;

    explicit Copies(const ScoreDocument& score) {
        QObject::connect(&score, &ScoreDocument::recoveryWritten, [this] { ++written; });
    }
    [[nodiscard]] bool reach(int count) {
        return settle([this, count] { return written >= count; });
    }
};

// A song with music to open, titled `title`.
ghostnote::core::Song songTitled(const char* title) {
    ghostnote::core::Song song;
    song.info().title = title;
    song.addTrack(ghostnote::core::Track::fromPreset(
        *ghostnote::core::findInstrumentPreset("electric-guitar")));
    song.appendMeasures(1);
    return song;
}

} // namespace

TEST_CASE(
    "saving: the file holds the song as the save found it, and an edit meanwhile is unsaved") {
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    Saves saves(score);

    score.setSongTitle(QStringLiteral("Saved"));
    REQUIRE(song.laidOut());
    score.save(QUrl::fromLocalFile(folder.filePath(QStringLiteral("saved"))));
    // Before the save can be done: its result comes through the event loop.
    score.setSongTitle(QStringLiteral("Edited while saving"));
    REQUIRE(saves.finished());
    const QString file = folder.filePath(QStringLiteral("saved.ghost"));
    CHECK(*saves.saved);
    CHECK_FALSE(score.saving());
    CHECK(score.source() == QUrl::fromLocalFile(file));
    CHECK(score.modified());
    CHECK(titleIn(file) == "Saved");

    // Undoing the edit made while saving returns to the state saved.
    score.undo();
    REQUIRE(song.laidOut());
    CHECK(score.songTitle() == QStringLiteral("Saved"));
    CHECK_FALSE(score.modified());
}

TEST_CASE("saving: a layout that ends after a change of the mix leaves the change to save") {
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    Saves saves(score);

    // The title is drawn, so its layout runs; the mix lays nothing out and
    // changes the song before that layout comes through the event loop.
    score.setSongTitle(QStringLiteral("Mixed"));
    score.setTrackMix(0, 0.25, -0.5, false, false);
    REQUIRE(song.laidOut());
    CHECK(score.songTitle() == QStringLiteral("Mixed"));
    CHECK(score.song()->track(0).mix().volume == 0.25);
    CHECK(score.song()->track(0).mix().pan == -0.5);

    score.save(QUrl::fromLocalFile(folder.filePath(QStringLiteral("mixed"))));
    REQUIRE(saves.finished());
    CHECK(*saves.saved);
    CHECK_FALSE(score.modified());
    const auto saved = ghostnote::io::loadNative(
        std::filesystem::path(folder.filePath(QStringLiteral("mixed.ghost")).toStdU16String()));
    REQUIRE(saved.has_value());
    CHECK(saved->info().title == "Mixed");
    CHECK(saved->track(0).mix().volume == 0.25);
    CHECK(saved->track(0).mix().pan == -0.5);
}

TEST_CASE("saving: a save that ends after another song replaced the one it wrote marks nothing") {
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    Saves saves(score);

    score.setSongTitle(QStringLiteral("Replaced"));
    score.save(QUrl::fromLocalFile(folder.filePath(QStringLiteral("replaced"))));
    score.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(saves.finished());
    CHECK(*saves.saved);
    CHECK(titleIn(folder.filePath(QStringLiteral("replaced.ghost"))) == "Replaced");
    CHECK(score.source().isEmpty());
    CHECK_FALSE(score.modified());
}

TEST_CASE("saving: the recovery copy holds the song's unsaved changes, and goes once undone") {
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    score.setRecoveryFolder(folder.path());
    const ghostnote::app::RecoveryStore* store = score.recovery();
    REQUIRE(store != nullptr);
    bool written = false;
    QObject::connect(&score, &ScoreDocument::recoveryWritten, [&written] { written = true; });

    score.setSongTitle(QStringLiteral("Recovery copy"));
    score.writeRecovery();
    REQUIRE(settle([&] { return written && store->hasCopy(); }));
    CHECK(titleIn(store->copyFile()) == "Recovery copy");

    score.undo();
    REQUIRE(song.laidOut());
    CHECK_FALSE(score.modified());
    CHECK_FALSE(store->hasCopy());
}

TEST_CASE("recovery: a change is copied a while after it, though the edits go on without a pause") {
    const QTemporaryDir folder;
    const QTemporaryDir files;
    REQUIRE(folder.isValid());
    REQUIRE(files.isValid());
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    score.setRecoveryDelay(kDelay);
    CHECK(score.recoveryDelay() == kDelay);
    score.setRecoveryFolder(folder.path());
    const ghostnote::app::RecoveryStore* store = score.recovery();
    REQUIRE(store != nullptr);
    Copies copies(score);

    // An edit every ten milliseconds for up to ten times the delay: a clock
    // started again by each edit would write nothing while they go on.
    QElapsedTimer clock;
    clock.start();
    int edits = 0;
    while (copies.written == 0 && clock.elapsed() < (10 * kDelay).count()) {
        score.setSongTitle(QStringLiteral("Edit %1").arg(++edits));
        runFor(std::chrono::milliseconds{10});
    }
    CHECK(copies.written == 1);
    CHECK(edits > 1);
    REQUIRE(store->hasCopy());
    CHECK(titleIn(store->copyFile()).starts_with("Edit "));

    // Saved, the song needs no copy.
    Saves saves(score);
    score.save(QUrl::fromLocalFile(files.filePath(QStringLiteral("edited"))));
    REQUIRE(saves.finished());
    CHECK_FALSE(score.modified());
    CHECK_FALSE(store->hasCopy());
}

TEST_CASE("recovery: an undo back to the state copied, before the delay ends, writes nothing") {
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    score.setRecoveryDelay(kDelay);
    score.setRecoveryFolder(folder.path());
    const ghostnote::app::RecoveryStore* store = score.recovery();
    REQUIRE(store != nullptr);
    Copies copies(score);

    score.setSongTitle(QStringLiteral("Copied"));
    REQUIRE(copies.reach(1));
    score.setSongTitle(QStringLiteral("Undone"));
    // The copy holds the song as it is again: it is known by its revision
    // (ADR-0284).
    score.undo();
    runFor(4 * kDelay);
    CHECK(copies.written == 1);
    CHECK(score.modified());
    REQUIRE(store->hasCopy());
    CHECK(titleIn(store->copyFile()) == "Copied");
}

TEST_CASE("recovery: another folder takes the copy out of the one before and holds it instead") {
    const QTemporaryDir first;
    const QTemporaryDir second;
    REQUIRE(first.isValid());
    REQUIRE(second.isValid());
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    score.setRecoveryDelay(kDelay);
    score.setRecoveryFolder(first.path());
    Copies copies(score);

    score.setSongTitle(QStringLiteral("Moved"));
    REQUIRE(copies.reach(1));
    REQUIRE(score.recovery() != nullptr);
    const QString before = score.recovery()->copyFile();
    CHECK(QFileInfo::exists(before));

    score.setRecoveryFolder(second.path());
    CHECK_FALSE(QFileInfo::exists(before));
    REQUIRE(copies.reach(2));
    REQUIRE(score.recovery() != nullptr);
    REQUIRE(score.recovery()->hasCopy());
    CHECK(score.recovery()->copyFile() != before);
    CHECK(titleIn(score.recovery()->copyFile()) == "Moved");
}

TEST_CASE("recovery: a copy recovered goes once this run's copy holds its song") {
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    {
        // What a run that ended with the song unsaved left behind.
        ghostnote::app::RecoveryStore earlier(folder.path());
        REQUIRE(earlier.write(songTitled("Recovered"), {}, QStringLiteral("Recovered"),
                              earlier.removals()));
    }
    ScoreDocument score;
    score.setRecoveryDelay(kDelay);
    score.setRecoveryFolder(folder.path());
    Copies copies(score);
    const QVariantList left = score.recoverable();
    REQUIRE(left.size() == 1);
    const QString recovered = left[0].toMap().value(QStringLiteral("file")).toString();
    REQUIRE(QFileInfo::exists(recovered));

    score.recover(recovered);
    REQUIRE(copies.reach(1));
    CHECK(score.songTitle() == QStringLiteral("Recovered"));
    CHECK(score.modified());
    CHECK_FALSE(QFileInfo::exists(recovered));
    REQUIRE(score.recovery() != nullptr);
    REQUIRE(score.recovery()->hasCopy());
    CHECK(titleIn(score.recovery()->copyFile()) == "Recovered");
}

TEST_CASE("recovery: a pending Save As updates the source of the newer recovery copy") {
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    const auto original = QUrl::fromLocalFile(folder.filePath(QStringLiteral("original.ghost")));
    const auto newFile = QUrl::fromLocalFile(folder.filePath(QStringLiteral("new.ghost")));
    Saves saves(score);
    score.save(original);
    REQUIRE(saves.finished());
    REQUIRE(*saves.saved);
    REQUIRE(score.source() == original);

    score.setRecoveryFolder(folder.filePath(QStringLiteral("recovery")));
    score.setRecoveryDelay(kDelay);
    score.setSongTitle(QStringLiteral("Saved revision"));
    saves.saved.reset();
    score.save(newFile);
    score.setSongTitle(QStringLiteral("Recover this revision"));
    score.writeRecovery(); // starts with the original source before Save As settles
    REQUIRE(saves.finished());
    REQUIRE(*saves.saved);
    CHECK(score.modified());
    CHECK(score.source() == newFile);

    const QString file = score.recovery()->copyFile();
    const QString metadata = QFileInfo(file).absolutePath() + QLatin1Char('/') +
                             QFileInfo(file).completeBaseName() + QStringLiteral(".json");
    REQUIRE(settle([&] {
        QFile about(metadata);
        if (!about.open(QIODevice::ReadOnly)) {
            return false;
        }
        const auto source = QJsonDocument::fromJson(about.readAll())
                                .object()
                                .value(QStringLiteral("source"))
                                .toString();
        return QUrl(source) == newFile && titleIn(file) == "Recover this revision";
    }));
    CHECK(titleIn(original.toLocalFile()).empty());
    CHECK(titleIn(newFile.toLocalFile()) == "Saved revision");
}

TEST_CASE("recovery: saving removes the prior copy after a failed recovery write") {
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    const QString recoveryFolder = folder.filePath(QStringLiteral("recovery"));
    score.setRecoveryFolder(recoveryFolder);
    score.setRecoveryDelay(std::chrono::hours(1));
    Copies copies(score);
    score.setSongTitle(QStringLiteral("Older edit"));
    score.writeRecovery();
    REQUIRE(copies.reach(1));

    const auto* store = score.recovery();
    REQUIRE(store != nullptr);
    const QString copy = store->copyFile();
    const QString blocked =
        QDir(recoveryFolder).filePath(QFileInfo(copy).baseName() + QStringLiteral(".json.part"));
    REQUIRE(QDir().mkpath(blocked));
    score.setSongTitle(QStringLiteral("Latest edit"));
    score.writeRecovery();
    REQUIRE(QThreadPool::globalInstance()->waitForDone(10000));
    QCoreApplication::processEvents();
    REQUIRE(copies.written == 1);
    REQUIRE(titleIn(copy) == "Older edit");
    REQUIRE(QDir().rmdir(blocked));

    const QString destination = folder.filePath(QStringLiteral("latest.ghost"));
    Saves saves(score);
    score.save(QUrl::fromLocalFile(destination));
    REQUIRE(saves.finished());
    REQUIRE(*saves.saved);
    CHECK_FALSE(score.modified());
    CHECK(titleIn(destination) == "Latest edit");
    CHECK_FALSE(store->hasCopy());
}
