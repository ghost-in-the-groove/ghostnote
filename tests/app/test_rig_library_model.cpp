// SPDX-License-Identifier: AGPL-3.0-or-later
// The player's rigs as a typed store (ADR-0441, section 4): entries, edits,
// and a listing that runs off the interface's thread and opens only the files
// that changed.
#include <ghostnote/core/builtin_rigs.hpp>

#include "rig_library.hpp"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QObject>
#include <QTemporaryDir>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>

namespace core = ghostnote::core;
using ghostnote::app::RigLibrary;

namespace {

core::Rig rigNamed(const std::string& name) {
    core::Rig rig = core::builtinRigs()[0].rig;
    rig.id = 1;
    rig.name = name;
    return rig;
}

QStringList names(const RigLibrary& library) {
    QStringList out;
    for (const RigLibrary::Entry& entry : library.entries()) {
        out << entry.name;
    }
    return out;
}

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents();
    }
    return done();
}

} // namespace

TEST_CASE("RigLibrary lists the rigs with their entries, edits and errors", "[app][rig]") {
    const QTemporaryDir temp;
    REQUIRE(temp.isValid());
    const QDir folder(temp.filePath(QStringLiteral("rigs")));
    RigLibrary library;
    library.setFolder(folder.path());
    // setFolder starts a worker. Let it finish before the first edit so it
    // cannot write an old index while the test is saving a rig.
    REQUIRE(settle([&] { return !library.loading(); }));
    CHECK(library.count() == 0);
    INFO(library.problem().toStdString());
    CHECK(library.problem().isEmpty());

    REQUIRE(!library
                 .saveRig(rigNamed("Warm clean"),
                          {.style = core::RigStyle::Clean, .gain = core::RigGain::Low})
                 .isEmpty());
    REQUIRE(!library
                 .saveRig(rigNamed("Brown"),
                          {.style = core::RigStyle::Crunch, .gain = core::RigGain::High})
                 .isEmpty());
    REQUIRE(!library.saveRig(rigNamed("Brown"), {}).isEmpty()); // two of a name
    {
        std::ofstream(folder.filesystemPath() / "Damaged.ghostrig") << "not a rig";
    }
    library.refreshNow();
    CHECK(library.count() == 4);
    CHECK(library.lastOpened() == 1); // only the file the index did not know
    CHECK(names(library) == QStringList{"Brown", "Brown (2)", "Damaged", "Warm clean"});

    const RigLibrary::Entry* damaged = library.find(QStringLiteral("Damaged.ghostrig"));
    REQUIRE(damaged != nullptr);
    CHECK_FALSE(damaged->error.isEmpty());
    CHECK(damaged->rigName.isEmpty());
    CHECK(damaged->style.isEmpty());
    const RigLibrary::Entry* warm = library.find(QStringLiteral("Warm clean.ghostrig"));
    REQUIRE(warm != nullptr);
    CHECK(warm->style == "clean");
    CHECK(warm->gain == "low");
    CHECK(warm->size > 0);
    CHECK(library.find(QStringLiteral("missing.ghostrig")) == nullptr);

    SECTION("favourites and recents emit entriesChanged only when state changes") {
        int changed = 0;
        QObject::connect(&library, &RigLibrary::entriesChanged, &library, [&] { ++changed; });
        REQUIRE(library.setFavourite("Warm clean.ghostrig", true));
        CHECK(changed == 1);
        REQUIRE(library.find(QStringLiteral("Warm clean.ghostrig"))->favourite);
        REQUIRE(library.setFavourite("Warm clean.ghostrig", true));
        CHECK(changed == 1); // unchanged value

        REQUIRE(library.noteRecent("Brown.ghostrig"));
        REQUIRE(library.noteRecent("Warm clean.ghostrig"));
        REQUIRE(library.noteRecent("Brown.ghostrig"));
        const RigLibrary::Entry* brown = library.find(QStringLiteral("Brown.ghostrig"));
        const RigLibrary::Entry* warmAfter = library.find(QStringLiteral("Warm clean.ghostrig"));
        REQUIRE(brown != nullptr);
        REQUIRE(warmAfter != nullptr);
        CHECK(brown->recent > warmAfter->recent);

        CHECK_FALSE(library.setFavourite("nothing.ghostrig", true));
        CHECK_FALSE(library.lastError().isEmpty());
        CHECK(library.setFavourite("Brown.ghostrig", false));
        CHECK(library.lastError().isEmpty());
    }
    SECTION("rename, tags and remove: the file keeps its name") {
        REQUIRE(library.rename("Warm clean.ghostrig", "Glass"));
        const RigLibrary::Entry* entry = library.find(QStringLiteral("Warm clean.ghostrig"));
        REQUIRE(entry != nullptr);
        CHECK(entry->name == "Glass");
        CHECK(names(library) == QStringList{"Brown", "Brown (2)", "Damaged", "Glass"});
        REQUIRE(library.setTags("Warm clean.ghostrig", "", "high"));
        entry = library.find(QStringLiteral("Warm clean.ghostrig"));
        REQUIRE(entry != nullptr);
        CHECK(entry->style.isEmpty());
        CHECK(entry->gain == "high");
        CHECK_FALSE(library.setTags("Warm clean.ghostrig", "loud", ""));
        CHECK_FALSE(library.rename("Damaged.ghostrig", "Fixed"));
        REQUIRE(library.remove("Brown.ghostrig"));
        CHECK(library.count() == 3);
        CHECK_FALSE(std::filesystem::exists(folder.filesystemPath() / "Brown.ghostrig"));
    }
    SECTION("a new library over the same folder opens no file") {
        RigLibrary again;
        again.setFolder(folder.path());
        REQUIRE(settle([&] { return !again.loading(); }));
        CHECK(again.count() == 4);
        CHECK(again.lastOpened() == 0);
    }
    SECTION("a rig saved can be opened again") {
        QStringList warnings;
        const auto rig = library.openRig("Warm clean.ghostrig", &warnings);
        REQUIRE(rig.has_value());
        CHECK(rig->name == "Warm clean");
        CHECK(warnings.isEmpty());
        CHECK_FALSE(library.openRig("Damaged.ghostrig", &warnings).has_value());
        CHECK_FALSE(library.lastError().isEmpty());
    }
}

TEST_CASE("RigLibrary lists off the interface's thread and settles on its event loop",
          "[app][rig]") {
    const QTemporaryDir temp;
    REQUIRE(temp.isValid());
    const QDir folder(temp.filePath(QStringLiteral("rigs")));
    {
        RigLibrary maker;
        maker.setFolder(folder.path());
        REQUIRE(settle([&] { return !maker.loading(); }));
        REQUIRE(!maker.saveRig(rigNamed("One"), {}).isEmpty());
        REQUIRE(!maker.saveRig(rigNamed("Two"), {}).isEmpty());
    }
    RigLibrary library;
    int refreshed = 0;
    QObject::connect(&library, &RigLibrary::refreshed, &library, [&] { ++refreshed; });
    library.setFolder(folder.path()); // lists at once
    CHECK(library.loading());
    // The index the folder kept is shown before the worker is done, which then
    // corrects it.
    CHECK(library.count() == 2);
    REQUIRE(settle([&] { return refreshed >= 1 && !library.loading(); }));
    CHECK(library.count() == 2);
    CHECK(library.lastOpened() == 0);

    SECTION("an edit made while a listing runs is not lost to it") {
        library.refresh();
        REQUIRE(library.setFavourite("One.ghostrig", true));
        REQUIRE(settle([&] { return !library.loading(); }));
        const RigLibrary::Entry* entry = library.find(QStringLiteral("One.ghostrig"));
        REQUIRE(entry != nullptr);
        CHECK(entry->favourite);
    }
    SECTION("a file that goes away leaves the entries") {
        std::filesystem::remove(folder.filesystemPath() / "Two.ghostrig");
        library.refresh();
        REQUIRE(settle([&] { return !library.loading(); }));
        CHECK(names(library) == QStringList{"One"});
    }
}
