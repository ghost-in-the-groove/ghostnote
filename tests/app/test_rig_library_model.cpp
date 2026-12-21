// SPDX-License-Identifier: AGPL-3.0-or-later
// The player's rigs as a list model (ADR-0441, section 4): rows, roles, search
// and filters, the edits, and a listing that runs off the interface's thread
// and opens only the files that changed.
#include <ghostnote/core/builtin_rigs.hpp>

#include "rig_library_model.hpp"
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
using ghostnote::app::RigLibraryModel;

namespace {

core::Rig rigNamed(const std::string& name) {
    core::Rig rig = core::builtinRigs()[0].rig;
    rig.id = 1;
    rig.name = name;
    return rig;
}

QString text(const RigLibraryModel& model, int row, int role) {
    return model.data(model.index(row), role).toString();
}

QStringList column(const RigLibraryModel& model, int role = RigLibraryModel::NameRole) {
    QStringList out;
    for (int row = 0; row < model.rowCount(); ++row) {
        out << text(model, row, role);
    }
    return out;
}

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 10000) {
        QCoreApplication::processEvents();
    }
    return done();
}

} // namespace

TEST_CASE("RigLibraryModel lists the rigs with their roles, search and filters", "[app][rig]") {
    const QTemporaryDir temp;
    REQUIRE(temp.isValid());
    const QDir folder(temp.filePath(QStringLiteral("rigs")));
    RigLibraryModel model;
    model.setFolder(folder.path());
    // setFolder starts a worker. Let it finish before the first edit so it
    // cannot write an old index while the test is saving a rig.
    REQUIRE(settle([&] { return !model.loading(); }));
    CHECK(model.rowCount() == 0);
    INFO(model.problem().toStdString());
    CHECK(model.problem().isEmpty());

    REQUIRE(!model
                 .saveRig(rigNamed("Warm clean"),
                          {.style = core::RigStyle::Clean, .gain = core::RigGain::Low})
                 .isEmpty());
    REQUIRE(!model
                 .saveRig(rigNamed("Brown"),
                          {.style = core::RigStyle::Crunch, .gain = core::RigGain::High})
                 .isEmpty());
    REQUIRE(!model.saveRig(rigNamed("Brown"), {}).isEmpty()); // two of a name
    {
        std::ofstream(folder.filesystemPath() / "Damaged.ghostrig") << "not a rig";
    }
    model.refreshNow();
    CHECK(model.total() == 4);
    CHECK(model.lastOpened() == 1); // only the file the index did not know
    CHECK(column(model) == QStringList{"Brown", "Brown (2)", "Damaged", "Warm clean"});

    const int damaged = model.rowOf("Damaged.ghostrig");
    REQUIRE(damaged >= 0);
    CHECK_FALSE(text(model, damaged, RigLibraryModel::ErrorRole).isEmpty());
    CHECK(text(model, damaged, RigLibraryModel::RigNameRole).isEmpty());
    CHECK(text(model, damaged, RigLibraryModel::StyleRole).isEmpty());
    const int warm = model.rowOf("Warm clean.ghostrig");
    CHECK(text(model, warm, RigLibraryModel::StyleRole) == "clean");
    CHECK(text(model, warm, RigLibraryModel::GainRole) == "low");
    CHECK(model.data(model.index(warm), RigLibraryModel::SizeRole).toULongLong() > 0);
    CHECK(model.fileAt(warm) == "Warm clean.ghostrig");
    CHECK(model.fileAt(99).isEmpty());

    SECTION("search words, style, gain") {
        model.setSearchText("WARM");
        CHECK(column(model) == QStringList{"Warm clean"});
        model.setSearchText("");
        model.setStyle("crunch");
        CHECK(column(model) == QStringList{"Brown"});
        model.setStyle("");
        model.setGain("low");
        CHECK(column(model) == QStringList{"Warm clean"});
        model.setGain("not-a-gain"); // names nothing: any
        CHECK(model.count() == 4);
        model.setGain("");
        CHECK(model.count() == 4);
    }
    SECTION("favourites and recents, and the views are told") {
        int resets = 0;
        QObject::connect(&model, &QAbstractItemModel::modelReset, &model, [&] { ++resets; });
        REQUIRE(model.setFavourite("Warm clean.ghostrig", true));
        CHECK(resets == 0); // the same rows: only their data changed
        model.setFavouritesOnly(true);
        CHECK(column(model) == QStringList{"Warm clean"});
        model.setFavouritesOnly(false);
        REQUIRE(model.noteRecent("Brown.ghostrig"));
        REQUIRE(model.noteRecent("Warm clean.ghostrig"));
        REQUIRE(model.noteRecent("Brown.ghostrig"));
        model.setRecentOnly(true);
        CHECK(column(model) == QStringList{"Brown", "Warm clean"});
        CHECK_FALSE(model.setFavourite("nothing.ghostrig", true));
        CHECK_FALSE(model.lastError().isEmpty());
        CHECK(model.setFavourite("Brown.ghostrig", false));
        CHECK(model.lastError().isEmpty());
    }
    SECTION("rename, tags and remove: the file keeps its name") {
        REQUIRE(model.rename("Warm clean.ghostrig", "Glass"));
        const int row = model.rowOf("Warm clean.ghostrig");
        REQUIRE(row >= 0);
        CHECK(text(model, row, RigLibraryModel::NameRole) == "Glass");
        REQUIRE(model.setTags("Warm clean.ghostrig", "", "high"));
        CHECK(text(model, row, RigLibraryModel::StyleRole).isEmpty());
        CHECK(text(model, row, RigLibraryModel::GainRole) == "high");
        CHECK_FALSE(model.setTags("Warm clean.ghostrig", "loud", ""));
        CHECK_FALSE(model.rename("Damaged.ghostrig", "Fixed"));
        REQUIRE(model.remove("Brown.ghostrig"));
        CHECK(model.total() == 3);
        CHECK_FALSE(std::filesystem::exists(folder.filesystemPath() / "Brown.ghostrig"));
    }
    SECTION("a new model over the same folder opens no file") {
        RigLibraryModel again;
        again.setFolder(folder.path());
        REQUIRE(settle([&] { return !again.loading(); }));
        CHECK(again.total() == 4);
        CHECK(again.lastOpened() == 0);
    }
    SECTION("a rig saved can be opened again") {
        QStringList warnings;
        const auto rig = model.openRig("Warm clean.ghostrig", &warnings);
        REQUIRE(rig.has_value());
        CHECK(rig->name == "Warm clean");
        CHECK(warnings.isEmpty());
        CHECK_FALSE(model.openRig("Damaged.ghostrig", &warnings).has_value());
        CHECK_FALSE(model.lastError().isEmpty());
    }
}

TEST_CASE("RigLibraryModel lists off the interface's thread and settles on its event loop",
          "[app][rig]") {
    const QTemporaryDir temp;
    REQUIRE(temp.isValid());
    const QDir folder(temp.filePath(QStringLiteral("rigs")));
    {
        RigLibraryModel maker;
        maker.setFolder(folder.path());
        REQUIRE(settle([&] { return !maker.loading(); }));
        REQUIRE(!maker.saveRig(rigNamed("One"), {}).isEmpty());
        REQUIRE(!maker.saveRig(rigNamed("Two"), {}).isEmpty());
    }
    RigLibraryModel model;
    int refreshed = 0;
    QObject::connect(&model, &RigLibraryModel::refreshed, &model, [&] { ++refreshed; });
    model.setFolder(folder.path()); // lists at once
    CHECK(model.loading());
    // The index the folder kept is shown before the worker is done, which then
    // corrects it.
    CHECK(model.rowCount() == 2);
    REQUIRE(settle([&] { return refreshed >= 1 && !model.loading(); }));
    CHECK(model.rowCount() == 2);
    CHECK(model.lastOpened() == 0);

    SECTION("an edit made while a listing runs is not lost to it") {
        model.refresh();
        REQUIRE(model.setFavourite("One.ghostrig", true));
        REQUIRE(settle([&] { return !model.loading(); }));
        const int row = model.rowOf("One.ghostrig");
        REQUIRE(row >= 0);
        CHECK(model.data(model.index(row), RigLibraryModel::FavouriteRole).toBool());
    }
    SECTION("a file that goes away leaves the list") {
        std::filesystem::remove(folder.filesystemPath() / "Two.ghostrig");
        model.refresh();
        REQUIRE(settle([&] { return !model.loading(); }));
        CHECK(column(model) == QStringList{"One"});
    }
}
