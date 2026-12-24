// SPDX-License-Identifier: AGPL-3.0-or-later
// Named loops (ADR-0197): passages saved with the song to practise, which
// stay on their measures when measures come and go.
#include <ghostnote/core/commands.hpp>
#include <ghostnote/core/document.hpp>
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <cstddef>
#include <memory>
#include <stdexcept>
#include <utility>
#include <vector>

using namespace ghostnote::core;

namespace {

Song songOf(std::size_t measures) {
    Song song;
    song.appendMeasures(measures);
    song.addTrack(Track::fromPreset(*findInstrumentPreset("electric-guitar")));
    return song;
}

NamedLoop loop(const char* name, std::size_t first, std::size_t last) {
    return NamedLoop{.name = name, .first = first, .last = last};
}

} // namespace

TEST_CASE("Named loops: kept in the song's order, and checked", "[core][loops]") {
    Song song = songOf(10);
    CHECK(song.loops().empty());
    song.setLoops({loop("Solo", 6, 9), loop("Riff", 0, 1), loop("Bridge", 4, 5)});
    CHECK(song.loops() ==
          std::vector<NamedLoop>{loop("Riff", 0, 1), loop("Bridge", 4, 5), loop("Solo", 6, 9)});

    const std::vector<NamedLoop> kept = song.loops();
    CHECK_THROWS_AS(song.setLoops({loop("", 0, 1)}), std::invalid_argument);
    CHECK_THROWS_AS(song.setLoops({loop("A", 0, 1), loop("A", 2, 3)}), std::invalid_argument);
    // Of two repeated names, the error names the one that starts first.
    CHECK_THROWS_WITH(
        song.setLoops({loop("B", 4, 5), loop("A", 0, 1), loop("B", 6, 7), loop("A", 8, 9)}),
        "Song: two loops are named \"A\"");
    CHECK_THROWS_AS(song.setLoops({loop("A", 3, 2)}), std::invalid_argument);
    CHECK_THROWS_AS(song.setLoops({loop("A", 8, 10)}), std::invalid_argument);
    CHECK(song.loops() == kept);
    song.setLoops({});
    CHECK(song.loops().empty());
}

TEST_CASE("Named loops: measures inserted move them or make them longer", "[core][loops]") {
    Song song = songOf(10);
    song.setLoops({loop("Before", 0, 1), loop("Around", 2, 5), loop("After", 6, 9)});
    song.insertMeasures(3, 2); // inside "Around", before "After"
    CHECK(song.loops() ==
          std::vector<NamedLoop>{loop("Before", 0, 1), loop("Around", 2, 7), loop("After", 8, 11)});
    song.insertMeasures(2); // just before "Around": it moves
    CHECK(song.loops().at(1) == loop("Around", 3, 8));
    song.insertMeasures(song.measureCount()); // after them all
    CHECK(song.loops().back() == loop("After", 9, 12));
}

TEST_CASE("Named loops: measures removed take them shorter, or away", "[core][loops]") {
    Song song = songOf(12);
    song.setLoops({loop("Head", 0, 3), loop("Inside", 5, 6), loop("Tail", 7, 11)});
    // Measures 3 to 7: the end of "Head", all of "Inside", the start of "Tail".
    song.removeMeasures(3, 5);
    CHECK(song.loops() == std::vector<NamedLoop>{loop("Head", 0, 2), loop("Tail", 3, 6)});
    song.removeMeasures(0, 1);
    CHECK(song.loops() == std::vector<NamedLoop>{loop("Head", 0, 1), loop("Tail", 2, 5)});
}

TEST_CASE("Named loops: one saved under a name it has replaces it", "[core][loops]") {
    Document doc(songOf(8));
    auto save = saveLoop(doc.song(), loop("Verse", 2, 3));
    REQUIRE(save != nullptr);
    CHECK(save->name() == "Save loop");
    doc.execute(std::move(save));
    doc.execute(saveLoop(doc.song(), loop("Chorus", 4, 7)));
    doc.execute(saveLoop(doc.song(), loop("Verse", 0, 3)));
    CHECK(doc.song().loops() == std::vector<NamedLoop>{loop("Verse", 0, 3), loop("Chorus", 4, 7)});
    CHECK(saveLoop(doc.song(), loop("Verse", 0, 3)) == nullptr); // has it already
    CHECK_THROWS_AS(saveLoop(doc.song(), loop("", 0, 1)), std::invalid_argument);
    CHECK_THROWS_AS(saveLoop(doc.song(), loop("Coda", 6, 8)), std::invalid_argument);

    auto remove = removeLoop(doc.song(), "Verse");
    REQUIRE(remove != nullptr);
    CHECK(remove->name() == "Remove loop");
    doc.execute(std::move(remove));
    CHECK(doc.song().loops() == std::vector<NamedLoop>{loop("Chorus", 4, 7)});
    CHECK(removeLoop(doc.song(), "Verse") == nullptr);
    doc.undo();
    CHECK(doc.song().loops().size() == 2);
}

TEST_CASE("Named loops: saved, and put back by undo", "[core][loops]") {
    Document doc(songOf(8));
    auto save =
        std::make_unique<SetLoops>(std::vector<NamedLoop>{loop("Verse", 2, 3)}, "Save loop");
    CHECK(save->name() == "Save loop");
    CHECK_FALSE(save->changes().notation);
    CHECK_FALSE(save->changes().sound);
    doc.execute(std::move(save));
    CHECK(doc.song().loops() == std::vector<NamedLoop>{loop("Verse", 2, 3)});
    doc.undo();
    CHECK(doc.song().loops().empty());
    doc.redo();

    // Removing measures takes the loop away; undo brings it back as it was.
    doc.execute(std::make_unique<RemoveMeasures>(1, 4));
    CHECK(doc.song().loops().empty());
    doc.undo();
    CHECK(doc.song().loops() == std::vector<NamedLoop>{loop("Verse", 2, 3)});
    doc.execute(std::make_unique<InsertMeasures>(3, 2));
    CHECK(doc.song().loops() == std::vector<NamedLoop>{loop("Verse", 2, 5)});
    doc.undo();
    CHECK(doc.song().loops() == std::vector<NamedLoop>{loop("Verse", 2, 3)});
}
