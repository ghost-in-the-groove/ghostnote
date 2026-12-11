// SPDX-License-Identifier: AGPL-3.0-or-later
// Macros, snapshots and block lanes in song.json (ADR-0410, section 2;
// ADR-0434): only the slots in use, each as the rig holds it, read back as it
// was; a rig file holds the rig's macros and snapshots but no lane, whose
// measures are a song's.
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace core = ghostnote::core;
using core::Rig;
using ghostnote::io::songFromJson;
using ghostnote::io::songToJson;

namespace {

constexpr std::size_t kGain = core::UtilityParameter::kGain;

core::Song withMotion() {
    core::Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    song.appendMeasures(4);
    Rig rig{.id = 1, .name = "Lead"};
    for (core::RigBlockId id = 1; id <= 3; ++id) {
        core::RigBlock block;
        block.id = id;
        block.effect =
            core::Effect::of(id == 3 ? core::EffectKind::Saturation : core::EffectKind::Utility);
        rig.blocks.push_back(std::move(block));
    }
    rig.nextBlock = 4;
    rig.blocks[1].effect.changes = {{.measure = 1,
                                     .offset = core::Fraction(1, 4),
                                     .parameter = kGain,
                                     .value = -6.0,
                                     .gradual = true},
                                    {.measure = 3, .offset = {}, .parameter = kGain, .value = 0.0}};
    rig.macros = {
        {.slot = 1,
         .name = "Level",
         .value = 0.25,
         .targets = {{.block = 1, .parameter = kGain, .from = -12.0, .to = 6.0}},
         .changes = {{.measure = 2, .offset = {}, .parameter = 0, .value = 0.75, .gradual = true}}},
        {.slot = 4, .name = "Bare"}};
    rig.snapshots = {
        {.slot = 0,
         .name = "Clean",
         .values = {{.block = 3, .parameter = core::SaturationParameter::kStyle, .value = 1.0},
                    {.block = 3, .parameter = core::SaturationParameter::kDrive, .value = 4.5}},
         .macros = {{.macro = 1, .value = 0.5}},
         .switches = {{.block = 3, .bypassed = true}, {.block = 2, .bypassed = false}}},
        {.slot = 6, .name = "Empty"}};
    song.setRigs(0, {std::move(rig)});
    core::RigChange change{.measure = 2, .rig = 1};
    change.snapshot = 6;
    song.setRigChanges(0, {change});
    return song;
}

} // namespace

TEST_CASE("native rig macros: they survive a round trip", "[io][native][rig]") {
    const core::Song song = withMotion();
    const std::string json = songToJson(song);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);
    CHECK(loaded->track(0).rigs()[0].macros[0].changes.size() == 1);
    CHECK(loaded->track(0).rigs()[0].blocks[1].effect.changes.size() == 2);
    // Only the slots in use are written, by their slots.
    CHECK(json.find(R"("macros":[{"slot":1,"name":"Level")") != std::string::npos);
    CHECK(json.find(R"({"slot":4,"name":"Bare","value":)") != std::string::npos);
    CHECK(json.find(R"("snapshots":[{"slot":0,"name":"Clean")") != std::string::npos);
    CHECK(json.find(R"({"slot":6,"name":"Empty"})") != std::string::npos);
    CHECK(json.find(R"("slot":2)") == std::string::npos);
    CHECK(json.find(R"("parameter":"drive","value":4.5)") != std::string::npos);
}

TEST_CASE("native rig macros: a rig with none writes none", "[io][native][rig]") {
    core::Song song = withMotion();
    std::vector<Rig> rigs = song.track(0).rigs();
    rigs[0].macros.clear();
    rigs[0].snapshots.clear();
    song.setRigChanges(0, {});
    song.setRigs(0, std::move(rigs));
    const std::string json = songToJson(song);
    CHECK(json.find("macros") == std::string::npos);
    CHECK(json.find("snapshots") == std::string::npos);
}

TEST_CASE("native rig macros: a macro that breaks a rule is refused", "[io][native][rig]") {
    const std::string json = songToJson(withMotion());
    // A name-less macro, a value above 1, a target past the blocks, a change
    // of a snapshot that is not there.
    std::string bad = json;
    bad.replace(bad.find(R"("value":0.25)"), 12, R"("value":1.25)");
    CHECK_FALSE(songFromJson(bad).has_value());
    bad = json;
    bad.replace(bad.find(R"("snapshot":6)"), 12, R"("snapshot":5)");
    CHECK_FALSE(songFromJson(bad).has_value());
    bad = json;
    bad.replace(bad.find(R"("slot":4)"), 8, R"("slot":9)");
    CHECK_FALSE(songFromJson(bad).has_value());
}

TEST_CASE("native rig macros: a rig file keeps macros and snapshots, not lanes",
          "[io][native][rig]") {
    const core::Song song = withMotion();
    const Rig& rig = song.track(0).rigs()[0];
    const auto bytes = ghostnote::io::encodeRigFile(rig);
    const auto loaded = ghostnote::io::readRigFile(bytes);
    REQUIRE(loaded.has_value());
    CHECK(loaded->rig.macros.size() == 2);
    CHECK(loaded->rig.snapshots == rig.snapshots);
    CHECK(loaded->rig.macros[0].targets == rig.macros[0].targets);
    CHECK(loaded->rig.macros[0].changes.empty());
    CHECK(loaded->rig.blocks[1].effect.changes.empty());
}
