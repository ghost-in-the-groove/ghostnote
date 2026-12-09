// SPDX-License-Identifier: AGPL-3.0-or-later
// The tempo changes a file gives, settled by one rule for every format.
#include <ghostnote/core/song.hpp>
#include <ghostnote/core/tempo_changes.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <cstddef>
#include <optional>
#include <vector>

using ghostnote::core::Duration;
using ghostnote::core::Fraction;
using ghostnote::core::NoteValue;
using ghostnote::core::PlacedTempo;
using ghostnote::core::ReadTempo;
using ghostnote::core::SettledTempos;
using ghostnote::core::Song;
using ghostnote::core::Tempo;
using ghostnote::core::TempoChange;
using ghostnote::core::TimeSignature;

namespace {

// Four measures of 4/4, the third in 3/4.
Song fourMeasures() {
    Song song;
    song.appendMeasures(4);
    song.measureHeader(2).timeSignature = TimeSignature(3, 4);
    return song;
}

ReadTempo at(std::size_t measure, Fraction offset, double bpm, bool gradual = false) {
    return {.measure = measure, .offset = offset, .bpm = bpm, .gradual = gradual};
}

PlacedTempo placed(std::size_t measure, Fraction offset, Tempo tempo, bool gradual = false) {
    return {.measure = measure,
            .change = TempoChange{.offset = offset, .tempo = tempo, .gradual = gradual}};
}

SettledTempos settle(const Song& song, const std::vector<ReadTempo>& read) {
    return ghostnote::core::settleTempoChanges(song, read);
}

} // namespace

TEST_CASE("Tempo changes settled: one at the very start is the song's start tempo",
          "[core][tempo changes]") {
    Song song = fourMeasures();
    song.setStartTempo(Tempo(90));
    // Nothing read: the song's own start tempo.
    CHECK(settle(song, {}).start == Tempo(90));

    const SettledTempos settled =
        settle(song, {at(0, {}, 100), at(1, {}, 80),
                      ReadTempo{.bpm = 70, .beatUnit = Duration(NoteValue::Quarter, 1)}});
    // The last at the start counts, its beat unit with it.
    CHECK(settled.start == Tempo(70, Duration(NoteValue::Quarter, 1)));
    CHECK(settled.changes == std::vector{placed(1, {}, Tempo(80))});
    CHECK(settled.clamped.empty());
    CHECK(settled.dropped.empty());
}

TEST_CASE("Tempo changes settled: a gradual one at the start sets it and stays",
          "[core][tempo changes]") {
    const Song song = fourMeasures();
    const SettledTempos settled = settle(song, {at(0, {}, 72, true), at(1, {}, 96)});
    CHECK(settled.start == Tempo(72));
    CHECK(settled.changes == std::vector{placed(0, {}, Tempo(72), true), placed(1, {}, Tempo(96))});

    // A sudden one read after it at the start: its tempo counts, the ramp stays.
    const SettledTempos both = settle(song, {at(0, {}, 72, true), at(0, {}, 80)});
    CHECK(both.start == Tempo(80));
    CHECK(both.changes == std::vector{placed(0, {}, Tempo(80), true)});
}

TEST_CASE("Tempo changes settled: in order of place, the last at a place counts",
          "[core][tempo changes]") {
    const Song song = fourMeasures();
    const SettledTempos settled =
        settle(song, {at(3, Fraction(1, 2), 140), at(1, Fraction(1, 4), 90), at(1, {}, 100),
                      at(1, Fraction(1, 4), 95), at(3, Fraction(1, 2), 150)});
    CHECK(settled.start == Tempo{});
    CHECK(settled.changes == std::vector{placed(1, {}, Tempo(100)),
                                         placed(1, Fraction(1, 4), Tempo(95)),
                                         placed(3, Fraction(1, 2), Tempo(150))});
}

TEST_CASE("Tempo changes settled: one outside the song's measures changes nothing",
          "[core][tempo changes]") {
    const Song song = fourMeasures();
    const SettledTempos settled =
        settle(song, {at(4, {}, 100),              // past the last measure
                      at(2, Fraction(3, 4), 100),  // at the end of a 3/4 measure
                      at(1, Fraction(-1, 8), 100), // before the start of its own
                      at(2, Fraction(1, 2), 60)});
    CHECK(settled.changes == std::vector{placed(2, Fraction(1, 2), Tempo(60))});
    CHECK(settled.clamped.empty());
    CHECK(settled.dropped.empty());

    // The very start is the song's even with no measures yet.
    CHECK(settle(Song{}, {at(0, {}, 66)}).start == Tempo(66));
}

TEST_CASE("Tempo changes settled: a tempo out of range is clamped, one that is no speed dropped",
          "[core][tempo changes]") {
    const Song song = fourMeasures();
    const SettledTempos settled =
        settle(song, {at(0, {}, 5), at(1, {}, 1500), at(1, Fraction(1, 4), 0), at(2, {}, -40),
                      at(3, {}, std::nan("")), at(3, Fraction(1, 2), 999.5)});
    CHECK(settled.start == Tempo(Tempo::kMinBpm));
    CHECK(settled.changes == std::vector{placed(1, {}, Tempo(Tempo::kMaxBpm)),
                                         placed(3, Fraction(1, 2), Tempo(Tempo::kMaxBpm))});
    CHECK(settled.clamped == std::vector<std::size_t>{0, 1, 3});
    CHECK(settled.dropped == std::vector<std::size_t>{1, 2, 3});

    // A dropped one is not read: the one before it at its place counts.
    const SettledTempos kept = settle(song, {at(1, {}, 80), at(1, {}, 0)});
    CHECK(kept.changes == std::vector{placed(1, {}, Tempo(80))});
    CHECK(kept.dropped == std::vector<std::size_t>{1});
}

TEST_CASE("Tempo changes settled: one with no tempo of its own takes the tempo in force",
          "[core][tempo changes]") {
    Song song = fourMeasures();
    song.setStartTempo(Tempo(100));
    const ReadTempo ramp{.measure = 0, .offset = Fraction(1, 2), .gradual = true};
    const SettledTempos settled = settle(
        song, {ramp, at(1, {}, 60), ReadTempo{.measure = 2, .gradual = true}, at(3, {}, 80)});
    CHECK(settled.changes == std::vector{placed(0, Fraction(1, 2), Tempo(100), true),
                                         placed(1, {}, Tempo(60)), placed(2, {}, Tempo(60), true),
                                         placed(3, {}, Tempo(80))});

    // At a place with a tempo read: the tempo counts, and the change is gradual.
    const SettledTempos joined =
        settle(song, {ReadTempo{.measure = 1, .gradual = true}, at(1, {}, 70)});
    CHECK(joined.changes == std::vector{placed(1, {}, Tempo(70), true)});
    const SettledTempos before =
        settle(song, {at(1, {}, 70), ReadTempo{.measure = 1, .gradual = true}});
    CHECK(before.changes == joined.changes);

    // At the start: the song's start tempo, gradual from there.
    const SettledTempos fromStart = settle(song, {ReadTempo{.gradual = true}});
    CHECK(fromStart.start == Tempo(100));
    CHECK(fromStart.changes == std::vector{placed(0, {}, Tempo(100), true)});
}

TEST_CASE("Tempo changes settled: one that repeats the tempo in force stays",
          "[core][tempo changes]") {
    const Song song = fourMeasures();
    const SettledTempos settled = settle(song, {at(0, {}, 120), at(1, {}, 120), at(2, {}, 120)});
    CHECK(settled.changes == std::vector{placed(1, {}, Tempo(120)), placed(2, {}, Tempo(120))});
}
