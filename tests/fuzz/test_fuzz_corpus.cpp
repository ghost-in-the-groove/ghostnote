// SPDX-License-Identifier: AGPL-3.0-or-later
// Replays every fuzz corpus seed and regression case without libFuzzer so all
// reader fuzz targets run under CTest on every platform and sanitizer preset.
#include <ghostnote/audio/flac_reader.hpp>
#include <ghostnote/audio/nam_captures.hpp>
#include <ghostnote/audio/sfz.hpp>
#include <ghostnote/audio/wav_reader.hpp>
#include <ghostnote/io/guitar_pro.hpp>
#include <ghostnote/io/musicxml.hpp>
#include <ghostnote/io/native_format.hpp>

#include "fuzz_harnesses.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {

using FuzzFn = int (*)(std::span<const std::uint8_t>) noexcept;

struct TargetSpec {
    std::string_view name;
    FuzzFn run;
};

constexpr std::array<TargetSpec, 13> kTargets{{
    {"fuzz_gp3_5", &ghostnote::fuzz::gp35},
    {"fuzz_gpx", &ghostnote::fuzz::gpx},
    {"fuzz_gp6_8", &ghostnote::fuzz::gp68},
    {"fuzz_musicxml", &ghostnote::fuzz::musicxml},
    {"fuzz_midi", &ghostnote::fuzz::midi},
    {"fuzz_text_tab", &ghostnote::fuzz::textTab},
    {"fuzz_ghost", &ghostnote::fuzz::ghost},
    {"fuzz_sfz", &ghostnote::fuzz::sfz},
    {"fuzz_wav", &ghostnote::fuzz::wav},
    {"fuzz_flac", &ghostnote::fuzz::flac},
    {"fuzz_nam", &ghostnote::fuzz::nam},
    {"fuzz_acp", &ghostnote::fuzz::acp},
    {"fuzz_mcp", &ghostnote::fuzz::mcp},
}};

std::vector<std::uint8_t> readBytes(const std::filesystem::path& path) {
    std::ifstream in(path, std::ios::binary);
    REQUIRE(in.good());
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

std::vector<std::filesystem::path> sortedFiles(const std::filesystem::path& dir) {
    REQUIRE(std::filesystem::is_directory(dir));
    std::vector<std::filesystem::path> files;
    for (const auto& entry : std::filesystem::directory_iterator(dir)) {
        if (entry.is_regular_file()) {
            files.push_back(entry.path());
        }
    }
    std::ranges::sort(files);
    return files;
}

std::string_view asText(std::span<const std::uint8_t> bytes) {
    return {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
}

} // namespace

TEST_CASE("Fuzz targets replay all seed and regression corpus files cleanly", "[fuzz][corpus]") {
    const std::filesystem::path fuzzCorpusDir(GHOSTNOTE_FUZZ_CORPUS_DIR);
    for (const auto& spec : kTargets) {
        CAPTURE(spec.name);
        CHECK(spec.run(ghostnote::fuzz::safeSpan(nullptr, 0)) == 0);
        for (const std::uint8_t probe :
             std::array<std::uint8_t, 7>{0x00, 'P', 'B', 'f', '<', '{', '#'}) {
            CHECK(spec.run(std::span(&probe, 1)) == 0);
        }

        const auto files = sortedFiles(fuzzCorpusDir / spec.name);
        REQUIRE_FALSE(files.empty());
        for (const auto& path : files) {
            CAPTURE(path.filename().string());
            const auto bytes = readBytes(path);
            CHECK(spec.run(bytes) == 0);
            if (!bytes.empty()) {
                const std::size_t half = bytes.size() / 2;
                CHECK(spec.run(std::span(bytes).subspan(0, half)) == 0);
            }
        }
    }
}

TEST_CASE("Fuzz targets replay the full project corpus cleanly", "[fuzz][corpus]") {
    const std::filesystem::path corpusDir(GHOSTNOTE_CORPUS_DIR);

    for (const auto& path : sortedFiles(corpusDir / "gp")) {
        const auto ext = path.extension().string();
        const auto bytes = readBytes(path);
        CAPTURE(path.filename().string());
        if (ext == ".gp3" || ext == ".gp4" || ext == ".gp5") {
            CHECK(ghostnote::fuzz::gp35(bytes) == 0);
        } else if (ext == ".gpx") {
            CHECK(ghostnote::fuzz::gpx(bytes) == 0);
        } else if (ext == ".gp") {
            CHECK(ghostnote::fuzz::gp68(bytes) == 0);
        }
    }
    for (const auto& path : sortedFiles(corpusDir / "musicxml")) {
        if (path.extension() == ".musicxml") {
            CAPTURE(path.filename().string());
            CHECK(ghostnote::fuzz::musicxml(readBytes(path)) == 0);
        }
    }
    for (const auto& path : sortedFiles(corpusDir / "midi")) {
        if (path.extension() != ".py") {
            CAPTURE(path.filename().string());
            CHECK(ghostnote::fuzz::midi(readBytes(path)) == 0);
        }
    }
    for (const auto& path : sortedFiles(corpusDir / "text")) {
        if (path.extension() == ".txt") {
            CAPTURE(path.filename().string());
            CHECK(ghostnote::fuzz::textTab(readBytes(path)) == 0);
        }
    }
}

TEST_CASE("Curated fuzz seeds parse as valid inputs for their readers", "[fuzz][corpus]") {
    const std::filesystem::path fuzzCorpusDir(GHOSTNOTE_FUZZ_CORPUS_DIR);

    {
        const auto bcfs = readBytes(fuzzCorpusDir / "fuzz_gpx" / "minimal-bcfs.gpx");
        CHECK(ghostnote::io::importGuitarPro(bcfs, {.threads = 1}).has_value());
    }
    for (const char* name : {"guitar-techniques.gpif", "band.gpif"}) {
        CAPTURE(name);
        const auto bytes = readBytes(fuzzCorpusDir / "fuzz_gp6_8" / name);
        CHECK(ghostnote::io::importGpif(asText(bytes), {.threads = 1}).has_value());
    }
    for (const char* name : {"melody.mxl", "guitar-tab.mxl"}) {
        CAPTURE(name);
        const auto bytes = readBytes(fuzzCorpusDir / "fuzz_musicxml" / name);
        CHECK(ghostnote::io::importMusicXmlBytes(bytes, {.threads = 1}).has_value());
    }
    for (const char* stem : {"minimal", "rich", "rig-files"}) {
        CAPTURE(stem);
        const auto jsonBytes =
            readBytes(fuzzCorpusDir / "fuzz_ghost" / (std::string(stem) + ".json"));
        CHECK(ghostnote::io::readSongJson(asText(jsonBytes)).has_value());
        const auto ghostBytes =
            readBytes(fuzzCorpusDir / "fuzz_ghost" / (std::string(stem) + ".ghost"));
        CHECK(ghostnote::io::readNative(ghostBytes).has_value());
    }
    {
        const auto whole = readBytes(fuzzCorpusDir / "fuzz_ghost" / "rig-files.ghostrig");
        const auto rig = ghostnote::io::readRigFile(whole);
        REQUIRE(rig.has_value());
        CHECK(rig->warnings.empty());
        // A capture gone and a response damaged: both said, the song kept.
        const auto lost = ghostnote::io::readNative(
            readBytes(fuzzCorpusDir / "fuzz_ghost" / "rig-files-lost.ghost"));
        REQUIRE(lost.has_value());
        CHECK(lost->warnings.size() == 2);
    }
    for (const char* name : {"one-size.nam", "two-sizes.nam"}) {
        CAPTURE(name);
        CHECK(ghostnote::audio::describeCapture(readBytes(fuzzCorpusDir / "fuzz_nam" / name))
                  .has_value());
    }
    for (const char* name : {"basic.sfz", "macros_includes.sfz"}) {
        CAPTURE(name);
        const auto bytes = readBytes(fuzzCorpusDir / "fuzz_sfz" / name);
        const auto parsed = ghostnote::audio::parseSfz(asText(bytes), ghostnote::fuzz::sfzInclude);
        REQUIRE(parsed.has_value());
        CHECK_FALSE(parsed->regions.empty());
    }
    for (const auto& path : sortedFiles(fuzzCorpusDir / "fuzz_wav")) {
        if (path.extension() == ".wav") {
            CAPTURE(path.filename().string());
            const auto bytes = readBytes(path);
            CHECK(ghostnote::audio::decodeWav(std::as_bytes(std::span(bytes))).has_value());
        }
    }
    for (const auto& path : sortedFiles(fuzzCorpusDir / "fuzz_flac")) {
        if (path.extension() == ".flac") {
            CAPTURE(path.filename().string());
            const auto bytes = readBytes(path);
            CHECK(ghostnote::audio::decodeFlac(std::as_bytes(std::span(bytes))).has_value());
        }
    }
}
