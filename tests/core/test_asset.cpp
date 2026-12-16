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

TEST_CASE("Asset: a file without its bytes keeps what is known of it", "[core][asset]") {
    const auto whole = response("RIFF....WAVE");
    const auto missing = Asset::withoutBytes(whole->hash(), whole->about());
    CHECK(missing->missing());
    CHECK_FALSE(whole->missing());
    CHECK(missing->bytes().empty());
    CHECK(missing->hash() == whole->hash());
    CHECK(missing->about() == whole->about());
    CHECK(missing->entryName() == whole->entryName());
    // A file found is a change; the same one missing twice is not.
    CHECK_FALSE(*missing == *whole);
    CHECK(*missing == *Asset::withoutBytes(whole->hash(), whole->about()));
    CHECK(missing->withAbout(whole->about())->missing());
    // An empty file is a file.
    CHECK_FALSE(Asset::make({}, whole->about())->missing());

    AssetAbout about = whole->about();
    about.extension = "../x";
    CHECK_THROWS_AS(Asset::withoutBytes(whole->hash(), about), std::invalid_argument);
}

TEST_CASE("Asset: bytes checked against a hash", "[core][asset]") {
    const auto whole = response("RIFF....WAVE");
    const auto same = Asset::ofHash(whole->hash(), bytesOf("RIFF....WAVE"), whole->about());
    REQUIRE(same != nullptr);
    CHECK(*same == *whole);
    CHECK(Asset::ofHash(whole->hash(), bytesOf("RIFF....WAVF"), whole->about()) == nullptr);
    CHECK_THROWS_AS(
        Asset::ofHash(whole->hash(), std::vector<std::uint8_t>(kMaxAssetBytes + 1), whole->about()),
        std::invalid_argument);
}

TEST_CASE("Asset: a text too long is cut between characters", "[core][asset]") {
    const std::string fits(kMaxAssetText, 'a');
    CHECK(assetText(fits) == fits);
    CHECK(assetText(fits + "b") == fits);
    // The limit falls inside a character of two bytes: it goes whole.
    const std::string split = std::string(kMaxAssetText - 1, 'a') + "\xC3\xA9";
    CHECK(assetText(split) == std::string(kMaxAssetText - 1, 'a'));
}

namespace {

std::shared_ptr<const Asset> missed(const std::shared_ptr<const Asset>& file) {
    return Asset::withoutBytes(file->hash(), file->about());
}

// Two guitars. The first has two rigs of one cabinet: the first plays `a` and
// `b`, the second `b`. The second guitar has one of `a`.
Song songWithFiles(const std::shared_ptr<const Asset>& a, const std::shared_ptr<const Asset>& b) {
    Song song = songWithCabinet();
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    Rig rig = song.track(0).rigs().front();
    rig.blocks[0].files = {a, b};
    Rig second = rig;
    second.id = 2;
    second.blocks[0].files = {b};
    Rig third = rig;
    third.blocks[0].files = {a};
    song.setRigs(0, {rig, second});
    song.setRigs(1, {third});
    return song;
}

const RigBlock& blockAt(const Song& song, std::size_t track, std::size_t rig) {
    return song.track(track).rigs().at(rig).blocks.front();
}

} // namespace

TEST_CASE("Rig: a block plays the files that are here", "[core][asset][rig]") {
    const auto a = response("a", "Close");
    const auto b = response("b", "Far");
    RigBlock block{.id = 1, .effect = Effect::of(EffectKind::Cabinet)};
    CHECK_FALSE(playsAFile(block));
    block.files = {missed(a), b};
    CHECK(playsAFile(block));
    REQUIRE(playedFiles(block).size() == 1);
    CHECK(playedFiles(block)[0].get() == b.get());
    block.files = {missed(a), missed(b)};
    CHECK_FALSE(playsAFile(block));
    CHECK(playedFiles(block).empty());
    // It is a block as any other: nothing to repair.
    Rig rig{.id = 1, .name = "Clean"};
    rig.blocks = {block};
    rig.nextBlock = 2;
    CHECK_NOTHROW(checkRig(rig));
}

TEST_CASE("Rig: a missing file stays through every edit of its rig", "[core][asset][rig]") {
    const auto a = missed(response("a", "Close"));
    const auto b = missed(response("b", "Far"));
    Document doc(songWithFiles(a, b));
    const Song before = doc.song();

    doc.execute(copyRig(doc.song(), 0, 1, "Copy"));
    doc.execute(bypassRigBlock(doc.song(), 0, 1, 1, true));
    doc.execute(bypassRigBlock(doc.song(), 0, 1, 1, false));
    doc.execute(renameRig(doc.song(), 0, 2, "Other"));
    doc.execute(loadRig(doc.song(), 1, doc.song().track(0).rigs().front()));
    doc.execute(replaceRig(doc.song(), 1, 1, doc.song().track(0).rigs().front()));
    CHECK(missingFiles(doc.song()).size() == 2 + 2 + 1 + 2 + 2);
    CHECK_FALSE(blockAt(doc.song(), 0, 0).effect.bypassed);
    CHECK(blockAt(doc.song(), 1, 0).files[1]->about().name == "Far");

    while (doc.canUndo()) {
        doc.undo();
    }
    CHECK(doc.song() == before);
    while (doc.canRedo()) {
        doc.redo();
    }
    CHECK(missingFiles(doc.song()).size() == 9);
}

TEST_CASE("Rig: the places whose file is missing, in order", "[core][asset][rig]") {
    const auto a = response("a", "Close");
    const auto b = response("b", "Far");
    const std::vector<MissingFile> missing = missingFiles(songWithFiles(a, missed(b)));
    REQUIRE(missing.size() == 2);
    CHECK(missing[0].track == 0);
    CHECK(missing[0].rig == 1);
    CHECK(missing[0].block == 1);
    CHECK(missing[0].slot == 1);
    CHECK(missing[0].file->about().name == "Far");
    CHECK(missing[1].rig == 2);
    CHECK(missing[1].slot == 0);
    CHECK(missingFiles(songWithFiles(a, b)).empty());
}

TEST_CASE("Rig: a file found goes into every block that misses it, in one step",
          "[core][asset][rig]") {
    const auto a = response("a", "Close");
    const auto b = response("b", "Far");
    Document doc(songWithFiles(missed(a), missed(b)));
    const Song before = doc.song();

    // Found under another name, by nobody: the song's own words stay.
    const auto found = Asset::make(bytesOf("a"), {.kind = AssetKind::Capture,
                                                  .extension = "bin",
                                                  .name = "download (1)",
                                                  .author = {},
                                                  .licence = {}});
    doc.execute(findRigFile(doc.song(), *found));
    CHECK(doc.undoName() == "Find file");
    CHECK(*blockAt(doc.song(), 0, 0).files[0] == *a);
    CHECK(*blockAt(doc.song(), 1, 0).files[0] == *a);
    CHECK(blockAt(doc.song(), 0, 0).files[0]->bytes().data() == found->bytes().data());
    CHECK(blockAt(doc.song(), 0, 0).files[1]->missing());
    CHECK(missingFiles(doc.song()).size() == 2);

    // Nobody misses it now, and nobody misses another file: nothing to do.
    CHECK(findRigFile(doc.song(), *found) == nullptr);
    CHECK(findRigFile(doc.song(), *response("c")) == nullptr);
    CHECK_THROWS_AS(findRigFile(doc.song(), *missed(a)), std::invalid_argument);

    doc.undo();
    CHECK_FALSE(doc.canUndo());
    CHECK(doc.song() == before);
    doc.redo();
    CHECK(*blockAt(doc.song(), 1, 0).files[0] == *a);
}

TEST_CASE("Rig: what the song does not say of a missing file, the one found says",
          "[core][asset][rig]") {
    const auto a = response("a", "Close");
    AssetAbout bare = a->about();
    bare.name.clear();
    bare.author.clear();
    bare.licence = "CC-BY-4.0";
    Document doc(songWithFiles(Asset::withoutBytes(a->hash(), bare), response("b")));
    doc.execute(findRigFile(doc.song(), *a));
    const AssetAbout& about = blockAt(doc.song(), 0, 0).files[0]->about();
    CHECK(about.name == "Close");
    CHECK(about.author == "Someone");
    CHECK(about.licence == "CC-BY-4.0");
}

TEST_CASE("Rig: a file given to one block reaches the others that miss it", "[core][asset][rig]") {
    const auto a = response("a", "Close");
    const auto b = response("b", "Far");
    Document doc(songWithFiles(missed(a), missed(b)));
    const Song before = doc.song();

    SECTION("the same file") {
        doc.execute(setRigBlockFile(doc.song(), 0, 1, 1, 1, response("b", "far-mic")));
        CHECK(*blockAt(doc.song(), 0, 0).files[1] == *b);
        CHECK(*blockAt(doc.song(), 0, 1).files[0] == *b);
    }
    SECTION("another file, on purpose") {
        const auto other = response("other", "Other");
        doc.execute(setRigBlockFile(doc.song(), 0, 1, 1, 1, other));
        CHECK(blockAt(doc.song(), 0, 0).files[1].get() == other.get());
        CHECK(blockAt(doc.song(), 0, 1).files[0]->missing());
    }
    SECTION("a rig loaded with it") {
        Rig loaded = doc.song().track(1).rigs().front();
        loaded.blocks[0].files = {a, missed(b)};
        doc.execute(loadRig(doc.song(), 1, loaded));
        CHECK(*blockAt(doc.song(), 0, 0).files[0] == *a);
        CHECK(*blockAt(doc.song(), 1, 0).files[0] == *a);
        CHECK(blockAt(doc.song(), 1, 1).files[1]->missing());
    }
    SECTION("a rig put in place of another with it") {
        Rig with = doc.song().track(1).rigs().front();
        with.blocks[0].files = {a};
        doc.execute(replaceRig(doc.song(), 1, 1, with));
        CHECK(*blockAt(doc.song(), 0, 0).files[0] == *a);
        CHECK(*blockAt(doc.song(), 1, 0).files[0] == *a);
    }
    doc.undo();
    CHECK_FALSE(doc.canUndo());
    CHECK(doc.song() == before);
}

TEST_CASE("Rig: a missing file that comes in takes the bytes the song has", "[core][asset][rig]") {
    const auto a = response("a", "Close");
    const auto b = response("b", "Far");
    Document doc(songWithFiles(a, b));
    Rig coming = doc.song().track(1).rigs().front();
    coming.blocks[0].files = {missed(b)};
    doc.execute(loadRig(doc.song(), 1, coming));
    CHECK(*blockAt(doc.song(), 1, 1).files[0] == *b);
    // The rig it is already, but for a file the song has: no change.
    coming.blocks[0].files = {missed(a)};
    CHECK(replaceRig(doc.song(), 1, 1, coming) == nullptr);
}

TEST_CASE("Rig: a block added with its file, and a file's words edited, are one step each",
          "[core][asset][rig]") {
    Document doc(songWithCabinet());
    const auto capture = Asset::make(bytesOf("amp"), {.kind = AssetKind::Capture,
                                                      .extension = "nam",
                                                      .name = "Plexi",
                                                      .author = {},
                                                      .licence = {}});
    const auto room = response("room");

    // A capture comes with its block, in one step; a file the kind does not
    // play is refused.
    CHECK_THROWS_AS(addRigBlock(doc.song(), 0, 1, EffectKind::Capture, std::nullopt, room),
                    std::invalid_argument);
    CHECK_THROWS_AS(addRigBlock(doc.song(), 0, 1, EffectKind::Compressor, std::nullopt, room),
                    std::invalid_argument);
    doc.execute(addRigBlock(doc.song(), 0, 1, EffectKind::Capture, std::nullopt, capture));
    CHECK(doc.undoName() == "Add block");
    const Rig& rig = doc.song().track(0).rigs().front();
    REQUIRE(rig.blocks.size() == 2);
    REQUIRE(rig.blocks.back().files.size() == 1);
    CHECK(rig.blocks.back().files.front()->about().name == "Plexi");
    doc.undo();
    CHECK(doc.song().track(0).rigs().front().blocks.size() == 1);

    // Its words, one step each, the file's own place alone.
    doc.execute(setRigBlockFile(doc.song(), 0, 1, 1, 0, room));
    AssetAbout about = blockAt(doc.song(), 0, 0).files[0]->about();
    about.name = "Garage";
    doc.execute(describeRigBlockFile(doc.song(), 0, 1, 1, 0, about));
    CHECK(doc.undoName() == "Name file");
    about.author = "Me";
    doc.execute(describeRigBlockFile(doc.song(), 0, 1, 1, 0, about));
    CHECK(doc.undoName() == "Credit file");
    about.licence = "CC0-1.0 ";
    about.author = "Me too";
    doc.execute(describeRigBlockFile(doc.song(), 0, 1, 1, 0, about));
    CHECK(doc.undoName() == "Describe file");
    CHECK(describeRigBlockFile(doc.song(), 0, 1, 1, 0, about) == nullptr);
    about.licence = "MIT";
    doc.execute(describeRigBlockFile(doc.song(), 0, 1, 1, 0, about));
    CHECK(doc.undoName() == "Set file licence");
    const AssetRef& file = blockAt(doc.song(), 0, 0).files[0];
    CHECK(file->about().name == "Garage");
    CHECK(file->hash() == room->hash());
    CHECK(file->bytes().data() == room->bytes().data());

    // Not its kind, its type or a slot it does not have; a text too long.
    about.extension = "flac";
    CHECK_THROWS_AS(describeRigBlockFile(doc.song(), 0, 1, 1, 0, about), std::invalid_argument);
    about.extension = "wav";
    CHECK_THROWS_AS(describeRigBlockFile(doc.song(), 0, 1, 1, 1, about), std::invalid_argument);
    about.name = std::string(kMaxAssetText + 1, 'x');
    CHECK_THROWS_AS(describeRigBlockFile(doc.song(), 0, 1, 1, 0, about), std::invalid_argument);
}
