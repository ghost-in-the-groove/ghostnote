// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/io/native_format.hpp>

#include "instrument_catalogue.hpp"
#include "instrument_choices.hpp"
#include "score_document.hpp"
#include "track_icons.hpp"
#include <QEventLoop>
#include <QSet>
#include <QSettings>
#include <QStringList>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <utility>

namespace core = ghostnote::core;
using ghostnote::app::instrumentCatalogueFamilies;
using ghostnote::app::instrumentCatalogueFamily;
using ghostnote::app::instrumentCataloguePreset;
using ghostnote::app::InstrumentChoices;
using ghostnote::app::instrumentFamilyLabel;
using ghostnote::app::instrumentPresetAliases;
using ghostnote::app::instrumentPresetName;
using ghostnote::app::instrumentPresetShortName;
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
    CHECK(idsOf(families) == QStringList{
                                 QStringLiteral("guitars"),
                                 QStringLiteral("basses"),
                                 QStringLiteral("keyboards"),
                                 QStringLiteral("percussion"),
                                 QStringLiteral("strings"),
                                 QStringLiteral("winds"),
                                 QStringLiteral("brass"),
                                 QStringLiteral("voices"),
                                 QStringLiteral("folk"),
                             });
    QStringList seen;
    for (const QVariant& row : families) {
        const QVariantMap family = row.toMap();
        const QString id = family.value(QStringLiteral("id")).toString();
        INFO(id.toStdString());
        CHECK_FALSE(family.value(QStringLiteral("name")).toString().isEmpty());
        // A drawing of its own, not the one of an unknown name.
        const QString drawing =
            ghostnote::app::instrumentPath(family.value(QStringLiteral("icon")).toString());
        CHECK_FALSE(drawing.isEmpty());
        CHECK(drawing != ghostnote::app::instrumentPath(QStringLiteral("nothing-so-called")));
        for (const QVariant& preset : instrumentCatalogueFamily(id)) {
            const QVariantMap entry = preset.toMap();
            const QString presetId = entry.value(QStringLiteral("id")).toString();
            INFO(presetId.toStdString());
            CHECK_FALSE(seen.contains(presetId));
            seen.append(presetId);
            CHECK(entry.value(QStringLiteral("family")).toString() == id);
            CHECK(entry.value(QStringLiteral("group")) == family.value(QStringLiteral("name")));
            CHECK_FALSE(entry.value(QStringLiteral("name")).toString().isEmpty());
            CHECK_FALSE(instrumentPresetShortName(presetId.toStdString()).isEmpty());
            CHECK_FALSE(instrumentPresetAliases(presetId.toStdString()).isEmpty());
            CHECK(instrumentCataloguePreset(presetId) == entry);
        }
    }
    CHECK(seen.size() == static_cast<qsizetype>(core::instrumentPresets().size()));
    CHECK(instrumentCatalogueFamily(QStringLiteral("unknown-family")).isEmpty());
    CHECK(instrumentCataloguePreset(u"not-a-preset").isEmpty());
    CHECK(instrumentPresetName("electric-guitar") == QStringLiteral("Electric guitar"));
    CHECK_FALSE(instrumentFamilyLabel(core::InstrumentFamily::Brass).isEmpty());
}

TEST_CASE("Instrument catalogue has every General MIDI sound, by its groups", "[app][instrument]") {
    const QVariantList sounds = instrumentCatalogueFamily(QStringLiteral("midi"));
    REQUIRE(sounds.size() == 128);
    QStringList groups;
    for (const QVariant& row : sounds) {
        const QString group = row.toMap().value(QStringLiteral("group")).toString();
        if (!groups.contains(group)) {
            groups.append(group);
        }
        CHECK(row.toMap().value(QStringLiteral("family")).toString() == QStringLiteral("midi"));
    }
    CHECK(groups.size() == 16);
    CHECK(sounds.at(104).toMap().value(QStringLiteral("name")).toString() ==
          QStringLiteral("Sitar"));
}

TEST_CASE("Instrument catalogue search finds the best match first", "[app][instrument]") {
    // In English or Spanish, with accents or without, whatever the language shown.
    for (const auto& [text, preset] : {
             std::pair{"uke", "ukulele"},
             std::pair{"ukelele", "ukulele"},
             std::pair{"nylon", "classical-guitar"},
             std::pair{"espanola", "classical-guitar"},
             std::pair{"Española", "classical-guitar"},
             std::pair{"rhodes", "electric-piano"},
             std::pair{"double bass", "contrabass"},
             std::pair{"contrabajo", "contrabass"},
             std::pair{"7 string", "seven-string-guitar"},
             std::pair{"bajo 5", "five-string-bass"},
             std::pair{"bateria", "drum-kit"},
             std::pair{"batería", "drum-kit"},
             std::pair{"flauta", "flute"},
             std::pair{"trompeta", "trumpet"},
             std::pair{"arpa", "harp"},
             std::pair{"guitarra de 12", "twelve-string-guitar"},
         }) {
        INFO(text);
        const QStringList found = idsOf(searchInstrumentCatalogue(QString::fromUtf8(text)));
        REQUIRE_FALSE(found.isEmpty());
        CHECK(found.front() == QString::fromLatin1(preset));
    }
    // A slip of a letter, when nothing is called so.
    CHECK(idsOf(searchInstrumentCatalogue(QStringLiteral("saxofon alto")))
              .contains(QStringLiteral("alto-sax")));
    CHECK(idsOf(searchInstrumentCatalogue(QStringLiteral("violni")))
              .contains(QStringLiteral("violin")));

    // A tuning gives the instrument tuned so.
    const QVariantMap dropped = searchInstrumentCatalogue(QStringLiteral("drop d")).front().toMap();
    CHECK(dropped.value(QStringLiteral("id")).toString() == QStringLiteral("electric-guitar"));
    CHECK(dropped.value(QStringLiteral("tuning")).toString() == QStringLiteral("guitar-drop-d"));
    CHECK(
        dropped.value(QStringLiteral("detail")).toString().contains(QStringLiteral("D A D G B E")));

    // Known by how its strings sound, whichever way they are spelled, and told as they are.
    const auto sharps = core::Tuning::parse("D#2 G#2 C#3 F#3 A#3 D#4");
    REQUIRE(sharps);
    CHECK(ghostnote::app::tuningId(*sharps) == QStringLiteral("guitar-half-step-down"));
    CHECK(ghostnote::app::tuningId(*core::Tuning::parse("D2 A2 D3 G3 B3 E4")) ==
          QStringLiteral("guitar-drop-d"));
    CHECK(ghostnote::app::openStrings(*core::Tuning::preset("guitar-half-step-down")) ==
          QStringLiteral("E♭ A♭ D♭ G♭ B♭ E♭"));

    // A sound without an instrument of its own.
    const QVariantList goblins = searchInstrumentCatalogue(QStringLiteral("goblins"));
    REQUIRE_FALSE(goblins.isEmpty());
    CHECK(goblins.front().toMap().value(QStringLiteral("family")).toString() ==
          QStringLiteral("midi"));

    CHECK(searchInstrumentCatalogue(QStringLiteral("guitar")).size() <= 24);
    CHECK(searchInstrumentCatalogue(QStringLiteral("kazoo-orchestra")).isEmpty());
    CHECK(searchInstrumentCatalogue(QStringLiteral("  ")).isEmpty());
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
    // They open the usual ones.
    CHECK(idsOf(choices.entries(QStringLiteral("usual"))).first(2) == choices.favouriteIds());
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
    const QStringList usual = idsOf(choices.entries(QStringLiteral("usual")));
    CHECK(usual.size() == 12);
    CHECK(usual.contains(QStringLiteral("banjo")));
    CHECK(QSet<QString>(usual.begin(), usual.end()).size() == usual.size());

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
