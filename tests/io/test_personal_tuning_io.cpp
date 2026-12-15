// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/io/personal_tuning_io.hpp>

#include <catch2/catch_test_macros.hpp>

#include <filesystem>
#include <string>

namespace {

using ghostnote::core::InstrumentFamily;
using ghostnote::core::PersonalTuningLibrary;
using ghostnote::core::Tuning;
using ghostnote::core::TuningStringOrder;
using ghostnote::io::loadPersonalTuningsFile;
using ghostnote::io::parsePersonalTuningsJson;
using ghostnote::io::PersonalTuningLoadResult;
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
    const PersonalTuningLoadResult missing = loadPersonalTuningsFile(filePath);
    REQUIRE(missing.ok);
    REQUIRE(missing.library.personalPresets().empty());

    PersonalTuningLibrary library;
    const Tuning customGuitar = *Tuning::parse("C2 G2 D3 G3 B3 D4");
    const Tuning customBass = *Tuning::parse("B0 E1 A1 D2");
    REQUIRE(library
                .save("Open C6", InstrumentFamily::Guitars, customGuitar,
                      TuningStringOrder::HighestToLowest)
                .ok);
    REQUIRE(library.save("Heavy Drop B", InstrumentFamily::Basses, customBass).ok);

    const std::string json = serializePersonalTuningsJson(library);
    const PersonalTuningLoadResult parsed = parsePersonalTuningsJson(json);
    REQUIRE(parsed.ok);
    REQUIRE(parsed.library.personalPresets().size() == 2);

    const auto saveRes = savePersonalTuningsFile(filePath, library);
    REQUIRE(saveRes.ok);

    const PersonalTuningLoadResult reloaded = loadPersonalTuningsFile(filePath);
    REQUIRE(reloaded.ok);
    REQUIRE(reloaded.library.personalPresets().size() == 2);

    const auto loadedGuitar = reloaded.library.findByName("Open C6");
    REQUIRE(loadedGuitar.has_value());
    REQUIRE(!loadedGuitar->builtIn);
    REQUIRE(loadedGuitar->family == InstrumentFamily::Guitars);
    REQUIRE(loadedGuitar->stringOrder == TuningStringOrder::HighestToLowest);
    REQUIRE(loadedGuitar->tuning == customGuitar);

    const auto loadedBass = reloaded.library.findByName("Heavy Drop B");
    REQUIRE(loadedBass.has_value());
    REQUIRE(loadedBass->family == InstrumentFamily::Basses);
    REQUIRE(loadedBass->tuning == customBass);
}

TEST_CASE("Personal tuning JSON reader rejects malformed payloads", "[personal_tuning][io]") {
    REQUIRE(!parsePersonalTuningsJson("{not json").ok);
    REQUIRE(!parsePersonalTuningsJson(R"({"version": 99, "tunings": []})").ok);
    REQUIRE(
        !parsePersonalTuningsJson(
             R"({"version": 1, "tunings": [{"id": "user:a", "name": "A", "family": "guitars", "stringOrder": "lowest-to-highest", "openStrings": "NOTAPITCH"}]})")
             .ok);
    REQUIRE(
        !parsePersonalTuningsJson(
             R"({"version": 1, "tunings": [{"id": "user:a", "name": "A", "family": "guitars", "stringCount": 3, "stringOrder": "lowest-to-highest", "openStrings": "E2 A2 D3 G3 B3 E4"}]})")
             .ok);
}
