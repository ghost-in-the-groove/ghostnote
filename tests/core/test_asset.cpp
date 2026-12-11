// SPDX-License-Identifier: AGPL-3.0-or-later
// Files a rig carries (ADR-0410, ADR-0414): SHA-256 against its standard
// vectors, assets, and the files of a rig's blocks.
#include <ghostnote/core/asset.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {

using namespace ghostnote::core;

std::vector<std::uint8_t> bytesOf(std::string_view text) {
    return {text.begin(), text.end()};
}

std::string hashOf(std::string_view text) {
    return hexOf(sha256(bytesOf(text)));
}

std::shared_ptr<const Asset> response(std::string_view bytes, std::string name = "Room") {
    return Asset::make(bytesOf(bytes), {.kind = AssetKind::ImpulseResponse,
                                        .extension = "wav",
                                        .name = std::move(name),
                                        .author = "Someone",
                                        .licence = "CC0-1.0"});
}

Song songWithCabinet() {
    Song song;
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    song.appendMeasures(1);
    Rig rig{.id = 1, .name = "Clean"};
    rig.blocks.push_back(RigBlock{.id = 1, .effect = Effect::of(EffectKind::Cabinet)});
    rig.nextBlock = 2;
    song.setRigs(0, {rig});
    return song;
}

} // namespace

TEST_CASE("SHA-256: the standard vectors", "[core][asset]") {
    // FIPS 180-4's examples and the usual long ones (NIST's test vectors).
    CHECK(hashOf("") == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    CHECK(hashOf("abc") == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
    CHECK(hashOf("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") ==
          "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1");
    CHECK(hashOf("abcdefghbcdefghicdefghijdefghijkefghijklfghijklmghijklmnhijklmnoijklmnopjklmnopq"
                 "klmnopqrlmnopqrsmnopqrstnopqrstu") ==
          "cf5b16a778af8380036ce59e7b0492370b249b11e8f07a51afac45037afee9d1");
    CHECK(hexOf(sha256(std::vector<std::uint8_t>(1'000'000, 'a'))) ==
          "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0");
    // Lengths around the padding's edges: 55, 56 and 64 bytes.
    CHECK(hashOf(std::string(55, 'a')) ==
          "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318");
    CHECK(hashOf(std::string(56, 'a')) ==
          "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a");
    CHECK(hashOf(std::string(64, 'a')) ==
          "ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb");
}

TEST_CASE("SHA-256: hexadecimal there and back", "[core][asset]") {
    const Sha256 digest = sha256(bytesOf("abc"));
    CHECK(sha256OfHex(hexOf(digest)) == digest);
    CHECK(sha256OfHex("BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD") ==
          digest);
    CHECK_FALSE(sha256OfHex("ba78").has_value());
    CHECK_FALSE(sha256OfHex(std::string(63, '0') + "g").has_value());
}

TEST_CASE("Asset: immutable bytes known by their hash", "[core][asset]") {
    const auto asset = response("RIFF....WAVE");
    CHECK(asset->hash() == sha256(bytesOf("RIFF....WAVE")));
    CHECK(asset->entryName() == "assets/" + hashOf("RIFF....WAVE") + ".wav");
    CHECK(asset->bytes().size() == 12);

    // What it says changes in a copy that shares the bytes.
    AssetAbout about = asset->about();
    about.name = "Hall";
    const auto renamed = asset->withAbout(about);
    CHECK(renamed->bytes().data() == asset->bytes().data());
    CHECK(renamed->hash() == asset->hash());
    CHECK_FALSE(*renamed == *asset);
    CHECK(AssetRef(asset) == AssetRef(response("RIFF....WAVE")));
    CHECK_FALSE(AssetRef(asset) == AssetRef(renamed));
    CHECK_FALSE(AssetRef(asset) == AssetRef());

    CHECK_THROWS_AS(Asset::make(std::vector<std::uint8_t>(kMaxAssetBytes + 1), asset->about()),
                    std::invalid_argument);
    CHECK_NOTHROW(Asset::make(std::vector<std::uint8_t>(kMaxAssetBytes), asset->about()));
    for (const std::string_view extension : {"", "WAV", ".wav", "toolongext", "w v"}) {
        about = asset->about();
        about.extension = extension;
        CHECK_THROWS_AS(Asset::make({}, about), std::invalid_argument);
    }
    about = asset->about();
    about.licence = std::string(kMaxAssetText + 1, 'x');
    CHECK_THROWS_AS(Asset::make({}, about), std::invalid_argument);
}

TEST_CASE("Rig: a cabinet plays up to two impulse responses, sitting only in a rig",
          "[core][asset][rig]") {
    CHECK(onlyInRig(EffectKind::Cabinet));
    CHECK_FALSE(onlyInRig(EffectKind::Utility));
    CHECK(blockFiles(EffectKind::Cabinet).most == 2);
    CHECK(blockFiles(EffectKind::Cabinet).kind == AssetKind::ImpulseResponse);
    CHECK(blockFiles(EffectKind::Compressor).most == 0);

    Song song = songWithCabinet();
    CHECK_THROWS_AS(song.setEffects(ChainPlace::ofTrack(0), {Effect::of(EffectKind::Cabinet)}),
                    std::invalid_argument);
    CHECK_THROWS_AS(addEffect(song, ChainPlace::ofTrack(0), EffectKind::Cabinet),
                    std::invalid_argument);

    Rig rig = song.track(0).rigs().front();
    rig.blocks[0].files = {response("a"), response("b"), response("c")};
    CHECK_THROWS_AS(checkRig(rig), std::invalid_argument);
    rig.blocks[0].files = {AssetRef()};
    CHECK_THROWS_AS(checkRig(rig), std::invalid_argument);
    AssetAbout capture = response("a")->about();
    capture.kind = AssetKind::Capture;
    capture.extension = "nam";
    rig.blocks[0].files = {Asset::make(bytesOf("{}"), capture)};
    CHECK_THROWS_AS(checkRig(rig), std::invalid_argument);
    rig.blocks[0].effect = Effect::of(EffectKind::Compressor);
    rig.blocks[0].files = {response("a")};
    CHECK_THROWS_AS(checkRig(rig), std::invalid_argument);
}

TEST_CASE("Rig: a block's files set, replaced and taken away, one undo step each",
          "[core][asset][rig]") {
    Document doc(songWithCabinet());
    const auto first = response("first");
    const auto second = response("second", "Close");

    doc.execute(setRigBlockFile(doc.song(), 0, 1, 1, 0, first));
    doc.execute(setRigBlockFile(doc.song(), 0, 1, 1, 1, second));
    const RigBlock& block = doc.song().track(0).rigs().front().blocks.front();
    REQUIRE(block.files.size() == 2);
    CHECK(block.files[0].get() == first.get());
    CHECK(block.files[1].get() == second.get());

    // The same file again changes nothing; a third slot is not there.
    CHECK(setRigBlockFile(doc.song(), 0, 1, 1, 0, response("first")) == nullptr);
    CHECK_THROWS_AS(setRigBlockFile(doc.song(), 0, 1, 1, 2, first), std::invalid_argument);
    CHECK_THROWS_AS(setRigBlockFile(doc.song(), 0, 1, 1, 3, nullptr), std::invalid_argument);

    // A copy of the song shares the bytes.
    const Song copy = doc.song();
    CHECK(copy.track(0).rigs().front().blocks.front().files[0].get() == first.get());

    doc.execute(setRigBlockFile(doc.song(), 0, 1, 1, 0, nullptr));
    const RigBlock& after = doc.song().track(0).rigs().front().blocks.front();
    REQUIRE(after.files.size() == 1);
    CHECK(after.files[0].get() == second.get());
    CHECK(doc.undoName() == "Remove block file");

    doc.undo();
    doc.undo();
    doc.undo();
    CHECK(doc.song().track(0).rigs().front().blocks.front().files.empty());
}

TEST_CASE("Rig: a rig loaded takes a new identifier and keeps its blocks and files",
          "[core][asset][rig]") {
    Document doc(songWithCabinet());
    Rig loaded = doc.song().track(0).rigs().front();
    loaded.name = "From a file";
    loaded.blocks[0].files = {response("ir")};
    doc.execute(loadRig(doc.song(), 0, loaded));
    const std::vector<Rig>& rigs = doc.song().track(0).rigs();
    REQUIRE(rigs.size() == 2);
    CHECK(rigs[1].id == 2);
    CHECK(rigs[1].name == "From a file");
    CHECK(rigs[1].blocks == loaded.blocks);
    CHECK(doc.undoName() == "Load rig");
}
