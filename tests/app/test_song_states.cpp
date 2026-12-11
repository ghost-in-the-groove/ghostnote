// SPDX-License-Identifier: AGPL-3.0-or-later
// The song being edited and which of its states each follower holds
// (ADR-0284): steps and deliveries in any order, without an event loop.
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/song.hpp>

#include "song_states.hpp"
#include <catch2/catch_test_macros.hpp>

#include <initializer_list>
#include <memory>

namespace {

using ghostnote::app::SongStates;
using Follower = SongStates::Follower;
using ghostnote::core::Changes;

constexpr Changes kNotation{.notation = true, .sound = false};
constexpr Changes kSound{.notation = false, .sound = true};
// What a track's mix or the named loops change: neither is drawn or sequenced.
constexpr Changes kNeither{.notation = false, .sound = false};
constexpr Changes kBoth{};

// A state of a song: each call makes another, told apart by its address.
SongStates::Song state() {
    return std::make_shared<const ghostnote::core::Song>();
}

} // namespace

TEST_CASE("song states: pages laid out before a change of the mix leave the song as it is") {
    SongStates states;
    states.replace(state(), 0);
    states.made(Follower::Pages, states.now());
    states.edit(state(), 1, kNotation);
    const SongStates::State asked = states.ask(Follower::Pages);
    const SongStates::Song mixed = state();
    states.edit(mixed, 2, kNeither);

    // The layout of the first edit comes after the second one.
    states.made(Follower::Pages, asked);
    CHECK(states.song() == mixed);
    CHECK(states.now().song == mixed);
    CHECK(states.now().revision == 2);
    CHECK(states.follows(Follower::Pages));
    CHECK(states.followed(Follower::Pages) == mixed);
    CHECK_FALSE(states.asked(Follower::Pages).has_value());
}

TEST_CASE("song states: pages show the state laid out until the layout of a new notation comes") {
    SongStates states;
    const SongStates::Song opened = state();
    states.replace(opened, 0);
    CHECK_FALSE(states.follows(Follower::Pages));
    CHECK(states.followed(Follower::Pages) == nullptr);
    states.made(Follower::Pages, states.now());
    CHECK(states.followed(Follower::Pages) == opened);

    const SongStates::Song noted = state();
    states.edit(noted, 1, kNotation);
    const SongStates::State asked = states.ask(Follower::Pages);
    CHECK_FALSE(states.follows(Follower::Pages));
    CHECK(states.followed(Follower::Pages) == opened);
    REQUIRE(states.asked(Follower::Pages).has_value());
    CHECK(states.asked(Follower::Pages)->song == noted);

    states.made(Follower::Pages, asked);
    CHECK(states.follows(Follower::Pages));
    CHECK(states.followed(Follower::Pages) == noted);
}

TEST_CASE(
    "song states: the sequence plays the last state it was made of while new sound is built") {
    SongStates states;
    states.replace(state(), 0);
    states.made(Follower::Sequence, states.now());
    const SongStates::Song titled = state();
    states.edit(titled, 1, kNotation); // drawn, not heard
    CHECK(states.follows(Follower::Sequence));
    CHECK(states.followed(Follower::Sequence) == titled);

    states.edit(state(), 2, kSound);
    const SongStates::State asked = states.ask(Follower::Sequence);
    const SongStates::Song mixed = state();
    states.edit(mixed, 3, kNeither);
    CHECK_FALSE(states.follows(Follower::Sequence));
    CHECK(states.followed(Follower::Sequence) == titled);
    CHECK(states.asked(Follower::Sequence).has_value());

    states.made(Follower::Sequence, asked);
    CHECK(states.follows(Follower::Sequence));
    CHECK(states.followed(Follower::Sequence) == mixed);
    CHECK_FALSE(states.asked(Follower::Sequence).has_value());
}

TEST_CASE("song states: what was asked and failed is no longer awaited") {
    SongStates states;
    states.replace(state(), 0);
    states.edit(state(), 1, kSound);
    states.ask(Follower::Sequence);
    states.drop(Follower::Sequence);
    CHECK_FALSE(states.asked(Follower::Sequence).has_value());
    CHECK_FALSE(states.follows(Follower::Sequence));
}

TEST_CASE("song states: a preview's pages show its song, and the song laid out again follows") {
    SongStates states;
    const SongStates::Song shown = state();
    states.replace(shown, 0);
    states.made(Follower::Pages, states.now());

    const SongStates::Song preview = state();
    states.made(Follower::Pages, SongStates::State{.song = preview});
    CHECK(states.song() == shown);
    CHECK_FALSE(states.follows(Follower::Pages));
    CHECK(states.followed(Follower::Pages) == preview);

    // The preview cancelled: the song as it is, laid out again.
    states.made(Follower::Pages, states.ask(Follower::Pages));
    CHECK(states.follows(Follower::Pages));
    CHECK(states.followed(Follower::Pages) == shown);
}

TEST_CASE("song states: nothing made of the song before follows another song") {
    SongStates states;
    const SongStates::Song before = state();
    states.replace(before, 0);
    states.made(Follower::Pages, states.now());
    states.made(Follower::Sequence, states.now());
    states.edit(state(), 1, kBoth);
    states.ask(Follower::Sequence);

    const SongStates::Song opened = state();
    states.replace(opened, 0);
    CHECK(states.song() == opened);
    CHECK(states.now().revision == 0);
    CHECK_FALSE(states.asked(Follower::Sequence).has_value());
    for (const Follower follower : {Follower::Pages, Follower::Sequence}) {
        CHECK_FALSE(states.follows(follower));
        CHECK(states.followed(follower) == before);
    }

    // Opening builds its sequence with its pages.
    states.made(Follower::Sequence, states.now());
    CHECK(states.followed(Follower::Sequence) == opened);
}

TEST_CASE("song states: the recovery copy holds the state written, which undo can return to") {
    SongStates states;
    states.replace(state(), 0);
    CHECK_FALSE(states.copyMayExist());
    states.edit(state(), 1, kNotation);
    const SongStates::State written = states.startCopy();
    CHECK(states.copyHoldsNow());
    CHECK(states.copyEnded(written, true));

    states.edit(state(), 2, kNotation);
    CHECK_FALSE(states.copyHoldsNow());
    states.edit(state(), 1, kNotation); // undone: back to the state written
    CHECK(states.copyHoldsNow());

    // Another song, whose revisions start again: the copy holds the song
    // before until it is removed.
    states.replace(state(), 1);
    CHECK(states.copyMayExist());
    CHECK_FALSE(states.copyHoldsNow());
    states.copyRemoved();
    CHECK_FALSE(states.copyMayExist());
}

TEST_CASE("song states: a written recovery copy releases its song snapshot") {
    SongStates states;
    states.replace(state(), 0);
    states.edit(state(), 1, kBoth);
    const std::weak_ptr<const ghostnote::core::Song> snapshot = states.song();
    {
        const SongStates::State writing = states.startCopy();
        states.edit(state(), 2, kBoth);
        REQUIRE_FALSE(snapshot.expired());
        REQUIRE(states.copyEnded(writing, true));
    }

    CHECK(snapshot.expired());
    CHECK(states.copyMayExist());
    CHECK_FALSE(states.copyHoldsNow());
    states.edit(state(), 1, kBoth); // undo to the saved revision
    CHECK(states.copyHoldsNow());
}

TEST_CASE("song states: a failed copy may still need removal; a removed copy is dropped") {
    SongStates states;
    states.replace(state(), 0);
    states.edit(state(), 1, kBoth);
    const SongStates::State failed = states.startCopy();
    CHECK_FALSE(states.copyEnded(failed, false));
    CHECK_FALSE(states.copyHoldsNow());
    CHECK(states.copyMayExist());

    const SongStates::State removed = states.startCopy();
    states.copyRemoved();
    CHECK_FALSE(states.copyEnded(removed, true));
    CHECK_FALSE(states.copyMayExist());
}
