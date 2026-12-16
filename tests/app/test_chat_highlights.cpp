// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chat_host.hpp"
#include "document_set.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QString>
#include <catch2/catch_test_macros.hpp>

namespace {

using namespace ghostnote;

bool settle(app::ScoreDocument& score) {
    QElapsedTimer clock;
    clock.start();
    while (score.busy() && clock.elapsed() < 10000) {
        QCoreApplication::processEvents();
    }
    return !score.busy();
}

TEST_CASE("chat: the changed measures stay lit without changing the selection") {
    app::DocumentSet documents;
    documents.newSong(QStringLiteral("electric-guitar"));
    auto& score = *documents.current();
    REQUIRE(settle(score));
    app::ChatHost host(documents, nullptr, [](const auto&) { return true; });
    score.extendSelection(1);
    host.beginTurn("Mark the sections");
    CHECK_FALSE(host.turnEdited());
    CHECK_FALSE(host.canUndoTurn());
    REQUIRE_FALSE(chat::callTool(host, "edit", R"({"steps":["section 2 Bridge"]})").error);
    REQUIRE_FALSE(chat::callTool(host, "edit", R"({"steps":["section 4 Solo"]})").error);
    REQUIRE_FALSE(chat::callTool(host, "edit", R"({"steps":["section 3 Chorus"]})").error);
    host.finishTurn();
    CHECK(host.turnEdited());
    REQUIRE(host.lastMeasures().size() == 1);
    CHECK(host.lastMeasures().front().first == 2);
    CHECK(host.lastMeasures().front().last == 4);
    REQUIRE(settle(score));
    CHECK(score.hasHighlights());
    CHECK(score.selectionFirst() == 0);
    CHECK(score.selectionLast() == 1);
    qsizetype count = 0;
    for (int page = 0; page < score.pageCount(); ++page) {
        count += score.highlightBoxes(page).size();
    }
    CHECK(count == 3);
    CHECK(score.highlightBoxes(-1).isEmpty());
    SECTION("A new call moves earlier marks with the measures") {
        host.beginTurn("Rearrange");
        REQUIRE_FALSE(chat::callTool(host, "edit", R"({"steps":["section 5 Verse"]})").error);
        REQUIRE_FALSE(
            chat::callTool(host, "edit", R"({"steps":["insert-measures 1","section 1 Intro"]})")
                .error);
        REQUIRE(host.lastMeasures().size() == 2);
        CHECK(host.lastMeasures().back().first == 6);
        REQUIRE_FALSE(chat::callTool(host, "edit", R"({"steps":["remove-measures 6"]})").error);
        REQUIRE(host.lastMeasures().size() == 1);
        CHECK(host.lastMeasures().front().first == 1);
    }
    SECTION("Escape clears the marks without another layout") {
        const auto asked = score.layoutWork().asked;
        score.clearHighlights();
        CHECK_FALSE(score.hasHighlights());
        CHECK(score.highlightBoxes(0).isEmpty());
        CHECK(score.hasSelection());
        CHECK(score.layoutWork().asked == asked);
    }
    SECTION("A new conversation cannot undo the previous one") {
        REQUIRE(host.canUndoTurn());
        host.forgetUndo();
        CHECK_FALSE(host.undoTurn());
        CHECK(score.canUndo());
    }
    SECTION("The player's edit takes precedence") {
        score.setSongTitle(QStringLiteral("A new song"));
        CHECK_FALSE(score.hasHighlights());
        CHECK_FALSE(host.canUndoTurn());
        CHECK_FALSE(host.undoTurn());
    }
    SECTION("A read in the next turn leaves undo intact") {
        host.beginTurn("What changed?");
        REQUIRE_FALSE(chat::callTool(host, "context", "{}").error);
        host.finishTurn();
        CHECK_FALSE(host.turnEdited());
        CHECK(score.hasHighlights());
        REQUIRE(host.canUndoTurn());
        REQUIRE(host.undoTurn());
        CHECK_FALSE(host.canUndoTurn());
        CHECK_FALSE(score.hasHighlights());
        CHECK(score.song()->measureHeader(2).section.empty());
    }
}

} // namespace
