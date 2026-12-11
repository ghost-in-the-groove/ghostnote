// SPDX-License-Identifier: AGPL-3.0-or-later
// Files a rig carries in the native format and in a rig file (ADR-0414):
// each asset once as an archive entry named by its hash, listed in the JSON
// with what it says of itself, read back checked against its hash and the
// reader's budgets; one that cannot be read switches its block off.
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/builtin_cabinets.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>

#include "../temporary_path.hpp"
#include "archive.hpp"
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace core = ghostnote::core;
namespace io = ghostnote::io;
using core::Asset;
using core::AssetKind;
using core::Effect;
using core::EffectKind;
using core::Rig;
using core::RigBlock;
using ghostnote::testing::temporaryPath;

namespace {

std::shared_ptr<const Asset> response(std::string_view bytes, std::string name) {
    return Asset::make({bytes.begin(), bytes.end()}, {.kind = AssetKind::ImpulseResponse,
                                                      .extension = "wav",
                                                      .name = std::move(name),
                                                      .author = "A. Player",
                                                      .licence = "CC-BY-4.0"});
}

// A guitar with one rig of two cabinets: the first plays `first` and
// `second`, the second `first` again.
core::Song songWith(const std::shared_ptr<const Asset>& first,
                    const std::shared_ptr<const Asset>& second) {
    core::Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    song.appendMeasures(1);
    Rig rig{.id = 1, .name = "Cabinets"};
    rig.blocks.push_back(RigBlock{.id = 1, .effect = Effect::of(EffectKind::Cabinet)});
    rig.blocks.push_back(RigBlock{.id = 2, .effect = Effect::of(EffectKind::Cabinet)});
    rig.blocks[0].files = {first, second};
    rig.blocks[1].files = {first};
    rig.nextBlock = 3;
    song.setRigs(0, {rig});
    return song;
}

struct Entry {
    std::string name;
    std::string content;

    friend bool operator==(const Entry&, const Entry&) = default;
};

std::vector<Entry> entriesOf(std::span<const std::uint8_t> bytes) {
    io::detail::ZipReader zip(bytes);
    REQUIRE(zip.ok());
    std::vector<Entry> out;
    for (const std::string& name : zip.names()) {
        out.push_back({name, zip.entry(name, std::size_t{64} << 20U).value()});
    }
    return out;
}

std::vector<std::uint8_t> archiveOf(const std::vector<Entry>& entries) {
    std::vector<io::detail::ZipEntry> zip;
    for (const Entry& entry : entries) {
        zip.push_back({.name = entry.name, .content = entry.content});
    }
    return io::detail::writeZip(zip);
}

const RigBlock& blockOf(const core::Song& song, std::size_t index) {
    return song.track(0).rigs().front().blocks.at(index);
}

} // namespace

TEST_CASE("native assets: each asset once, named by its hash, read back as it was",
          "[io][native][asset]") {
    const auto first = response("RIFF first response", "Close");
    const auto second = response("RIFF second response", "Far");
    const core::Song song = songWith(first, second);
    const std::vector<std::uint8_t> bytes = io::encodeNative(song);

    const std::vector<Entry> entries = entriesOf(bytes);
    REQUIRE(entries.size() == 4);
    CHECK(entries[0].name == "mimetype");
    CHECK(entries[1].name == "song.json");
    CHECK(entries[2].name == first->entryName());
    CHECK(entries[3].name == second->entryName());
    CHECK(entries[2].content == "RIFF first response");
    const std::string& json = entries[1].content;
    CHECK(json.find(R"("assets":[")" + core::hexOf(first->hash())) != std::string::npos);
    CHECK(json.find(R"("kind":"impulse-response","type":"wav","name":"Close","author":"A. )"
                    R"(Player","licence":"CC-BY-4.0")") != std::string::npos);

    const auto read = io::readNative(bytes);
    REQUIRE(read.has_value());
    CHECK(read->warnings.empty());
    CHECK(read->song.track(0).rigs() == song.track(0).rigs());
    // One asset made per hash, shared by the blocks that play it.
    CHECK(blockOf(read->song, 0).files[0].get() == blockOf(read->song, 1).files[0].get());
    // Written again, the same entries in the same order, each with the same
    // bytes. Not the archive's own bytes: two writes can fall on either side
    // of a time stamp's two-second step.
    CHECK(entriesOf(io::encodeNative(read->song)) == entriesOf(bytes));
}

TEST_CASE("native assets: a song with none saves no entry and no list", "[io][native][asset]") {
    core::Song song = songWith(response("a", "A"), response("b", "B"));
    Rig rig = song.track(0).rigs().front();
    rig.blocks[0].files.clear();
    rig.blocks[1].files.clear();
    song.setRigs(0, {rig});
    const std::vector<Entry> entries = entriesOf(io::encodeNative(song));
    REQUIRE(entries.size() == 2);
    CHECK(entries[1].content.find("assets") == std::string::npos);
}

TEST_CASE("native assets: a file that cannot be read switches its block off",
          "[io][native][asset]") {
    const auto first = response("RIFF first response", "Close");
    const auto second = response("RIFF second response", "Far");
    const std::vector<Entry> whole = entriesOf(io::encodeNative(songWith(first, second)));

    SECTION("missing from the archive") {
        std::vector<Entry> entries = whole;
        entries.erase(entries.begin() + 3); // the second
        const auto read = io::readNative(archiveOf(entries));
        REQUIRE(read.has_value());
        REQUIRE(read->warnings.size() == 1);
        CHECK(read->warnings[0].find("tracks[0].rigs[0].blocks[0].assets") == 0);
        CHECK(read->warnings[0].find("(missing); its block is switched off") != std::string::npos);
        CHECK(blockOf(read->song, 0).effect.bypassed);
        CHECK(blockOf(read->song, 0).files.size() == 1);
        CHECK_FALSE(blockOf(read->song, 1).effect.bypassed);
    }
    SECTION("not matching its hash") {
        std::vector<Entry> entries = whole;
        entries[2].content = "RIFF something else";
        const auto read = io::readNative(archiveOf(entries));
        REQUIRE(read.has_value());
        REQUIRE(read->warnings.size() == 2); // both blocks play it
        CHECK(read->warnings[1].find("its bytes do not match its hash") != std::string::npos);
        CHECK(blockOf(read->song, 0).effect.bypassed);
        CHECK(blockOf(read->song, 1).effect.bypassed);
        CHECK(blockOf(read->song, 1).files.empty());
    }
    SECTION("larger than an asset may be") {
        std::vector<Entry> entries = whole;
        entries[3].content.assign(core::kMaxAssetBytes + 1, 'x');
        const auto read = io::readNative(archiveOf(entries));
        REQUIRE(read.has_value());
        REQUIRE(read->warnings.size() == 1);
        CHECK(blockOf(read->song, 0).effect.bypassed);
    }
    SECTION("song.json alone") {
        const auto read = io::readSongJson(whole[1].content);
        REQUIRE(read.has_value());
        CHECK(read->warnings.size() == 3);
        CHECK(blockOf(read->song, 0).files.empty());
        CHECK(blockOf(read->song, 1).effect.bypassed);
    }
    SECTION("not listed") {
        std::vector<Entry> entries = whole;
        std::string& json = entries[1].content;
        json.erase(json.find(R"(,"assets":[{)"));
        json += "}";
        const auto read = io::readNative(archiveOf(entries));
        REQUIRE(read.has_value());
        CHECK(read->warnings.size() == 3);
        CHECK(read->warnings[0].find("not listed") != std::string::npos);
    }
    SECTION("a list that does not hold fails where it is") {
        std::vector<Entry> entries = whole;
        std::string& json = entries[1].content;
        json.replace(json.find(R"("hash":")") + 8, 4, "zzzz");
        const auto read = io::readNative(archiveOf(entries));
        REQUIRE_FALSE(read.has_value());
        CHECK(read.error().message.find("assets[0]") == 0);
    }
}

TEST_CASE("native assets: a song with assets opened from a file", "[io][native][asset]") {
    const auto first = response("RIFF first response", "Close");
    const core::Song song = songWith(first, response("RIFF second", "Far"));
    const std::filesystem::path path = temporaryPath("ghostnote-assets-test.ghost");
    io::saveNative(song, path);
    const auto opened = io::openNative(path);
    std::filesystem::remove(path);
    REQUIRE(opened.has_value());
    CHECK(opened->warnings.empty());
    CHECK(opened->song.track(0).rigs() == song.track(0).rigs());
}

TEST_CASE("rig file: one rig and the assets it plays, there and back", "[io][native][asset]") {
    const auto first = response("RIFF first response", "Close");
    const auto second = response("RIFF second response", "Far");
    const Rig rig = songWith(first, second).track(0).rigs().front();
    const std::vector<std::uint8_t> bytes = io::encodeRigFile(rig);

    const std::vector<Entry> entries = entriesOf(bytes);
    REQUIRE(entries.size() == 4);
    CHECK(entries[0].content == io::kRigMimeType);
    CHECK(entries[1].name == "rig.json");
    CHECK(entries[1].content.find(R"("format":"ghostnote-rig")") != std::string::npos);

    const auto read = io::readRigFile(bytes);
    REQUIRE(read.has_value());
    CHECK(read->warnings.empty());
    CHECK(read->rig == rig);

    // A song is not a rig, nor a rig a song.
    const auto notRig = io::readRigFile(io::encodeNative(songWith(first, second)));
    REQUIRE_FALSE(notRig.has_value());
    CHECK(notRig.error().message.find("not a Ghostnote rig file") == 0);
    CHECK_FALSE(io::readNative(bytes).has_value());

    const std::filesystem::path path = temporaryPath("ghostnote-assets-test.ghostrig");
    io::saveRigFile(rig, path);
    const auto opened = io::openRigFile(path);
    std::filesystem::remove(path);
    REQUIRE(opened.has_value());
    CHECK(opened->rig == rig);
}

TEST_CASE("native assets: a cabinet that comes with the program is named, not carried",
          "[io][native][asset][builtin]") {
    const auto builtin = core::builtinCabinetAsset(*core::findBuiltinCabinet("2x12-open"));
    const auto own = response("RIFF a player's own response", "Mine");
    const core::Song song = songWith(builtin, own);
    const std::vector<std::uint8_t> bytes = io::encodeNative(song);

    // The archive holds the player's file and not the program's.
    const std::vector<Entry> entries = entriesOf(bytes);
    REQUIRE(entries.size() == 3);
    CHECK(entries[2].name == own->entryName());
    const std::string& json = entries[1].content;
    CHECK(json.find(R"("builtin":"2x12-open")") != std::string::npos);
    CHECK(bytes.size() < 4000); // no 11 kB response in it

    // Read back, both files are there, the built-in one the program's own.
    const auto read = io::readNative(bytes);
    REQUIRE(read.has_value());
    CHECK(read->warnings.empty());
    CHECK(read->song.track(0).rigs() == song.track(0).rigs());
    CHECK(blockOf(read->song, 0).files[0].get() == builtin.get());
    // Written again, the same entries in the same order, each with the same
    // bytes. Not the archive's own bytes: two writes can fall on either side
    // of a time stamp's two-second step.
    CHECK(entriesOf(io::encodeNative(read->song)) == entriesOf(bytes));
}

TEST_CASE("native assets: a song of built-in cabinets only has no archive entry but its JSON",
          "[io][native][asset][builtin]") {
    const auto cabinet = core::builtinCabinetAsset(0);
    const core::Song song = songWith(cabinet, core::builtinCabinetAsset(1));
    const std::vector<std::uint8_t> bytes = io::encodeNative(song);
    REQUIRE(entriesOf(bytes).size() == 2);
    const auto read = io::readNative(bytes);
    REQUIRE(read.has_value());
    CHECK(read->warnings.empty());
    CHECK(read->song.track(0).rigs() == song.track(0).rigs());
    // Opened as song.json alone, it needs no archive either.
    CHECK(blockOf(read->song, 1).files[0].get() == cabinet.get());
}

TEST_CASE("native assets: a built-in cabinet this version has not switches its block off",
          "[io][native][asset][builtin]") {
    const core::Song song = songWith(core::builtinCabinetAsset(0), core::builtinCabinetAsset(1));
    std::vector<Entry> entries = entriesOf(io::encodeNative(song));
    std::string& json = entries[1].content;
    const std::size_t at = json.find(R"("builtin":"1x12-closed")");
    REQUIRE(at != std::string::npos);
    json.replace(at, std::string_view(R"("builtin":"1x12-closed")").size(),
                 R"("builtin":"9x99-closed")");
    const auto read = io::readNative(archiveOf(entries));
    REQUIRE(read.has_value());
    REQUIRE_FALSE(read->warnings.empty());
    CHECK(read->warnings.front().find("9x99-closed") != std::string::npos);
    CHECK(blockOf(read->song, 0).effect.bypassed);
}
