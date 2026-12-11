// SPDX-License-Identifier: AGPL-3.0-or-later
// Rig changes in song.json (ADR-0410, section 5; ADR-0432): written after the
// track's rigs only when it has some, each its measure, its offset when not
// at the start, its rig and its snapshot slot when it names one; read back as
// they were, and refused when they name a rig the track does not hold.
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/io/native_format.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string>
#include <string_view>
#include <utility>

namespace core = ghostnote::core;
using core::Rig;
using core::RigChange;
using ghostnote::io::songFromJson;
using ghostnote::io::songToJson;

namespace {

core::Song twoRigs() {
    core::Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    song.appendMeasures(3);
    Rig clean{.id = 1, .name = "Clean"};
    clean.snapshots.push_back({.slot = 3, .name = "Edge"}); // for a change that names one
    song.setRigs(0, {std::move(clean), Rig{.id = 4, .name = "Lead"}});
    return song;
}

} // namespace

TEST_CASE("native rig changes: they survive a round trip", "[io][native][rig]") {
    core::Song song = twoRigs();
    RigChange lead{.measure = 1, .offset = core::Fraction(1, 4), .rig = 4};
    RigChange back{.measure = 2, .rig = 1};
    back.snapshot = 3;
    song.setRigChanges(0, {lead, back});

    const std::string json = songToJson(song);
    const auto loaded = songFromJson(json);
    REQUIRE(loaded.has_value());
    CHECK(*loaded == song);
    CHECK(
        json.find(
            R"("rigChanges":[{"measure":1,"offset":"1/4","rig":4},{"measure":2,"rig":1,"snapshot":3}])") !=
        std::string::npos);
    CHECK(json.find(R"("rigs":)") < json.find(R"("rigChanges":)"));
}

TEST_CASE("native rig changes: none written for a track without", "[io][native][rig]") {
    CHECK(songToJson(twoRigs()).find("rigChanges") == std::string::npos);
}

TEST_CASE("native rig changes: one naming a rig not there is refused", "[io][native][rig]") {
    core::Song song = twoRigs();
    song.setRigChanges(0, {RigChange{.measure = 1, .rig = 4}});
    std::string json = songToJson(song);
    const std::string_view named = R"("rig":4})";
    json.replace(json.find(named), named.size(), R"("rig":9})");
    CHECK_FALSE(songFromJson(json).has_value());
}
