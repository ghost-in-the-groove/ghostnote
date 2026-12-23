// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/notation/display_list.hpp>

#include "score_document.hpp"
#include "score_gestures.hpp"
#include "songs_to_edit.hpp"
#include <QRectF>
#include <catch2/catch_test_macros.hpp>

#include <string>

using ghostnote::app::ScoreDocument;
using ghostnote::app::testing::SongToEdit;

TEST_CASE("Score gestures select one measure and extend across the original anchor") {
    SongToEdit song("new");
    auto& score = song.score;
    ghostnote::app::ScoreGestures gestures;
    gestures.setDocument(&score);
    REQUIRE(song.laidOut());
    const QRectF box = score.measureBox(0, 2);
    REQUIRE(box.isValid());
    CHECK(gestures.measureUnder(0, box.center().x(), box.center().y()) == 2);
    CHECK(gestures.measureUnder(-1, 0, 0) == -1);
    const auto numbers = gestures.measureNumbers(0);
    REQUIRE(numbers.size() >= 4);
    const auto third = numbers.at(2).toMap();
    CHECK(third.value(QStringLiteral("measure")).toInt() == 2);
    // Its number is in a row over the system, clear of what it draws, as wide
    // as the measure.
    const QRectF place = third.value(QStringLiteral("area")).toRectF();
    CHECK(gestures.numberPlace(0, 2) == place);
    CHECK(place.left() == box.left());
    CHECK(place.width() > box.width() - 0.5);
    CHECK(place.bottom() < gestures.systemInk(0, 2).top());
    CHECK(place.height() > 1.0);
    CHECK(gestures.numberAt(0, place.left() + 0.5, place.center().y()) == 2);
    CHECK(gestures.numberAt(0, place.right() - 0.1, place.center().y()) == 2);
    CHECK(gestures.numberAt(0, box.x() + 0.5, box.y() - 0.1) == -1);
    CHECK(gestures.numberPlace(0, -1).isEmpty());
    CHECK(gestures.numberPlace(0, 999).isEmpty());
    gestures.selectMeasure(score.measureCount() - 1, false);
    CHECK(score.selectionFirst() == score.measureCount() - 1);
    gestures.selectMeasure(2, false);
    REQUIRE(score.hasSelection());
    CHECK(score.selectionFirst() == 2);
    CHECK(score.selectionLast() == 2);
    gestures.selectMeasure(0, true);
    CHECK(score.selectionFirst() == 0);
    CHECK(score.selectionLast() == 2);
    gestures.selectMeasure(3, true);
    CHECK(score.selectionFirst() == 2);
    CHECK(score.selectionLast() == 3);
    gestures.groupMeasures(0);
    REQUIRE(song.laidOut());
    CHECK(score.caretBreak() == static_cast<int>(ScoreDocument::Break::Keep));
    score.undo();
    REQUIRE(song.laidOut());
    CHECK_FALSE(score.modified());
}

TEST_CASE("Score gestures: a measure's number keeps off the notes above its staff") {
    SongToEdit song("new");
    auto& score = song.score;
    ghostnote::app::ScoreGestures gestures;
    gestures.setDocument(&score);
    REQUIRE(song.laidOut());
    const double empty = gestures.systemInk(0, 0).top();
    // Fret 22 of the first string, far over the staff.
    score.typeDigit(2);
    score.typeDigit(2);
    score.endTyping();
    REQUIRE(song.laidOut());
    const QRectF ink = gestures.systemInk(0, 0);
    const QRectF place = gestures.numberPlace(0, 0);
    CHECK(ink.top() <= empty);
    CHECK(place.bottom() < ink.top());
    CHECK(gestures.numberAt(0, place.center().x(), ink.top() + 0.1) == -1);
}

TEST_CASE("Barline previews can be cancelled or committed in one step") {
    SongToEdit song("new");
    auto& score = song.score;
    ghostnote::app::ScoreGestures gestures;
    gestures.setDocument(&score);
    REQUIRE(song.laidOut());
    score.previewSpacing(125);
    CHECK(score.previewing());
    CHECK_FALSE(score.modified());
    score.cancelPreview();
    CHECK_FALSE(score.previewing());
    gestures.changeBreak(1, static_cast<int>(ScoreDocument::Break::Keep));
    REQUIRE(song.laidOut());
    score.caretToMeasure(1);
    CHECK(score.caretBreak() == static_cast<int>(ScoreDocument::Break::Keep));
    score.undo();
    REQUIRE(song.laidOut());
    CHECK_FALSE(score.modified());
    gestures.groupMeasures(2);
    REQUIRE(song.laidOut());
    score.caretToMeasure(2);
    CHECK(score.caretBreak() == static_cast<int>(ScoreDocument::Break::System));
    score.undo();
    REQUIRE(song.laidOut());
    CHECK_FALSE(score.modified());
}

TEST_CASE("app.score barline previews preserve the selection and affect one measure") {
    SongToEdit song("new");
    auto& score = song.score;
    score.caretToMeasure(1);
    score.extendSelection(2);
    score.previewSpacingAt(2, 135);
    REQUIRE(score.previewing());
    score.commitPreview();
    REQUIRE(song.laidOut());
    CHECK(score.spacingAt(2) == 135);
    CHECK(score.spacingAt(3) == 100);
    CHECK(score.selectionFirst() == 1);
    CHECK(score.selectionLast() == 3);
    score.setSpacingAt(2, 100);
    CHECK(score.spacingAt(2) == 100);
    score.undo();
    CHECK(score.spacingAt(2) == 135);
}

TEST_CASE("app.score second heading line edits the original field") {
    SongToEdit song("new");
    auto& score = song.score;
    score.setCredit(0, QStringLiteral("First\nSecond"));
    score.setCredit(2, QStringLiteral("Artist"));
    REQUIRE(song.laidOut());
    ghostnote::app::ScoreGestures gestures;
    gestures.setDocument(&score);
    int matched = 0;
    for (const auto& item : score.page(0)->texts) {
        if (item.text == "Second" || item.text == "Artist") {
            CHECK(gestures.creditUnder(0, item.origin.x, item.origin.y) ==
                  (item.text == "Second" ? 0 : 2));
            ++matched;
        }
    }
    CHECK(matched == 2);
}

TEST_CASE("app.score every line of a heading broken for the page edits its field") {
    SongToEdit song("new");
    auto& score = song.score;
    std::string title;
    for (int i = 0; i < 40; ++i) {
        title += (i > 0 ? " " : "") + std::string("longword");
    }
    score.setCredit(0, QString::fromStdString(title));
    score.setCredit(2, QStringLiteral("Artist"));
    REQUIRE(song.laidOut());
    ghostnote::app::ScoreGestures gestures;
    gestures.setDocument(&score);
    int lines = 0;
    for (const auto& item : score.page(0)->texts) {
        if (item.text.starts_with("longword")) {
            ++lines;
            CHECK(gestures.creditUnder(0, item.origin.x, item.origin.y) == 0);
        } else if (item.text == "Artist") {
            CHECK(gestures.creditUnder(0, item.origin.x, item.origin.y) == 2);
        }
    }
    CHECK(lines > 1);
}
