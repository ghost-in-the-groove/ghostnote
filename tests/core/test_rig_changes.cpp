// SPDX-License-Identifier: AGPL-3.0-or-later
// Rig changes on a track (ADR-0410, section 5; ADR-0432): a mark on a beat
// naming one of the track's rigs, checked, moved with their measures, set and
// taken away a place at a time, gone with the rig they name, and drawn by the
// rig's name, so renaming a rig changes the pages.
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace core = ghostnote::core;
using core::Fraction;
using core::Rig;
using core::RigChange;
using core::Song;

namespace {

// A guitar of `measures` 4/4 measures with three rigs: 1 Clean, 2 Crunch,
// 3 Lead.
Song guitar(std::size_t measures = 4) {
    Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    song.appendMeasures(measures);
    song.setRigs(0, {Rig{.id = 1, .name = "Clean"}, Rig{.id = 2, .name = "Crunch"},
                     Rig{.id = 3, .name = "Lead"}});
    return song;
}

RigChange to(core::RigId rig, std::size_t measure, Fraction offset = {}) {
    return RigChange{.measure = measure, .offset = offset, .rig = rig};
}

} // namespace

TEST_CASE("rig changes: kept in order, each naming a rig of the track", "[core][rig]") {
    Song song = guitar();
    song.setRigChanges(0, {to(3, 2), to(2, 1, Fraction(1, 4))});
    REQUIRE(song.track(0).rigChanges().size() == 2);
    CHECK(song.track(0).rigChanges()[0] == to(2, 1, Fraction(1, 4)));
    CHECK(song.track(0).rigChanges()[1] == to(3, 2));

    const std::vector<RigChange> before = song.track(0).rigChanges();
    CHECK_THROWS_AS(song.setRigChanges(0, {to(9, 1)}), std::invalid_argument);
    CHECK_THROWS_AS(song.setRigChanges(0, {to(2, 4)}), std::invalid_argument);
    CHECK_THROWS_AS(song.setRigChanges(0, {to(2, 1, Fraction(1))}), std::invalid_argument);
    CHECK_THROWS_AS(song.setRigChanges(0, {to(2, 1), to(3, 1)}), std::invalid_argument);
    RigChange slot = to(2, 1);
    slot.snapshot = static_cast<std::uint8_t>(core::kMaxSnapshots);
    CHECK_THROWS_AS(song.setRigChanges(0, {slot}), std::invalid_argument);
    CHECK(song.track(0).rigChanges() == before);

    // A change may name a snapshot of its rig (ADR-0434), not one it lacks.
    slot.snapshot = 7;
    CHECK_THROWS_AS(song.setRigChanges(0, {slot}), std::invalid_argument);
    std::vector<Rig> rigs = song.track(0).rigs();
    rigs[1].snapshots.push_back({.slot = 7, .name = "Solo"});
    song.setRigs(0, std::move(rigs));
    song.setRigChanges(0, {slot});
    CHECK(song.track(0).rigChanges().front().snapshot == 7);
}

TEST_CASE("rig changes: a track plays its first rig and those its changes name", "[core][rig]") {
    Song song = guitar();
    CHECK(core::usedRigs(song.track(0).rigs(), song.track(0).rigChanges()) ==
          std::vector<std::size_t>{0});
    song.setRigChanges(0, {to(3, 1), to(1, 2)});
    CHECK(core::usedRigs(song.track(0).rigs(), song.track(0).rigChanges()) ==
          std::vector<std::size_t>{0, 2});
    CHECK(core::usedRigs({}, {}).empty());
}

TEST_CASE("rig changes: set and taken away a place at a time, as one undo step",
          "[core][rig][commands]") {
    Song song = guitar();
    std::unique_ptr<core::Command> set = core::changeRig(song, 0, 2, Fraction(1, 2), 2);
    REQUIRE(set);
    CHECK(set->name() == "Change rig changes");
    CHECK(set->changes().notation);
    CHECK(set->changes().sound);
    set->apply(song);
    CHECK(song.track(0).rigChanges() == std::vector<RigChange>{to(2, 2, Fraction(1, 2))});
    CHECK_FALSE(core::changeRig(song, 0, 2, Fraction(1, 2), 2));
    CHECK_FALSE(core::changeRig(song, 0, 1, {}, std::nullopt));
    CHECK_THROWS_AS(core::changeRig(song, 0, 1, {}, 7), std::out_of_range);

    std::unique_ptr<core::Command> other = core::changeRig(song, 0, 2, Fraction(1, 2), 3);
    REQUIRE(other);
    other->apply(song);
    CHECK(song.track(0).rigChanges() == std::vector<RigChange>{to(3, 2, Fraction(1, 2))});
    std::unique_ptr<core::Command> gone = core::changeRig(song, 0, 2, Fraction(1, 2), std::nullopt);
    REQUIRE(gone);
    gone->apply(song);
    CHECK(song.track(0).rigChanges().empty());
    gone->revert(song);
    other->revert(song);
    CHECK(song.track(0).rigChanges() == std::vector<RigChange>{to(2, 2, Fraction(1, 2))});
}

TEST_CASE("rig changes: removing a rig takes the changes to it away, undone together",
          "[core][rig][commands]") {
    Song song = guitar();
    song.setRigChanges(0, {to(2, 1), to(3, 2), to(2, 3)});
    const Song before = song;
    std::unique_ptr<core::Command> remove = core::removeRig(song, 0, 2);
    REQUIRE(remove);
    CHECK(remove->name() == "Remove rig");
    remove->apply(song);
    CHECK(song.track(0).rigs().size() == 2);
    CHECK(song.track(0).rigChanges() == std::vector<RigChange>{to(3, 2)});
    remove->revert(song);
    CHECK(song == before);

    // A rig the changes name cannot be taken away behind their back.
    std::vector<Rig> fewer = {song.track(0).rigs()[0]};
    CHECK_THROWS_AS(song.setRigs(0, fewer), std::invalid_argument);
    CHECK(song == before);
}

TEST_CASE("rig changes: renaming a rig a change shows changes the pages", "[core][rig][commands]") {
    Song song = guitar();
    std::unique_ptr<core::Command> quiet = core::renameRig(song, 0, 3, "Solo");
    REQUIRE(quiet);
    quiet->apply(song);
    CHECK_FALSE(quiet->changes().notation);
    quiet->revert(song);

    song.setRigChanges(0, {to(3, 1)});
    std::unique_ptr<core::Command> shown = core::renameRig(song, 0, 3, "Solo");
    REQUIRE(shown);
    shown->apply(song);
    CHECK(shown->changes().notation);
    CHECK(core::rigChangeMeasures(guitar().track(0).rigs(), song.track(0).rigChanges(),
                                  song.track(0).rigs(),
                                  song.track(0).rigChanges()) == std::vector<std::size_t>{1});
}

TEST_CASE("rig changes: they move with their measures", "[core][rig]") {
    Song song = guitar(6);
    song.setRigChanges(0, {to(2, 1), to(3, 3, Fraction(1, 4)), to(1, 5)});
    song.insertMeasures(2, 2);
    CHECK(song.track(0).rigChanges() ==
          std::vector<RigChange>{to(2, 1), to(3, 5, Fraction(1, 4)), to(1, 7)});
    song.removeMeasures(4, 2);
    CHECK(song.track(0).rigChanges() == std::vector<RigChange>{to(2, 1), to(1, 5)});

    // Taken with their measures and put back with them.
    const Song before = song;
    core::RemovedMeasures taken = song.takeMeasures(1, 2);
    CHECK(song.track(0).rigChanges() == std::vector<RigChange>{to(1, 3)});
    song.restoreMeasures(1, std::move(taken));
    CHECK(song == before);
}

TEST_CASE("rig changes: a shorter measure keeps its change inside it", "[core][rig][commands]") {
    Song song = guitar(3);
    song.setRigChanges(0, {to(2, 1, Fraction(3, 4))});
    std::unique_ptr<core::Command> shorter =
        core::changeTimeSignature(song, 1, core::TimeSignature(2, 4));
    REQUIRE(shorter);
    shorter->apply(song);
    CHECK(song.track(0).rigChanges() == std::vector<RigChange>{to(2, 2)});
    shorter->revert(song);
    CHECK(song.track(0).rigChanges() == std::vector<RigChange>{to(2, 1, Fraction(3, 4))});
}

namespace {

// The built-in rig called `name`.
Rig builtin(std::string_view name) {
    return core::builtinRigs()[*core::findBuiltinRig(name)].rig;
}

// Runs `command` on `song` as the one step it is: named `name`, undone to the
// song it was and redone to the song it made.
void asOneStep(Song& song, std::unique_ptr<core::Command> command, std::string_view name) {
    REQUIRE(command != nullptr);
    CHECK(command->name() == name);
    const Song before = song;
    command->apply(song);
    const Song after = song;
    CHECK(after != before);
    command->revert(song);
    CHECK(song == before);
    command->apply(song);
    CHECK(song == after);
}

} // namespace

TEST_CASE("rig replaced: the identifier stays, so do the changes and the macro's lane",
          "[core][rig][commands]") {
    Song song = guitar();
    Rig lead = builtin("lead");
    lead.id = 2;
    lead.macros[0].changes = {core::EffectChange{.measure = 1, .value = 0.9}};
    // A lane of a block, which the new rig cannot take.
    lead.blocks[1].effect.changes = {
        core::EffectChange{.measure = 2, .parameter = core::AmpParameter::kMiddle, .value = 40.0}};
    lead.snapshots.push_back(core::RigSnapshot{.slot = 3, .name = "Extra"});
    song.setRigs(0, {Rig{.id = 1, .name = "Clean"}, lead, Rig{.id = 3, .name = "Lead"}});
    RigChange onSnapshot = to(2, 1);
    onSnapshot.snapshot = 3;
    RigChange onOne = to(2, 2);
    onOne.snapshot = 1;
    song.setRigChanges(0, {onSnapshot, onOne, to(3, 3)});

    CHECK(core::lanesLostByReplacing(song, 0, 2, builtin("crunch")) == 1);
    asOneStep(song, core::replaceRig(song, 0, 2, builtin("crunch")), "Change rig");
    const std::vector<Rig>& rigs = song.track(0).rigs();
    REQUIRE(rigs.size() == 3);
    CHECK(rigs[1].id == 2);
    CHECK(rigs[1].name == "Crunch");
    CHECK(rigs[1].blocks.size() == builtin("crunch").blocks.size());
    CHECK(rigs[0].name == "Clean");
    CHECK(rigs[2].name == "Lead");
    // The macro's lane stays in its slot, the block's lane goes.
    CHECK(rigs[1].macros[0].changes ==
          std::vector<core::EffectChange>{core::EffectChange{.measure = 1, .value = 0.9}});
    for (const core::RigBlock& block : rigs[1].blocks) {
        CHECK(block.effect.changes.empty());
    }
    // Changes stay; the one naming a snapshot the new rig lacks plays the rig
    // as it stands, the one naming a snapshot it has keeps it.
    const std::vector<RigChange>& changes = song.track(0).rigChanges();
    REQUIRE(changes.size() == 3);
    CHECK(changes[0] == to(2, 1));
    CHECK(changes[1] == onOne);
    CHECK(changes[2] == to(3, 3));
}

TEST_CASE("rig replaced: a lane of a slot the new rig lacks goes, counted",
          "[core][rig][commands]") {
    Song song = guitar();
    Rig lead = builtin("lead");
    lead.id = 1;
    lead.macros[2].changes = {core::EffectChange{.measure = 1, .value = 0.5}};
    song.setRigs(0, {lead});
    Rig fewer = builtin("clean");
    std::erase_if(fewer.macros, [](const core::RigMacro& macro) { return macro.slot == 2; });
    for (core::RigSnapshot& snapshot : fewer.snapshots) {
        snapshot.macros.clear();
    }
    CHECK(core::lanesLostByReplacing(song, 0, 1, fewer) == 1);
    asOneStep(song, core::replaceRig(song, 0, 1, fewer), "Change rig");
    CHECK(song.track(0).rigs()[0].macros.size() == 3);
}

TEST_CASE("rig replaced: nothing to do, a missing rig and a rig that is not one are refused",
          "[core][rig][commands]") {
    Song song = guitar();
    Rig same = builtin("clean");
    same.id = 1;
    song.setRigs(0, {same});
    CHECK(core::replaceRig(song, 0, 1, builtin("clean")) == nullptr);
    CHECK_THROWS_AS(core::replaceRig(song, 0, 9, builtin("lead")), std::out_of_range);
    CHECK_THROWS_AS(core::replaceRig(song, 4, 1, builtin("lead")), std::out_of_range);
    Rig nameless = builtin("lead");
    nameless.name.clear();
    const Song before = song;
    CHECK_THROWS_AS(core::replaceRig(song, 0, 1, nameless), std::invalid_argument);
    CHECK(song == before);
}

TEST_CASE("rigs reordered: the first is the sound from the start", "[core][rig][commands]") {
    Song song = guitar();
    song.setRigChanges(0, {to(3, 1)});
    const std::vector<core::RigId> order = {3, 1, 2};
    asOneStep(song, core::reorderRigs(song, 0, order), "Reorder rigs");
    CHECK(song.track(0).rigs()[0].id == 3);
    CHECK(song.track(0).rigs()[1].id == 1);
    CHECK(song.track(0).rigs()[2].id == 2);
    // The change still names its rig.
    CHECK(song.track(0).rigChanges() == std::vector<RigChange>{to(3, 1)});

    const std::vector<core::RigId> same = {3, 1, 2};
    CHECK(core::reorderRigs(song, 0, same) == nullptr);
}

TEST_CASE("rigs reordered: an order that is not a permutation is refused, naming why",
          "[core][rig][commands]") {
    Song song = guitar();
    const Song before = song;
    const std::vector<core::RigId> unknown = {1, 2, 9};
    const std::vector<core::RigId> twice = {1, 1, 2};
    const std::vector<core::RigId> left = {1, 2};
    CHECK_THROWS_WITH(core::reorderRigs(song, 0, unknown), "no rig 9 on track 0");
    CHECK_THROWS_WITH(core::reorderRigs(song, 0, twice), "rig 1 is named twice");
    CHECK_THROWS_WITH(core::reorderRigs(song, 0, left), "the order names 2 of the track's 3 rigs");
    CHECK_THROWS_AS(core::reorderRigs(song, 5, left), std::out_of_range);
    CHECK(song == before);
}

TEST_CASE("rig changes: the rig in force at a measure", "[core][rig]") {
    Song song = guitar(6);
    const auto& rigs = song.track(0).rigs();
    // No changes: the first rig everywhere.
    CHECK(core::rigInForceAt(rigs, song.track(0).rigChanges(), 0)->id == 1);
    CHECK(core::rigInForceAt(rigs, song.track(0).rigChanges(), 5)->id == 1);

    song.setRigChanges(0, {to(3, 4), to(2, 1, Fraction(1, 4))});
    const auto& changes = song.track(0).rigChanges();
    CHECK(core::rigInForceAt(rigs, changes, 0)->id == 1);
    CHECK(core::rigInForceAt(rigs, changes, 1)->id == 2); // a change inside a measure counts for it
    CHECK(core::rigInForceAt(rigs, changes, 3)->id == 2);
    CHECK(core::rigInForceAt(rigs, changes, 4)->id == 3);
    CHECK(core::rigInForceAt(rigs, changes, 5)->id == 3);

    // A change naming a rig the track lacks is passed over; no rig, none.
    const std::vector<RigChange> stray{to(9, 1), to(2, 2)};
    CHECK(core::rigInForceAt(rigs, stray, 1)->id == 1);
    CHECK(core::rigInForceAt(rigs, stray, 2)->id == 2);
    CHECK(core::rigInForceAt({}, changes, 2) == nullptr);
}
