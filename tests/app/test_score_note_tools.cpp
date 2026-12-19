// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/notation/score_notes.hpp>

#include "score_note_tools.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <catch2/catch_test_macros.hpp>

namespace {
void waitForPage(ghostnote::app::ScoreDocument& document) {
    QElapsedTimer timer;
    timer.start();
    while (document.busy() && timer.elapsed() < 10000) {
        QCoreApplication::processEvents();
    }
    REQUIRE_FALSE(document.busy());
    REQUIRE(document.page(0));
}
} // namespace

TEST_CASE("app.score notes share a selection across notation, tablature and piano roll") {
    using namespace ghostnote;
    app::ScoreDocument document;
    app::ScoreNotePicker tools;
    document.newSong(QStringLiteral("electric-guitar"));
    document.setView(app::ScoreDocument::View::Both);
    document.addRollNoteAt(0, 0, 0, 0, 0, 1, 64);
    document.addRollNoteAt(0, 0, 0, 0, 1, 4, 67);
    waitForPage(document);
    document.clearRollSelection();
    const auto notes = notation::scoreNotes(*document.page(0), *document.editedSong());
    REQUIRE(notes.size() == 4);
    const QPointF first(notes.front().centre.x, notes.front().centre.y);
    const QPointF last(notes.back().centre.x, notes.back().centre.y);
    REQUIRE_FALSE(tools.tap(&document, 0, {}, 0));
    REQUIRE(tools.tap(&document, 0, first, 0));
    REQUIRE(document.rollSelectionCount() == 1);
    REQUIRE(tools.boxes(&document, 0).size() == 2);
    REQUIRE(tools.tap(&document, 0, last, Qt::ShiftModifier));
    REQUIRE(document.rollSelectionCount() == 2);
    REQUIRE(tools.tap(&document, 0, first, Qt::ControlModifier));
    REQUIRE(document.rollSelectionCount() == 1);
    tools.marquee(&document, 0, QRectF(last, first), false);
    REQUIRE(document.rollSelectionCount() == 2);
    REQUIRE(tools.boxes(&document, 0).size() == 4);
}
