// SPDX-License-Identifier: AGPL-3.0-or-later
// The browser of rigs (ADR-0441, section 4): the list that joins the program's
// rigs and the player's, each filter and the cost chips; moving through it hears
// the last rig only, every way out gives the song's own back, choosing is one
// undo step, and the player's own rigs are saved, renamed and removed in a
// folder of the test's own, never the real settings folder.
#include <ghostnote/audio/rig_cost.hpp>
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/rig_library.hpp>
#include <ghostnote/io/native_format.hpp>

#include "../temporary_path.hpp"
#include "audio_controller.hpp"
#include "rig_browser.hpp"
#include "rig_browser_list.hpp"
#include "rig_editor.hpp"
#include "rig_library.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

namespace {

namespace core = ghostnote::core;
namespace audio = ghostnote::audio;
using ghostnote::app::RigBrowser;
using ghostnote::app::RigBrowserList;
using ghostnote::app::RigCostReading;
using ghostnote::app::RigEditor;
using ghostnote::app::RigLibrary;
using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;
using ghostnote::testing::RemovedAfter;
using ghostnote::testing::temporaryPath;

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents();
    }
    return done();
}

void pump(int milliseconds) {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < milliseconds) {
        QCoreApplication::processEvents();
    }
}

QString text(const RigBrowserList& list, int row, int role = RigBrowserList::NameRole) {
    return list.data(list.index(row), role).toString();
}

QStringList names(const RigBrowserList& list) {
    QStringList out;
    for (int row = 0; row < list.count(); ++row) {
        out << text(list, row);
    }
    return out;
}

core::Rig rigNamed(const std::string& name, std::size_t from = 0) {
    core::Rig rig = core::builtinRigs()[from].rig;
    rig.id = 1;
    rig.name = name;
    return rig;
}

QString pathText(const std::filesystem::path& path) {
    return QString::fromStdString(path.string());
}

// Timings that hold every key a built-in rig's blocks cost, each `share` of a core.
std::shared_ptr<audio::MemoryCostStore> timings(double share) {
    auto store = std::make_shared<audio::MemoryCostStore>();
    for (const core::BuiltinRig& each : core::builtinRigs()) {
        for (const core::RigBlock& block : each.rig.blocks) {
            if (const std::string key = audio::costKey(block, 48000.0); !key.empty()) {
                store->put(key, share);
            }
        }
    }
    return store;
}

} // namespace

TEST_CASE("rig browser list: the program's six first, then the player's, each filter",
          "[app][rig]") {
    // Catch2 repeats this setup for each section in the same process. A file still
    // open on Windows can leave the previous section's rigs in a PID-based folder.
    const QTemporaryDir folder;
    REQUIRE(folder.isValid());
    RigLibrary library;
    library.setFolder(folder.path());
    REQUIRE(settle([&] { return !library.loading(); }));
    REQUIRE_FALSE(library
                      .saveRig(rigNamed("Warm clean"),
                               {.style = core::RigStyle::Clean, .gain = core::RigGain::Low})
                      .isEmpty());
    REQUIRE_FALSE(library
                      .saveRig(rigNamed("Wall of crunch"),
                               {.style = core::RigStyle::Crunch, .gain = core::RigGain::High})
                      .isEmpty());
    REQUIRE_FALSE(library.saveRig(rigNamed("Untagged"), {}).isEmpty());

    RigBrowserList list;
    list.setLibrary(&library);
    const auto programs = static_cast<int>(core::builtinRigs().size());
    CHECK(programs == 6);
    CHECK(list.total() == programs + 3);
    CHECK(list.count() == programs + 3);
    // Ghostnote's first, in their order; the player's after, by name.
    for (int row = 0; row < programs; ++row) {
        CHECK(list.builtinAt(row));
        CHECK(text(list, row) == QString::fromStdString(std::string(
                                     core::builtinRigs()[static_cast<std::size_t>(row)].title)));
    }
    CHECK(names(list).mid(programs) == QStringList{"Untagged", "Wall of crunch", "Warm clean"});
    CHECK(list.keyAt(0) == QStringLiteral("builtin:") +
                               QString::fromStdString(std::string(core::builtinRigs()[0].name)));
    CHECK_FALSE(list.builtinAt(programs));
    CHECK(list.rowOf(list.keyAt(programs)) == programs);

    SECTION("search finds each word in the name") {
        list.setSearchText(QStringLiteral("wall crunch"));
        CHECK(names(list) == QStringList{"Wall of crunch"});
        list.setSearchText(QStringLiteral("CLEAN"));
        CHECK(names(list).contains(QStringLiteral("Warm clean")));
        CHECK(names(list).contains(QStringLiteral("Clean")));
        list.setSearchText(QStringLiteral("nothing like it"));
        CHECK(list.count() == 0);
    }
    SECTION("style and gain are tags, the program's included") {
        list.setStyle(QStringLiteral("crunch"));
        CHECK(names(list).contains(QStringLiteral("Wall of crunch")));
        CHECK(names(list).contains(QStringLiteral("Crunch")));
        CHECK_FALSE(names(list).contains(QStringLiteral("Warm clean")));
        list.setGain(QStringLiteral("high"));
        CHECK(names(list).contains(QStringLiteral("Wall of crunch")));
        CHECK(list.count() <= 2 + programs);
        list.setStyle({});
        list.setGain(QStringLiteral("low"));
        CHECK(names(list).contains(QStringLiteral("Warm clean")));
        CHECK_FALSE(names(list).contains(QStringLiteral("Untagged")));
    }
    SECTION("favourites and recents are the player's") {
        const QString file = QStringLiteral("Warm clean.ghostrig");
        REQUIRE(library.find(file) != nullptr);
        REQUIRE(library.setFavourite(file, true));
        list.setFavouritesOnly(true);
        CHECK(names(list) == QStringList{"Warm clean"});
        list.setFavouritesOnly(false);
        list.setRecentOnly(true);
        CHECK(list.count() == 0);
        REQUIRE(library.noteRecent(QStringLiteral("Wall of crunch.ghostrig")));
        REQUIRE(library.noteRecent(QStringLiteral("Untagged.ghostrig")));
        CHECK(names(list) == QStringList{"Untagged", "Wall of crunch"}); // the latest first
    }
    SECTION("a row is read as its name, tags and cost") {
        list.setSearchText(QStringLiteral("wall"));
        const QString speech = text(list, 0, RigBrowserList::SpeechRole);
        CHECK(speech.startsWith(QStringLiteral("Wall of crunch, crunch, high gain")));
        list.setSearchText(QStringLiteral("Crunch"));
        // The program's "Crunch" is tagged crunch, medium gain.
        const int row = list.rowOf(QStringLiteral("builtin:crunch"));
        REQUIRE(row >= 0);
        CHECK(text(list, row, RigBrowserList::SpeechRole)
                  .startsWith(QStringLiteral("Crunch, crunch, medium gain, ")));
    }
}

TEST_CASE("rig browser list: cost classes come from this machine's timings and are never guessed",
          "[app][rig]") {
    CHECK(ghostnote::app::costClassOf({.share = 0.019, .timed = true, .pending = false}) ==
          QStringLiteral("light"));
    CHECK(ghostnote::app::costClassOf({.share = 0.02, .timed = true, .pending = false}) ==
          QStringLiteral("medium"));
    CHECK(ghostnote::app::costClassOf({.share = 0.05, .timed = true, .pending = false}) ==
          QStringLiteral("medium"));
    CHECK(ghostnote::app::costClassOf({.share = 0.051, .timed = true, .pending = false}) ==
          QStringLiteral("heavy"));
    CHECK(ghostnote::app::costClassOf({.share = 0.0, .timed = false, .pending = false}) ==
          QStringLiteral("untimed"));
    CHECK(ghostnote::app::costClassOf({}) == QStringLiteral("pending"));

    const std::filesystem::path folder = temporaryPath("ghostnote-rig-browser-costs");
    const RemovedAfter removed(folder);
    RigLibrary library;
    library.setFolder(pathText(folder));
    REQUIRE(settle([&] { return !library.loading(); }));
    REQUIRE_FALSE(library.saveRig(rigNamed("Mine", 3), {}).isEmpty());
    RigBrowserList list;
    list.setLibrary(&library);

    auto classOf = [&](const QString& key) {
        const int row = list.rowOf(key);
        REQUIRE(row >= 0);
        return text(list, row, RigBrowserList::CostClassRole);
    };
    // No timings: a rig with a block that costs says so, whatever its size.
    list.setCosts(nullptr);
    bool untimed = false;
    for (int row = 0; row < list.count(); ++row) {
        untimed =
            untimed || text(list, row, RigBrowserList::CostClassRole) == QStringLiteral("untimed");
    }
    CHECK(untimed);
    list.setCost(QStringLiteral("light"));
    for (int row = 0; row < list.count(); ++row) {
        CHECK(list.costAt(row).timed);
    }
    list.setCost({});

    // Cheap timings: everything is light, and the player's rig after its file is read.
    list.setCosts(timings(0.001));
    CHECK(classOf(QStringLiteral("builtin:crunch")) == QStringLiteral("light"));
    CHECK(settle([&] {
        return classOf(QStringLiteral("file:Mine.ghostrig")) != QStringLiteral("pending");
    }));
    CHECK(classOf(QStringLiteral("file:Mine.ghostrig")) == QStringLiteral("light"));
    CHECK(list.filesCosted() >= 1);
    list.setCost(QStringLiteral("heavy"));
    CHECK(list.count() == 0);

    // Dear timings: the rigs with a block that costs are heavy.
    list.setCost({});
    list.setCosts(timings(0.2));
    CHECK(settle([&] {
        return classOf(QStringLiteral("file:Mine.ghostrig")) != QStringLiteral("pending");
    }));
    list.setCost(QStringLiteral("heavy"));
    CHECK(list.count() >= 1);
    for (int row = 0; row < list.count(); ++row) {
        CHECK(text(list, row, RigBrowserList::CostClassRole) == QStringLiteral("heavy"));
        CHECK(list.costAt(row).share > 0.05);
    }
    // Costing a file once: the same listing again does not read it again.
    const int costed = list.filesCosted();
    list.setCost({});
    list.setSearchText(QStringLiteral("mine"));
    pump(50);
    CHECK(list.filesCosted() == costed);
}

TEST_CASE("rig browser list: a file's keys are kept in the folder, so it is opened to cost once",
          "[app][rig]") {
    const std::filesystem::path folder = temporaryPath("ghostnote-rig-browser-kept-keys");
    const RemovedAfter removed(folder);
    RigLibrary library;
    library.setFolder(pathText(folder));
    REQUIRE(settle([&] { return !library.loading(); }));
    REQUIRE_FALSE(library.saveRig(rigNamed("Mine", 3), {}).isEmpty());
    REQUIRE_FALSE(library.saveRig(rigNamed("Other", 4), {}).isEmpty());
    const auto reading = [](RigBrowserList& list, const char* key) {
        const int row = list.rowOf(QString::fromLatin1(key));
        REQUIRE(row >= 0);
        return text(list, row, RigBrowserList::CostClassRole);
    };

    {
        RigBrowserList first;
        first.setLibrary(&library);
        first.setCosts(timings(0.001));
        CHECK(settle(
            [&] { return reading(first, "file:Mine.ghostrig") != QStringLiteral("pending"); }));
        CHECK(settle([&] { return !first.costing(); }));
        CHECK(first.filesCosted() == 2);
    }
    CHECK(std::filesystem::exists(folder / "cost_keys.json"));

    // Another list over the folder, as at the next opening: the costs are
    // there at once and no file is opened.
    RigBrowserList again;
    again.setLibrary(&library);
    again.setCosts(timings(0.001));
    CHECK(reading(again, "file:Mine.ghostrig") == QStringLiteral("light"));
    CHECK(reading(again, "file:Other.ghostrig") == QStringLiteral("light"));
    pump(50);
    CHECK(again.filesCosted() == 0);

    // New timings change the costs without a file being opened.
    again.setCosts(timings(0.2));
    CHECK(reading(again, "file:Mine.ghostrig") == QStringLiteral("heavy"));
    pump(50);
    CHECK(again.filesCosted() == 0);

    // Another rate makes other keys: the files are looked at again, once.
    again.setCosts(timings(0.001), 44100.0);
    CHECK(reading(again, "file:Mine.ghostrig") == QStringLiteral("pending"));
    CHECK(
        settle([&] { return reading(again, "file:Mine.ghostrig") != QStringLiteral("pending"); }));
    CHECK(settle([&] { return !again.costing(); }));
    CHECK(again.filesCosted() == 2);

    // A file that changed is opened again, the other is not.
    REQUIRE(library.rename(QStringLiteral("Mine.ghostrig"), QStringLiteral("Mine, renamed")));
    CHECK(settle([&] { return !again.costing() && !library.loading(); }));
    CHECK(
        settle([&] { return reading(again, "file:Mine.ghostrig") != QStringLiteral("pending"); }));
    CHECK(again.filesCosted() == 3);
}

TEST_CASE("rig library: the index the folder kept is shown at once, before the files are looked at",
          "[app][rig]") {
    const std::filesystem::path folder = temporaryPath("ghostnote-rig-browser-at-once");
    const RemovedAfter removed(folder);
    {
        RigLibrary library;
        library.setFolder(pathText(folder));
        REQUIRE(settle([&] { return !library.loading(); }));
        REQUIRE_FALSE(library.saveRig(rigNamed("One"), {}).isEmpty());
        REQUIRE_FALSE(library.saveRig(rigNamed("Two"), {}).isEmpty());
    }
    RigLibrary library;
    library.setFolder(pathText(folder));
    // No turn of the event loop yet: the listing on the worker has not come back.
    CHECK(library.count() == 2);
    CHECK(settle([&] { return !library.loading(); }));
    CHECK(library.count() == 2);
}

namespace {

// A song with a rig on its first track, a browser over it and an audio controller.
struct Browsing {
    std::filesystem::path folder = temporaryPath("ghostnote-rig-browser-session");
    RemovedAfter removed{folder};
    SongToEdit song;
    RigEditor editor;
    AudioController audio;
    std::unique_ptr<RigBrowser> browser;
    int closed = 0;

    explicit Browsing(const char* source = "new", bool withRig = true) : song(source) {
        editor.setDocument(&song.score);
        audio.setDocument(&song.score);
        editor.setAudio(&audio);
        REQUIRE(editor.ready());
        if (withRig) {
            REQUIRE(editor.loadBuiltin(QStringLiteral("crunch")));
        }
        open();
    }
    void open() {
        editor.browse();
        browser = std::make_unique<RigBrowser>();
        browser->setFolder(pathText(folder));
        browser->setEditor(&editor);
        QObject::connect(browser.get(), &RigBrowser::closeRequested, [this] { ++closed; });
        REQUIRE(settle([&] { return !browser->list()->library()->loading(); }));
    }
    ScoreDocument& score() { return song.score; }
    int row(const char* key) { return browser->list()->rowOf(QString::fromLatin1(key)); }
    QString playing() {
        const auto& rigs = song.score.song()->track(0).rigs();
        return rigs.empty() ? QString() : QString::fromStdString(rigs.front().name);
    }
};

} // namespace

TEST_CASE("rig browser: moving hears the last rig only, and Escape gives the song's back",
          "[app][rig]") {
    Browsing b;
    CHECK(b.editor.browsing());
    CHECK_FALSE(b.audio.auditioning());
    const core::Rig song = *b.editor.shownRig();

    b.browser->setCurrent(b.row("builtin:lead"));
    REQUIRE(b.audio.auditionAsked().has_value());
    CHECK(b.audio.auditionAsked()->rig.name == "Lead");
    CHECK(b.audio.auditionAsked()->rig.id == song.id); // the identifier the track's rig has
    CHECK(b.browser->heard() == QStringLiteral("Lead"));

    // Running down the list: only the one it stops on is asked of the audio.
    b.browser->step(1);
    b.browser->step(1);
    b.browser->step(-1);
    CHECK(b.audio.auditionAsked()->rig.name ==
          std::string(core::builtinRigs()[static_cast<std::size_t>(b.browser->current())].title));
    // Nothing of it reached the song: no step, the rig as it was.
    CHECK(b.playing() == "Crunch");
    CHECK(*b.editor.shownRig() == song);

    b.browser->cancel();
    CHECK_FALSE(b.audio.auditioning());
    CHECK(b.browser->heard().isEmpty());
    CHECK_FALSE(b.editor.browsing());
    CHECK(b.closed == 1);
    CHECK(b.playing() == "Crunch");
}

TEST_CASE("rig browser: a file waits for a pause in the moving, and one is read", "[app][rig]") {
    Browsing b;
    for (const char* name : {"Alpha", "Beta", "Gamma"}) {
        REQUIRE_FALSE(b.browser->list()->library()->saveRig(rigNamed(name, 2), {}).isEmpty());
    }
    const int first = b.row("file:Alpha.ghostrig");
    REQUIRE(first >= 0);
    b.browser->setCurrent(first);
    b.browser->setCurrent(first + 1);
    b.browser->setCurrent(first + 2);
    // Nothing yet: the pause has not passed, so no file was read.
    CHECK_FALSE(b.audio.auditionAsked().has_value());
    REQUIRE(settle([&] { return b.audio.auditionAsked().has_value(); }));
    CHECK(b.audio.auditionAsked()->rig.name == "Gamma");
    b.browser->cancel();
    CHECK_FALSE(b.audio.auditioning());
}

TEST_CASE("rig browser: every other way out gives the song's rig back", "[app][rig]") {
    SECTION("another song") {
        Browsing b;
        b.browser->setCurrent(b.row("builtin:metal"));
        REQUIRE(b.audio.auditioning());
        b.score().newSong(QStringLiteral("electric-guitar"));
        CHECK_FALSE(b.audio.auditioning());
        CHECK_FALSE(b.editor.browsing());
        CHECK(b.closed == 1);
    }
    SECTION("an undo of the rig") {
        Browsing b;
        b.browser->setCurrent(b.row("builtin:metal"));
        REQUIRE(b.audio.auditioning());
        b.score().undo();
        CHECK_FALSE(b.audio.auditioning());
        CHECK_FALSE(b.editor.browsing());
    }
    SECTION("an edit of notes does not close it") {
        Browsing b;
        b.browser->setCurrent(b.row("builtin:metal"));
        const QString before = b.score().undoName();
        b.score().setCaretMix(QStringLiteral("volume"), 0.31);
        CHECK(b.score().undoName() != before);
        CHECK(b.audio.auditioning());
        CHECK(b.editor.browsing());
        CHECK(b.closed == 0);
    }
    SECTION("another track") {
        Browsing b("band.gp", false);
        b.browser->setCurrent(b.row("builtin:metal"));
        REQUIRE(b.audio.auditioning());
        b.score().setCaretTrack(1);
        CHECK_FALSE(b.audio.auditioning());
        CHECK_FALSE(b.editor.browsing());
    }
    SECTION("the browser going away, as the tab does") {
        Browsing b;
        b.browser->setCurrent(b.row("builtin:metal"));
        REQUIRE(b.audio.auditioning());
        b.browser.reset();
        CHECK_FALSE(b.audio.auditioning());
    }
    SECTION("the editor going away") {
        auto b = std::make_unique<Browsing>();
        b->browser->setCurrent(b->row("builtin:metal"));
        REQUIRE(b->audio.auditioning());
        b->browser->setEditor(nullptr);
        CHECK_FALSE(b->audio.auditioning());
    }
}

TEST_CASE("rig browser: choosing is one step that keeps the identifier", "[app][rig]") {
    Browsing b;
    const core::RigId id = b.editor.shownRig()->id;
    const QString before = b.score().undoName();
    b.browser->setCurrent(b.row("builtin:lead"));
    REQUIRE(b.audio.auditioning());
    REQUIRE(b.browser->choose(b.browser->current()));
    CHECK(b.score().undoName() == ScoreDocument::tr("Change rig"));
    CHECK(b.playing() == "Lead");
    CHECK(b.score().song()->track(0).rigs().size() == 1);
    CHECK(b.score().song()->track(0).rigs().front().id == id);
    CHECK_FALSE(b.audio.auditioning());
    CHECK_FALSE(b.editor.browsing());
    CHECK(b.closed == 1);
    // One undo gives the first rig back.
    b.score().undo();
    CHECK(b.playing() == "Crunch");
    CHECK(b.score().undoName() == before);
}

TEST_CASE("rig browser: on a track with no rig it is added, and a library rig is noted recent",
          "[app][rig]") {
    Browsing b("new", false);
    REQUIRE_FALSE(b.editor.hasRig());
    REQUIRE_FALSE(b.browser->list()->library()->saveRig(rigNamed("Mine", 2), {}).isEmpty());
    const int row = b.row("file:Mine.ghostrig");
    REQUIRE(row >= 0);
    b.browser->setCurrent(row);
    REQUIRE(b.browser->choose(row));
    CHECK(b.editor.hasRig());
    CHECK(b.playing() == "Mine");
    CHECK(b.score().song()->track(0).rigs().size() == 1);
    b.score().undo();
    CHECK_FALSE(b.editor.hasRig());
    // Chosen: the file is the latest recent.
    b.open();
    CHECK(b.browser->list()
              ->data(b.browser->list()->index(b.row("file:Mine.ghostrig")),
                     RigBrowserList::RecentRole)
              .toULongLong() > 0);
}

TEST_CASE("rig browser: another rig is added beside the song's", "[app][rig]") {
    Browsing b;
    REQUIRE(b.browser->addAnother(b.row("builtin:clean")));
    CHECK(b.score().song()->track(0).rigs().size() == 2);
    CHECK(b.playing() == "Crunch");
}

TEST_CASE(
    "rig browser: the player's rigs are saved, tagged, renamed, marked and removed in a folder",
    "[app][rig]") {
    Browsing b;
    const std::string folder = b.folder.string();
    const QString file = b.browser->saveShown(QStringLiteral("My crunch"), QStringLiteral("crunch"),
                                              QStringLiteral("medium"));
    REQUIRE(file == QStringLiteral("My crunch.ghostrig"));
    CHECK(std::filesystem::exists(b.folder / "My crunch.ghostrig"));
    CHECK(b.browser->list()->total() == 7);
    CHECK(b.browser->problem().isEmpty());
    // The rig saved is the song's, name changed: the song's own is not renamed.
    CHECK(b.playing() == "Crunch");

    int row = b.row("file:My crunch.ghostrig");
    REQUIRE(row >= 0);
    CHECK(text(*b.browser->list(), row, RigBrowserList::GainRole) == QStringLiteral("medium"));
    CHECK(b.browser->toggleFavourite(row));
    CHECK(b.browser->list()
              ->data(b.browser->list()->index(row), RigBrowserList::FavouriteRole)
              .toBool());
    CHECK(b.browser->setTags(row, QStringLiteral("lead"), QStringLiteral("high")));
    CHECK(text(*b.browser->list(), row, RigBrowserList::StyleRole) == QStringLiteral("lead"));
    // The rig heard says its new name.
    b.browser->setCurrent(row);
    b.browser->hearNow();
    REQUIRE_FALSE(b.browser->heard().isEmpty());
    CHECK(b.browser->rename(row, QStringLiteral("Renamed")));
    CHECK(b.browser->heard() == QStringLiteral("Renamed"));
    b.browser->setCurrent(-1);
    row = static_cast<int>(names(*b.browser->list()).indexOf(QStringLiteral("Renamed")));
    REQUIRE(row >= 0);
    const QString renamed = b.browser->list()->fileAt(row);
    // A name the rig lacks.
    CHECK_FALSE(b.browser->rename(row, QString()));
    CHECK_FALSE(b.browser->problem().isEmpty());
    CHECK(b.browser->saveShown(QStringLiteral("  "), {}, {}).isEmpty());

    // The program's rigs have no file to rename or remove.
    CHECK_FALSE(b.browser->rename(b.row("builtin:clean"), QStringLiteral("x")));
    CHECK_FALSE(b.browser->removeRow(b.row("builtin:clean")));

    // The current follows its rig through the list changing.
    b.browser->setCurrent(row);
    b.browser->list()->setSearchText(QStringLiteral("Renamed"));
    CHECK(b.browser->current() == 0);
    b.browser->list()->setSearchText(QStringLiteral("Clean"));
    CHECK(b.browser->current() == -1);
    CHECK_FALSE(b.audio.auditioning());
    b.browser->list()->setSearchText({});

    const int gone = b.row(("file:" + renamed.toStdString()).c_str());
    REQUIRE(gone >= 0);
    CHECK(b.browser->removeRow(gone));
    CHECK_FALSE(std::filesystem::exists(b.folder / renamed.toStdString()));
    CHECK(b.browser->list()->total() == 6);
    // Only the temporary folder was written.
    CHECK(b.browser->folder() == QString::fromStdString(folder));
}

TEST_CASE("rig browser: a rig file is opened and chosen, and a file that is no rig says so",
          "[app][rig]") {
    Browsing b;
    const std::filesystem::path file = b.folder / "sent.ghostrig";
    std::filesystem::create_directories(b.folder);
    ghostnote::io::saveRigFile(rigNamed("Sent to me", 4), file);
    const std::string before(b.score().undoName().toStdString());
    REQUIRE(b.browser->openFile(pathText(file)));
    CHECK(b.playing() == "Sent to me");
    CHECK(b.score().undoName() == ScoreDocument::tr("Change rig"));
    CHECK_FALSE(b.editor.browsing());

    // Not a rig: nothing changes, and the reason is the player's words.
    const std::filesystem::path bad = b.folder / "bad.ghostrig";
    std::ofstream(bad) << "not a zip";
    b.open();
    CHECK_FALSE(b.browser->openFile(pathText(bad)));
    CHECK(b.browser->problem() ==
          QCoreApplication::translate("ghostnote::app::RigEditor",
                                      "This file cannot be read as a rig."));
    CHECK(b.playing() == "Sent to me");
    CHECK(b.editor.browsing());
    // A url from a dialog or a drop reads too.
    const QVariantMap done = b.editor.chooseRigFile(QStringLiteral("file:///") + pathText(file));
    CHECK(done.value(QStringLiteral("ok")).toBool());
}

TEST_CASE(
    "rig browser: the notice says how many lanes went, and what the library says is translated",
    "[app][rig]") {
    Browsing b;
    b.editor.announceChange(0);
    CHECK(b.editor.notice().isEmpty());
    b.editor.announceChange(1);
    CHECK_FALSE(b.editor.notice().isEmpty());
    b.editor.announceChange(3, QStringLiteral("a warning"));
    CHECK(b.editor.notice().contains(QLatin1Char('3')));
    CHECK(b.editor.notice().contains(QStringLiteral("a warning")));
    b.editor.clearNotice();
    CHECK(b.editor.notice().isEmpty());

    using ghostnote::app::RigBrowser;
    using Problem = ghostnote::io::RigLibraryProblem;
    CHECK(RigBrowser::translated(Problem::Open) ==
          QCoreApplication::translate("ghostnote::app::RigBrowser",
                                      "Could not open the rig's file."));
    CHECK(RigBrowser::translated(Problem::DamagedIndex).contains(QStringLiteral("damaged")));
    CHECK(RigBrowser::translated(Problem::Other) ==
          QCoreApplication::translate("ghostnote::app::RigBrowser",
                                      "Something went wrong with your rigs."));
}

TEST_CASE("rig browser: Listen says why a track cannot be listened to", "[app][rig]") {
    Browsing b;
    b.browser->setCurrent(b.row("builtin:lead"));
    // A new song's first measures hold no note: dimmed, with the reason.
    CHECK_FALSE(b.browser->canListen());
    CHECK(b.browser->listenProblem() == b.audio.listenProblem(0));
    CHECK_FALSE(b.browser->listenProblem().isEmpty());
    CHECK_FALSE(b.browser->listen());
}

TEST_CASE("rig browser: an editor with a rig can be saved from the start", "[app][rig]") {
    const std::filesystem::path folder = temporaryPath("ghostnote-rig-browser-can-save");
    const RemovedAfter removed{folder};
    SongToEdit song("new");
    RigEditor editor;
    editor.setDocument(&song.score);
    REQUIRE(editor.loadBuiltin(QStringLiteral("crunch")));
    RigBrowser browser;
    browser.setFolder(pathText(folder));
    CHECK_FALSE(browser.canSave());
    int told = 0;
    QObject::connect(&browser, &RigBrowser::listenChanged, [&told] { ++told; });
    browser.setEditor(&editor);
    CHECK(browser.canSave());
    CHECK(told > 0);
}
