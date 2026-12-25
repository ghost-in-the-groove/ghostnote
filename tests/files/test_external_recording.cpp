// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/files/external_recording.hpp>

#include "../temporary_path.hpp"
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <filesystem>
#include <fstream>
#include <ios>
#include <string>
#include <system_error>

using ghostnote::files::crossPlatformBasename;
using ghostnote::files::ExternalRecordingPath;
using ghostnote::files::findExternalRecordingFile;
using ghostnote::files::parseExternalRecordingPath;

namespace {

void writeTextFile(const std::filesystem::path& path, const std::string& contents) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(contents.data(), static_cast<std::streamsize>(contents.size()));
}

} // namespace

TEST_CASE("External recording: cross-platform path parsing and relocation",
          "[files][external_recording]") {
    SECTION("crossPlatformBasename handles POSIX, Windows, and drive-prefixed paths") {
        CHECK(crossPlatformBasename("take.wav") == "take.wav");
        CHECK(crossPlatformBasename("/Users/artist/Audio/take.wav") == "take.wav");
        CHECK(crossPlatformBasename(R"(C:\Users\Artist\Audio\take.wav)") == "take.wav");
        CHECK(crossPlatformBasename("C:take.wav") == "take.wav");
        CHECK(crossPlatformBasename("D:") == "");
        CHECK(crossPlatformBasename(R"(sub\folder\)") == "");
        CHECK(crossPlatformBasename("") == "");
    }

    SECTION("parseExternalRecordingPath normalizes slashes and classifies relative/folder paths") {
        const ExternalRecordingPath winAbs =
            parseExternalRecordingPath(R"(C:\Users\Artist\Audio\take.wav)");
        CHECK(winAbs.portablePath == std::filesystem::path("C:/Users/Artist/Audio/take.wav"));
        CHECK_FALSE(winAbs.relative);
        CHECK_FALSE(winAbs.explicitFolder);
        CHECK(winAbs.basename == "take.wav");

        const ExternalRecordingPath winDriveRel = parseExternalRecordingPath("C:take.wav");
        CHECK_FALSE(winDriveRel.relative);
        CHECK_FALSE(winDriveRel.explicitFolder);
        CHECK(winDriveRel.basename == "take.wav");

        const ExternalRecordingPath posixAbs =
            parseExternalRecordingPath("/Users/artist/Audio/take.wav");
        CHECK_FALSE(posixAbs.relative);
        CHECK_FALSE(posixAbs.explicitFolder);
        CHECK(posixAbs.basename == "take.wav");

        const ExternalRecordingPath relSub = parseExternalRecordingPath(R"(audio\takes\take.wav)");
        CHECK(relSub.portablePath == std::filesystem::path("audio/takes/take.wav"));
        CHECK(relSub.relative);
        CHECK(relSub.explicitFolder);
        CHECK(relSub.basename == "take.wav");

        const ExternalRecordingPath bareRel = parseExternalRecordingPath("take.wav");
        CHECK(bareRel.relative);
        CHECK_FALSE(bareRel.explicitFolder);
        CHECK(bareRel.basename == "take.wav");
    }

    SECTION("findExternalRecordingFile relocates drive paths and honors explicitFolder") {
        const std::filesystem::path tempRoot =
            ghostnote::testing::temporaryPath("ghostnote_external_recording");
        const ghostnote::testing::RemovedAfter cleanup(tempRoot);
        std::error_code ec;
        std::filesystem::remove_all(tempRoot, ec);
        std::filesystem::create_directories(tempRoot, ec);

        const std::filesystem::path scoreDir = tempRoot / "score";
        const std::filesystem::path subDir = scoreDir / "sub";
        const std::filesystem::path altDir = tempRoot / "alt";
        const std::filesystem::path takeBeside = scoreDir / "take.wav";
        const std::filesystem::path takeInSub = subDir / "nested.wav";
        const std::filesystem::path suggestedInAlt = altDir / "suggested.wav";
        writeTextFile(takeBeside, "beside");
        writeTextFile(takeInSub, "nested");
        writeTextFile(suggestedInAlt, "suggested");

        const std::array search{scoreDir, altDir};

        const auto winFound = findExternalRecordingFile(R"(C:\Users\Artist\Audio\take.wav)",
                                                        "recording.audio", scoreDir, search);
        REQUIRE(winFound.has_value());
        CHECK(*winFound == takeBeside);

        const auto driveRelFound =
            findExternalRecordingFile("C:take.wav", "recording.audio", scoreDir, search);
        REQUIRE(driveRelFound.has_value());
        CHECK(*driveRelFound == takeBeside);

        const auto suggestedFound =
            findExternalRecordingFile(R"(D:\Missing\other.wav)", "suggested.wav", scoreDir, search);
        REQUIRE(suggestedFound.has_value());
        CHECK(*suggestedFound == suggestedInAlt);

        const auto subFound =
            findExternalRecordingFile(R"(sub\nested.wav)", "take.wav", scoreDir, search);
        REQUIRE(subFound.has_value());
        CHECK(*subFound == takeInSub);

        // A relative path with an explicit parent folder must not silently fall back to
        // an unrelated file with the same basename or suggestedFilename in searchDirs.
        CHECK_FALSE(
            findExternalRecordingFile(R"(missing_sub\take.wav)", "suggested.wav", scoreDir, search)
                .has_value());
    }
}
