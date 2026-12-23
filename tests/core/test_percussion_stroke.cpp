// SPDX-License-Identifier: AGPL-3.0-or-later
// What a percussion stroke is, said once in core (ADR-0470): the row of every
// id has a name, a group, a place on the staff, a head, a foot and what it
// stops, and a variant sits where its piece sits. A new stroke fails here
// until its row says all of it.
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/percussion.hpp>

#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>

using namespace ghostnote::core;

namespace {
bool hasRow(int id) {
    return drumKnown(id);
}
// The strokes that are written somewhere of their own, not with their piece.
bool placedOnItsOwn(int id) {
    static const std::set<int> own{31,  37,  91,  92,  93,  94,  95,  96, 97, 98, 104, 105,
                                   106, 107, 108, 109, 110, 126, 127, 46, 53, 62, 99,  102};
    return own.contains(id);
}
} // namespace

TEST_CASE("Percussion stroke: every id has a place, a head and a group", "[core][percussion]") {
    int rows = 0;
    for (int id = 0; id < 128; ++id) {
        const DrumSound sound = drumSound(id);
        CAPTURE(id);
        CHECK(sound.group < DrumGroup::Count);
        CHECK_FALSE(sound.name.empty());
        CHECK(sound.output >= 0);
        CHECK(sound.output < 128);
        CHECK(sound.piece >= 0);
        CHECK(sound.piece < 128);
        CHECK(sound.step >= -3);
        CHECK(sound.step <= 9);
        CHECK(static_cast<int>(sound.head) <= static_cast<int>(DrumHead::CircleX));
        // A piece is a stroke of its own: its piece is itself.
        CHECK(drumSound(sound.piece).piece == sound.piece);
        // Cutting names a key the kit plays.
        if (sound.cuts != 0) {
            CHECK(hasRow(sound.cuts));
        }
        if (hasRow(id)) {
            ++rows;
            CHECK(drumSound(sound.piece).name != "Unmapped");
        }
    }
    CHECK(rows == 95);
}

TEST_CASE("Percussion stroke: a variant sits with its piece unless it has a place of its own",
          "[core][percussion]") {
    for (int id = 0; id < 128; ++id) {
        const DrumSound sound = drumSound(id);
        if (!hasRow(id) || sound.piece == id || placedOnItsOwn(id)) {
            continue;
        }
        const DrumSound piece = drumSound(sound.piece);
        CAPTURE(id, sound.piece);
        CHECK(sound.step == piece.step);
        CHECK(sound.head == piece.head);
        CHECK(sound.foot == piece.foot);
    }
    // The cowbell tips were drawn on the middle line; their pieces are a diamond
    // above the second space.
    for (const int tip : {100, 101, 103}) {
        const DrumSound sound = drumSound(tip);
        CAPTURE(tip);
        CHECK(sound.step == 1);
        CHECK(sound.head == DrumHead::Diamond);
    }
    // The alternate side stick is written as the side stick is.
    CHECK(drumSound(31).step == drumSound(37).step);
    CHECK(drumSound(31).head == DrumHead::CircleX);
}

TEST_CASE("Percussion stroke: where the usual kit is written", "[core][percussion]") {
    const auto expect = [](int id, int step, DrumHead head, bool foot) {
        const DrumSound sound = drumSound(id);
        CAPTURE(id);
        CHECK(sound.step == step);
        CHECK(sound.head == head);
        CHECK(sound.foot == foot);
    };
    expect(36, 7, DrumHead::Normal, true);   // kick: first space below, a foot
    expect(38, 3, DrumHead::Normal, false);  // snare
    expect(37, 3, DrumHead::CircleX, false); // side stick
    expect(91, 3, DrumHead::Diamond, false); // rimshot
    expect(42, -1, DrumHead::X, false);      // closed hi-hat
    expect(92, -1, DrumHead::Diamond, false);
    expect(44, 9, DrumHead::X, true);        // hi-hat pedal: a foot, below the staff
    expect(51, 0, DrumHead::X, false);       // ride
    expect(53, 0, DrumHead::Diamond, false); // ride bell
    expect(49, -2, DrumHead::X, false);      // crash
    expect(55, -3, DrumHead::X, false);      // splash
    expect(43, 5, DrumHead::Normal, false);  // floor tom
    // An id with no row: the middle line, a normal head, no foot.
    for (const int id : {0, 3, 26, 88, 90, 121}) {
        CAPTURE(id);
        CHECK_FALSE(hasRow(id));
        expect(id, 4, DrumHead::Normal, false);
        CHECK(drumSound(id).output == id);
        CHECK(drumSound(id).piece == id);
    }
    // Outside the MIDI range is the same unmapped stroke, not a crash.
    CHECK(drumSound(-1).step == 4);
    CHECK(drumSound(500).step == 4);
}

TEST_CASE("Percussion stroke: a position on the staff reads back to a key", "[core][percussion]") {
    for (int id = 35; id <= 81; ++id) {
        if (!hasRow(id)) {
            continue;
        }
        const DrumSound sound = drumSound(id);
        const int back = drumIdAt(sound.step, sound.head);
        CAPTURE(id, back);
        REQUIRE(back >= 35);
        REQUIRE(back <= 81);
        CHECK(drumSound(back).step == sound.step);
        CHECK(drumSound(back).head == sound.head);
        // The first key written there reads back as itself.
        CHECK(drumIdAt(drumSound(back).step, drumSound(back).head) == back);
    }
    CHECK(drumIdAt(3, DrumHead::Normal) == 38);
    CHECK(drumIdAt(7, DrumHead::Normal) == 35);
    CHECK(drumIdAt(-1, DrumHead::X) == 42);
    // A head the row does not know at that place falls back to the place alone.
    CHECK(drumIdAt(3, DrumHead::X) == 37);
    CHECK(drumIdAt(100, DrumHead::Normal) == -1);
}

TEST_CASE("Percussion stroke: what a stroke stops", "[core][percussion]") {
    // General MIDI's exclusive hi-hat class: a closed, pedal, half-open or new open
    // hat stops the open hat that rings.
    for (const int id : {42, 44, 46, 92}) {
        CAPTURE(id);
        CHECK(drumSound(id).cuts == 46);
        CHECK_FALSE(drumSound(id).silent);
    }
    CHECK(drumSound(80).cuts == 81);
    CHECK(drumSound(81).cuts == 0);
    // A choke stops its piece's sound and plays none.
    CHECK(drumSound(94).cuts == 51);
    CHECK(drumSound(95).cuts == 55);
    CHECK(drumSound(96).cuts == 52);
    CHECK(drumSound(97).cuts == 49);
    CHECK(drumSound(98).cuts == 57);
    for (int id = 0; id < 128; ++id) {
        CAPTURE(id);
        CHECK(drumChoke(id) == (id >= 94 && id <= 98));
        CHECK(drumChoke(id) == drumSound(id).silent);
        if (drumSound(id).silent) {
            // It cuts the output of the piece it is a choke of.
            CHECK(drumSound(id).cuts == drumSound(drumSound(id).piece).output);
        }
    }
    // The kick, the snare and the toms stop nothing.
    for (const int id : {36, 38, 41, 43, 45, 47, 48, 50, 51, 49}) {
        CHECK(drumSound(id).cuts == 0);
    }
}

TEST_CASE("Percussion stroke: a kit piece is called what its stroke is", "[core][percussion]") {
    std::set<int> keys;
    for (const DrumPiece& piece : drumPieces()) {
        CAPTURE(piece.key);
        CHECK(keys.insert(piece.key).second);
        CHECK(piece.name == drumSound(piece.key).name);
    }
    CHECK(drumPieces().size() == 12);
    CHECK(drumPieces().front().name == "High crash");
}

TEST_CASE("Percussion stroke: open and muted strokes have a sign over their note",
          "[core][percussion]") {
    CHECK(drumSound(46).mark == DrumMark::Open);
    CHECK(drumSound(42).mark == DrumMark::None);
    CHECK(drumSound(38).mark == DrumMark::None);
    CHECK(drumSound(80).mark == DrumMark::Closed); // a muted triangle
    CHECK(drumSound(81).mark == DrumMark::None);   // an open one
}
