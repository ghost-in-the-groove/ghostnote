// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/personal_templates.hpp>
#include <ghostnote/core/song_template.hpp>
#include <ghostnote/core/tuning.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/song_template_io.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>

namespace {

using namespace ghostnote;

class TempDir {
public:
    explicit TempDir(const std::string& prefix) {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        path_ = std::filesystem::temp_directory_path() / (prefix + "-" + std::to_string(stamp));
        std::filesystem::create_directories(path_);
    }

    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path_, ec);
    }

    const std::filesystem::path& path() const noexcept { return path_; }

private:
    std::filesystem::path path_{};
};

std::string readTextFile(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in.good());
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void writeTextFile(const std::filesystem::path& path, std::string_view content) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    REQUIRE(out.good());
    out.write(content.data(), static_cast<std::streamsize>(content.size()));
    out.flush();
    REQUIRE(out.good());
}

core::Song makeSampleSong() {
    core::Song song;
    song.info().title = "Private Source Song";
    song.setStartTempo(core::Tempo(128.0));
    core::Track guitar = core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar"));
    guitar.setName("Drop D Lead");
    guitar.setColour(core::Colour{0x12, 0x34, 0x56});
    guitar.staff(0).setTuning(core::Tuning::preset("guitar-drop-d"), 0);
    song.addTrack(std::move(guitar));
    song.appendMeasures(3);
    song.measureHeader(0).section = "Intro";
    song.measureHeader(2).section = "Chorus";
    return song;
}

} // namespace

TEST_CASE("io.song_template_io round-trips templates and preserves disk on failed atomic writes",
          "[song_templates][io]") {
    TempDir dir("ghostnote-template-io");
    const core::Song source = makeSampleSong();
    core::SongTemplate v1 = core::extractSongTemplate(
        source, {.includeEnsemble = true, .includeScoreSetup = true, .includeStructure = true},
        {.viewMode = core::TemplateViewMode::Continuous,
         .readingDirection = core::TemplateReadingDirection::Horizontal,
         .showNotation = false,
         .showTablature = true},
        "Drop D Template", "Version 1");
    v1.id = "personal-drop-d";

    const std::filesystem::path targetPath = io::personalTemplateFilePath(dir.path(), v1.id);
    const io::PersonalTemplateSaveResult savedV1 = io::savePersonalTemplateFile(targetPath, v1);
    REQUIRE(savedV1.ok);
    const std::string originalBytes = readTextFile(targetPath);

    // Reloading gives the exact template back.
    const auto reloaded = io::loadPersonalTemplateFile(targetPath);
    REQUIRE(reloaded.has_value());
    REQUIRE(reloaded->tmpl.id == v1.id);
    REQUIRE(reloaded->tmpl.name == "Drop D Template");
    REQUIRE(reloaded->tmpl.viewHints.viewMode == core::TemplateViewMode::Continuous);
    REQUIRE(reloaded->tmpl.song.track(0).staff(0).tuning() ==
            core::Tuning::preset("guitar-drop-d"));

    // Simulated interrupted/failed atomic write preserves the previous template on disk.
    core::SongTemplate v2 = v1;
    v2.name = "Corrupted Replacement";
    const io::PersonalTemplateSaveResult failedWrite = io::savePersonalTemplateFile(
        targetPath, v2, [](const std::filesystem::path&, std::string_view) {
            throw std::runtime_error("simulated disk full during atomic write");
        });
    REQUIRE(!failedWrite.ok);
    REQUIRE(failedWrite.error.find("simulated disk full") != std::string::npos);
    REQUIRE(readTextFile(targetPath) == originalBytes);

    // Invalid templates are refused before touching disk.
    core::SongTemplate invalid = v1;
    invalid.song.info().title = "Leaked Title";
    const io::PersonalTemplateSaveResult refusedInvalid =
        io::savePersonalTemplateFile(targetPath, invalid);
    REQUIRE(!refusedInvalid.ok);
    REQUIRE(readTextFile(targetPath) == originalBytes);
}

TEST_CASE("io.song_template_io keeps Ghostnote's own cabinets in a rig", "[song_templates][io]") {
    core::Song source = makeSampleSong();
    core::Rig rig = core::builtinRigs()[*core::findBuiltinRig("crunch")].rig;
    rig.id = 1;
    source.setRigs(0, {rig});
    core::SongTemplate tmpl = core::extractSongTemplate(
        source, {.includeEnsemble = true, .includeSound = true}, {}, "Crunch", "");
    tmpl.id = "personal-crunch";
    CHECK(tmpl.missingSounds.empty());

    const auto parsed = io::parseSongTemplateJson(io::serializeSongTemplateJson(tmpl));
    REQUIRE(parsed.has_value());
    CHECK(parsed->warnings.empty());
    CHECK(parsed->tmpl.song.track(0).rigs() == source.track(0).rigs());
}

TEST_CASE(
    "io.song_template_io flags unsupported versions, damaged files and missing optional sounds",
    "[song_templates][io]") {
    TempDir dir("ghostnote-template-issues");

    // 1. Valid template.
    core::SongTemplate valid = core::extractSongTemplate(makeSampleSong(), {}, {}, "Valid Rig", "");
    valid.id = "personal-valid";
    REQUIRE(
        io::savePersonalTemplateFile(io::personalTemplateFilePath(dir.path(), valid.id), valid).ok);

    // 2. Unsupported template formatVersion.
    writeTextFile(
        dir.path() / "future.ghosttemplate",
        R"({"formatVersion":99,"id":"future","name":"Future","song":{"formatVersion":1}})");

    // 3. Damaged JSON payload.
    writeTextFile(dir.path() / "damaged.ghosttemplate", "{not valid json");

    // 4. Template with missing optional sound asset reference in rig block JSON.
    core::Song soundSong = makeSampleSong();
    core::Rig rig = core::builtinRigs()[*core::findBuiltinRig("clean")].rig;
    rig.id = 1;
    const auto customIr =
        core::Asset::make({5, 6, 7, 8}, core::AssetAbout{.kind = core::AssetKind::ImpulseResponse,
                                                         .extension = "wav",
                                                         .name = "Missing Custom Cab IR",
                                                         .author = "Player",
                                                         .licence = "CC0-1.0"});
    rig.blocks.push_back(core::RigBlock{
        .id = rig.nextBlock++,
        .effect = core::Effect::of(core::EffectKind::Cabinet),
        .files = {customIr},
    });
    soundSong.setRigs(0, {rig});
    core::SongTemplate withMissing = core::extractSongTemplate(soundSong,
                                                               {.includeEnsemble = true,
                                                                .includeScoreSetup = true,
                                                                .includeStructure = true,
                                                                .includeSound = true,
                                                                .includeMusic = false},
                                                               {}, "Sound Template", "");
    withMissing.id = "personal-sound";
    REQUIRE(io::savePersonalTemplateFile(io::personalTemplateFilePath(dir.path(), withMissing.id),
                                         withMissing)
                .ok);

    // Directory load returns both valid templates and both structured problems.
    const io::PersonalTemplateDirectoryLoad loaded = io::loadPersonalTemplatesDirectory(dir.path());
    REQUIRE(loaded.ok);
    REQUIRE(loaded.templates.size() == 2);
    REQUIRE(loaded.problems.size() == 2);

    bool sawUnsupported = false;
    bool sawDamaged = false;
    for (const io::TemplateFileProblem& problem : loaded.problems) {
        if (problem.kind == io::TemplateFileProblemKind::UnsupportedVersion) {
            sawUnsupported = true;
        } else if (problem.kind == io::TemplateFileProblemKind::DamagedData) {
            sawDamaged = true;
        }
    }
    REQUIRE(sawUnsupported);
    REQUIRE(sawDamaged);

    // Check missing optional sound warnings on the loaded sound template.
    bool sawSoundWarnings = false;
    for (const io::PersonalTemplateFileEntry& entry : loaded.templates) {
        if (entry.tmpl.id == "personal-sound") {
            sawSoundWarnings = !entry.warnings.empty() && !entry.tmpl.missingSounds.empty();
        }
    }
    REQUIRE(sawSoundWarnings);

    // Direct JSON containing an unresolved rig asset hash surfaces Asset::missing() as a warning.
    core::Song unresolvedSong = makeSampleSong();
    unresolvedSong.info() = core::SongInfo{};
    core::Rig unresolvedRig{.id = 1, .name = "Main Rig", .nextBlock = 2};
    unresolvedRig.blocks.push_back(core::RigBlock{
        .id = 1,
        .effect = core::Effect::of(core::EffectKind::Cabinet),
        .files = {customIr},
    });
    unresolvedSong.setRigs(0, {unresolvedRig});
    const std::string rawSongJson = io::songToJson(unresolvedSong);
    const std::string jsonWithMissingHash =
        std::string(R"({"formatVersion":1,"id":"personal-unresolved-ir","name":"Unresolved IR",)") +
        R"("included":{"ensemble":true,"scoreSetup":true,"structure":true,"sound":true,"music":false},)" +
        R"("viewHints":{"viewMode":"page","readingDirection":"vertical","showNotation":true,"showTablature":true},)" +
        R"("song":)" + rawSongJson + "}";
    const auto parsedMissing = io::parseSongTemplateJson(jsonWithMissingHash);
    REQUIRE(parsedMissing.has_value());
    REQUIRE(!parsedMissing->warnings.empty());
    REQUIRE(!parsedMissing->tmpl.missingSounds.empty());
    REQUIRE(core::validateSongTemplate(parsedMissing->tmpl) == std::nullopt);
    REQUIRE(parsedMissing->tmpl.song.track(0).rigs().front().blocks.back().effect.bypassed);
}
