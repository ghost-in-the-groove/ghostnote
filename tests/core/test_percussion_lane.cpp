// SPDX-License-Identifier: AGPL-3.0-or-later
// The lane of a drum note is asked of core once (ADR-0470): by its stroke, never
// by the key it sounds, and a note with no lane is after the lanes, not in the first.
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/measure.hpp>
#include <ghostnote/core/percussion.hpp>

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <vector>

using namespace ghostnote::core;

namespace {
/// The note a drum entry makes for stroke `id`: its output key, and the id when the key alone
/// does not say it.
Note stroke(int id) {
    const DrumSound sound = drumSound(id);
    Note note{.pitch = Pitch::fromMidi(sound.output)};
    if (id != sound.output) {
        note.drumArticulation = static_cast<std::uint8_t>(id);
    }
    return note;
}
} // namespace

TEST_CASE("Percussion lane: a lane and its key answer each other", "[core][percussion]") {
    const auto pieces = drumPieces();
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        const int lane = static_cast<int>(i) + 1;
        CAPTURE(lane);
        CHECK(drumLaneOf(pieces[i].key) == lane);
        CHECK(drumLaneKeyAt(lane) == pieces[i].key);
    }
    // Outside the lanes there is none, not the first.
    CHECK(drumLaneKeyAt(0) == 0);
    CHECK(drumLaneKeyAt(-3) == 0);
    CHECK(drumLaneKeyAt(static_cast<int>(pieces.size()) + 1) == 0);
    CHECK(drumLaneOf(63) == 0); // a conga
    CHECK(drumLaneOf(0) == 0);
    CHECK(drumLaneOf(-1) == 0);
}

TEST_CASE("Percussion lane: a note's lane is its stroke's, not its key's", "[core][percussion]") {
    const int snare = drumLaneOf(38);
    const int closedHat = drumLaneOf(42);
    const int openHat = drumLaneOf(46);
    REQUIRE(snare > 0);
    REQUIRE(closedHat > 0);
    REQUIRE(openHat > 0);
    // A rimshot sounds key 40 and lies with the snare; by its key it would have no lane.
    CHECK(drumLane(stroke(91)) == snare);
    CHECK(drumLaneOf(stroke(91).pitch.midiNumber()) == 0);
    // A half-open hi-hat sounds key 46 and lies with the closed one; by its key it would be
    // in the open hi-hat's.
    CHECK(drumLane(stroke(92)) == closedHat);
    CHECK(drumLaneOf(stroke(92).pitch.midiNumber()) == openHat);
    // The open hi-hat, the ride bell and the side stick keep lanes of their own.
    CHECK(drumLane(stroke(46)) == openHat);
    CHECK(drumLane(stroke(53)) == drumLaneOf(53));
    CHECK(drumLane(stroke(37)) == drumLaneOf(37));
    // A variant is in its piece's lane: the choked crash is in the crash's.
    CHECK(drumLane(stroke(97)) == drumLaneOf(49));
    // Every id with a lane has the lane of its lane key.
    for (int id = 0; id < 128; ++id) {
        CAPTURE(id);
        CHECK(drumLane(stroke(id)) == drumLaneOf(drumLaneKey(stroke(id))));
    }
}

TEST_CASE("Percussion lane: a note the kit has no lane for is after the lanes",
          "[core][percussion]") {
    const std::size_t lanes = drumPieces().size();
    for (const int id : {63, 64, 60, 70, 82, 56, 0}) {
        CAPTURE(id);
        CHECK(drumLane(stroke(id)) == 0);
        CHECK(drumLaneOrder(stroke(id)) == lanes);
    }
    std::vector<Note> notes{stroke(63), stroke(49), stroke(38), stroke(91), stroke(60)};
    std::ranges::stable_sort(notes, {}, [](const Note& n) { return drumLaneOrder(n); });
    CHECK(drumId(notes[0]) == 49);
    CHECK(drumId(notes[1]) == 38);
    CHECK(drumId(notes[2]) == 91);
    CHECK(drumId(notes[3]) == 63); // unlaned notes keep their order, after the lanes
    CHECK(drumId(notes[4]) == 60);
    CHECK(drumLaneOrder(stroke(49)) == 0); // the crash is the first lane
}
