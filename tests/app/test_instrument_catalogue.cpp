// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/io/native_format.hpp>

#include "instrument_catalogue.hpp"
#include "instrument_choices.hpp"
#include "score_document.hpp"
#include <QEventLoop>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlError>
#include <QSet>
#include <QSettings>
#include <QStringList>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <filesystem>
#include <memory>

namespace core = ghostnote::core;
using ghostnote::app::instrumentCatalogueFamilies;
using ghostnote::app::instrumentCataloguePreset;
using ghostnote::app::instrumentCataloguePresets;
using ghostnote::app::InstrumentChoices;
using ghostnote::app::instrumentFamilyLabel;
using ghostnote::app::instrumentPresetAliases;
using ghostnote::app::instrumentPresetName;
using ghostnote::app::ScoreDocument;
using ghostnote::app::searchInstrumentCatalogue;

namespace {

QStringList idsOf(const QVariantList& entries) {
    QStringList ids;
    for (const QVariant& item : entries) {
        ids.append(item.toMap().value(QStringLiteral("id")).toString());
    }
    return ids;
}

bool openAndWait(ScoreDocument& doc, const QUrl& url) {
    QEventLoop loop;
    bool finished = false;
    const auto conn = QObject::connect(&doc, &ScoreDocument::busyChanged, &loop, [&] {
        if (!doc.busy()) {
            finished = true;
            loop.quit();
        }
    });
    QTimer::singleShot(5000, &loop, &QEventLoop::quit);
    doc.open(url);
    if (doc.busy()) {
        loop.exec();
    } else {
        finished = true;
    }
    QObject::disconnect(conn);
    return finished && doc.status() == ScoreDocument::Status::Ready;
}

} // namespace

TEST_CASE("Instrument catalogue groups every preset once across all nine families",
          "[app][instrument]") {
    const QVariantList families = instrumentCatalogueFamilies();
    const QStringList expectedFamilyIds{
        QStringLiteral("guitars"),    QStringLiteral("basses"),  QStringLiteral("keyboards"),
        QStringLiteral("percussion"), QStringLiteral("strings"), QStringLiteral("winds"),
        QStringLiteral("brass"),      QStringLiteral("voices"),  QStringLiteral("other"),
    };
    REQUIRE(families.size() == expectedFamilyIds.size());

    QStringList seenOrder;
    QSet<QString> seenUnique;
    for (qsizetype i = 0; i < families.size(); ++i) {
        const QVariantMap family = families[i].toMap();
        const QString familyId = family.value(QStringLiteral("id")).toString();
        const QString familyName = family.value(QStringLiteral("name")).toString();
        const QVariantList presets = family.value(QStringLiteral("presets")).toList();

        CHECK(familyId == expectedFamilyIds[i]);
        CHECK_FALSE(familyName.isEmpty());
        CHECK_FALSE(presets.isEmpty());

        for (const QVariant& presetVar : presets) {
            const QVariantMap entry = presetVar.toMap();
            const QString id = entry.value(QStringLiteral("id")).toString();
            INFO(id.toStdString());
            CHECK_FALSE(id.isEmpty());
            CHECK_FALSE(entry.value(QStringLiteral("name")).toString().isEmpty());
            CHECK(entry.value(QStringLiteral("family")).toString() == familyId);
            CHECK(entry.value(QStringLiteral("familyName")).toString() == familyName);
            CHECK_FALSE(entry.value(QStringLiteral("icon")).toString().isEmpty());
            CHECK_FALSE(entry.value(QStringLiteral("aliases")).toStringList().isEmpty());
            CHECK_FALSE(seenUnique.contains(id));
            seenUnique.insert(id);
            seenOrder.append(id);
        }
    }

    const QVariantList flat = instrumentCataloguePresets();
    CHECK(seenOrder.size() == static_cast<qsizetype>(core::instrumentPresets().size()));
    CHECK(idsOf(flat) == seenOrder);
    CHECK(ScoreDocument::instrumentFamilies() == families);
    CHECK(ScoreDocument::instrumentPresets() == flat);
}

TEST_CASE("Instrument catalogue exposes real defaults for bass, 7-string guitar, piano and drums",
          "[app][instrument]") {
    const QVariantMap bass = instrumentCataloguePreset(u"electric-bass");
    CHECK(bass.value(QStringLiteral("family")).toString() == QStringLiteral("basses"));
    CHECK(bass.value(QStringLiteral("kind")).toString() == QStringLiteral("fretted"));
    CHECK(bass.value(QStringLiteral("midiProgram")).toInt() == 33);
    CHECK(bass.value(QStringLiteral("writtenOffset")).toInt() == 12);
    CHECK(bass.value(QStringLiteral("staffCount")).toInt() == 1);
    CHECK(bass.value(QStringLiteral("clefs")).toStringList() ==
          QStringList{QStringLiteral("bass-8vb")});
    CHECK(bass.value(QStringLiteral("fretted")).toBool());
    CHECK(bass.value(QStringLiteral("stringCount")).toInt() == 4);
    CHECK(bass.value(QStringLiteral("tuningPreset")).toString() == QStringLiteral("bass"));
    CHECK(bass.value(QStringLiteral("tuningNotes")).toString() == QStringLiteral("E1 A1 D2 G2"));
    CHECK(bass.value(QStringLiteral("defaultView")).toString() == QStringLiteral("both"));
    CHECK_FALSE(bass.value(QStringLiteral("soundName")).toString().isEmpty());

    const QVariantMap seven = instrumentCataloguePreset(u"seven-string-guitar");
    CHECK(seven.value(QStringLiteral("family")).toString() == QStringLiteral("guitars"));
    CHECK(seven.value(QStringLiteral("kind")).toString() == QStringLiteral("fretted"));
    CHECK(seven.value(QStringLiteral("midiProgram")).toInt() == 30);
    CHECK(seven.value(QStringLiteral("writtenOffset")).toInt() == 12);
    CHECK(seven.value(QStringLiteral("staffCount")).toInt() == 1);
    CHECK(seven.value(QStringLiteral("clefs")).toStringList() ==
          QStringList{QStringLiteral("treble-8vb")});
    CHECK(seven.value(QStringLiteral("stringCount")).toInt() == 7);
    CHECK(seven.value(QStringLiteral("tuningPreset")).toString() == QStringLiteral("guitar-7"));
    CHECK(seven.value(QStringLiteral("tuningNotes")).toString() ==
          QStringLiteral("B1 E2 A2 D3 G3 B3 E4"));

    const QVariantMap piano = instrumentCataloguePreset(u"piano");
    CHECK(piano.value(QStringLiteral("family")).toString() == QStringLiteral("keyboards"));
    CHECK(piano.value(QStringLiteral("kind")).toString() == QStringLiteral("keyboard"));
    CHECK(piano.value(QStringLiteral("midiProgram")).toInt() == 0);
    CHECK(piano.value(QStringLiteral("staffCount")).toInt() == 2);
    CHECK(piano.value(QStringLiteral("clefs")).toStringList() ==
          QStringList{QStringLiteral("treble"), QStringLiteral("bass")});
    CHECK_FALSE(piano.value(QStringLiteral("fretted")).toBool());
    CHECK(piano.value(QStringLiteral("stringCount")).toInt() == 0);
    CHECK(piano.value(QStringLiteral("defaultView")).toString() == QStringLiteral("standard"));

    const QVariantMap drums = instrumentCataloguePreset(u"drum-kit");
    CHECK(drums.value(QStringLiteral("family")).toString() == QStringLiteral("percussion"));
    CHECK(drums.value(QStringLiteral("kind")).toString() == QStringLiteral("percussion"));
    CHECK(drums.value(QStringLiteral("staffCount")).toInt() == 1);
    CHECK(drums.value(QStringLiteral("clefs")).toStringList() ==
          QStringList{QStringLiteral("percussion")});
    CHECK_FALSE(drums.value(QStringLiteral("fretted")).toBool());
    CHECK(drums.value(QStringLiteral("stringCount")).toInt() == 0);
    CHECK(drums.value(QStringLiteral("soundName")).toString().isEmpty());

    CHECK(instrumentCataloguePreset(u"not-a-preset").isEmpty());
    CHECK_FALSE(instrumentFamilyLabel(core::InstrumentFamily::Brass).isEmpty());
    CHECK(instrumentPresetName("electric-guitar") == QStringLiteral("Electric guitar"));
    CHECK_FALSE(instrumentPresetAliases("ukulele").isEmpty());
}

TEST_CASE("Instrument catalogue search matches names, aliases, ids and families",
          "[app][instrument]") {
    CHECK(idsOf(searchInstrumentCatalogue(QStringLiteral("uke")))
              .contains(QStringLiteral("ukulele")));
    CHECK(idsOf(searchInstrumentCatalogue(QStringLiteral("nylon")))
              .contains(QStringLiteral("classical-guitar")));
    CHECK(idsOf(searchInstrumentCatalogue(QStringLiteral("kit")))
              .contains(QStringLiteral("drum-kit")));
    CHECK(idsOf(searchInstrumentCatalogue(QStringLiteral("rhodes")))
              .contains(QStringLiteral("electric-piano")));
    CHECK(idsOf(searchInstrumentCatalogue(QStringLiteral("double bass")))
              .contains(QStringLiteral("contrabass")));
    CHECK(idsOf(searchInstrumentCatalogue(QStringLiteral("7 string")))
              .contains(QStringLiteral("seven-string-guitar")));

    // Family filter restricts results to that family only.
    const QVariantList brassOnly =
        searchInstrumentCatalogue(QStringLiteral("horn"), QStringLiteral("brass"));
    const QStringList brassIds = idsOf(brassOnly);
    CHECK(brassIds.contains(QStringLiteral("french-horn")));
    CHECK_FALSE(brassIds.contains(QStringLiteral("alto-sax")));

    // Empty query returns the whole family or whole catalogue.
    CHECK(searchInstrumentCatalogue(QString(), QStringLiteral("basses")).size() ==
          static_cast<qsizetype>(core::instrumentPresets(core::InstrumentFamily::Basses).size()));
    CHECK(searchInstrumentCatalogue(QString()).size() ==
          static_cast<qsizetype>(core::instrumentPresets().size()));
    CHECK(searchInstrumentCatalogue(QStringLiteral("kazoo-orchestra")).isEmpty());
    CHECK(searchInstrumentCatalogue(QStringLiteral("guitar"), QStringLiteral("unknown-family"))
              .isEmpty());
}

TEST_CASE("InstrumentChoices keeps favourites and recents separate from the catalogue",
          "[app][instrument]") {
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString settingsPath = dir.filePath(QStringLiteral("choices.ini"));

    const QVariantList catalogueBefore = instrumentCatalogueFamilies();

    InstrumentChoices choices;
    choices.setSettingsFile(settingsPath);
    choices.setRemember(true);

    CHECK(choices.favouriteIds().isEmpty());
    CHECK(choices.recentIds().isEmpty());

    // Unknown ids are rejected.
    CHECK_FALSE(choices.toggleFavourite(QStringLiteral("unknown-instrument")));
    choices.addFavourite(QStringLiteral("unknown-instrument"));
    choices.recordRecent(QStringLiteral("unknown-instrument"));
    CHECK(choices.favouriteIds().isEmpty());
    CHECK(choices.recentIds().isEmpty());

    // Favourites preserve order, deduplicate and toggle.
    CHECK(choices.toggleFavourite(QStringLiteral("seven-string-guitar")));
    choices.addFavourite(QStringLiteral("piano"));
    choices.addFavourite(QStringLiteral("piano"));
    CHECK(choices.isFavourite(QStringLiteral("seven-string-guitar")));
    CHECK(choices.favouriteIds() ==
          QStringList{QStringLiteral("seven-string-guitar"), QStringLiteral("piano")});
    CHECK(idsOf(choices.favourites()) == choices.favouriteIds());
    CHECK_FALSE(choices.toggleFavourite(QStringLiteral("seven-string-guitar")));
    CHECK(choices.favouriteIds() == QStringList{QStringLiteral("piano")});

    // Recent choices keep latest first, deduplicated and capped at kRecentLimit.
    const QStringList sampleIds{
        QStringLiteral("electric-guitar"), QStringLiteral("electric-bass"),
        QStringLiteral("piano"),           QStringLiteral("drum-kit"),
        QStringLiteral("violin"),          QStringLiteral("flute"),
        QStringLiteral("trumpet"),         QStringLiteral("voice"),
        QStringLiteral("ukulele"),         QStringLiteral("banjo"),
    };
    for (const QString& id : sampleIds) {
        choices.recordRecent(id);
    }
    CHECK(choices.recentIds().size() == InstrumentChoices::kRecentLimit);
    CHECK(choices.recentIds().front() == QStringLiteral("banjo"));
    CHECK_FALSE(choices.recentIds().contains(QStringLiteral("electric-guitar")));

    // Re-recording an existing recent moves it to the top without duplicating.
    choices.recordRecent(QStringLiteral("piano"));
    CHECK(choices.recentIds().size() == InstrumentChoices::kRecentLimit);
    CHECK(choices.recentIds().front() == QStringLiteral("piano"));
    CHECK(choices.recentIds().count(QStringLiteral("piano")) == 1);
    CHECK(idsOf(choices.recent()) == choices.recentIds());

    // Catalogue itself stays completely unchanged.
    CHECK(instrumentCatalogueFamilies() == catalogueBefore);

    // Reloading from settings keeps valid ids and drops corrupted/unknown entries.
    {
        QSettings raw(settingsPath, QSettings::IniFormat);
        QStringList favs = raw.value(QStringLiteral("instruments/favourites")).toStringList();
        favs.append(QStringLiteral("stale-preset-id"));
        raw.setValue(QStringLiteral("instruments/favourites"), favs);
        raw.sync();
    }

    InstrumentChoices reloaded;
    reloaded.setSettingsFile(settingsPath);
    reloaded.setRemember(true);
    CHECK(reloaded.favouriteIds() == QStringList{QStringLiteral("piano")});
    CHECK(reloaded.recentIds() == choices.recentIds());
}

TEST_CASE("ScoreDocument resolves presets and preserves an imported custom instrument",
          "[app][instrument]") {
    ScoreDocument score;
    score.newSong(QStringLiteral("electric-bass"));
    score.addTrack(QStringLiteral("seven-string-guitar"));
    score.addTrack(QStringLiteral("piano"));
    score.addTrack(QStringLiteral("drum-kit"));

    const QVariantList tracks = score.tracks();
    REQUIRE(tracks.size() == 4);
    CHECK(tracks[0].toMap().value(QStringLiteral("fretted")).toBool());
    CHECK(tracks[0].toMap().value(QStringLiteral("program")).toInt() == 33);
    CHECK(score.trackTuning(0).value(QStringLiteral("notes")).toString() ==
          QStringLiteral("E1 A1 D2 G2"));
    CHECK(tracks[1].toMap().value(QStringLiteral("fretted")).toBool());
    CHECK(tracks[1].toMap().value(QStringLiteral("program")).toInt() == 30);
    CHECK(score.trackTuning(1).value(QStringLiteral("notes")).toString() ==
          QStringLiteral("B1 E2 A2 D3 G3 B3 E4"));
    CHECK_FALSE(tracks[2].toMap().value(QStringLiteral("fretted")).toBool());
    CHECK(tracks[2].toMap().value(QStringLiteral("program")).toInt() == 0);
    CHECK_FALSE(tracks[3].toMap().value(QStringLiteral("fretted")).toBool());
    CHECK(tracks[3].toMap().value(QStringLiteral("program")).toInt() == -1);
    CHECK(tracks[3].toMap().value(QStringLiteral("icon")).toString() == QStringLiteral("drums"));

    // Opening a native file containing a custom instrument preserves its values.
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const auto baritone = core::Tuning::parse("B1 E2 A2 D3 F#3 B3");
    REQUIRE(baritone.has_value());

    core::Song custom;
    custom.appendMeasures(1);
    core::Staff staff(core::Clef::Treble8vb, *baritone, 2);
    custom.addTrack(core::Track("Baritone Custom",
                                core::Instrument{
                                    .name = "Baritone Custom",
                                    .kind = core::InstrumentKind::Fretted,
                                    .midiProgram = 28,
                                    .writtenOffset = 12,
                                },
                                {staff}));

    const std::filesystem::path file =
        std::filesystem::path(dir.filePath(QStringLiteral("custom.ghost")).toStdWString());
    REQUIRE_NOTHROW(ghostnote::io::saveNative(custom, file));

    ScoreDocument opened;
    REQUIRE(openAndWait(opened, QUrl::fromLocalFile(dir.filePath(QStringLiteral("custom.ghost")))));
    REQUIRE(opened.tracks().size() == 1);
    const QVariantMap row = opened.tracks()[0].toMap();
    CHECK(row.value(QStringLiteral("name")).toString() == QStringLiteral("Baritone Custom"));
    CHECK(row.value(QStringLiteral("program")).toInt() == 28);
    CHECK(row.value(QStringLiteral("fretted")).toBool());
    const QVariantMap tuning = opened.trackTuning(0);
    CHECK(tuning.value(QStringLiteral("notes")).toString() == QStringLiteral("B1 E2 A2 D3 F#3 B3"));
    CHECK(tuning.value(QStringLiteral("capo")).toInt() == 2);
}

TEST_CASE("AddTrackMenu creates one submenu per catalogue family on first open",
          "[app][instrument]") {
    ScoreDocument score;
    score.newSong(QStringLiteral("electric-guitar"));

    QQmlEngine engine;
    QStringList warnings;
    QObject::connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
        for (const QQmlError& error : list) {
            warnings.append(error.toString());
        }
    });

    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import Ghostnote.App
        Item {
            id: root
            required property ScoreDocument document
            property alias menu: addMenu
            AddTrackMenu {
                id: addMenu
                document: root.document
            }
            function familyAt(index) { return addMenu.menuAt(index); }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());

    std::unique_ptr<QObject> host(component.createWithInitialProperties(
        {{QStringLiteral("document"), QVariant::fromValue(&score)}}));
    REQUIRE(host);
    auto* menu = host->property("menu").value<QObject*>();
    REQUIRE(menu != nullptr);
    // Lazy before first open: no submenus instantiated with the window.
    CHECK(menu->property("count").toInt() == 0);

    menu->setProperty("wanted", true);
    const auto families = core::instrumentFamilies();
    REQUIRE(menu->property("count").toInt() == static_cast<int>(families.size()));
    for (int i = 0; i < static_cast<int>(families.size()); ++i) {
        QVariant result;
        REQUIRE(QMetaObject::invokeMethod(host.get(), "familyAt", Q_RETURN_ARG(QVariant, result),
                                          Q_ARG(QVariant, i)));
        auto* submenu = result.value<QObject*>();
        REQUIRE(submenu != nullptr);
        CHECK(submenu->property("title").toString() ==
              instrumentFamilyLabel(families[static_cast<std::size_t>(i)].family));
        CHECK(submenu->property("count").toInt() ==
              static_cast<int>(
                  core::instrumentPresets(families[static_cast<std::size_t>(i)].family).size()));
    }
    CHECK(warnings.isEmpty());
}
