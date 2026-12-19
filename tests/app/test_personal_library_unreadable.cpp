// SPDX-License-Identifier: AGPL-3.0-or-later
// A personal library file that could not be read is never saved over: the
// player is told, and the damaged file is kept aside unchanged on the next save.
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>

#include "chord_library_model.hpp"
#include "personal_tunings_model.hpp"
#include "song_template_chooser.hpp"
#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

namespace {

using ghostnote::app::ChordLibraryModel;
using ghostnote::app::PersonalTuningsModel;
using ghostnote::app::SongTemplateChooser;

const QByteArray kDamaged = QByteArrayLiteral("{\"version\": 1, \"presets\": [ this is not json");

void writeFile(const QString& path, const QByteArray& bytes) {
    QFile file(path);
    REQUIRE(file.open(QIODevice::WriteOnly));
    REQUIRE(file.write(bytes) == bytes.size());
}

QByteArray readFile(const QString& path) {
    QFile file(path);
    REQUIRE(file.open(QIODevice::ReadOnly));
    return file.readAll();
}

} // namespace

TEST_CASE("Personal tunings keep an unreadable file aside instead of saving over it",
          "[app][personal_tuning][library]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    // A non-ASCII folder name checks the path survives the trip to the file system.
    REQUIRE(QDir(dir.path()).mkpath(QStringLiteral("afinación")));
    const QString path = dir.filePath(QStringLiteral("afinación/tunings.json"));
    writeFile(path, kDamaged);

    PersonalTuningsModel model;
    model.setStoragePath(path);
    model.setRemember(true);
    CHECK_FALSE(model.lastError().isEmpty());
    CHECK(readFile(path) == kDamaged);

    REQUIRE(model.saveTuning(QStringLiteral("Open D"), QStringLiteral("guitars"),
                             QStringLiteral("D2 A2 D3 F#3 A3 D4")));
    CHECK(model.lastMessage().contains(QStringLiteral("tunings.json.unreadable")));

    const QString aside = path + QStringLiteral(".unreadable");
    REQUIRE(QFile::exists(aside));
    CHECK(readFile(aside) == kDamaged);

    PersonalTuningsModel restarted;
    restarted.setStoragePath(path);
    restarted.setRemember(true);
    CHECK(restarted.lastError().isEmpty());
    REQUIRE(restarted.personalPresets().size() == 1);
}

TEST_CASE("Chord library keeps an unreadable file aside instead of saving over it",
          "[app][chord][library]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    REQUIRE(QDir(dir.path()).mkpath(QStringLiteral("acordes ñ")));
    const QString path = dir.filePath(QStringLiteral("acordes ñ/chords.json"));
    writeFile(path, kDamaged);
    // A file already kept aside earlier is not overwritten either.
    writeFile(path + QStringLiteral(".unreadable"), QByteArrayLiteral("older"));

    ChordLibraryModel model;
    model.setFilePath(path);
    model.setRemember(true);
    CHECK_FALSE(model.lastError().isEmpty());
    CHECK(readFile(path) == kDamaged);

    const QVariantMap saved =
        model.saveItem(QStringLiteral("Campfire C"), QStringLiteral("C"), QStringLiteral("x32010"),
                       {}, QStringLiteral("guitar"), 0, false);
    REQUIRE(saved.value(QStringLiteral("ok")).toBool());

    CHECK(readFile(path + QStringLiteral(".unreadable")) == QByteArrayLiteral("older"));
    const QString aside = path + QStringLiteral(".unreadable-2");
    REQUIRE(QFile::exists(aside));
    CHECK(readFile(aside) == kDamaged);
    CHECK(model.lastError().contains(QStringLiteral("chords.json.unreadable-2")));

    ChordLibraryModel restarted;
    restarted.setFilePath(path);
    restarted.setRemember(true);
    CHECK(restarted.lastError().isEmpty());
    restarted.setPersonalOnly(true);
    CHECK(restarted.items().size() == 1);
}

TEST_CASE("Song templates keep an unreadable file aside instead of saving over it",
          "[app][song_templates][library]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    // The file a template called "Drop D Rig" would be saved to.
    const QString path = dir.filePath(QStringLiteral("personal-drop-d-rig.ghosttemplate"));
    writeFile(path, kDamaged);

    SongTemplateChooser chooser;
    chooser.setStorageDirectory(dir.path());
    chooser.setRemember(true);
    CHECK(chooser.personalTemplates().isEmpty());
    CHECK(readFile(path) == kDamaged);

    const ghostnote::core::InstrumentPreset* guitar =
        ghostnote::core::findInstrumentPreset("acoustic-guitar");
    REQUIRE(guitar != nullptr);
    ghostnote::core::Song song;
    song.addTrack(ghostnote::core::Track::fromPreset(*guitar));
    song.appendMeasures(1);
    REQUIRE(chooser.savePersonalTemplateFromSong(song, QStringLiteral("Drop D Rig")));
    CHECK(chooser.lastMessage().contains(QStringLiteral("unreadable")));

    const QString aside = path + QStringLiteral(".unreadable");
    REQUIRE(QFile::exists(aside));
    CHECK(readFile(aside) == kDamaged);
    CHECK(readFile(path) != kDamaged);
}
TEST_CASE("Personal tunings with an entry left out keep the file aside before saving",
          "[app][personal_tuning][library]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString path = dir.filePath(QStringLiteral("tunings.json"));
    const QByteArray partly = QByteArrayLiteral(R"({"formatVersion": 1, "tunings": [
        {"id": "personal-good", "name": "Good", "family": "guitars",
         "stringOrder": "lowest-to-highest", "openStrings": "D2 A2 D3 G3 B3 E4"},
        {"id": "personal-bad", "name": "Bad", "family": "guitars",
         "stringOrder": "lowest-to-highest", "openStrings": "NOTAPITCH"}
    ]})");
    writeFile(path, partly);

    PersonalTuningsModel model;
    model.setStoragePath(path);
    model.setRemember(true);
    CHECK(model.lastError().contains(QStringLiteral("'Bad'")));
    REQUIRE(model.personalPresets().size() == 1);

    REQUIRE(model.saveTuning(QStringLiteral("Open D"), QStringLiteral("guitars"),
                             QStringLiteral("D2 A2 D3 F#3 A3 D4")));
    CHECK(readFile(path + QStringLiteral(".unreadable")) == partly);

    PersonalTuningsModel restarted;
    restarted.setStoragePath(path);
    restarted.setRemember(true);
    CHECK(restarted.lastError().isEmpty());
    CHECK(restarted.personalPresets().size() == 2);
}
