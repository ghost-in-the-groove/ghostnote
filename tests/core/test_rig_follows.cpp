// SPDX-License-Identifier: AGPL-3.0-or-later
// A block's parameter that follows a score lane (ADR-0427) and the gate kind:
// the edit is one undo step, only a parameter that glides may follow, a split
// or a mix cannot, and the gate's parameters and place in the rig.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstddef>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace core = ghostnote::core;
using Catch::Matchers::ContainsSubstring;
using core::Document;
using core::EffectKind;
using core::LaneSource;

namespace {

// A guitar whose first rig holds a utility (block 1), a gate (2) and a split
// (3).
Document guitarWithRig() {
    core::Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    song.appendMeasures(1);
    Document doc(std::move(song));
    doc.execute(core::addRig(doc.song(), 0, "Rig"));
    doc.execute(core::addRigBlock(doc.song(), 0, 1, EffectKind::Utility));
    doc.execute(core::addRigBlock(doc.song(), 0, 1, EffectKind::Gate));
    doc.execute(core::addRigBlock(doc.song(), 0, 1, EffectKind::Split));
    return doc;
}

const core::Rig& rigOf(const Document& doc) {
    return doc.song().track(0).rigs().front();
}

} // namespace

TEST_CASE("gate: a rig-only kind of its own, with the parameters of both modes",
          "[core][rig][gate]") {
    CHECK(core::nameOf(EffectKind::Gate) == "gate");
    CHECK(core::onlyInRig(EffectKind::Gate));
    CHECK(core::changesSound(core::Effect::of(EffectKind::Gate)));
    const auto parameters = core::effectParameters(EffectKind::Gate);
    REQUIRE(parameters.size() == core::GateParameter::kRange + 1);
    CHECK(parameters[core::GateParameter::kMode].choices.size() == 2);
    CHECK(parameters[core::GateParameter::kMode].choices[0] == "notes");
    CHECK(parameters[core::GateParameter::kMode].choices[1] == "level");
    CHECK(parameters[core::GateParameter::kRange].initial == -80.0);
    // A chain of mixing effects does not take it.
    core::Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    CHECK_THROWS_WITH(song.setEffects(core::ChainPlace::ofTrack(0),
                                      std::vector{core::Effect::of(EffectKind::Gate)}),
                      ContainsSubstring("only in a rig"));
}

TEST_CASE("follow: a parameter follows a lane, one undo step", "[core][rig][gate]") {
    Document doc = guitarWithRig();
    // The utility's gain follows the notes.
    auto follow = core::followRigBlockLane(doc.song(), 0, 1, 1, core::UtilityParameter::kGain,
                                           LaneSource::Notes);
    REQUIRE(follow != nullptr);
    CHECK(follow->name() == "Follow lane");
    CHECK(follow->changes().sound);
    doc.execute(std::move(follow));
    REQUIRE(rigOf(doc).blocks[0].follows.size() == 1);
    CHECK(rigOf(doc).blocks[0].follows[0].parameter == core::UtilityParameter::kGain);
    CHECK(rigOf(doc).blocks[0].follows[0].source == LaneSource::Notes);
    // Again: nothing to do. The gate's attack, too.
    CHECK(core::followRigBlockLane(doc.song(), 0, 1, 1, core::UtilityParameter::kGain,
                                   LaneSource::Notes) == nullptr);
    doc.execute(core::followRigBlockLane(doc.song(), 0, 1, 1, core::UtilityParameter::kWidth,
                                         LaneSource::Notes));
    // Kept by parameter.
    CHECK(rigOf(doc).blocks[0].follows[0].parameter == core::UtilityParameter::kGain);
    CHECK(rigOf(doc).blocks[0].follows[1].parameter == core::UtilityParameter::kWidth);
    // Stopped, one at a time.
    auto stop =
        core::followRigBlockLane(doc.song(), 0, 1, 1, core::UtilityParameter::kGain, std::nullopt);
    REQUIRE(stop != nullptr);
    CHECK(stop->name() == "Stop following lane");
    doc.execute(std::move(stop));
    REQUIRE(rigOf(doc).blocks[0].follows.size() == 1);
    CHECK(core::followRigBlockLane(doc.song(), 0, 1, 1, core::UtilityParameter::kGain,
                                   std::nullopt) == nullptr);
    doc.undo();
    CHECK(rigOf(doc).blocks[0].follows.size() == 2);
    doc.undo();
    doc.undo();
    CHECK(rigOf(doc).blocks[0].follows.empty());
    doc.redo();
    CHECK(rigOf(doc).blocks[0].follows.size() == 1);
}

TEST_CASE("follow: only a parameter that glides, never a routing block's", "[core][rig][gate]") {
    const Document doc = guitarWithRig();
    // A choice and a switch change at once, so no lane moves them.
    CHECK_THROWS_WITH(core::followRigBlockLane(doc.song(), 0, 1, 2, core::GateParameter::kMode,
                                               LaneSource::Notes),
                      ContainsSubstring("does not glide"));
    CHECK_THROWS_WITH(core::followRigBlockLane(doc.song(), 0, 1, 1, core::UtilityParameter::kPhase,
                                               LaneSource::Notes),
                      ContainsSubstring("does not glide"));
    CHECK_THROWS_AS(core::followRigBlockLane(doc.song(), 0, 1, 1, 99, LaneSource::Notes),
                    std::out_of_range);
    CHECK_THROWS_AS(core::followRigBlockLane(doc.song(), 0, 1, 9, 0, LaneSource::Notes),
                    std::out_of_range);
    // A split routes the sound and has no lane to move.
    CHECK_THROWS_WITH(core::followRigBlockLane(doc.song(), 0, 1, 3, core::SplitParameter::kBalance,
                                               LaneSource::Notes),
                      ContainsSubstring("routes the sound"));
    // Stopping one that was never started is not an error.
    CHECK(core::followRigBlockLane(doc.song(), 0, 1, 3, core::SplitParameter::kBalance,
                                   std::nullopt) == nullptr);
}

TEST_CASE("follow: checkRig refuses what an edit would", "[core][rig][gate]") {
    core::Rig rig{.id = 1, .name = "Rig"};
    rig.blocks.push_back({.id = 1, .effect = core::Effect::of(EffectKind::Utility)});
    rig.nextBlock = 2;
    rig.blocks[0].follows = {
        {.parameter = core::UtilityParameter::kGain, .source = LaneSource::Notes}};
    CHECK_NOTHROW(core::checkRig(rig));
    rig.blocks[0].follows.push_back({.parameter = core::UtilityParameter::kGain});
    CHECK_THROWS_WITH(core::checkRig(rig), ContainsSubstring("follows two lanes"));
    rig.blocks[0].follows = {{.parameter = 99}};
    CHECK_THROWS_WITH(core::checkRig(rig), ContainsSubstring("has no parameter 99"));
    rig.blocks[0].follows = {{.parameter = core::UtilityParameter::kPhase}};
    CHECK_THROWS_WITH(core::checkRig(rig), ContainsSubstring("does not glide"));
}

TEST_CASE("follow: a block taken out takes its lanes with it, a copy keeps them",
          "[core][rig][gate]") {
    Document doc = guitarWithRig();
    doc.execute(core::followRigBlockLane(doc.song(), 0, 1, 1, core::UtilityParameter::kGain,
                                         LaneSource::Notes));
    // Moved: the block keeps what it follows.
    doc.execute(core::moveRigBlock(doc.song(), 0, 1, 1, std::nullopt));
    CHECK(rigOf(doc).blocks.back().id == 1);
    CHECK(rigOf(doc).blocks.back().follows.size() == 1);
    doc.execute(core::removeRigBlock(doc.song(), 0, 1, 1));
    CHECK(rigOf(doc).find(1) == nullptr);
}
