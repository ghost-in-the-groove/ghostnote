// SPDX-License-Identifier: AGPL-3.0-or-later
// Macros and snapshots of a rig (ADR-0410, section 2; ADR-0434): what core
// checks of them, what a parameter is worth at a moment (rigValue(): macro,
// else own lane, else snapshot, else the rig), their edits as undo steps, and
// how they move with their measures and go with what they name.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <utility>
#include <vector>

namespace core = ghostnote::core;
using Catch::Approx;
using core::EffectKind;
using core::Fraction;
using core::Rig;
using core::Song;
using Util = core::UtilityParameter;

namespace {

constexpr std::size_t kGain = Util::kGain;   // dB, -48 to +24: glides
constexpr std::size_t kPhase = Util::kPhase; // a switch: does not glide

// A guitar of 4 measures with rig 1 "Lead": block 1 a utility, block 2 a
// utility, block 3 a saturation.
Song guitar() {
    Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    song.appendMeasures(4);
    Rig rig{.id = 1, .name = "Lead"};
    for (core::RigBlockId id = 1; id <= 3; ++id) {
        core::RigBlock block;
        block.id = id;
        block.effect = core::Effect::of(id == 3 ? EffectKind::Saturation : EffectKind::Utility);
        rig.blocks.push_back(std::move(block));
    }
    rig.nextBlock = 4;
    song.setRigs(0, {std::move(rig)});
    return song;
}

void run(Song& song, std::unique_ptr<core::Command> command) {
    REQUIRE(command);
    command->apply(song);
}

core::MacroTarget target(core::RigBlockId block, std::size_t parameter, double from, double to) {
    return {.block = block, .parameter = parameter, .from = from, .to = to};
}

const Rig& rigOf(const Song& song) {
    return song.track(0).rigs().front();
}

} // namespace

TEST_CASE("rig macros: a macro has a slot, a name, a value and up to 8 targets", "[core][rig]") {
    Song song = guitar();
    std::vector<Rig> rigs = song.track(0).rigs();
    rigs[0].macros.push_back({.slot = 0, .name = "Drive", .value = 0.5});
    song.setRigs(0, rigs);
    CHECK(rigOf(song).macro(0) != nullptr);
    CHECK(rigOf(song).macro(1) == nullptr);

    rigs[0].macros[0].name.clear();
    CHECK_THROWS_AS(song.setRigs(0, rigs), std::invalid_argument);
    rigs[0].macros[0].name = "Drive";
    rigs[0].macros[0].value = 1.5;
    CHECK_THROWS_AS(song.setRigs(0, rigs), std::invalid_argument);
    rigs[0].macros[0].value = 0.5;
    rigs[0].macros[0].slot = static_cast<std::uint8_t>(core::kMaxMacros);
    CHECK_THROWS_AS(song.setRigs(0, rigs), std::invalid_argument);
    rigs[0].macros[0].slot = 0;
    // Out of order or twice.
    rigs[0].macros.push_back({.slot = 0, .name = "Again"});
    CHECK_THROWS_AS(song.setRigs(0, rigs), std::invalid_argument);
    rigs[0].macros.pop_back();
    // At most 8 targets, each of a parameter that glides, within its range.
    rigs[0].macros[0].targets = {target(1, kGain, -12, 6)};
    song.setRigs(0, rigs);
    rigs[0].macros[0].targets = {target(1, kPhase, 0, 1)};
    CHECK_THROWS_AS(song.setRigs(0, rigs), std::invalid_argument); // a switch
    rigs[0].macros[0].targets = {target(1, kGain, -99, 6)};
    CHECK_THROWS_AS(song.setRigs(0, rigs), std::invalid_argument); // outside -48..24
    rigs[0].macros[0].targets = {target(9, kGain, 0, 1)};
    CHECK_THROWS_AS(song.setRigs(0, rigs), std::invalid_argument); // no such block
    rigs[0].macros[0].targets.assign(core::kMaxMacroTargets + 1, target(1, kGain, 0, 1));
    CHECK_THROWS_AS(song.setRigs(0, rigs), std::invalid_argument);
}

TEST_CASE("rig macros: a parameter a macro drives has no other driver", "[core][rig]") {
    Song song = guitar();
    std::vector<Rig> rigs = song.track(0).rigs();
    rigs[0].macros = {{.slot = 0, .name = "A", .targets = {target(1, kGain, 0, 6)}},
                      {.slot = 1, .name = "B", .targets = {target(1, kGain, 0, 6)}}};
    CHECK_THROWS_AS(song.setRigs(0, rigs), std::invalid_argument); // two macros
    rigs[0].macros.pop_back();
    song.setRigs(0, rigs);

    // Neither its own lane, nor a followed lane, nor a snapshot's value.
    std::vector<Rig> withLane = rigs;
    withLane[0].blocks[0].effect.changes = {
        {.measure = 1, .offset = {}, .parameter = kGain, .value = 3.0}};
    CHECK_THROWS_AS(song.setRigs(0, withLane), std::invalid_argument);
    std::vector<Rig> withFollow = rigs;
    withFollow[0].blocks[0].follows = {{.parameter = kGain, .source = core::LaneSource::Wah}};
    CHECK_THROWS_AS(song.setRigs(0, withFollow), std::invalid_argument);
    std::vector<Rig> withSnapshot = rigs;
    withSnapshot[0].snapshots = {
        {.slot = 0, .name = "S", .values = {{.block = 1, .parameter = kGain, .value = 3.0}}}};
    CHECK_THROWS_AS(song.setRigs(0, withSnapshot), std::invalid_argument);
    // Another parameter of the block is free.
    withSnapshot[0].snapshots[0].values = {{.block = 2, .parameter = kGain, .value = 3.0}};
    song.setRigs(0, withSnapshot);
}

TEST_CASE("rig macros: a block's own lane follows ADR-0342's rules", "[core][rig]") {
    Song song = guitar();
    std::vector<Rig> rigs = song.track(0).rigs();
    rigs[0].blocks[0].effect.changes = {
        {.measure = 1, .offset = {}, .parameter = kGain, .value = -6.0, .gradual = true},
        {.measure = 2, .offset = {}, .parameter = kGain, .value = 0.0}};
    song.setRigs(0, rigs);
    // A switch changes at once, not gradually; out of range; out of order.
    std::vector<Rig> bad = rigs;
    bad[0].blocks[0].effect.changes = {
        {.measure = 1, .offset = {}, .parameter = kPhase, .value = 1.0, .gradual = true}};
    CHECK_THROWS_AS(song.setRigs(0, bad), std::invalid_argument);
    bad[0].blocks[0].effect.changes = {
        {.measure = 1, .offset = {}, .parameter = kGain, .value = 99.0}};
    CHECK_THROWS_AS(song.setRigs(0, bad), std::invalid_argument);
    bad[0].blocks[0].effect.changes = {
        {.measure = 2, .offset = {}, .parameter = kGain, .value = 1.0},
        {.measure = 1, .offset = {}, .parameter = kGain, .value = 2.0}};
    CHECK_THROWS_AS(song.setRigs(0, bad), std::invalid_argument);
    // A measure the song lacks.
    bad[0].blocks[0].effect.changes = {
        {.measure = 9, .offset = {}, .parameter = kGain, .value = 1.0}};
    CHECK_THROWS_AS(song.setRigs(0, bad), std::invalid_argument);
    // A parameter that follows a score lane has no changes of its own.
    bad = rigs;
    bad[0].blocks[0].follows = {{.parameter = kGain, .source = core::LaneSource::Wah}};
    CHECK_THROWS_AS(song.setRigs(0, bad), std::invalid_argument);
    // A split routes the sound and the whammy and octaver are read at the
    // source: no lane.
    std::vector<Rig> routing = rigs;
    routing[0].blocks[1].effect = core::Effect::of(EffectKind::Split);
    routing[0].blocks[1].effect.changes = {
        {.measure = 1, .offset = {}, .parameter = 0, .value = 0.0}};
    CHECK_THROWS_AS(song.setRigs(0, routing), std::invalid_argument);
}

TEST_CASE("rig macros: of the pedals made at the source only the whammy's position moves",
          "[core][rig]") {
    using Wha = core::WhammyParameter;
    CHECK(core::rigParameterMoves(EffectKind::Whammy, Wha::kPosition));
    for (const std::size_t other : {Wha::kHeel, Wha::kToe, Wha::kLevel, Wha::kDry}) {
        CHECK_FALSE(core::rigParameterMoves(EffectKind::Whammy, other));
    }
    for (std::size_t p = 0; p < core::effectParameters(EffectKind::Octaver).size(); ++p) {
        CHECK_FALSE(core::rigParameterMoves(EffectKind::Octaver, p));
    }

    Song song = guitar();
    Rig rig{.id = 1, .name = "Dive"};
    rig.blocks.push_back({.id = 1, .effect = core::Effect::of(EffectKind::Whammy)});
    rig.blocks.push_back({.id = 2, .effect = core::Effect::of(EffectKind::Utility)});
    rig.nextBlock = 3;
    // A macro drives the position, inverted; a snapshot sets the macro.
    rig.macros = {{.slot = 1,
                   .name = "Dive",
                   .value = 0.25,
                   .targets = {target(1, Wha::kPosition, 100.0, 0.0)}}};
    rig.snapshots = {{.slot = 0, .name = "Up", .macros = {{.macro = 1, .value = 1.0}}}};
    song.setRigs(0, {rig});
    // The position at the macro's value through its inverted range.
    CHECK(core::rigValue(rig, 0, Wha::kPosition) == Approx(75.0));
    CHECK(core::rigValue(rig, 0, Wha::kPosition, {.snapshot = 0}) == Approx(0.0));
    // The position has its own lane when no macro drives it.
    Rig own = rig;
    own.macros.clear();
    own.snapshots.clear();
    own.blocks[0].effect.changes = {
        {.measure = 1, .offset = {}, .parameter = Wha::kPosition, .value = 80.0}};
    song.setRigs(0, {own});
    Rig bad = own;
    bad.blocks[0].effect.changes = {
        {.measure = 1, .offset = {}, .parameter = Wha::kHeel, .value = 3.0}};
    CHECK_THROWS_AS(song.setRigs(0, {bad}), std::invalid_argument);
    // Not both a lane and a macro.
    bad = rig;
    bad.blocks[0].effect.changes = own.blocks[0].effect.changes;
    CHECK_THROWS_AS(song.setRigs(0, {bad}), std::invalid_argument);
    // Nor a macro on the level.
    bad = rig;
    bad.macros[0].targets = {target(1, Wha::kLevel, 0.0, 100.0)};
    CHECK_THROWS_AS(song.setRigs(0, {bad}), std::invalid_argument);
}

TEST_CASE("rig macros: snapshots hold only what differs, by slot", "[core][rig]") {
    Song song = guitar();
    std::vector<Rig> rigs = song.track(0).rigs();
    rigs[0].macros = {{.slot = 2, .name = "M"}};
    rigs[0].snapshots = {{.slot = 0,
                          .name = "Clean",
                          .values = {{.block = 1, .parameter = kGain, .value = -6.0},
                                     {.block = 1, .parameter = kPhase, .value = 1.0}},
                          .macros = {{.macro = 2, .value = 0.25}},
                          .switches = {{.block = 3, .bypassed = true}}}};
    song.setRigs(0, rigs);

    std::vector<Rig> bad = rigs;
    bad[0].snapshots[0].name.clear();
    CHECK_THROWS_AS(song.setRigs(0, bad), std::invalid_argument);
    bad = rigs;
    bad[0].snapshots[0].values[0].value = 99.0;
    CHECK_THROWS_AS(song.setRigs(0, bad), std::invalid_argument);
    bad = rigs;
    bad[0].snapshots[0].values.push_back({.block = 1, .parameter = kGain, .value = 1.0});
    CHECK_THROWS_AS(song.setRigs(0, bad), std::invalid_argument); // twice
    bad = rigs;
    bad[0].snapshots[0].macros = {{.macro = 5, .value = 0.5}};
    CHECK_THROWS_AS(song.setRigs(0, bad), std::invalid_argument); // no macro 5
    bad = rigs;
    bad[0].snapshots[0].switches = {{.block = 9, .bypassed = true}};
    CHECK_THROWS_AS(song.setRigs(0, bad), std::invalid_argument);
    bad = rigs;
    bad[0].snapshots.push_back(
        {.slot = static_cast<std::uint8_t>(core::kMaxSnapshots), .name = "x"});
    CHECK_THROWS_AS(song.setRigs(0, bad), std::invalid_argument);
}

TEST_CASE("rig macros: a parameter's value is the macro's, else its lane's, else the snapshot's, "
          "else the rig's",
          "[core][rig]") {
    Song song = guitar();
    std::vector<Rig> rigs = song.track(0).rigs();
    Rig& rig = rigs[0];
    rig.blocks[0].effect.values[kGain] = -1.0; // the rig's
    rig.blocks[1].effect.values[kGain] = -2.0;
    rig.blocks[2].effect.values[core::SaturationParameter::kDrive] = 10.0;
    rig.macros = {
        {.slot = 0, .name = "Level", .value = 0.5, .targets = {target(1, kGain, -12.0, 12.0)}}};
    rig.snapshots = {{.slot = 0,
                      .name = "Hot",
                      .values = {{.block = 2, .parameter = kGain, .value = -20.0}},
                      .macros = {{.macro = 0, .value = 1.0}}}};
    song.setRigs(0, rigs);
    const Rig& held = rigOf(song);

    // 4. nothing moves it: the rig's.
    CHECK(core::rigValue(held, 2, core::SaturationParameter::kDrive) == Approx(10.0));
    CHECK(core::rigValue(held, 1, kGain) == Approx(-2.0));
    // 1. the macro's value through its range.
    CHECK(core::rigValue(held, 0, kGain) == Approx(0.0));
    // 3. the snapshot in force: its value for block 2, and the macro's value for block 1.
    const core::RigMoment inHot{.snapshot = 0};
    CHECK(core::rigValue(held, 1, kGain, inHot) == Approx(-20.0));
    CHECK(core::rigValue(held, 0, kGain, inHot) == Approx(12.0));
    CHECK(core::rigValue(held, 2, core::SaturationParameter::kDrive, inHot) == Approx(10.0));
    // 2. its own lane, where it has begun, over the snapshot.
    const std::vector<core::RigLaneValue> lane{{.block = 2, .parameter = kGain, .value = -5.0}};
    CHECK(core::rigValue(held, 1, kGain, {.snapshot = 0, .lanes = lane}) == Approx(-5.0));
    CHECK(core::rigValue(held, 1, kGain, {.lanes = lane}) == Approx(-5.0));
    // ... but never over a macro: the macro's lane, over its snapshot value.
    const std::vector<core::RigLaneValue> own{{.block = 1, .parameter = kGain, .value = 5.0}};
    CHECK(core::rigValue(held, 0, kGain, {.snapshot = 0, .lanes = own}) == Approx(12.0));
    const std::vector<core::RigMacroLaneValue> moved{{.macro = 0, .value = 0.25}};
    CHECK(core::rigValue(held, 0, kGain, {.snapshot = 0, .macroLanes = moved}) == Approx(-6.0));
    // A snapshot that is not there says nothing.
    CHECK(core::rigValue(held, 1, kGain, {.snapshot = 5}) == Approx(-2.0));
}

TEST_CASE("rig macros: a reversed range inverts the macro", "[core][rig]") {
    Song song = guitar();
    std::vector<Rig> rigs = song.track(0).rigs();
    rigs[0].macros = {{.slot = 0,
                       .name = "Reverse",
                       .value = 0.0,
                       .targets = {target(1, kGain, 6.0, -18.0), target(2, kGain, 0.0, 6.0)}}};
    song.setRigs(0, rigs);
    const Rig& held = rigOf(song);
    CHECK(core::rigValue(held, 0, kGain) == Approx(6.0));
    CHECK(core::rigValue(held, 1, kGain) == Approx(0.0));
    const std::vector<core::RigMacroLaneValue> half{{.macro = 0, .value = 0.5}};
    CHECK(core::rigValue(held, 0, kGain, {.macroLanes = half}) == Approx(-6.0));
    const std::vector<core::RigMacroLaneValue> full{{.macro = 0, .value = 1.0}};
    CHECK(core::rigValue(held, 0, kGain, {.macroLanes = full}) == Approx(-18.0));
    CHECK(core::rigValue(held, 1, kGain, {.macroLanes = full}) == Approx(6.0));
}

TEST_CASE("rig macros: a snapshot switches a block on or off", "[core][rig]") {
    Song song = guitar();
    std::vector<Rig> rigs = song.track(0).rigs();
    rigs[0].blocks[2].effect.bypassed = true;
    rigs[0].snapshots = {
        {.slot = 1,
         .name = "On",
         .switches = {{.block = 3, .bypassed = false}, {.block = 1, .bypassed = true}}}};
    song.setRigs(0, rigs);
    const Rig& held = rigOf(song);
    CHECK(core::rigBypassed(held, 2));
    CHECK_FALSE(core::rigBypassed(held, 0));
    CHECK_FALSE(core::rigBypassed(held, 2, {.snapshot = 1}));
    CHECK(core::rigBypassed(held, 0, {.snapshot = 1}));
    // A switch of a block a snapshot cannot switch is refused.
    rigs[0].blocks[1].effect = core::Effect::of(EffectKind::Mix);
    rigs[0].snapshots[0].switches = {{.block = 2, .bypassed = true}};
    CHECK_THROWS_AS(song.setRigs(0, rigs), std::invalid_argument);
}

TEST_CASE("rig macros: rigValues() is the rig as it stands at a moment", "[core][rig]") {
    Song song = guitar();
    std::vector<Rig> rigs = song.track(0).rigs();
    rigs[0].macros = {
        {.slot = 0, .name = "L", .value = 1.0, .targets = {target(1, kGain, 0.0, 12.0)}}};
    rigs[0].blocks[1].effect.changes = {
        {.measure = 1, .offset = {}, .parameter = kGain, .value = 3.0}};
    rigs[0].snapshots = {
        {.slot = 0,
         .name = "S",
         .values = {{.block = 3, .parameter = core::SaturationParameter::kDrive, .value = 30.0}},
         .switches = {{.block = 3, .bypassed = true}}}};
    song.setRigs(0, rigs);
    const Rig now = core::rigValues(rigOf(song));
    CHECK(now.blocks[0].effect.values[kGain] == Approx(12.0));
    CHECK(now.blocks[1].effect.changes.empty());
    CHECK_FALSE(now.blocks[2].effect.bypassed);
    const Rig snapped = core::rigValues(rigOf(song), {.snapshot = 0});
    CHECK(snapped.blocks[2].effect.values[core::SaturationParameter::kDrive] == Approx(30.0));
    CHECK(snapped.blocks[2].effect.bypassed);
}

TEST_CASE("rig macros: edits are undo steps, null when nothing changes", "[core][rig][commands]") {
    Song song = guitar();
    const Song start = song;
    CHECK_THROWS_AS(core::setRigMacro(song, 0, 1, core::kMaxMacros, "x", 0.0), std::out_of_range);
    CHECK_THROWS_AS(core::setRigMacro(song, 0, 7, 0, "x", 0.0), std::out_of_range);
    std::unique_ptr<core::Command> make = core::setRigMacro(song, 0, 1, 0, "Gain", 0.25);
    REQUIRE(make);
    CHECK(make->name() == "Set macro");
    make->apply(song);
    CHECK_FALSE(core::setRigMacro(song, 0, 1, 0, "Gain", 0.25));
    CHECK_THROWS_AS(core::setRigMacro(song, 0, 1, 0, "Gain", 2.0)->apply(song),
                    std::invalid_argument);

    run(song, core::assignRigMacro(song, 0, 1, 0, 1, kGain, -12.0, 12.0));
    CHECK(rigOf(song).macros[0].targets.size() == 1);
    CHECK_FALSE(core::assignRigMacro(song, 0, 1, 0, 1, kGain, -12.0, 12.0));
    // A range that moves is an edit; a parameter that does not glide is refused.
    run(song, core::assignRigMacro(song, 0, 1, 0, 1, kGain, 12.0, -12.0));
    CHECK(rigOf(song).macros[0].targets[0].from == 12.0);
    CHECK_THROWS_AS(core::assignRigMacro(song, 0, 1, 0, 1, kPhase, 0.0, 1.0)->apply(song),
                    std::invalid_argument);
    CHECK_THROWS_AS(core::assignRigMacro(song, 0, 1, 3, 1, kGain, 0.0, 1.0), std::out_of_range);
    // A parameter with a lane cannot be driven.
    run(song, core::changeRigBlock(song, 0, 1, 2, kGain, 1, {}, -3.0));
    CHECK_THROWS_AS(core::assignRigMacro(song, 0, 1, 0, 2, kGain, 0.0, 1.0)->apply(song),
                    std::invalid_argument);

    // Unassigning leaves the parameter where the macro had it (0.25 of 12..-12 = 6).
    run(song, core::unassignRigMacro(song, 0, 1, 0, 1, kGain));
    CHECK(rigOf(song).macros[0].targets.empty());
    CHECK(rigOf(song).blocks[0].effect.values[kGain] == Approx(6.0));
    CHECK_FALSE(core::unassignRigMacro(song, 0, 1, 0, 1, kGain));

    // Removing a block takes what names it away; clearing a macro too.
    run(song, core::assignRigMacro(song, 0, 1, 0, 1, kGain, 0.0, 6.0));
    run(song, core::storeRigSnapshot(song, 0, 1, 0, "A"));
    run(song, core::setRigSnapshotMacro(song, 0, 1, 0, 0, 0.5));
    run(song, core::setRigSnapshotSwitch(song, 0, 1, 0, 3, true));
    run(song, core::setRigSnapshotValue(song, 0, 1, 0, 2, kGain, -4.0));
    auto drop = core::removeRigBlock(song, 0, 1, 3);
    drop->apply(song);
    CHECK(rigOf(song).snapshots[0].switches.empty());
    drop->revert(song);
    CHECK(rigOf(song).snapshots[0].switches.size() == 1);
    run(song, core::clearRigMacro(song, 0, 1, 0));
    CHECK(rigOf(song).macros.empty());
    CHECK(rigOf(song).snapshots[0].macros.empty());
    // The block keeps the value the macro had given it (0.25 through 0..6).
    CHECK(rigOf(song).blocks[0].effect.values[kGain] == Approx(1.5));
    CHECK_THROWS_AS(core::clearRigMacro(song, 0, 1, 0), std::out_of_range);
    (void)start;
}

TEST_CASE("rig macros: snapshot edits, and a change of snapshot", "[core][rig][commands]") {
    Song song = guitar();
    run(song, core::storeRigSnapshot(song, 0, 1, 3, "Solo"));
    run(song, core::storeRigSnapshot(song, 0, 1, 1, "Rhythm"));
    REQUIRE(rigOf(song).snapshots.size() == 2);
    CHECK(rigOf(song).snapshots[0].slot == 1); // by slot
    CHECK_FALSE(core::storeRigSnapshot(song, 0, 1, 3, "Solo"));
    run(song, core::setRigSnapshotValue(song, 0, 1, 3, 1, kGain, 4.0));
    CHECK_FALSE(core::setRigSnapshotValue(song, 0, 1, 3, 1, kGain, 4.0));
    run(song, core::setRigSnapshotValue(song, 0, 1, 3, 1, kGain, std::nullopt));
    CHECK(rigOf(song).snapshots[1].values.empty());
    CHECK_THROWS_AS(core::setRigSnapshotValue(song, 0, 1, 5, 1, kGain, 4.0), std::out_of_range);

    // A change naming a snapshot the rig has; a light change: the rig in force.
    CHECK_THROWS_AS(core::changeRig(song, 0, 1, {}, 1, 6), std::invalid_argument);
    run(song, core::changeRig(song, 0, 1, {}, 1, 3));
    CHECK(song.track(0).rigChanges().front().snapshot == 3);
    CHECK_FALSE(core::changeRig(song, 0, 1, {}, 1, 3));
    // Clearing the snapshot a change names resets the change, in one undo step.
    auto clear = core::clearRigSnapshot(song, 0, 1, 3);
    REQUIRE(clear);
    clear->apply(song);
    REQUIRE(song.track(0).rigChanges().size() == 1);
    CHECK_FALSE(song.track(0).rigChanges().front().snapshot);
    CHECK(rigOf(song).snapshots.size() == 1);
    clear->revert(song);
    CHECK(song.track(0).rigChanges().front().snapshot == 3);
    CHECK(rigOf(song).snapshots.size() == 2);
    // The rigs cannot be swapped for ones that lose a snapshot a change names.
    std::vector<Rig> rigs = song.track(0).rigs();
    std::erase_if(rigs[0].snapshots, [](const core::RigSnapshot& s) { return s.slot == 3; });
    CHECK_THROWS_AS(song.setRigs(0, rigs), std::invalid_argument);
}

TEST_CASE("rig macros: lanes move with their measures and are undone with them",
          "[core][rig][commands]") {
    Song song = guitar();
    run(song, core::setRigMacro(song, 0, 1, 0, "Gain", 0.0));
    run(song, core::changeRigMacro(song, 0, 1, 0, 2, Fraction(1, 4), 0.75, true));
    run(song, core::changeRigBlock(song, 0, 1, 2, kGain, 3, {}, -6.0));
    CHECK_FALSE(core::changeRigMacro(song, 0, 1, 0, 2, Fraction(1, 4), 0.75, true));
    CHECK_THROWS_AS(core::changeRigMacro(song, 0, 1, 0, 9, {}, 0.5), std::invalid_argument);
    CHECK_THROWS_AS(core::changeRigMacro(song, 0, 1, 0, 1, {}, 1.5)->apply(song),
                    std::invalid_argument);
    REQUIRE(rigOf(song).macros[0].changes.size() == 1);
    REQUIRE(rigOf(song).blocks[1].effect.changes.size() == 1);

    const Song before = song;
    auto insert = core::insertMeasures(song, 1, 2);
    REQUIRE(insert);
    insert->apply(song);
    CHECK(rigOf(song).macros[0].changes[0].measure == 4);
    CHECK(rigOf(song).blocks[1].effect.changes[0].measure == 5);
    insert->revert(song);
    CHECK(song == before);

    // Removing the measures that hold them takes them away, and undo puts them back.
    auto remove = core::removeMeasures(song, 2, 2);
    REQUIRE(remove);
    remove->apply(song);
    CHECK(rigOf(song).macros[0].changes.empty());
    CHECK(rigOf(song).blocks[1].effect.changes.empty());
    remove->revert(song);
    CHECK(song == before);

    // A lane may be taken away too.
    run(song, core::changeRigMacro(song, 0, 1, 0, 2, Fraction(1, 4), std::nullopt));
    CHECK(rigOf(song).macros[0].changes.empty());
}

TEST_CASE("rig macros: a shorter measure keeps the lanes inside it", "[core][rig][commands]") {
    Song song = guitar();
    run(song, core::setRigMacro(song, 0, 1, 0, "X", 0.0));
    run(song, core::changeRigMacro(song, 0, 1, 0, 0, Fraction(3, 4), 0.5));
    REQUIRE(rigOf(song).macros[0].changes.size() == 1);
    auto shorter = core::changeTimeSignature(song, 0, core::TimeSignature(3, 8));
    REQUIRE(shorter);
    shorter->apply(song);
    // Kept, moved inside the shorter measure.
    REQUIRE(rigOf(song).macros[0].changes.size() == 1);
    CHECK(rigOf(song).macros[0].changes[0].offset < Fraction(3, 8));
    shorter->revert(song);
    CHECK(rigOf(song).macros[0].changes[0].offset == Fraction(3, 4));
    shorter->apply(song);
    shorter->revert(song);
    CHECK(rigOf(song).macros[0].changes.size() == 1);
}
