// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chat_controller.hpp"
#include "score_document.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <catch2/catch_test_macros.hpp>

TEST_CASE("A chat previews its chosen scope before sending anything") {
    ghostnote::app::DocumentSet documents;
    documents.newSong(QStringLiteral("electric-guitar"));
    const auto* score = documents.current();
    REQUIRE(score);
    QElapsedTimer clock;
    clock.start();
    while (score->busy() && clock.elapsed() < 10000) {
        QCoreApplication::processEvents();
    }
    REQUIRE(score->status() == ghostnote::app::ScoreDocument::Status::Ready);

    ghostnote::app::ChatController controller;
    controller.attach(&documents, nullptr);
    const auto header = controller.previewContext({});
    CHECK(header.contains("measures"));
    CHECK_FALSE(header.contains("write "));
    CHECK(controller.previewContext({}) == header);
    CHECK(controller.previewContext("@m1").contains("write 0 0"));
    CHECK(controller.contextSuggestions("@m").contains("@m1"));
    REQUIRE(controller.setProperty("contextScope", 0));
    CHECK(controller.previewContext("@m1").isEmpty());
    REQUIRE(controller.setProperty("contextScope", 2));
    CHECK(controller.previewContext({}).contains("write 0 0"));
    CHECK_FALSE(controller.busy());
}
