// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/chord_library.hpp>
#include <ghostnote/io/chord_library_io.hpp>

#include <catch2/catch_test_macros.hpp>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

using namespace ghostnote;

struct TempDirGuard {
    std::filesystem::path dir;
    TempDirGuard() {
        const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
        dir = std::filesystem::temp_directory_path() /
              ("ghostnote_chord_lib_io_" + std::to_string(stamp));
        std::filesystem::create_directories(dir);
    }
    ~TempDirGuard() {
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

} // namespace

TEST_CASE("Chord library IO round trips personal items and built-in favourites atomically",
          "[io][chord][library]") {
    TempDirGuard temp;
    const std::filesystem::path file = temp.dir / "sub" / "chord_library.json";

    // Missing file returns fresh default library cleanly.
    const auto initial = io::loadChordLibrary(file, true);
    REQUIRE(initial.has_value());
    CHECK(initial->library.personalItems().empty());
    CHECK_FALSE(initial->library.items().empty());

    core::ChordLibrary library(true);
    REQUIRE(library.setFavourite("builtin:c-open", true).ok);

    core::ChordLibraryItem custom;
    custom.name = "Rich Cadd9";
    custom.chordSymbol = "Cadd9";
    custom.relativeFrets = std::vector<int>{0, 3, 0, 2, 3, -1};
    custom.tags = {"Acoustic", "Shimmer"};
    custom.tuning = "guitar";
    custom.capo = 2;
    custom.favourite = true;
    REQUIRE(library.addItem(custom).ok);

    core::ChordLibraryItem symbolOnly;
    symbolOnly.name = "Harmonic Fmaj7#11";
    symbolOnly.chordSymbol = "Fmaj7#11";
    symbolOnly.tags = {"jazz"};
    REQUIRE(library.addItem(symbolOnly).ok);

    REQUIRE(io::saveChordLibrary(library, file).has_value());
    REQUIRE(std::filesystem::exists(file));

    const auto reloaded = io::loadChordLibrary(file, true);
    REQUIRE(reloaded.has_value());
    CHECK(reloaded->problems.empty());
    const core::ChordLibrary& back = reloaded->library;
    CHECK(back.builtinFavouriteIds() == std::vector<std::string>{"builtin:c-open"});
    CHECK(back.findById("builtin:c-open")->favourite);
    REQUIRE(back.personalItems().size() == 2);
    CHECK(back.personalItems()[0].id == "personal-rich-cadd9");
    CHECK(back.personalItems()[0].name == "Rich Cadd9");
    CHECK(back.personalItems()[0].capo == 2);
    CHECK(back.personalItems()[0].stringCount == 6);
    CHECK(back.personalItems()[0].favourite);
    CHECK(back.personalItems()[0].tags == std::vector<std::string>{"acoustic", "shimmer"});
    CHECK(back.personalItems()[1].name == "Harmonic Fmaj7#11");
    CHECK_FALSE(back.personalItems()[1].relativeFrets.has_value());
}

TEST_CASE("Chord library IO refuses a bad file and skips a bad item", "[io][chord][library]") {
    TempDirGuard temp;
    const std::filesystem::path badFile = temp.dir / "corrupt.json";
    {
        std::ofstream out(badFile, std::ios::binary);
        out << "{not valid json";
    }
    CHECK_FALSE(io::loadChordLibrary(badFile).has_value());
    CHECK_FALSE(io::parseChordLibraryJson(R"({"formatVersion":999,"items":[]})").has_value());
    CHECK_FALSE(io::parseChordLibraryJson(R"({"version":1,"items":[]})").has_value());
    CHECK_FALSE(io::parseChordLibraryJson(R"([1,2,3])").has_value());
    CHECK_FALSE(io::parseChordLibraryJson(R"({"formatVersion":1,"items":{}})").has_value());
    CHECK_FALSE(
        io::parseChordLibraryJson(R"({"formatVersion":1,"builtinFavourites":"bad","items":[]})")
            .has_value());
    CHECK_FALSE(
        io::parseChordLibraryJson(R"({"formatVersion":1,"builtinFavourites":[1],"items":[]})")
            .has_value());

    const auto withoutItems =
        io::parseChordLibraryJson(R"({"formatVersion":1,"builtinFavourites":["builtin:c-open"]})");
    REQUIRE(withoutItems.has_value());
    CHECK(withoutItems->problems.empty());
    CHECK(withoutItems->library.personalItems().empty());
    CHECK(withoutItems->library.builtinFavouriteIds() ==
          std::vector<std::string>{"builtin:c-open"});

    const auto parsed = io::parseChordLibraryJson(R"({"formatVersion": 1, "items": [
        {"name": "Nonsense", "chordSymbol": "Qzz"},
        {"name": "Mine", "chordSymbol": "C", "relativeFrets": [0, 3, 2, 0, 1, 0]},
        {"chordSymbol": "D"},
        123
    ]})");
    REQUIRE(parsed.has_value());
    REQUIRE(parsed->library.personalItems().size() == 1);
    CHECK(parsed->library.personalItems()[0].name == "Mine");
    REQUIRE(parsed->problems.size() == 3);
    CHECK(parsed->problems[0].starts_with("Entry 1 ('Nonsense'): "));
    CHECK(parsed->problems[1].starts_with("Entry 3: "));
    CHECK(parsed->problems[2] == "Entry 4: it is not an object");
}
