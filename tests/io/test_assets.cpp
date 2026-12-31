// SPDX-License-Identifier: AGPL-3.0-or-later
// Files a rig carries in the native format and in a rig file (ADR-0414):
// each asset once as an archive entry named by its hash, listed in the JSON
// with what it says of itself, read back checked against its hash and the
// reader's budgets; one that cannot be read stays in its block without its
// bytes (ADR-0447).
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/builtin_cabinets.hpp>
#include <ghostnote/core/builtin_captures.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>

#include "../temporary_path.hpp"
#include "archive.hpp"
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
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

std::shared_ptr<const Asset> missed(const std::shared_ptr<const Asset>& file) {
    return Asset::withoutBytes(file->hash(), file->about());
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

TEST_CASE("native assets: a file that cannot be read stays in the song without its bytes",
          "[io][native][asset]") {
    const auto first = response("RIFF first response", "Close");
    const auto second = response("RIFF second response", "Far");
    const core::Song song = songWith(first, second);
    const std::vector<Entry> whole = entriesOf(io::encodeNative(song));
    std::vector<Entry> entries = whole;
    // Which of the two are missing, why, and how many blocks are told of.
    bool firstMissing = false;
    bool secondMissing = true;
    std::string why = "(missing)";
    std::size_t warnings = 1;

    SECTION("missing from the archive") {
        entries.erase(entries.begin() + 3);
    }
    SECTION("all of them, the archive left with none") {
        entries.erase(entries.begin() + 2, entries.end());
        firstMissing = true;
        warnings = 3; // the first is played by two blocks
    }
    SECTION("not matching its hash") {
        entries[2].content = "RIFF something else";
        firstMissing = true;
        secondMissing = false;
        why = "(damaged: its bytes do not match its hash)";
        warnings = 2;
    }
    SECTION("cut short") {
        entries[3].content.resize(5);
        why = "its bytes do not match its hash";
    }
    SECTION("larger than an asset may be") {
        entries[3].content.assign(core::kMaxAssetBytes + 1, 'x');
        why = "(";
    }

    const auto read = io::readNative(archiveOf(entries));
    REQUIRE(read.has_value());
    REQUIRE(read->warnings.size() == warnings);
    CHECK(toString(read->warnings.back()).find("tracks[0].rigs[0].blocks[") == 0);
    CHECK(toString(read->warnings.back()).find(why) != std::string::npos);
    CHECK(toString(read->warnings.back())
              .find(firstMissing ? "the file Close (" : "the file Far (") != std::string::npos);

    // In its place, with all that is said of it; the blocks' own switches as
    // the player left them.
    const auto expected =
        songWith(firstMissing ? missed(first) : first, secondMissing ? missed(second) : second);
    CHECK(read->song.track(0).rigs() == expected.track(0).rigs());
    CHECK_FALSE(blockOf(read->song, 0).effect.bypassed);

    // Saved, its list is the one it had, and the archive has what was read.
    // Saved again, the same.
    const std::vector<Entry> saved = entriesOf(io::encodeNative(read->song));
    CHECK(saved[1].content == whole[1].content);
    CHECK(saved.size() == 2 + (firstMissing ? 0U : 1U) + (secondMissing ? 0U : 1U));
    const auto again = io::readNative(archiveOf(saved));
    REQUIRE(again.has_value());
    CHECK(again->song == read->song);
    CHECK(again->warnings.size() == warnings);
    CHECK(entriesOf(io::encodeNative(again->song)) == saved);

    // And found, it is the song it was.
    core::Document doc(read->song);
    for (const auto& file : {first, second}) {
        if (auto found = core::findRigFile(doc.song(), *file)) {
            doc.execute(std::move(found));
        }
    }
    CHECK(doc.song() == song);
    CHECK(entriesOf(io::encodeNative(doc.song())) == whole);
}

TEST_CASE("native assets: a file whose entry is damaged in the archive is missing",
          "[io][native][asset]") {
    // Bytes that do not compress, so that the entry is longer than its headers.
    std::string noise;
    std::uint32_t state = 5;
    for (int i = 0; i < 400; ++i) {
        state = (state * 1664525U) + 1013904223U;
        noise.push_back(static_cast<char>(state >> 24U));
    }
    const auto first = response("RIFF first response", "Close");
    const auto second = response(noise, "Far");
    std::vector<std::uint8_t> bytes = io::encodeNative(songWith(first, second));
    const std::string_view central = "PK\x01\x02";
    const auto directory = std::ranges::search(
        bytes, central, [](std::uint8_t a, char b) { return a == static_cast<std::uint8_t>(b); });
    REQUIRE(std::ranges::distance(bytes.begin(), directory.begin()) > 200);
    *(directory.begin() - 150) ^= 0x5AU; // inside the second file
    const auto read = io::readNative(bytes);
    REQUIRE(read.has_value());
    REQUIRE(read->warnings.size() == 1);
    CHECK(read->song.track(0).rigs() == songWith(first, missed(second)).track(0).rigs());
}

TEST_CASE("native assets: a switch the player turned off stays off", "[io][native][asset]") {
    const auto first = response("RIFF first response", "Close");
    core::Song song = songWith(missed(first), missed(response("RIFF second", "Far")));
    std::vector<Rig> rigs = song.track(0).rigs();
    rigs[0].blocks[1].effect.bypassed = true;
    song.setRigs(0, rigs);
    const auto read = io::readNative(io::encodeNative(song));
    REQUIRE(read.has_value());
    CHECK_FALSE(blockOf(read->song, 0).effect.bypassed);
    CHECK(blockOf(read->song, 1).effect.bypassed);
    CHECK(read->song.track(0).rigs() == rigs);
}

TEST_CASE("native assets: song.json alone keeps its files without their bytes",
          "[io][native][asset]") {
    const auto first = response("RIFF first response", "Close");
    const auto second = response("RIFF second response", "Far");
    const std::string json = io::songToJson(songWith(first, second));
    const auto read = io::readSongJson(json);
    REQUIRE(read.has_value());
    CHECK(read->warnings.size() == 3);
    CHECK(read->song.track(0).rigs() == songWith(missed(first), missed(second)).track(0).rigs());
    CHECK(io::songToJson(read->song) == json);
}

TEST_CASE("native assets: a list that does not hold loses no file", "[io][native][asset]") {
    const auto first = response("RIFF first response", "Close");
    const auto second = response("RIFF second response", "Far");
    std::vector<Entry> entries = entriesOf(io::encodeNative(songWith(first, second)));
    std::string& json = entries[1].content;
    const std::size_t list = json.find(R"(,"assets":[{)");
    REQUIRE(list != std::string::npos);
    const auto change = [&](std::string_view from, std::string_view to) {
        const std::size_t at = json.find(from, list);
        REQUIRE(at != std::string::npos);
        json.replace(at, from.size(), to);
    };
    // What the first file reads as, and the first warning.
    core::AssetAbout about = first->about();
    std::string warning;
    std::size_t warnings = 1;

    SECTION("no list") {
        json.erase(list);
        json += "}";
        about.name.clear();
        about.author.clear();
        about.licence.clear();
        warning = "is not listed";
        warnings = 2; // both files
    }
    SECTION("a hash that is not one") {
        change(R"("hash":")" + core::hexOf(first->hash()).substr(0, 4), R"("hash":"zzzz)");
        about.name.clear();
        about.author.clear();
        about.licence.clear();
        warning = "assets[0]: the description of a file whose hash is not";
        warnings = 2;
    }
    SECTION("an entry that is no object") {
        change("{", R"(7,"x",{)");
        warning = "assets[0]: the description";
        warnings = 2;
    }
    SECTION("one file listed twice") {
        change("{", R"({"hash":")" + core::hexOf(first->hash()) +
                        R"(","kind":"impulse-response","type":"wav","name":"First said"},{)");
        about.name = "First said";
        about.author.clear();
        about.licence.clear();
        warning = "assets[1]: a file listed twice";
    }
    SECTION("a text too long") {
        change(R"("name":"Close")", R"("name":")" + std::string(1500, 'n') + '"');
        about.name = std::string(core::kMaxAssetText, 'n');
        warning = "assets[0]: a file's name longer than 1000 bytes cut";
    }
    SECTION("a type that is a path") {
        change(R"("type":"wav")", R"("type":"../../x")");
        warning = "assets[0]: a file's type";
    }
    SECTION("a kind not known") {
        change(R"("kind":"impulse-response")", R"("kind":"hologram")");
        warning = "assets[0]: a kind of file";
    }
    SECTION("the kind of another block") {
        change(R"("kind":"impulse-response")", R"("kind":"capture")");
        warnings = 0;
    }

    const auto read = io::readNative(archiveOf(entries));
    REQUIRE(read.has_value());
    REQUIRE(read->warnings.size() == warnings);
    if (warnings > 0) {
        CHECK(toString(read->warnings[0]).find(warning) != std::string::npos);
    }
    const core::AssetRef& file = blockOf(read->song, 0).files.at(0);
    CHECK_FALSE(file->missing());
    CHECK(*file == *first->withAbout(about));
    // What was written of it reads back the same, with nothing to tell.
    const std::vector<Entry> saved = entriesOf(io::encodeNative(read->song));
    const auto again = io::readNative(archiveOf(saved));
    REQUIRE(again.has_value());
    CHECK(again->warnings.empty());
    CHECK(again->song == read->song);
    CHECK(entriesOf(io::encodeNative(again->song)) == saved);
}

TEST_CASE("native assets: a list of nothing but problems tells a few", "[io][native][asset]") {
    std::string json = io::songToJson(songWith(response("a", "A"), response("b", "B")));
    std::string wrong = R"("assets":[)";
    for (int i = 0; i < 5000; ++i) {
        wrong += "0,";
    }
    json.replace(json.rfind(R"("assets":[)"), std::string_view(R"("assets":[)").size(), wrong);
    const auto read = io::readSongJson(json);
    REQUIRE(read.has_value());
    CHECK(read->warnings.size() == 8 + 1 + 3);
    CHECK(toString(read->warnings[8]).find("4992 more") != std::string::npos);
}

TEST_CASE("native assets: a hash in a block that is not one fails where it is",
          "[io][native][asset]") {
    std::string json = io::songToJson(songWith(response("a", "A"), response("b", "B")));
    const std::size_t at = json.find(R"("assets":[")") + 11;
    json.replace(at, 4, "zzzz");
    const auto read = io::readSongJson(json);
    REQUIRE_FALSE(read.has_value());
    CHECK(read.error().message.find("tracks[0].rigs[0].blocks[0].assets[0]") == 0);
}

TEST_CASE("native assets: the same bytes played by two kinds of block read back",
          "[io][native][asset]") {
    const auto file = response("neither a response nor a capture", "Odd");
    core::AssetAbout about = file->about();
    about.kind = AssetKind::Capture;
    core::Song song = songWith(file, file);
    std::vector<Rig> rigs = song.track(0).rigs();
    rigs[0].blocks.push_back(RigBlock{.id = 3, .effect = Effect::of(EffectKind::Capture)});
    rigs[0].blocks.back().files = {file->withAbout(about)};
    rigs[0].nextBlock = 4;
    song.setRigs(0, rigs);
    const auto read = io::readNative(io::encodeNative(song));
    REQUIRE(read.has_value());
    CHECK(read->song.track(0).rigs() == rigs);
    CHECK(entriesOf(io::encodeNative(read->song)) == entriesOf(io::encodeNative(song)));
}

TEST_CASE("native assets: a file one block misses and another has is saved",
          "[io][native][asset]") {
    const auto first = response("RIFF first response", "Close");
    core::Song song = songWith(missed(first), response("RIFF second", "Far"));
    std::vector<Rig> rigs = song.track(0).rigs();
    rigs[0].blocks[1].files = {first};
    song.setRigs(0, rigs);
    const auto read = io::readNative(io::encodeNative(song));
    REQUIRE(read.has_value());
    CHECK(read->warnings.empty());
    CHECK(*blockOf(read->song, 0).files[0] == *first);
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

TEST_CASE("native assets: a built-in cabinet this version has not is missing",
          "[io][native][asset][builtin]") {
    const core::Song song = songWith(core::builtinCabinetAsset(0), core::builtinCabinetAsset(1));
    std::vector<Entry> entries = entriesOf(io::encodeNative(song));
    std::string& json = entries[1].content;
    const auto change = [&](std::string_view from, std::string_view to) {
        for (std::size_t at = json.find(from); at != std::string::npos;
             at = json.find(from, at + to.size())) {
            json.replace(at, from.size(), to);
        }
    };
    change(R"("builtin":"1x12-closed")", R"("builtin":"9x99-closed")");

    SECTION("known by its hash under another name") {
        const auto read = io::readNative(archiveOf(entries));
        REQUIRE(read.has_value());
        CHECK(read->warnings.empty());
        CHECK(read->song == song);
    }
    SECTION("not known at all") {
        // The cabinet of another version: its own hash.
        const std::string hash = core::hexOf(core::sha256(std::vector<std::uint8_t>{1, 2, 3}));
        change(core::hexOf(core::builtinCabinetAsset(0)->hash()), hash);
        const auto read = io::readNative(archiveOf(entries));
        REQUIRE(read.has_value());
        REQUIRE(read->warnings.size() == 2);
        CHECK(toString(read->warnings.front()).find("9x99-closed is not in this version") !=
              std::string::npos);
        const core::AssetRef& file = blockOf(read->song, 0).files.at(0);
        CHECK(file->missing());
        CHECK(core::hexOf(file->hash()) == hash);
        CHECK(file->about() == core::builtinCabinetAsset(0)->about());
        CHECK_FALSE(blockOf(read->song, 0).effect.bypassed);
        // Saved and read again, the same song.
        const auto again = io::readNative(io::encodeNative(read->song));
        REQUIRE(again.has_value());
        CHECK(again->song == read->song);
    }
}

TEST_CASE("native assets: a capture that comes with the program is named, not carried",
          "[io][native][asset][builtin]") {
    core::setBuiltinCaptureFolder(GHOSTNOTE_CAPTURE_DIR);
    const auto capture = core::builtinCaptureAsset(0);
    REQUIRE_FALSE(capture->missing());
    core::Song song = songWith(core::builtinCabinetAsset(0), core::builtinCabinetAsset(1));
    Rig rig = song.track(0).rigs().front();
    rig.blocks[1] = RigBlock{.id = 2, .effect = Effect::of(EffectKind::Capture)};
    rig.blocks[1].files = {capture};
    song.setRigs(0, {rig});
    const std::vector<std::uint8_t> bytes = io::encodeNative(song);
    REQUIRE(entriesOf(bytes).size() == 2); // no 300 kB capture in it
    CHECK(entriesOf(bytes)[1].content.find(std::format(
              R"("builtin":"{}")", core::builtinCaptures()[0].name)) != std::string::npos);
    auto read = io::readNative(bytes);
    REQUIRE(read.has_value());
    CHECK(read->warnings.empty());
    CHECK(read->song == song);

    // Without its file the song keeps it by its name, saved again too, and
    // plays it once the file is back.
    core::setBuiltinCaptureFolder({});
    rig.blocks[1].files = {missed(capture)};
    song.setRigs(0, {rig});
    CHECK(entriesOf(io::encodeNative(song))[1].content == entriesOf(bytes)[1].content);
    core::setBuiltinCaptureFolder(GHOSTNOTE_CAPTURE_DIR);
    read = io::readNative(io::encodeNative(song));
    REQUIRE(read.has_value());
    CHECK_FALSE(blockOf(read->song, 1).files[0]->missing());
    core::setBuiltinCaptureFolder({});
}

TEST_CASE("native assets: a built-in capture without its file is told and kept",
          "[io][native][asset][builtin]") {
    core::setBuiltinCaptureFolder({});
    const auto capture = core::builtinCaptureAsset(1);
    REQUIRE(capture->missing());
    core::Song song = songWith(core::builtinCabinetAsset(0), core::builtinCabinetAsset(1));
    Rig rig = song.track(0).rigs().front();
    rig.blocks[1] = RigBlock{.id = 2, .effect = Effect::of(EffectKind::Capture)};
    rig.blocks[1].files = {capture};
    song.setRigs(0, {rig});
    const auto read = io::readNative(io::encodeNative(song));
    REQUIRE(read.has_value());
    REQUIRE_FALSE(read->warnings.empty());
    CHECK(toString(read->warnings.front()).find("could not be read (missing)") !=
          std::string::npos);
    CHECK(read->song == song);
}

TEST_CASE("rig file: a missing file travels by its name", "[io][native][asset]") {
    const auto first = response("RIFF first response", "Close");
    const auto second = response("RIFF second response", "Far");
    const Rig rig = songWith(missed(first), second).track(0).rigs().front();
    const std::vector<std::uint8_t> bytes = io::encodeRigFile(rig);
    CHECK(entriesOf(bytes).size() == 3);
    const auto read = io::readRigFile(bytes);
    REQUIRE(read.has_value());
    CHECK(read->rig == rig);
    CHECK(read->warnings.size() == 2);
    CHECK_FALSE(read->leftOut);
    CHECK(entriesOf(io::encodeRigFile(read->rig)) == entriesOf(bytes));
}
