// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/song_template_io.hpp>

#include "song_template_chooser.hpp"
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QTranslator>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

using ghostnote::app::SongTemplateChooser;

void writeText(const std::filesystem::path& path, std::string_view content) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    REQUIRE(out.good());
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    out.flush();
    REQUIRE(out.good());
}

std::string readText(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in.good());
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

ghostnote::core::Song makePersonalTestSong() {
    using namespace ghostnote::core;
    Song song;
    song.info().title = "My Open Song";
    song.info().artist = "Composer";
    song.setStartTempo(Tempo(136.0));

    Track guitar = Track::fromPreset(*findInstrumentPreset("electric-guitar"));
    guitar.setName("Drop D Guitar");
    guitar.setColour(Colour{0xAA, 0x33, 0x22});
    guitar.staff(0).setTuning(Tuning::preset("guitar-drop-d"), 0);
    song.addTrack(std::move(guitar));

    Track bass = Track::fromPreset(*findInstrumentPreset("electric-bass"));
    bass.setName("Bass");
    song.addTrack(std::move(bass));

    Rig rig = builtinRigs()[*findBuiltinRig("clean")].rig;
    rig.id = 1;
    const auto customIr = Asset::make({9, 8, 7, 6}, AssetAbout{.kind = AssetKind::ImpulseResponse,
                                                               .extension = "wav",
                                                               .name = "Custom Vintage 4x12",
                                                               .author = "Player",
                                                               .licence = "CC0-1.0"});
    rig.blocks.push_back(RigBlock{
        .id = rig.nextBlock++, .effect = Effect::of(EffectKind::Cabinet), .files = {customIr}});
    song.setRigs(0, {rig});

    song.appendMeasures(3);
    song.measureHeader(0).section = "Intro";
    song.measureHeader(2).section = "Riff";
    song.track(0).staff(0).measure(0).voices[0].beats.push_back(Beat{
        .duration = Duration(NoteValue::Quarter), .notes = {Note{.pitch = Pitch(Step::D, 0, 2)}}});
    return song;
}

} // namespace

TEST_CASE("SongTemplateChooser previews and instantiates every built-in template and blank path",
          "[song_templates][app]") {
    SongTemplateChooser chooser;
    const QVariantList items = chooser.templates();
    REQUIRE(items.size() == 11);

    // Direct blank-song path stays independent of selection.
    const auto blank = chooser.createBlankSong();
    REQUIRE(blank.trackCount() == 1);
    REQUIRE(blank.measureCount() == 8);
    REQUIRE(blank.info().title.empty());

    // Instantiate every template through the chooser and verify caret, staves,
    // source path, and immutability of the catalogue.
    for (const QVariant& item : items) {
        const QVariantMap summary = item.toMap();
        const QString id = summary.value(QStringLiteral("id")).toString();
        CAPTURE(id.toStdString());

        const QVariantMap result = chooser.instantiateSummary(id);
        REQUIRE(result.value(QStringLiteral("ok")).toBool());
        REQUIRE(!result.value(QStringLiteral("hasSourcePath")).toBool());
        REQUIRE(result.value(QStringLiteral("firstCaretTrack")).toInt() == 0);
        REQUIRE(result.value(QStringLiteral("firstCaretStaff")).toInt() == 0);
        REQUIRE(result.value(QStringLiteral("firstCaretMeasure")).toInt() == 0);
        REQUIRE(result.value(QStringLiteral("trackCount")).toInt() ==
                summary.value(QStringLiteral("trackCount")).toInt());
        REQUIRE(result.value(QStringLiteral("measureCount")).toInt() ==
                summary.value(QStringLiteral("measureCount")).toInt());
        REQUIRE(!result.value(QStringLiteral("staves")).toList().isEmpty());
    }

    chooser.setSelectedTemplateId(QStringLiteral("rock-band"));
    const QVariantMap selected = chooser.selectedSummary();
    REQUIRE(selected.value(QStringLiteral("name")).toString() == QStringLiteral("Rock Band"));
    REQUIRE(selected.value(QStringLiteral("sections")).toList().size() == 5);

    const QVariantMap missing = chooser.instantiateSummary(QStringLiteral("unknown-preset"));
    REQUIRE(!missing.value(QStringLiteral("ok")).toBool());
    REQUIRE(!chooser.lastError().isEmpty());
}

TEST_CASE("SongTemplateChooser saves, manages, persists and isolates personal templates",
          "[song_templates][personal_templates][app]") {
    QTemporaryDir tempDir;
    REQUIRE(tempDir.isValid());
    const std::filesystem::path dirPath(tempDir.path().toStdU16String());

    const ghostnote::core::Song source = makePersonalTestSong();

    SongTemplateChooser chooser;
    chooser.setStorageDirectory(tempDir.path());
    chooser.setRemember(true);

    // Preview before saving shows IT-10 choices + missing optional sound warning.
    const ghostnote::core::SongTemplateOptions opts{.includeEnsemble = true,
                                                    .includeScoreSetup = true,
                                                    .includeStructure = true,
                                                    .includeSound = true,
                                                    .includeMusic = false};
    const QVariantMap preview =
        chooser.previewFromSong(source, opts, {}, QStringLiteral("Drop D Rig"));
    REQUIRE(preview.value(QStringLiteral("trackCount")).toInt() == 2);
    REQUIRE(preview.value(QStringLiteral("measureCount")).toInt() == 3);
    REQUIRE(preview.value(QStringLiteral("hasWarnings")).toBool());

    // Save personal template from the open song without mutating `source`.
    REQUIRE(chooser.savePersonalTemplateFromSong(source, QStringLiteral("Drop D Rig"), opts, {},
                                                 QStringLiteral("Band setup")));
    REQUIRE(source.info().title == "My Open Song");
    REQUIRE(!source.track(0).staff(0).measure(0).isEmpty());
    REQUIRE(chooser.personalTemplates().size() == 1);
    REQUIRE(chooser.templates().size() == 12);

    const QString savedId =
        chooser.personalTemplates().front().toMap().value(QStringLiteral("id")).toString();
    const std::filesystem::path savedFilePath =
        ghostnote::io::personalTemplateFilePath(dirPath, savedId.toUtf8().toStdString());
    REQUIRE(std::filesystem::exists(savedFilePath));
    const std::string v1DiskContent = readText(savedFilePath);

    // Replacing by name requires explicit confirmation.
    REQUIRE(!chooser.savePersonalTemplateFromSong(source, QStringLiteral("Drop D Rig"), opts, {},
                                                  QStringLiteral("New desc"), false));
    REQUIRE(chooser.pendingReplaceId() == savedId);

    // Simulated failed write preserves previous template on disk and in memory, and leaves source
    // untouched.
    chooser.setAtomicWriterForTesting([](const std::filesystem::path&, std::string_view) {
        throw std::runtime_error("simulated write failure");
    });
    REQUIRE(!chooser.savePersonalTemplateFromSong(source, QStringLiteral("Drop D Rig"), opts, {},
                                                  QStringLiteral("Should fail"), true));
    REQUIRE(!chooser.lastError().isEmpty());
    REQUIRE(readText(savedFilePath) == v1DiskContent);
    REQUIRE(chooser.previewTemplate(savedId).value(QStringLiteral("description")).toString() ==
            QStringLiteral("Band setup"));
    REQUIRE(source.info().title == "My Open Song");

    // Restore normal atomic writer and confirm replace + rename + duplicate.
    chooser.setAtomicWriterForTesting({});
    REQUIRE(chooser.replacePersonalTemplateFromSong(savedId, source, opts, {},
                                                    QStringLiteral("Updated setup"), true));
    REQUIRE(chooser.previewTemplate(savedId).value(QStringLiteral("description")).toString() ==
            QStringLiteral("Updated setup"));
    REQUIRE(chooser.renameTemplate(savedId, QStringLiteral("Drop D Studio")));
    REQUIRE(chooser.previewTemplate(savedId).value(QStringLiteral("name")).toString() ==
            QStringLiteral("Drop D Studio"));
    REQUIRE(chooser.duplicateTemplate(QStringLiteral("rock-band")));
    REQUIRE(chooser.personalTemplates().size() == 2);

    // Instantiating reports missing optional sounds and produces independent songs.
    const QVariantMap instSummary = chooser.instantiateSummary(savedId);
    REQUIRE(instSummary.value(QStringLiteral("ok")).toBool());
    REQUIRE(instSummary.value(QStringLiteral("hasWarnings")).toBool());

    auto songOne = chooser.createSong(savedId);
    auto songTwo = chooser.createSong(savedId);
    REQUIRE(songOne.has_value());
    REQUIRE(songTwo.has_value());
    songOne->info().title = "Draft 1";
    songOne->track(0).setName("Altered Track");
    songOne->track(0).staff(0).setTuning(ghostnote::core::Tuning::standardGuitar(), 0);
    REQUIRE(songTwo->info().title.empty());
    REQUIRE(songTwo->track(0).name() == "Drop D Guitar");
    REQUIRE(songTwo->track(0).staff(0).tuning() ==
            ghostnote::core::Tuning::preset("guitar-drop-d"));

    // Restart: new chooser reads persisted personal templates, plus unsupported & damaged files.
    writeText(dirPath / "future.ghosttemplate",
              R"({"formatVersion":99,"id":"future","name":"Future","song":{"formatVersion":1}})");
    writeText(dirPath / "broken.ghosttemplate", "{corrupt");

    SongTemplateChooser restarted;
    restarted.setStorageDirectory(tempDir.path());
    restarted.setRemember(true);
    REQUIRE(restarted.personalTemplates().size() == 2);
    REQUIRE(restarted.templateIssues().size() == 2);

    const auto reopenedSongTwo = restarted.createSong(savedId);
    REQUIRE(reopenedSongTwo.has_value());
    REQUIRE(reopenedSongTwo->track(0).name() == "Drop D Guitar");

    // Deleting requires confirmation when confirm == false, succeeds with confirm == true.
    REQUIRE(!restarted.removeTemplate(savedId, false));
    REQUIRE(restarted.pendingReplaceId() == savedId);
    REQUIRE(restarted.removeTemplate(savedId, true));
    REQUIRE(!std::filesystem::exists(savedFilePath));
    REQUIRE(restarted.personalTemplates().size() == 1);
}

TEST_CASE("SongTemplateChooser source-song binding, failed write preservation and reopened song "
          "isolation",
          "[song_templates][personal_templates][app]") {
    QTemporaryDir tempDir;
    REQUIRE(tempDir.isValid());
    const std::filesystem::path dirPath(tempDir.path().toStdU16String());

    const ghostnote::core::Song originalDoc = makePersonalTestSong();

    SongTemplateChooser chooser;
    chooser.setStorageDirectory(tempDir.path());
    chooser.setRemember(true);
    REQUIRE(!chooser.hasSourceSong());

    chooser.setSourceSong(
        originalDoc, {.viewMode = ghostnote::core::TemplateViewMode::Continuous,
                      .readingDirection = ghostnote::core::TemplateReadingDirection::Horizontal,
                      .showNotation = false,
                      .showTablature = true});
    REQUIRE(chooser.hasSourceSong());
    REQUIRE(chooser.sourceSongTitle() == QStringLiteral("My Open Song"));

    // Preview updates dynamically with IT-10 inclusion flags without mutating the open song.
    const QVariantMap setupOnlyPreview =
        chooser.previewSourceSong(true, true, true, false, false, QStringLiteral("Live Rig"));
    REQUIRE(setupOnlyPreview.value(QStringLiteral("trackCount")).toInt() == 2);
    REQUIRE(setupOnlyPreview.value(QStringLiteral("measureCount")).toInt() == 3);
    REQUIRE(!setupOnlyPreview.value(QStringLiteral("hasWarnings")).toBool());

    const QVariantMap withSoundPreview =
        chooser.previewSourceSong(true, true, true, true, false, QStringLiteral("Live Rig"));
    REQUIRE(withSoundPreview.value(QStringLiteral("hasWarnings")).toBool());

    // Save through Q_INVOKABLE source-song API.
    REQUIRE(chooser.saveSourceSong(QStringLiteral("Live Rig"), true, true, true, true, false,
                                   QStringLiteral("v1 description"), false));
    const QString tmplId = chooser.lastSavedTemplateId();
    REQUIRE(!tmplId.isEmpty());
    const std::filesystem::path tmplPath =
        ghostnote::io::personalTemplateFilePath(dirPath, tmplId.toUtf8().toStdString());
    const std::string v1Bytes = readText(tmplPath);

    // Simulated failed write on replaceFromSourceSong, renameTemplate, and duplicateTemplate
    // preserves the previous template on disk, in memory, and the open document.
    chooser.setAtomicWriterForTesting([](const std::filesystem::path&, std::string_view) {
        throw std::runtime_error("simulated atomic write failure");
    });
    REQUIRE(!chooser.replaceFromSourceSong(tmplId, true, true, true, false, true,
                                           QStringLiteral("v2 should fail"), true));
    REQUIRE(!chooser.lastError().isEmpty());
    REQUIRE(readText(tmplPath) == v1Bytes);
    REQUIRE(chooser.previewTemplate(tmplId).value(QStringLiteral("description")).toString() ==
            QStringLiteral("v1 description"));

    REQUIRE(!chooser.renameTemplate(tmplId, QStringLiteral("Renamed Fail")));
    REQUIRE(readText(tmplPath) == v1Bytes);
    REQUIRE(chooser.previewTemplate(tmplId).value(QStringLiteral("name")).toString() ==
            QStringLiteral("Live Rig"));

    REQUIRE(!chooser.duplicateTemplate(tmplId, QStringLiteral("Dup Fail")));
    REQUIRE(chooser.personalTemplates().size() == 1);
    REQUIRE(originalDoc.info().title == "My Open Song");
    REQUIRE(!originalDoc.track(0).staff(0).measure(0).isEmpty());
    chooser.setAtomicWriterForTesting({});

    // Start two songs from the saved template, save the second, change the first, save it too,
    // then reopen the second song and reload the template from disk: neither changes.
    auto songOne = chooser.createSong(tmplId);
    auto songTwo = chooser.createSong(tmplId);
    REQUIRE(songOne.has_value());
    REQUIRE(songTwo.has_value());

    const std::filesystem::path songOnePath = dirPath / "song-one.ghost";
    const std::filesystem::path songTwoPath = dirPath / "song-two.ghost";
    ghostnote::io::saveNative(*songTwo, songTwoPath);

    songOne->info().title = "Song One Edited";
    songOne->setStartTempo(ghostnote::core::Tempo(92.0));
    songOne->track(0).setName("Changed Lead");
    songOne->track(0).staff(0).setTuning(ghostnote::core::Tuning::standardGuitar(), 0);
    songOne->track(0).staff(0).measure(0).voices[0].beats.push_back(ghostnote::core::Beat{
        .duration = ghostnote::core::Duration(ghostnote::core::NoteValue::Half),
        .notes = {ghostnote::core::Note{
            .pitch = ghostnote::core::Pitch(ghostnote::core::Step::E, 0, 2)}}});
    ghostnote::io::saveNative(*songOne, songOnePath);

    const auto reopenedTwo = ghostnote::io::loadNative(songTwoPath);
    REQUIRE(reopenedTwo.has_value());
    REQUIRE(reopenedTwo->info().title.empty());
    REQUIRE(reopenedTwo->startTempo().bpm() == 136.0);
    REQUIRE(reopenedTwo->track(0).name() == "Drop D Guitar");
    REQUIRE(reopenedTwo->track(0).staff(0).tuning() ==
            ghostnote::core::Tuning::preset("guitar-drop-d"));
    REQUIRE(reopenedTwo->track(0).staff(0).measure(0).isEmpty());

    SongTemplateChooser reloaded;
    reloaded.setStorageDirectory(tempDir.path());
    reloaded.setRemember(true);
    const auto templateFromDisk = reloaded.createSong(tmplId);
    REQUIRE(templateFromDisk.has_value());
    REQUIRE(templateFromDisk->track(0).name() == "Drop D Guitar");
    REQUIRE(templateFromDisk->track(0).staff(0).tuning() ==
            ghostnote::core::Tuning::preset("guitar-drop-d"));
    REQUIRE(templateFromDisk->track(0).staff(0).measure(0).isEmpty());

    chooser.clearSourceSong();
    REQUIRE(!chooser.hasSourceSong());
}

TEST_CASE("SongTemplateChooser speaks the interface's language: keys and the names reserved",
          "[song_templates][app]") {
    QTranslator spanish;
    REQUIRE(spanish.load(QStringLiteral(GHOSTNOTE_APP_SPANISH_QM)));
    REQUIRE(QCoreApplication::installTranslator(&spanish));
    SongTemplateChooser chooser;
    const QVariantMap metal = chooser.previewTemplate(QStringLiteral("metal-band"));
    CHECK(metal.value(QStringLiteral("keySignature")).toString() == QStringLiteral("D menor"));
    const QString shown = metal.value(QStringLiteral("name")).toString();
    CHECK(shown == QStringLiteral("Grupo de metal"));

    // The name the list shows a built-in by is taken, as core's own is.
    REQUIRE(chooser.duplicateTemplate(QStringLiteral("solo-guitar")));
    const QString copy =
        chooser.personalTemplates().front().toMap().value(QStringLiteral("id")).toString();
    for (const QString& name : {shown, shown.toUpper(), QStringLiteral("Metal Band")}) {
        CHECK_FALSE(chooser.renameTemplate(copy, name));
        CHECK_FALSE(chooser.lastError().isEmpty());
        CHECK_FALSE(chooser.duplicateTemplate(copy, name));
        CHECK_FALSE(chooser.savePersonalTemplateFromSong(makePersonalTestSong(), name, {}, {}, {}));
    }
    CHECK(chooser.personalTemplates().size() == 1);
    CHECK(chooser.renameTemplate(copy, QStringLiteral("Mi grupo de metal")));
}

TEST_CASE("SongTemplateChooser lists every word of the built-in templates for translation",
          "[song_templates][app]") {
    const auto words = ghostnote::app::builtInTemplateWords();
    const std::set<std::string_view> listed(words.begin(), words.end());
    const auto check = [&listed](const std::string& word) {
        CAPTURE(word);
        CHECK(listed.contains(word));
    };
    for (const std::string_view id : ghostnote::core::builtInSongTemplateIds()) {
        const auto tmpl = ghostnote::core::builtInSongTemplate(id);
        REQUIRE(tmpl);
        check(tmpl->name);
        check(tmpl->description);
        for (std::size_t t = 0; t < tmpl->song.trackCount(); ++t) {
            check(tmpl->song.track(t).name());
        }
        for (std::size_t m = 0; m < tmpl->song.measureCount(); ++m) {
            if (!tmpl->song.measureHeader(m).section.empty()) {
                check(tmpl->song.measureHeader(m).section);
            }
        }
    }
}
