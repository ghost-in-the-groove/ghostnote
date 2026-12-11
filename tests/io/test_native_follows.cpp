// SPDX-License-Identifier: AGPL-3.0-or-later
// The parameters of a rig's blocks that follow a score lane (ADR-0427) in
// song.json: written by name beside the block, read back as they were; a
// parameter or a lane this Ghostnote does not know left out with a warning.
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>

namespace core = ghostnote::core;
using core::Effect;
using core::EffectKind;
using core::LaneSource;
using core::RigBlock;
using ghostnote::io::readSongJson;
using ghostnote::io::songFromJson;
using ghostnote::io::songToJson;

namespace {

core::Song withFollowingRig() {
    core::Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    song.appendMeasures(1);
    core::Rig rig{.id = 1, .name = "Tight"};
    rig.blocks = {
        RigBlock{
            .id = 1,
            .effect = Effect::of(EffectKind::Gate),
            .follows = {{.parameter = core::GateParameter::kRelease, .source = LaneSource::Notes}}},
        RigBlock{.id = 2, .effect = Effect::of(EffectKind::Utility)},
    };
    rig.nextBlock = 3;
    song.setRigs(0, {rig});
    return song;
}

} // namespace

TEST_CASE("native follows: a block's lanes survive a round trip", "[io][native][rig][gate]") {
    const core::Song song = withFollowingRig();
    const std::string json = songToJson(song);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);
    CHECK(
        json.find(R"({"id":1,"kind":"gate","follows":[{"parameter":"release","lane":"notes"}]})") !=
        std::string::npos);
    // A block that follows nothing writes nothing more.
    CHECK(json.find(R"({"id":2,"kind":"utility"})") != std::string::npos);
}

TEST_CASE("native follows: a lane or a parameter this Ghostnote does not know is left out",
          "[io][native][rig][gate]") {
    std::string json = songToJson(withFollowingRig());
    const std::string known = R"({"parameter":"release","lane":"notes"})";
    const std::size_t at = json.find(known);
    REQUIRE(at != std::string::npos);
    json.replace(
        at, known.size(),
        R"({"parameter":"release","lane":"hair"},{"parameter":"warmth","lane":"notes"},{"parameter":"hold","lane":"notes"})");
    const auto result = readSongJson(json);
    REQUIRE(result.has_value());
    CHECK(result->warnings.size() == 2);
    const core::Rig& rig = result->song.track(0).rigs().front();
    REQUIRE(rig.blocks[0].follows.size() == 1);
    CHECK(rig.blocks[0].follows[0].parameter == core::GateParameter::kHold);
}
