// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/song_outline.hpp>

#include <catch2/catch_test_macros.hpp>

using namespace ghostnote::core;

namespace {

void keyFrom(Song& song, std::size_t first, const KeySignature& key) {
    for (std::size_t m = first; m < song.measureCount(); ++m) {
        song.measureHeader(m).keySignature = key;
    }
}

} // namespace

TEST_CASE("Song outline: sections with their measures and what changes where they start",
          "[core][outline]") {
    Song song;
    song.appendMeasures(12);
    song.measureHeader(0).section = "Intro";
    song.measureHeader(4).section = "Solo";
    song.measureHeader(4).tempoChanges = {{.tempo = Tempo(126)}};
    keyFrom(song, 4, KeySignature(0, KeyMode::Minor));

    CHECK(songOutline(song) ==
          std::vector<OutlineRow>{{.measure = 0, .last = 3, .section = "Intro"},
                                  {.measure = 4,
                                   .last = 11,
                                   .section = "Solo",
                                   .tempo = Tempo(126),
                                   .key = KeySignature(0, KeyMode::Minor)}});
}

TEST_CASE("Song outline: a change inside a section is a row, and leaves the section whole",
          "[core][outline]") {
    Song song;
    song.appendMeasures(8);
    song.measureHeader(2).section = "Verse";
    song.measureHeader(5).timeSignature = TimeSignature(3, 4);
    // Before the first section, too.
    song.measureHeader(1).tempoChanges = {{.tempo = Tempo(90)},
                                          {.offset = Fraction(1, 2), .tempo = Tempo(80)}};

    CHECK(songOutline(song) ==
          std::vector<OutlineRow>{{.measure = 1, .last = 1, .tempo = Tempo(80)},
                                  {.measure = 2, .last = 7, .section = "Verse"},
                                  {.measure = 5, .last = 5, .time = TimeSignature(3, 4)},
                                  {.measure = 6, .last = 6, .time = TimeSignature(4, 4)}});
}

TEST_CASE("Song outline: what the song starts with, or has already, is no change",
          "[core][outline]") {
    CHECK(songOutline(Song{}).empty());

    Song song;
    song.appendMeasures(4);
    // As Guitar Pro files write the first tempo.
    song.measureHeader(0).tempoChanges = {{.tempo = Tempo(140)}};
    song.measureHeader(2).tempoChanges = {{.tempo = Tempo(140)}};
    CHECK(songOutline(song).empty());
}
