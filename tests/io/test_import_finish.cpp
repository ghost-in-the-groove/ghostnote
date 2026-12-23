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
#include <new>
#include <stdexcept>
#include <string>
#include <string_view>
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
    result.warnings = {ghostnote::core::Loss{.what = "a feature dropped"}};
    return result;
}

// Throws the standard exception `name` names, saying "a bad value".
[[noreturn]] void raise(std::string_view name) {
    if (name == "invalid_argument") {
        throw std::invalid_argument("a bad value");
    }
    if (name == "out_of_range") {
        throw std::out_of_range("a bad value");
    }
    if (name == "overflow_error") {
        throw std::overflow_error("a bad value");
    }
    if (name == "length_error") {
        throw std::length_error("a bad value");
    }
    if (name == "domain_error") {
        throw std::domain_error("a bad value");
    }
    throw std::runtime_error("a bad value");
}

// Opens `file` through the reader `reader` names.
std::expected<ImportResult, FormatError> openWith(std::string_view reader,
                                                  const std::filesystem::path& file) {
    if (reader == "native") {
        return io::openNative(file);
    }
    if (reader == "MusicXML") {
        return io::importMusicXmlFile(file);
    }
    if (reader == "MIDI") {
        return io::importMidiFile(file);
    }
    if (reader == "Guitar Pro") {
        return io::importGuitarProFile(file);
    }
    if (reader == "text tablature") {
        return io::importTextTabFile(file);
    }
    return io::openFile(file);
}

} // namespace

TEST_CASE("Import finish: what a reader throws is an error named after its format",
          "[io][finish]") {
    for (const std::string_view name : {"invalid_argument", "out_of_range", "overflow_error",
                                        "length_error", "domain_error", "runtime_error"}) {
        INFO(name);
        const auto read = finishImport("Some format", [name]() -> ImportResult { raise(name); });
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
    CHECK(ghostnote::core::toStrings(read->warnings) ==
          std::vector<std::string>{"a feature dropped"});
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
    struct Missing {
        std::string_view reader;
        std::u8string_view name;
    };
    const std::vector<Missing> files{
        {.reader = "native", .name = u8"canción-ギター.ghost"},
        {.reader = "MusicXML", .name = u8"canción-ギター.musicxml"},
        {.reader = "MIDI", .name = u8"canción-ギター.mid"},
        {.reader = "Guitar Pro", .name = u8"canción-ギター.gp5"},
        {.reader = "text tablature", .name = u8"canción-ギター.txt"},
        {.reader = "any by its extension", .name = u8"canción-ギター.gp"},
    };
    for (const auto& [reader, name] : files) {
        INFO(reader);
        const auto opened = openWith(reader, folder / name);
        REQUIRE_FALSE(opened.has_value());
        CHECK(opened.error().message == "cannot open the file");
    }
}

TEST_CASE("Loss: the English sentence has the value, the count and the place", "[io][loss]") {
    using ghostnote::core::Loss;
    using ghostnote::core::LossPlace;

    CHECK(toString(Loss{.what = "effect {} dropped", .args = {"A01"}}) == "effect A01 dropped");
    CHECK(toString(Loss{.who = "Lead",
                        .what = "bends dropped",
                        .first = LossPlace::atMeasure(1),
                        .count = 3}) == "Lead: bends dropped (3 times, first in measure 2)");
    CHECK(
        toString(Loss{.what = "track has no end-of-track event", .first = LossPlace::atTrack(0)}) ==
        "track has no end-of-track event (track 1)");
    CHECK(toString(Loss{.what = "tuning not understood", .first = LossPlace::atLine(4)}) ==
          "tuning not understood (line 5)");
    CHECK(toString(Loss{.what = "rig dropped", .count = 2}) == "rig dropped (2 times)");
}
