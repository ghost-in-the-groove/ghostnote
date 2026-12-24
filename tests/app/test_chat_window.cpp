// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/chat/tools.hpp>

#include "chat_host.hpp"
#include "chat_preview.hpp"
#include "document_set.hpp"
#include <QByteArray>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QImage>
#include <QString>
#include <QTemporaryDir>
#include <QUrl>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <string>

namespace {

using namespace ghostnote;

template <typename Done>
bool settled(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents();
    }
    return done();
}

TEST_CASE("chat: comparing a proposed passage never edits the live document") {
    app::DocumentSet documents;
    documents.newSong(QStringLiteral("electric-guitar"));
    auto& score = *documents.current();
    REQUIRE(settled([&] { return !score.busy(); }));
    app::ChatHost host(documents);
    host.beginTurn("Add a note");
    const auto revision = score.editRevision();
    const std::array<std::string, 1> addNote{"roll-add 0 0 0 E3 4 string 5"};
    const auto preview = app::chatPreview(host, addNote);
    REQUIRE_FALSE(preview.isEmpty());
    CHECK(preview["original"].toList().isEmpty());
    const auto notes = preview["proposal"].toList();
    REQUIRE(notes.size() == 1);
    CHECK(notes.front().toMap()["key"].toInt() == 52);
    const std::array<std::string, 1> writeRiff{"write 0 0 4 6:0 6:2 6:3 6:5"};
    const auto written = app::chatPreview(host, writeRiff);
    CHECK(written["proposal"].toList().size() == 4);
    const std::array<std::string, 1> section{"section 0 Intro"};
    const std::array<std::string, 1> save{"save out.ghost"};
    CHECK(app::chatPreview(host, section).isEmpty());
    CHECK(app::chatPreview(host, save).isEmpty());
    CHECK(score.editRevision() == revision);
    CHECK_FALSE(host.canUndoTurn());
}

TEST_CASE("chat: render draws a bounded passage without changing the displayed score") {
    app::DocumentSet documents;
    documents.newSong(QStringLiteral("electric-guitar"));
    auto& score = *documents.current();
    REQUIRE(settled([&] { return !score.busy(); }));
    app::ChatHost host(documents);
    host.beginTurn("Show the ending");
    const auto layouts = score.layoutWork().asked;
    const auto reply = chat::callTool(host, "render", R"({"first":0,"last":7,"tracks":[0]})");
    INFO(reply.text);
    REQUIRE_FALSE(reply.error);
    const auto png = QByteArray::fromBase64(QByteArray::fromStdString(reply.pngBase64));
    const auto image = QImage::fromData(png, "PNG");
    REQUIRE_FALSE(image.isNull());
    CHECK(image.width() <= 1024);
    CHECK(image.height() <= 1024);
    CHECK(score.layoutWork().asked == layouts);
    CHECK_FALSE(score.modified());
    CHECK(chat::callTool(host, "render", R"({"first":4,"last":3})").error);
    CHECK(chat::callTool(host, "render", R"({"tracks":[1]})").error);
    CHECK(chat::callTool(host, "render", R"({"tracks":[0,0]})").error);
    score.setMeasureCount(9);
    CHECK(chat::callTool(host, "render", R"({"first":0,"last":8})").error);
}

TEST_CASE("chat: every file action asks and the player alone chooses files") {
    app::DocumentSet documents;
    documents.newSong(QStringLiteral("electric-guitar"));
    auto& score = *documents.current();
    REQUIRE(settled([&] { return !score.busy(); }));
    int asked = 0;
    int opened = 0;
    bool grant = false;
    app::ChatHost host(documents, nullptr, [&](const chat::ToolRequest& request) {
        CHECK(request.kind == chat::Kind::Files);
        ++asked;
        return grant;
    });
    host.beginTurn("Save and export");
    QString dialog;
    host.setFileDialog([&](const QString& action, const QString& format) {
        ++opened;
        dialog = action + format;
        return true;
    });
    for (const auto* action : {R"({"action":"save"})", R"({"action":"open"})",
                               R"({"action":"export","format":"pdf"})"}) {
        grant = false;
        CHECK(chat::callTool(host, "file", action).error);
        grant = true;
        CHECK_FALSE(chat::callTool(host, "file", action).error);
    }
    CHECK(asked == 6);
    CHECK(opened == 3);
    CHECK(dialog == QStringLiteral("exportpdf"));
    CHECK(chat::callTool(host, "file", R"({"action":"open","path":"other.ghost"})").error);
    CHECK(chat::callTool(host, "file", R"({"action":"export","format":"unknown"})").error);
    CHECK(opened == 3);

    QTemporaryDir directory;
    REQUIRE(directory.isValid());
    score.save(QUrl::fromLocalFile(directory.filePath(QStringLiteral("saved.ghost"))));
    REQUIRE(settled([&] { return !score.saving(); }));
    REQUIRE(score.savesInPlace());
    score.setSongTitle(QStringLiteral("Updated"));
    grant = false;
    CHECK(chat::callTool(host, "file", R"({"action":"save"})").error);
    CHECK(score.modified());
    grant = true;
    REQUIRE_FALSE(chat::callTool(host, "file", R"({"action":"save"})").error);
    REQUIRE(settled([&] { return !score.saving(); }));
    CHECK_FALSE(score.modified());
    CHECK(opened == 3);
}

} // namespace
