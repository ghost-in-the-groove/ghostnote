// SPDX-License-Identifier: AGPL-3.0-or-later
#include "percussion_editor.hpp"
#include <catch2/catch_test_macros.hpp>
using namespace ghostnote::app;
TEST_CASE("Percussion: the score digits and the dock edit the same kit", "[app][percussion]") {
    ScoreDocument score;
    score.newSong(QStringLiteral("drum-kit"));
    PercussionEditor editor;
    editor.setDocument(&score);
    score.moveCaret(ScoreDocument::CaretMove::StringDown);
    score.typeDigit(1);
    CHECK(editor.active().contains(42));
    score.typeDigit(2);
    CHECK(editor.active().contains(92));
    score.typeDigit(3);
    CHECK(editor.active().contains(46));
    editor.hit(63);
    CHECK(editor.active().contains(63));
    CHECK(editor.active().contains(46));
    editor.extract(static_cast<int>(ghostnote::core::DrumGroup::Congas));
    REQUIRE(score.editedSong()->trackCount() == 2);
    score.undo();
    REQUIRE(score.editedSong()->trackCount() == 1);
    CHECK(editor.active().contains(63));
}
