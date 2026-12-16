// SPDX-License-Identifier: AGPL-3.0-or-later
// A rig heard on a track before it is chosen (ADR-0441, section 4):
// songWithRig() gives the song in which the track plays that rig throughout,
// and leaves the song it was given alone.
#include <ghostnote/core/builtin_rigs.hpp>
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/rig.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/song_with_rig.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>

namespace core = ghostnote::core;
using core::Rig;
using core::RigChange;
using core::Song;

namespace {

Rig builtin(std::string_view name) {
    return core::builtinRigs()[*core::findBuiltinRig(name)].rig;
}

// Two tracks of four measures; the first plays rig 4 Clean, rig 7 Crunch from
// measure 3, and has a rig's lane in its first rig.
Song band() {
    Song song;
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    song.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-bass")));
    song.appendMeasures(4);
    song.setRigs(0, {Rig{.id = 4, .name = "Clean"}, Rig{.id = 7, .name = "Crunch"}});
    song.setRigChanges(0, {RigChange{.measure = 2, .offset = {}, .rig = 7}});
    song.setRigs(1, {Rig{.id = 1, .name = "Bass"}});
    return song;
}

} // namespace

TEST_CASE("songWithRig: the track plays that rig alone, with no change of rig", "[core][rig]") {
    const Song song = band();
    const Song heard = core::songWithRig(song, 0, builtin("lead"));

    REQUIRE(heard.track(0).rigs().size() == 1);
    const Rig& rig = heard.track(0).rigs().front();
    CHECK(rig.name == builtin("lead").name);
    CHECK(rig.blocks == builtin("lead").blocks);
    CHECK(rig.macros == builtin("lead").macros);
    CHECK(rig.id == 4); // the first rig's, which it replaces
    CHECK(heard.track(0).rigChanges().empty());
    CHECK_FALSE(heard == song);
}

TEST_CASE("songWithRig: the song it is given is not touched, the other tracks are the same",
          "[core][rig]") {
    const Song song = band();
    const Song before = song;
    const Song heard = core::songWithRig(song, 0, builtin("metal"));
    CHECK(song == before);
    CHECK(heard.track(1) == song.track(1));
    CHECK(heard.measureCount() == song.measureCount());
    // The measures are shared, not copied.
    for (std::size_t track = 0; track < song.trackCount(); ++track) {
        for (std::size_t m = 0; m < song.measureCount(); ++m) {
            CHECK(&heard.track(track).staff(0).measure(m) ==
                  &song.track(track).staff(0).measure(m));
        }
    }
}

TEST_CASE("songWithRig: the rig's identifier, and a track with no rig", "[core][rig]") {
    Song song = band();
    Rig given = builtin("clean");
    given.id = 9;
    CHECK(core::songWithRig(song, 0, given).track(0).rigs().front().id == 9);
    CHECK(core::songWithRig(song, 1, builtin("bass")).track(1).rigs().front().id == 1);

    song.setRigChanges(0, {});
    song.setRigs(0, {});
    const Song heard = core::songWithRig(song, 0, builtin("clean"));
    REQUIRE(heard.track(0).rigs().size() == 1);
    CHECK(heard.track(0).rigs().front().id == 1);
    CHECK(song.track(0).rigs().empty());
}

TEST_CASE("songWithRig: from a snapshot of the rig", "[core][rig]") {
    const Song song = band();
    const Rig lead = builtin("lead");
    REQUIRE_FALSE(lead.snapshots.empty());
    const std::uint8_t slot = lead.snapshots.front().slot;
    const Song heard = core::songWithRig(song, 0, lead, slot);
    REQUIRE(heard.track(0).rigChanges().size() == 1);
    const RigChange& change = heard.track(0).rigChanges().front();
    CHECK(change.measure == 0);
    CHECK(change.offset == core::Fraction{});
    CHECK(change.rig == heard.track(0).rigs().front().id);
    CHECK(change.snapshot == std::optional<std::uint8_t>(slot));

    CHECK_THROWS_AS(core::songWithRig(song, 0, lead, 7), std::invalid_argument);
}

TEST_CASE("songWithRig: a missing track, a rig no track may hold, a song with no measure",
          "[core][rig]") {
    const Song song = band();
    CHECK_THROWS_AS(core::songWithRig(song, 2, builtin("lead")), std::out_of_range);
    Rig broken = builtin("lead");
    broken.blocks.front().id = 0;
    CHECK_THROWS_AS(core::songWithRig(song, 0, broken), std::invalid_argument);
    // Refused, nothing changed.
    CHECK(song == band());

    Song empty;
    empty.addTrack(core::Track::fromPreset(*core::findInstrumentPreset("electric-guitar")));
    CHECK_NOTHROW(core::songWithRig(empty, 0, builtin("lead")));
}

TEST_CASE("songWithRig: the same song and rig give the same song as choosing the rig",
          "[core][rig]") {
    // What replaceRig() leaves in a track that changes no rig and has no lane
    // is what the audition plays.
    core::Document doc(band());
    doc.execute(core::replaceRig(doc.song(), 1, 1, builtin("bass")));
    const Song heard = core::songWithRig(band(), 1, builtin("bass"));
    CHECK(heard.track(1).rigs() == doc.song().track(1).rigs());
}
