// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/chat/tools.hpp>

#include "audio_controller.hpp"
#include "chat_host.hpp"
#include "document_set.hpp"
#include "effect_chain_editor.hpp"
#include "score_document.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <catch2/catch_test_macros.hpp>

namespace {

using namespace ghostnote;

bool permitEdits(const chat::ToolRequest& request) {
    return request.kind != chat::Kind::Files;
}

void openSong(app::DocumentSet& documents, const QString& preset) {
    documents.newSong(preset);
    auto* score = documents.current();
    QElapsedTimer clock;
    clock.start();
    while (score->busy() && clock.elapsed() < 10000) {
        QCoreApplication::processEvents();
    }
    REQUIRE(score->status() == app::ScoreDocument::Status::Ready);
}

TEST_CASE("chat: a batch takes the player's place and reaches the score only once") {
    app::DocumentSet documents;
    openSong(documents, QStringLiteral("electric-guitar"));
    auto& score = *documents.current();
    score.caretToMeasure(2);
    score.setCaretVoice(2);
    score.setInputValue(8);
    score.setInsertMode(true);
    const auto before = score.song();
    const auto caret = score.session().caret();
    app::ChatHost host(documents, nullptr, permitEdits);
    host.beginTurn("Extend the ending");
    const auto state = host.stepState();
    CHECK(state.session.caret() == caret);
    CHECK(state.session.input() == score.session().input());
    CHECK(state.session.typing() == core::TypingMode::Insert);
    CHECK(state.font != nullptr);

    int changes = 0;
    QObject::connect(&score, &app::ScoreDocument::songChanged, [&changes] { ++changes; });
    const auto layouts = score.layoutWork().asked;
    const auto sequences = score.sequenceWork().asked;
    CHECK(chat::callTool(host, "edit", R"({"steps":["append-measures 2","bad-step"]})").error);
    CHECK(changes == 0);
    REQUIRE_FALSE(
        chat::callTool(host, "edit", R"({"steps":["append-measures 2","section 8 Ending"]})")
            .error);
    CHECK(score.caretMeasure() == 2);
    CHECK(score.session().caret() == caret);
    CHECK(score.measureCount() == 10);
    CHECK(changes == 1);
    CHECK(score.layoutWork().asked == layouts + 1);
    CHECK(score.sequenceWork().asked == sequences + 1);
    REQUIRE_FALSE(host.lastMeasures().empty());
    CHECK(host.lastMeasures().front().first == 8);
    REQUIRE_FALSE(chat::callTool(host, "edit", R"({"steps":["append-measures 1"]})").error);
    host.finishTurn();
    CHECK(score.measureCount() == 11);
    CHECK(score.undoName() == QStringLiteral("Chat: Extend the ending"));
    REQUIRE(host.undoTurn());
    CHECK(*score.song() == *before);
    score.redo();
    CHECK(score.measureCount() == 11);
}

TEST_CASE("chat: an effect added under a removed one's number keeps nothing of it") {
    app::DocumentSet documents;
    openSong(documents, QStringLiteral("electric-guitar"));
    auto& score = *documents.current();
    app::EffectChainEditor chain;
    chain.setDocument(&score);
    const auto last = [&score] {
        return score.song()->track(0).effects().back().id;
    };
    const auto openLast = [&] {
        chain.setOpenId(static_cast<int>(last()));
        REQUIRE(chain.open() >= 0);
    };
    REQUIRE(chain.add(QStringLiteral("compressor")));
    const auto removed = last();
    openLast();
    chain.switchAB();
    chain.remove(chain.open());

    app::ChatHost host(documents, nullptr, permitEdits);
    host.beginTurn("Compress");
    REQUIRE_FALSE(chat::callTool(host, "edit", R"({"steps":["effect-add 0 compressor"]})").error);
    host.finishTurn();
    REQUIRE(last() == removed);
    openLast();
    CHECK(chain.abSide() == QStringLiteral("A"));

    REQUIRE(host.undoTurn());
    score.undo(); // the removal
    openLast();
    CHECK(chain.abSide() == QStringLiteral("B"));
}

TEST_CASE("chat: a failed turn can only reverse its own newest step") {
    app::DocumentSet documents;
    openSong(documents, QStringLiteral("electric-guitar"));
    auto& score = *documents.current();
    app::ChatHost host(documents, nullptr, permitEdits);
    host.beginTurn("Longer");
    const auto extend = [&] {
        return chat::callTool(host, "edit", R"({"steps":["append-measures 2"]})");
    };
    REQUIRE_FALSE(extend().error);
    SECTION("No interruption") {
        REQUIRE_FALSE(extend().error);
        CHECK(host.failTurn());
        CHECK(score.measureCount() == 8);
    }
    SECTION("The player edited after the call") {
        score.setTrackName(0, QStringLiteral("Solo"));
        CHECK_FALSE(host.failTurn());
        CHECK(score.measureCount() == 10);
        CHECK(score.song()->track(0).name() == "Solo");
    }
    SECTION("The player edited between calls") {
        score.setTrackName(0, QStringLiteral("Solo"));
        REQUIRE_FALSE(extend().error);
        host.finishTurn();
        score.undo();
        CHECK(score.measureCount() == 10);
        CHECK(score.song()->track(0).name() == "Solo");
        score.undo();
        CHECK(score.song()->track(0).name() != "Solo");
        score.undo();
        CHECK(score.measureCount() == 8);
    }
    SECTION("Switching tabs cannot redirect the second edit") {
        openSong(documents, QStringLiteral("flute"));
        REQUIRE(extend().error);
        CHECK(documents.current()->measureCount() == 8);
    }
}

TEST_CASE("chat: tools see the other songs in tab order and respect permissions") {
    app::DocumentSet documents;
    openSong(documents, QStringLiteral("flute"));
    openSong(documents, QStringLiteral("electric-guitar"));
    openSong(documents, QStringLiteral("drum-kit"));
    documents.setCurrentIndex(1);
    app::ChatHost host(documents);
    const auto sources = host.sources();
    REQUIRE(sources.size() == 2);
    CHECK(sources[0] == *documents.at(0)->song());
    CHECK(sources[1] == *documents.at(2)->song());
    host.beginTurn("Extend");
    CHECK(chat::callTool(host, "edit", R"({"steps":["append-measures 1"]})").error);
    CHECK(chat::callTool(host, "file", R"({"action":"save"})").error);
    CHECK(documents.current()->measureCount() == 8);
}

TEST_CASE("chat: view and transport validate a whole request before changing the window") {
    app::DocumentSet documents;
    openSong(documents, QStringLiteral("electric-guitar"));
    auto& score = *documents.current();
    AudioController audio;
    audio.setDocument(&score);
    app::ChatHost host(documents, &audio, permitEdits);
    host.beginTurn("Show measure four");
    CHECK(chat::callTool(host, "view", R"({"track":0,"measure":3,"view":"bad"})").error);
    CHECK(score.caretMeasure() == 0);
    REQUIRE_FALSE(chat::callTool(host, "view", R"({"measure":3,"view":"tab"})").error);
    CHECK(score.caretMeasure() == 3);
    CHECK(host.viewName() == "tab");
    score.addTrack(QStringLiteral("electric-guitar"));
    REQUIRE_FALSE(chat::callTool(host, "view", R"({"track":1,"view":"score"})").error);
    CHECK(score.trackView(0) == app::ScoreDocument::View::Tablature);
    CHECK(score.trackView(1) == app::ScoreDocument::View::Standard);
    CHECK(host.viewName() == "score");
    CHECK(chat::callTool(host, "play", R"({"action":"play","last":99,"speed":0.5})").error);
    CHECK(score.speed() == 100);
    REQUIRE_FALSE(chat::callTool(host, "play", R"({"action":"stop"})").error);
    CHECK_FALSE(audio.playingSong());
}

} // namespace
