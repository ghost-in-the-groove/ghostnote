// SPDX-License-Identifier: AGPL-3.0-or-later
// Where a tuplet group closes (tuplet_group.hpp): the one rule, checked on the
// groups that the score, the piano roll and MusicXML once split differently.
#include <ghostnote/core/duration.hpp>
#include <ghostnote/core/tuplet_group.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <initializer_list>
#include <utility>
#include <vector>

using namespace ghostnote::core;

namespace {

/// A beat in a 3:2 triplet: e, s, q (undotted) or a dotted value.
Duration t(NoteValue value, int dots = 0) {
    return Duration(value, dots, Tuplet(3, 2));
}

/// The indexes at which the group closes.
std::vector<std::size_t> closings(std::initializer_list<Duration> beats) {
    TupletGroupCloser closer;
    std::vector<std::size_t> at;
    std::size_t i = 0;
    for (const Duration& beat : beats) {
        if (closer.add(beat)) {
            at.push_back(i);
        }
        ++i;
    }
    return at;
}

} // namespace

TEST_CASE("core.tuplet_group: a triplet closes where its written length makes a power-of-two unit",
          "[tuplet]") {
    using V = NoteValue;
    using Closings = std::vector<std::size_t>;
    CHECK(closings({t(V::Eighth), t(V::Eighth), t(V::Eighth)}) == Closings{2});
    CHECK(closings({t(V::Eighth), t(V::Eighth), t(V::Sixteenth), t(V::Sixteenth)}) ==
          Closings{3});
    CHECK(closings({t(V::Sixteenth), t(V::Sixteenth), t(V::Eighth), t(V::Eighth)}) ==
          Closings{3});
    CHECK(closings({t(V::Quarter), t(V::Quarter), t(V::Sixteenth), t(V::Eighth),
                    t(V::Sixteenth)}) == Closings{4});
    CHECK(closings({t(V::Eighth, 1), t(V::Eighth, 1), t(V::Eighth), t(V::Eighth),
                    t(V::Eighth)}) == Closings{1, 4});
    CHECK(closings({t(V::Quarter, 1), t(V::Quarter, 1), t(V::Quarter, 1)}) == Closings{1, 2});
}

TEST_CASE("core.tuplet_group: a closed group starts afresh and reset forgets an open one",
          "[tuplet]") {
    TupletGroupCloser closer;
    CHECK_FALSE(closer.add(t(NoteValue::Eighth)));
    closer.reset();
    CHECK_FALSE(closer.add(t(NoteValue::Eighth)));
    CHECK_FALSE(closer.add(t(NoteValue::Eighth)));
    CHECK(closer.add(t(NoteValue::Eighth)));
    CHECK_FALSE(closer.add(t(NoteValue::Eighth)));
}
