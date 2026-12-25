// SPDX-License-Identifier: AGPL-3.0-or-later
#include "songs_to_edit.hpp"
#include <catch2/catch_test_macros.hpp>

TEST_CASE("Batch insertion and copying use the active document history", "[app][measure_batch]") {
    ghostnote::app::testing::SongToEdit song("new");
    auto& score = song.score;
    CHECK_FALSE(score.applyMeasureBatch(0, 513));
    CHECK_FALSE(score.applyMeasureBatch(3, 1));
    CHECK(score.measureBatchTotal(1, 2) == 10);
    REQUIRE(score.applyMeasureBatch(1, 2));
    REQUIRE(song.laidOut());
    CHECK(score.measureCount() == 10);
    CHECK(score.caretMeasure() == 1);
    score.undo();
    REQUIRE(song.laidOut());
    REQUIRE(score.applyMeasureBatch(2, 1));
    REQUIRE(song.laidOut());
    CHECK(score.measureCount() == 9);
    score.undo();
    REQUIRE(song.laidOut());
    score.selectAll();
    CHECK(score.measureBatchTotal(3, 2) == 24);
    REQUIRE(score.applyMeasureBatch(3, 2));
    REQUIRE(song.laidOut());
    CHECK(score.measureCount() == 24);
    score.undo();
    REQUIRE(song.laidOut());
    CHECK(song.unchanged());
}
