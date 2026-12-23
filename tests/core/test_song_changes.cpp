// SPDX-License-Identifier: AGPL-3.0-or-later
// What differs between two songs: which parts of a track, and what of the song
// beside its tracks and measures.
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song_changes.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string_view>
#include <vector>

using namespace ghostnote::core;

namespace {

using Parts = std::vector<std::string_view>;

Song aSong() {
    Song song;
    const auto preset = findInstrumentPreset("electric-guitar");
    REQUIRE(preset != nullptr);
    song.addTrack(Track::fromPreset(*preset));
    song.appendMeasures(2);
    return song;
}

// The parts of track 0 that `change` makes differ, the rest of the song the same.
template <typename Change>
Parts partsAfter(Change change) {
    const Song before = aSong();
    Song after = before;
    change(after);
    const SongChanges changes = songChanges(before, after);
    CHECK(changes.song.empty());
    CHECK(changes.measures.empty());
    REQUIRE(changes.tracks.size() == 1);
    CHECK(changes.tracks[0].track == 0);
    return changes.tracks[0].parts;
}

} // namespace

TEST_CASE("Song changes in core: the parts of a track that differ", "[core][changes]") {
    CHECK(partsAfter([](Song& s) { s.track(0).setName("Lead"); }) == Parts{"name"});
    CHECK(partsAfter([](Song& s) { s.track(0).setShortName("Ld"); }) == Parts{"name"});
    CHECK(partsAfter([](Song& s) { s.track(0).setColour(Colour{.red = 1}); }) == Parts{"colour"});
    CHECK(partsAfter([](Song& s) { s.track(0).setMidiProgram(30); }) == Parts{"instrument"});
    CHECK(partsAfter([](Song& s) {
              Staff& staff = s.track(0).staff(0);
              staff.setTuning(staff.tuning(), 2);
          }) == Parts{"staves"});
    CHECK(partsAfter([](Song& s) {
              TrackSends sends;
              sends.reverb = 0.5;
              s.track(0).setSends(sends);
          }) == Parts{"sends"});
    CHECK(partsAfter([](Song& s) {
              TrackMix mix = s.track(0).mix();
              mix.pan = 0.5;
              s.track(0).setMix(mix);
              s.track(0).setName("Lead");
          }) == Parts{"name", "mix"});
}

TEST_CASE("Song changes in core: a new track, and a bus's effects", "[core][changes]") {
    const Song before = aSong();
    Song after = before;
    after.addTrack(after.track(0));
    after.setEffects(ChainPlace::ofBus(Bus::Master), {Effect::of(EffectKind::Limiter)});
    const SongChanges changes = songChanges(before, after);
    CHECK(changes.tracks == std::vector<TrackChange>{{.track = 1, .parts = {"new"}}});
    CHECK(changes.song == Parts{"master-bus"});
}

TEST_CASE("Song changes in core: nothing between a song and its copy", "[core][changes]") {
    const Song song = aSong();
    CHECK(songChanges(song, Song(song)).nothing());
}
