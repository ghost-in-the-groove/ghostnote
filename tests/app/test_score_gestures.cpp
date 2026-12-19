// SPDX-License-Identifier: AGPL-3.0-or-later
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include <QRectF>
#include <catch2/catch_test_macros.hpp>

using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;

TEST_CASE("Score gestures select one measure and extend across the original anchor") {
    SongToEdit song("new");
    auto& score = song.score;
    REQUIRE(song.laidOut());
    const QRectF box = score.measureBox(0, 2);
    REQUIRE(box.isValid());
    CHECK(score.measureUnder(0, box.center().x(), box.center().y()) == 2);
    CHECK(score.measureUnder(-1, 0, 0) == -1);
    score.selectMeasure(2, false);
    REQUIRE(score.hasSelection());
    CHECK(score.selectionFirst() == 2);
    CHECK(score.selectionLast() == 2);
    score.selectMeasure(0, true);
    CHECK(score.selectionFirst() == 0);
    CHECK(score.selectionLast() == 2);
    score.selectMeasure(3, true);
    CHECK(score.selectionFirst() == 2);
    CHECK(score.selectionLast() == 3);
    score.groupMeasures(0);
    REQUIRE(song.laidOut());
    CHECK(score.caretBreak() == static_cast<int>(ScoreDocument::Break::Keep));
    score.undo();
    REQUIRE(song.laidOut());
    CHECK_FALSE(score.modified());
}

TEST_CASE("Barline previews can be cancelled or committed in one step") {
    SongToEdit song("new");
    auto& score = song.score;
    REQUIRE(song.laidOut());
    score.previewBreak(1, false);
    CHECK(score.previewing());
    CHECK_FALSE(score.modified());
    score.cancelPreview();
    CHECK_FALSE(score.previewing());
    score.previewBreak(1, true);
    score.commitPreview();
    REQUIRE(song.laidOut());
    score.caretToMeasure(1);
    CHECK(score.caretBreak() == static_cast<int>(ScoreDocument::Break::Keep));
    score.undo();
    REQUIRE(song.laidOut());
    CHECK_FALSE(score.modified());
}
