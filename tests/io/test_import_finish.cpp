// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/guitar_pro.hpp>
#include <ghostnote/io/midi.hpp>
#include <ghostnote/io/musicxml.hpp>
#include <ghostnote/io/native_format.hpp>
#include <ghostnote/io/open.hpp>
#include <ghostnote/io/text_tab.hpp>

#include "../temporary_path.hpp"
#include "import_finish.hpp"
#include <catch2/catch_test_macros.hpp>

#include <expected>
#include <filesystem>
#include <functional>
#include <new>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace core = ghostnote::core;
namespace io = ghostnote::io;
using io::FormatError;
using io::ImportResult;
using io::detail::finishImport;

namespace {

ImportResult aSong() {
    ImportResult result;
    result.song.appendMeasures(1);
    result.warnings = {"a feature dropped"};
    return result;
}

} // namespace

TEST_CASE("Import finish: what a reader throws is an error named after its format",
          "[io][finish]") {
    const std::vector<std::pair<std::string, std::function<void()>>> throws{
        {"invalid_argument", [] { throw std::invalid_argument("a bad value"); }},
        {"out_of_range", [] { throw std::out_of_range("a bad value"); }},
        {"overflow_error", [] { throw std::overflow_error("a bad value"); }},
        {"length_error", [] { throw std::length_error("a bad value"); }},
        {"domain_error", [] { throw std::domain_error("a bad value"); }},
        {"runtime_error", [] { throw std::runtime_error("a bad value"); }},
    };
    for (const auto& [name, raise] : throws) {
        INFO(name);
        const auto read = finishImport("Some format", [&]() -> ImportResult {
            raise();
            return aSong();
        });
        REQUIRE_FALSE(read.has_value());
        CHECK(read.error().message == "Some format: a bad value");
    }
}

TEST_CASE("Import finish: a reader's own error is kept as it is", "[io][finish]") {
    const auto thrown = finishImport("Some format", []() -> ImportResult {
        throw FormatError{"Some format: measure 3 refers to missing bar 9"};
    });
    REQUIRE_FALSE(thrown.has_value());
    CHECK(thrown.error().message == "Some format: measure 3 refers to missing bar 9");

    const auto returned =
        finishImport("Some format", []() -> std::expected<ImportResult, FormatError> {
            return std::unexpected(FormatError{"not a file of this format"});
        });
    REQUIRE_FALSE(returned.has_value());
    CHECK(returned.error().message == "not a file of this format");
}

TEST_CASE("Import finish: running out of memory is not the file's fault", "[io][finish]") {
    CHECK_THROWS_AS(finishImport("Some format", []() -> ImportResult { throw std::bad_alloc(); }),
                    std::bad_alloc);
}

TEST_CASE("Import finish: a song read whole keeps its warnings", "[io][finish]") {
    const auto read = finishImport("Some format", [] { return aSong(); });
    REQUIRE(read.has_value());
    CHECK(read->song.measureCount() == 1);
    CHECK(read->warnings == std::vector<std::string>{"a feature dropped"});
}

TEST_CASE("Import finish: a song that breaks an invariant is an error of its format",
          "[io][finish]") {
    const auto read = finishImport("Some format", [] {
        ImportResult result = aSong();
        result.song.measureHeader(0).tempoChanges.push_back(
            core::TempoChange{.offset = core::Fraction(-1, 4), .tempo = core::Tempo(120)});
        return result;
    });
    REQUIRE_FALSE(read.has_value());
    CHECK(read.error().message.starts_with("Some format: invalid song invariant: "));
}

TEST_CASE("Import finish: every reader says the same of a file it cannot open", "[io][finish]") {
    // A folder that is not there, and a name with letters outside any code
    // page: the reader must neither mangle it nor name it.
    const std::filesystem::path folder = ghostnote::testing::temporaryPath("no-such-folder");
    const auto missing = [&folder](const char8_t* name) {
        return folder / std::u8string(name);
    };
    using Read = std::function<std::expected<ImportResult, FormatError>()>;
    const std::vector<std::pair<std::string, Read>> readers{
        {"native", [&] { return io::openNative(missing(u8"canción-ギター.ghost")); }},
        {"MusicXML", [&] { return io::importMusicXmlFile(missing(u8"canción-ギター.musicxml")); }},
        {"MIDI", [&] { return io::importMidiFile(missing(u8"canción-ギター.mid")); }},
        {"Guitar Pro", [&] { return io::importGuitarProFile(missing(u8"canción-ギター.gp5")); }},
        {"text tablature", [&] { return io::importTextTabFile(missing(u8"canción-ギター.txt")); }},
        {"any by its extension", [&] { return io::openFile(missing(u8"canción-ギター.gp")); }},
    };
    for (const auto& [name, read] : readers) {
        INFO(name);
        const auto opened = read();
        REQUIRE_FALSE(opened.has_value());
        CHECK(opened.error().message == "cannot open the file");
    }
}
