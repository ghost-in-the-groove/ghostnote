// SPDX-License-Identifier: AGPL-3.0-or-later
// Rig changes on a track (ADR-0410, section 5; ADR-0432): a mark on a beat
// naming one of the track's rigs, checked, moved with their measures, set and
// taken away a place at a time, gone with the rig they name, and drawn by the
// rig's name, so renaming a rig changes the pages.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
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
