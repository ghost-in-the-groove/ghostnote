// SPDX-License-Identifier: AGPL-3.0-or-later
// The cabinets that come with the program (ADR-0436): listed, each a mono
// 24-bit WAV that is an impulse response of its own, and found again by its
// name or by its bytes.
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/builtin_cabinets.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <set>
#include <string>
#include <string_view>

namespace core = ghostnote::core;

namespace {

std::uint32_t little(std::span<const std::uint8_t> bytes, std::size_t at, std::size_t size) {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < size; ++i) {
        value |= static_cast<std::uint32_t>(bytes[at + i]) << (8U * i);
    }
    return value;
}

} // namespace

TEST_CASE("Built-in cabinets: designed ones of one, two and four speakers, and measured ones",
          "[core][asset][builtin]") {
    std::set<std::string_view> names;
    int designed = 0;
    for (const core::BuiltinCabinet& cabinet : core::builtinCabinets()) {
        names.insert(cabinet.name);
        CHECK_FALSE(cabinet.title.empty());
        CHECK_FALSE(cabinet.description.empty());
        CHECK_FALSE(cabinet.author.empty());
        designed += cabinet.designed() ? 1 : 0;
    }
    CHECK(designed == 7);
    CHECK(names == std::set<std::string_view>{
                       "1x12-closed",    "1x12-open",      "2x12-closed",    "2x12-open",
                       "4x12-closed",    "4x12-open",      "bass-4x10",      "studio-4x12-a",
                       "studio-4x12-b",  "studio-4x12-c",  "studio-4x12-d",  "studio-4x12-e",
                       "studio-4x12-f",  "british-4x12-a", "british-4x12-b", "british-4x12-c",
                       "british-4x12-d", "british-4x12-e", "british-4x12-f", "bass-cab"});
}

TEST_CASE("Built-in cabinets: each is a mono 24-bit WAV at 48 kHz that ends in silence",
          "[core][asset][builtin]") {
    for (const core::BuiltinCabinet& cabinet : core::builtinCabinets()) {
        CAPTURE(cabinet.name);
        const std::span<const std::uint8_t> wav = cabinet.wav;
        REQUIRE(wav.size() > 44);
        CHECK(std::string_view(reinterpret_cast<const char*>(wav.data()), 4) == "RIFF");
        CHECK(std::string_view(reinterpret_cast<const char*>(wav.data()) + 8, 4) == "WAVE");
        CHECK(little(wav, 20, 2) == 1);     // PCM
        CHECK(little(wav, 22, 2) == 1);     // mono
        CHECK(little(wav, 24, 4) == 48000); // rate
        CHECK(little(wav, 34, 2) == 24);    // bits
        // The last frames are silence, as the file is faded.
        const std::size_t last = wav.size() - 3;
        CHECK(wav[last] == 0);
        CHECK(wav[last + 1] == 0);
        CHECK(wav[last + 2] == 0);
        CHECK(wav.size() < 60000);
    }
}

TEST_CASE("Built-in cabinets: an asset of its own, found by name and by bytes",
          "[core][asset][builtin]") {
    for (std::size_t i = 0; i < core::builtinCabinets().size(); ++i) {
        const core::BuiltinCabinet& cabinet = core::builtinCabinets()[i];
        CAPTURE(cabinet.name);
        CHECK(core::findBuiltinCabinet(cabinet.name) == i);
        const auto asset = core::builtinCabinetAsset(i);
        CHECK(asset == core::builtinCabinetAsset(i)); // made once
        CHECK(asset->kind() == core::AssetKind::ImpulseResponse);
        CHECK(asset->about().author == cabinet.author);
        CHECK(asset->about().licence == cabinet.licence);
        CHECK(asset->about().extension == "wav");
        CHECK(core::builtinCabinetOf(*asset) == i);
        // A player's own copy under another name is theirs.
        core::AssetAbout theirs = asset->about();
        theirs.name = "My copy";
        CHECK_FALSE(core::builtinCabinetOf(*asset->withAbout(theirs)).has_value());
    }
    CHECK_FALSE(core::findBuiltinCabinet("8x12").has_value());
    CHECK_THROWS_AS(core::builtinCabinetAsset(core::builtinCabinets().size()), std::out_of_range);
}
