// SPDX-License-Identifier: AGPL-3.0-or-later
// Rigs in song.json (ADR-0410): written only when a track has some, blocks as
// effects are with their identifiers, the cables written and their places on
// the board, read back as they were; a block of a kind this Ghostnote does
// not know left out with a warning and the cables through it joined.
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace core = ghostnote::core;
using core::Effect;
using core::EffectKind;
using core::Rig;
using core::RigBlock;
using core::RigCable;
using ghostnote::io::readSongJson;
using ghostnote::io::songFromJson;
using ghostnote::io::songToJson;

namespace {

core::Song oneTrack() {
    core::Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    song.appendMeasures(1);
    return song;
}

// A song.json of one guitar and one measure whose track holds `track`
// besides, as written by hand.
std::string withRigs(std::string_view track) {
    std::string json = songToJson(oneTrack());
    const std::string staves = R"("staves":)";
    json.insert(json.find(staves), std::string(track));
    return json;
}

} // namespace

TEST_CASE("native rigs: a track's rigs survive a round trip", "[io][native][rig]") {
    core::Song song = oneTrack();
    Effect quiet = Effect::of(EffectKind::Utility);
    quiet.values[core::UtilityParameter::kGain] = -6.0;
    quiet.bypassed = true;
    Rig clean{.id = 1, .name = "Clean"};
    clean.blocks = {
        RigBlock{.id = 1, .effect = quiet},
        RigBlock{
            .id = 3, .effect = Effect::of(EffectKind::Compressor), .from = {RigCable::ofInput()}},
        RigBlock{.id = 4,
                 .effect = Effect::of(EffectKind::Equalizer),
                 .from = {RigCable::ofBlock(1), RigCable::ofBlock(3)},
                 .at = core::BoardCell{.x = 2, .y = -1}},
    };
    // Block 2 was removed: its identifier is not given again.
    clean.nextBlock = 6;
    const Rig empty{.id = 2, .name = "Empty"};
    song.setRigs(0, {clean, empty});

    const std::string json = songToJson(song);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);
    CHECK(
        json.find(
            R"("rigs":[{"id":1,"name":"Clean","blocks":[{"id":1,"kind":"utility","bypassed":true,"gain":-6},{"id":3,"kind":"compressor","from":["input"]},{"id":4,"kind":"eq","from":[1,3],"at":[2,-1]}],"nextId":6},{"id":2,"name":"Empty"}])") !=
        std::string::npos);
    // The rig runs before the chain: it is written before it.
    CHECK(json.find(R"("rigs":)") < json.find(R"("staves":)"));
}

TEST_CASE("native rigs: a rig's trim is written only when it is not 0", "[io][native][rig]") {
    core::Song song = oneTrack();
    Rig loud{.id = 1, .name = "Loud"};
    loud.trim = -7.5;
    const Rig plain{.id = 2, .name = "Plain"};
    song.setRigs(0, {loud, plain});
    const std::string json = songToJson(song);
    CHECK(json.find(R"({"id":1,"name":"Loud","trim":-7.5},{"id":2,"name":"Plain"})") !=
          std::string::npos);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);
    CHECK(loaded->track(0).rigs()[0].trim == -7.5);
    const auto failure = songFromJson(withRigs(R"("rigs":[{"id":1,"name":"A","trim":30}],)"));
    REQUIRE_FALSE(failure.has_value());
    CHECK(failure.error().message == "tracks[0].rigs[0].trim: 30 is outside -24..24");
}

TEST_CASE("native rigs: an amp keeps the circuit it is shown as", "[io][native][rig]") {
    core::Song song = oneTrack();
    Rig rig{.id = 1, .name = "Amp"};
    rig.blocks = {RigBlock{.id = 1, .effect = Effect::of(EffectKind::Amp), .circuit = 2}};
    rig.nextBlock = 2;
    song.setRigs(0, {rig});
    const std::string json = songToJson(song);
    CHECK(json.find(R"("circuit":"roar")") != std::string::npos);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);

    // Not written, or not known here: the nearest to its values.
    for (const char* circuit : {"", R"(,"circuit":"tweed")"}) {
        const auto other =
            songFromJson(withRigs(std::string(R"("rigs":[{"id":1,"name":"A","blocks":[{"id":1,)") +
                                  R"("kind":"amp")" + circuit + "}]}],"));
        REQUIRE(other.has_value());
        CHECK(other->track(0).rigs()[0].blocks[0].circuit == 1);
    }
}

TEST_CASE("native rigs: a song without rigs saves the same bytes", "[io][native][rig]") {
    core::Song song = oneTrack();
    // Rigs set and taken away again are none.
    song.setRigs(0, {Rig{.id = 1, .name = "Clean"}});
    song.setRigs(0, {});
    const std::string json = songToJson(song);
    CHECK(json.find("rigs") == std::string::npos);
    CHECK(json.find("nextId") == std::string::npos);
    CHECK(json == songToJson(oneTrack()));
    // As main wrote it before rigs came: the track's keys in their order.
    CHECK(json.find(R"("instrument":{)") != std::string::npos);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(loaded->track(0).rigs().empty());
}

TEST_CASE("native rigs: a block this Ghostnote does not know is left out, its cables joined",
          "[io][native][rig]") {
    // Block 2 (a wah from a newer Ghostnote) feeds block 3 beside block 1.
    const auto read = readSongJson(withRigs(
        R"("rigs":[{"id":1,"name":"Lead","blocks":[{"id":1,"kind":"utility"},{"id":2,"kind":"wobble","from":["input"],"gain":30},{"id":3,"kind":"eq","from":[1,2],"asset":"ab"}]}],)"));
    REQUIRE(read.has_value());
    const std::vector<Rig>& rigs = read->song.track(0).rigs();
    REQUIRE(rigs.size() == 1);
    REQUIRE(rigs[0].blocks.size() == 2);
    CHECK(rigs[0].blocks[0].id == 1);
    CHECK(rigs[0].blocks[1].id == 3);
    CHECK(rigs[0].blocks[1].from == std::vector{RigCable::ofBlock(1), RigCable::ofInput()});
    // Its identifier stays taken.
    CHECK(rigs[0].nextBlock == 4);
    REQUIRE(read->warnings.size() == 2);
    CHECK(toString(read->warnings[0]) == "a block this Ghostnote does not know left out: wobble");
    CHECK(toString(read->warnings[1]) ==
          "a eq parameter this Ghostnote does not know left out: asset");
}

TEST_CASE("native rigs: rigs that do not hold fail where they are", "[io][native][rig]") {
    const auto failure = [](std::string_view track) {
        const auto read = songFromJson(withRigs(track));
        REQUIRE_FALSE(read.has_value());
        return read.error().message;
    };
    CHECK(failure(R"("rigs":[{"name":"A"}],)") == R"(tracks[0].rigs[0]: missing "id")");
    CHECK(failure(R"("rigs":[{"id":1}],)") == R"(tracks[0].rigs[0]: missing "name")");
    CHECK(failure(R"("rigs":[{"id":1,"name":"A","blocks":[{"kind":"utility"}]}],)") ==
          R"(tracks[0].rigs[0].blocks[0]: missing "id")");
    CHECK(
        failure(
            R"("rigs":[{"id":1,"name":"A","blocks":[{"id":1,"kind":"utility","from":[2]},{"id":2,"kind":"utility"}]}],)") ==
        "tracks[0].rigs: a cable into block 1 comes from block 2, which is not before it");
    CHECK(
        failure(
            R"("rigs":[{"id":1,"name":"A","blocks":[{"id":1,"kind":"utility","from":["output"]}]}],)") ==
        R"(tracks[0].rigs[0].blocks[0].from[0]: expected "input", a block or a cable)");
    CHECK(
        failure(R"("rigs":[{"id":1,"name":"A","blocks":[{"id":1,"kind":"utility","at":[1]}]}],)") ==
        "tracks[0].rigs[0].blocks[0].at: expected [x, y]");
    CHECK(failure(
              R"("rigs":[{"id":1,"name":"A","blocks":[{"id":3,"kind":"utility"}],"nextId":2}],)") ==
          "tracks[0].rigs[0].nextId: 2 is outside 4..2147483648");
    CHECK(failure(R"("rigs":[{"id":1,"name":"A"},{"id":1,"name":"B"}],)") ==
          "tracks[0].rigs: two rigs 1 on one track");
}

TEST_CASE("native rigs: a rig edited on the board is read back as it was written",
          "[io][native][rig]") {
    core::Document doc(oneTrack());
    doc.execute(core::addRig(doc.song(), 0, "Board"));
    for (int i = 0; i < 3; ++i) {
        doc.execute(core::addRigBlock(doc.song(), 0, 1, EffectKind::Utility));
    }
    doc.execute(
        core::insertRigBlockOnCable(doc.song(), 0, 1, EffectKind::Reverb, 2, RigCable::ofBlock(1)));
    doc.execute(core::addRigPath(doc.song(), 0, 1, 4, 2));
    doc.execute(core::connectRigBlocks(doc.song(), 0, 1, 6, RigCable::ofBlock(1)));
    doc.execute(core::placeRigBlock(doc.song(), 0, 1, 3, core::BoardCell{.x = 4, .y = -2}));

    const std::string json = songToJson(doc.song());
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == doc.song());
    CHECK(core::rigPaths(loaded->track(0).rigs().front()) == 3);
    CHECK(songToJson(*loaded) == json);
}

TEST_CASE("native rigs: a replaced and reordered rig keeps its changes through a round trip",
          "[io][native][rig]") {
    core::Song song = oneTrack();
    song.setRigs(0, {Rig{.id = 1, .name = "Clean"}, Rig{.id = 2, .name = "Other"}});
    song.setRigChanges(0, {core::RigChange{.measure = 0, .offset = {}, .rig = 2}});
    core::Document doc(std::move(song));
    core::Rig lead = core::builtinRigs()[*core::findBuiltinRig("lead")].rig;
    doc.execute(core::replaceRig(doc.song(), 0, 2, lead));
    const std::vector<core::RigId> order = {2, 1};
    doc.execute(core::reorderRigs(doc.song(), 0, order));
    const auto loaded = songFromJson(songToJson(doc.song()));
    REQUIRE(loaded.has_value());
    CHECK(*loaded == doc.song());
    CHECK(loaded->track(0).rigs()[0].id == 2);
    CHECK(loaded->track(0).rigs()[0].name == "Lead");
    CHECK(loaded->track(0).rigChanges().front().rig == 2);
}
