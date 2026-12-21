// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/io/personal_tuning_io.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <fstream>
#include <string>

namespace {

using ghostnote::core::InstrumentFamily;
using ghostnote::core::PersonalTuningLibrary;
using ghostnote::core::Tuning;
using ghostnote::core::TuningStringOrder;
using ghostnote::io::loadPersonalTuningsFile;
using ghostnote::io::parsePersonalTuningsJson;
using ghostnote::io::savePersonalTuningsFile;
using ghostnote::io::serializePersonalTuningsJson;

struct TempDirGuard {
    std::filesystem::path dir;
    explicit TempDirGuard(const std::filesystem::path& path) : dir(path) {
        std::filesystem::create_directories(dir);
    }
    ~TempDirGuard() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

} // namespace

TEST_CASE("Personal tuning JSON serialization and atomic file storage round-trip",
          "[personal_tuning][io]") {
    const TempDirGuard guard(std::filesystem::temp_directory_path() / "ghostnote_it09_io_test");
    const std::filesystem::path filePath = guard.dir / "sub" / "personal_tunings.json";

    // Missing file loads cleanly as an empty personal library.
    const auto missing = loadPersonalTuningsFile(filePath);
    REQUIRE(missing.has_value());
    REQUIRE(missing->library.personalPresets().empty());

    PersonalTuningLibrary library;
    const Tuning customGuitar = *Tuning::parse("C2 G2 D3 G3 B3 D4");
    const Tuning customBass = *Tuning::parse("B0 E1 A1 D2");
    REQUIRE(library
                .save("Open C6", InstrumentFamily::Guitars, customGuitar,
                      TuningStringOrder::HighestToLowest)
                .ok);
    REQUIRE(library.save("Heavy Drop B", InstrumentFamily::Basses, customBass).ok);

    const std::string json = serializePersonalTuningsJson(library);
    CHECK(json.find("\"formatVersion\": 1") != std::string::npos);
    const auto parsed = parsePersonalTuningsJson(json);
    REQUIRE(parsed.has_value());
    REQUIRE(parsed->problems.empty());
    REQUIRE(parsed->library.personalPresets().size() == 2);

    REQUIRE(savePersonalTuningsFile(filePath, library).has_value());

    const auto reloaded = loadPersonalTuningsFile(filePath);
    REQUIRE(reloaded.has_value());
    REQUIRE(reloaded->library.personalPresets().size() == 2);

    const auto loadedGuitar = reloaded->library.findByName("Open C6");
    REQUIRE(loadedGuitar.has_value());
    REQUIRE(!loadedGuitar->builtIn);
    REQUIRE(loadedGuitar->id == "personal-open-c6");
    REQUIRE(loadedGuitar->family == InstrumentFamily::Guitars);
    REQUIRE(loadedGuitar->stringOrder == TuningStringOrder::HighestToLowest);
    REQUIRE(loadedGuitar->tuning == customGuitar);

    const auto loadedBass = reloaded->library.findByName("Heavy Drop B");
    REQUIRE(loadedBass.has_value());
    REQUIRE(loadedBass->family == InstrumentFamily::Basses);
    REQUIRE(loadedBass->tuning == customBass);
}

TEST_CASE("Personal tuning JSON reader refuses a bad file and skips a bad entry",
          "[personal_tuning][io]") {
    // A file that is not a personal tunings file is unreadable as a whole.
    CHECK_FALSE(parsePersonalTuningsJson("{not json").has_value());
    CHECK_FALSE(parsePersonalTuningsJson(R"({"formatVersion": 99, "tunings": []})").has_value());
    CHECK_FALSE(parsePersonalTuningsJson(R"({"version": 1, "tunings": []})").has_value());
    CHECK_FALSE(parsePersonalTuningsJson(R"({"formatVersion": 1, "tunings": {}})").has_value());

    // Missing "tunings" loads cleanly as empty.
    const auto withoutTunings = parsePersonalTuningsJson(R"({"formatVersion": 1})");
    REQUIRE(withoutTunings.has_value());
    CHECK(withoutTunings->problems.empty());
    CHECK(withoutTunings->library.personalPresets().empty());

    // An entry that cannot be taken is named; the others load.
    const auto parsed = parsePersonalTuningsJson(R"({"formatVersion": 1, "tunings": [
        {"id": "a", "name": "Bad pitches", "family": "guitars",
         "stringOrder": "lowest-to-highest", "openStrings": "NOTAPITCH"},
        {"id": "b", "name": "Wrong count", "family": "guitars", "stringCount": 3,
         "stringOrder": "lowest-to-highest", "openStrings": "E2 A2 D3 G3 B3 E4"},
        {"id": "c", "name": "Guitar Standard", "family": "guitars",
         "stringOrder": "lowest-to-highest", "openStrings": "E2 A2 D3 G3 B3 E4"},
        {"id": "d", "name": "Fine", "family": "guitars",
         "stringOrder": "lowest-to-highest", "openStrings": "D2 A2 D3 G3 B3 E4"},
        {"id": "e", "name": "fine", "family": "guitars",
         "stringOrder": "lowest-to-highest", "openStrings": "D2 A2 D3 G3 B3 E4"},
        null
    ]})");
    REQUIRE(parsed.has_value());
    REQUIRE(parsed->library.personalPresets().size() == 1);
    CHECK(parsed->library.personalPresets()[0].name == "Fine");
    REQUIRE(parsed->problems.size() == 5);
    CHECK(parsed->problems[0].starts_with("Entry 1 ('Bad pitches'): "));
    CHECK(parsed->problems[2].starts_with("Entry 3 ('Guitar Standard'): "));
    CHECK(parsed->problems[3].starts_with("Entry 5 ('fine'): "));
    CHECK(parsed->problems[4] == "Entry 6: it is not an object");
}

TEST_CASE("Personal tuning file larger than the bound is not read", "[personal_tuning][io]") {
    const TempDirGuard guard(std::filesystem::temp_directory_path() / "ghostnote_it09_io_bound");
    const std::filesystem::path filePath = guard.dir / "personal_tunings.json";
    {
        std::ofstream out(filePath, std::ios::binary);
        out.seekp(static_cast<std::streamoff>(ghostnote::io::kMaxPersonalLibraryBytes));
        out.put(' ');
    }
    const auto loaded = loadPersonalTuningsFile(filePath);
    REQUIRE_FALSE(loaded.has_value());
    CHECK(loaded.error().find("exceeds") != std::string::npos);
}
