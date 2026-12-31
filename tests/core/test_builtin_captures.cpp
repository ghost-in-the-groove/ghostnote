// SPDX-License-Identifier: AGPL-3.0-or-later
// The captures that come with the program (ADR-0521): listed, each a file of
// its own that is the one its hash says, found again by its name or by its
// hash, and missing, not refused, when its file is not there.
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/builtin_cabinets.hpp>
#include <ghostnote/core/builtin_captures.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <filesystem>
#include <set>
#include <stdexcept>
#include <string>
#include <string_view>

namespace core = ghostnote::core;

namespace {

// The folder of the captures, and none again at the end.
struct WithCaptures {
    WithCaptures() { core::setBuiltinCaptureFolder(GHOSTNOTE_CAPTURE_DIR); }
    ~WithCaptures() { core::setBuiltinCaptureFolder({}); }
    WithCaptures(const WithCaptures&) = delete;
    WithCaptures& operator=(const WithCaptures&) = delete;
};

} // namespace

TEST_CASE("Built-in captures: each file has a name of its own, words and credits",
          "[core][asset][builtin]") {
    std::set<std::string_view> names;
    std::set<std::string_view> titles;
    for (const core::BuiltinCapture& capture : core::builtinCaptures()) {
        CAPTURE(capture.name);
        CHECK(names.insert(capture.name).second);
        CHECK(titles.insert(capture.title).second);
        CHECK_FALSE(core::findBuiltinCabinet(capture.name).has_value());
        CHECK_FALSE(capture.description.empty());
        CHECK_FALSE(capture.author.empty());
        CHECK(capture.licence == "MIT");
    }
    std::size_t files = 0;
    for (const auto& entry : std::filesystem::directory_iterator(GHOSTNOTE_CAPTURE_DIR)) {
        if (entry.path().extension() == ".nam") {
            ++files;
            CHECK(names.contains(entry.path().stem().string()));
        }
    }
    CHECK(files == names.size());
}

TEST_CASE("Built-in captures: an asset of its own, found by name and by hash",
          "[core][asset][builtin]") {
    const WithCaptures folder;
    for (std::size_t i = 0; i < core::builtinCaptures().size(); ++i) {
        const core::BuiltinCapture& capture = core::builtinCaptures()[i];
        CAPTURE(capture.name);
        const auto asset = core::builtinCaptureAsset(i);
        // The bytes are those of the hash: a released file never changes.
        REQUIRE_FALSE(asset->missing());
        CHECK(core::hexOf(core::sha256(asset->bytes())) == capture.hash);
        CHECK(asset->kind() == core::AssetKind::Capture);
        CHECK(asset->about().author == capture.author);
        CHECK(core::builtinCaptureAsset(i) == asset); // shared while held
        CHECK(core::builtinFile(capture.name) == asset);
        CHECK(core::builtinFileWithHash(asset->hash()) == asset);
        CHECK(core::builtinNameOf(*asset) == capture.name);
        // A player's own copy under another name is theirs.
        core::AssetAbout theirs = asset->about();
        theirs.name = "My copy";
        CHECK(core::builtinNameOf(*asset->withAbout(theirs)).empty());
    }
    CHECK_THROWS_AS(core::builtinCaptureAsset(core::builtinCaptures().size()), std::out_of_range);
}

TEST_CASE("Built-in captures: one whose file is not there is missing and keeps its name",
          "[core][asset][builtin]") {
    const auto asset = core::builtinCaptureAsset(0);
    CHECK(asset->missing());
    CHECK(core::hexOf(asset->hash()) == core::builtinCaptures()[0].hash);
    CHECK(core::builtinNameOf(*asset) == core::builtinCaptures()[0].name);
    CHECK(core::builtinFileWithHash(asset->hash()) == nullptr);
}

TEST_CASE("Built-in files: a cabinet is found as a capture is", "[core][asset][builtin]") {
    const auto cabinet = core::builtinCabinetAsset(0);
    CHECK(core::builtinFile(core::builtinCabinets()[0].name) == cabinet);
    CHECK(core::builtinFileWithHash(cabinet->hash()) == cabinet);
    CHECK(core::builtinNameOf(*cabinet) == core::builtinCabinets()[0].name);
    CHECK(core::builtinFile("no-such-file") == nullptr);
    CHECK(core::builtinFileWithHash(core::Sha256{}) == nullptr);
}
