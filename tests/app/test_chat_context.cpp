// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chat_controller.hpp"
#include "score_document.hpp"
#include <QByteArray>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QList>
#include <QTcpServer>
#include <QTcpSocket>
#include <catch2/catch_test_macros.hpp>

#include <functional>

namespace {

bool waitUntil(const std::function<bool()>& done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

class LocalLoopServer final : public QObject {
public:
    QTcpServer listener;
    QList<QByteArray> requests;
    QList<QByteArray> responses;
    LocalLoopServer() {
        REQUIRE(listener.listen(QHostAddress::LocalHost));
        connect(&listener, &QTcpServer::newConnection, this, [this] {
            while (auto* socket = listener.nextPendingConnection()) {
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, this, [this, socket] { read(socket); });
                if (socket->bytesAvailable() > 0) {
                    read(socket);
                }
            }
        });
    }
    QString address() const {
        return QStringLiteral("http://127.0.0.1:%1/v1/chat/completions").arg(listener.serverPort());
    }

private:
    void read(QTcpSocket* socket) {
        const auto data = socket->peek(socket->bytesAvailable());
        const auto end = data.indexOf("\r\n\r\n");
        if (end < 0) {
            return;
        }
        for (const auto& line : data.first(end).toLower().split('\n')) {
            if (line.startsWith("content-length:") &&
                data.size() < end + 4 + line.mid(15).trimmed().toInt()) {
                return;
            }
        }
        requests.push_back(socket->readAll());
        if (responses.empty()) {
            return;
        }
        auto body = responses.takeFirst();
        body = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nContent-Length: " +
               QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
        socket->write(body);
        socket->disconnectFromHost();
    }
};

QByteArray toolCallSse(const QByteArray& id, const QByteArray& name, const QByteArray& argsJson) {
    return "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"" + id +
           "\",\"function\":{\"name\":\"" + name + "\",\"arguments\":\"" + argsJson +
           "\"}}]},\"finish_reason\":\"tool_calls\"}]}\n\ndata: [DONE]\n\n";
}

QByteArray stopSse(const QByteArray& text) {
    return "data: {\"choices\":[{\"delta\":{\"content\":\"" + text +
           "\"},\"finish_reason\":\"stop\"}]}\n\ndata: [DONE]\n\n";
}

} // namespace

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

TEST_CASE("chat: controller holds prepared calls across deny, allow once, always and stop",
          "[app][chat]") {
    ghostnote::app::DocumentSet documents;
    documents.newSong(QStringLiteral("electric-guitar"));
    auto* score = documents.current();
    REQUIRE(score);
    REQUIRE(waitUntil([&] { return !score->busy(); }));
    REQUIRE(score->status() == ghostnote::app::ScoreDocument::Status::Ready);

    LocalLoopServer server;
    ghostnote::app::ChatController controller;
    controller.attach(&documents, nullptr);
    controller.chooseServer(server.address(), QStringLiteral("small"), 8192, {});

    // 1. Deny, preview (with escaped JSON verb), allow once, always in this chat, and file ask.
    server.responses = {
        toolCallSse("c1", "edit",
                    R"({\"steps\":[\"\\u0072oll-add 0 0 0 E3 4 string 5\"],\"json\":false})"),
        toolCallSse("c2", "edit", R"(  {\"steps\":[\"\\u0072oll-add 0 0 0 E3 4 string 5\"]}  )"),
        toolCallSse("c3", "edit", R"({\"steps\":[\"roll-add 0 1 0 G3 4 string 4\"]})"),
        toolCallSse("c4", "edit", R"({\"steps\":[\"roll-add 0 2 0 A3 4 string 3\"]})"),
        toolCallSse("c5", "edit", R"({\"steps\":[\"rig-load 0 edit\\nnot-json\"]})"),
        stopSse("Done"),
    };
    const auto initialRevision = score->editRevision();
    REQUIRE(controller.send(QStringLiteral("Add notes")));
    REQUIRE(waitUntil([&] { return controller.requestNumber() != 0; }));
    REQUIRE(controller.repeatable());
    const auto firstAsk = controller.requestNumber();
    const auto preview1 = controller.previewEdit(firstAsk);
    REQUIRE_FALSE(preview1.isEmpty());
    REQUIRE(preview1["proposal"].toList().size() == 1);
    CHECK(preview1["proposal"].toList().front().toMap()["key"].toInt() == 52);

    // Deny: edit is discarded and next call arrives.
    controller.decide(firstAsk, false, false);
    CHECK(score->editRevision() == initialRevision);
    CHECK(controller.requestNumber() == 0);
    CHECK(controller.previewEdit(firstAsk).isEmpty());
    REQUIRE(
        waitUntil([&] { return server.requests.size() == 2 && controller.requestNumber() != 0; }));
    CHECK(server.requests.back().contains("Permission denied"));

    // Allow once: leading whitespace and JSON escape still preview cleanly from PreparedCall.
    const auto secondAsk = controller.requestNumber();
    REQUIRE(controller.repeatable());
    const auto preview2 = controller.previewEdit(secondAsk);
    REQUIRE_FALSE(preview2.isEmpty());
    CHECK(preview2["proposal"].toList().front().toMap()["key"].toInt() == 52);
    controller.decide(secondAsk, true, false);
    CHECK(controller.requestNumber() == 0);
    REQUIRE(
        waitUntil([&] { return server.requests.size() == 3 && controller.requestNumber() != 0; }));
    const auto revAfterOnce = score->editRevision();
    CHECK(revAfterOnce != initialRevision);

    // Always in this chat: c3 is approved and remembered, so c4 executes without asking.
    const auto thirdAsk = controller.requestNumber();
    REQUIRE(controller.repeatable());
    controller.decide(thirdAsk, true, true);
    REQUIRE(
        waitUntil([&] { return server.requests.size() == 5 && controller.requestNumber() != 0; }));
    CHECK_FALSE(server.requests[3].contains(R"("tool_call_id":"c3","content":"Error:)"));
    CHECK_FALSE(server.requests[4].contains(R"("tool_call_id":"c4","content":"Error:)"));
    CHECK(score->editRevision() != revAfterOnce);

    // File step still asks every time even after "always", is not repeatable, and never previews.
    const auto fileAsk = controller.requestNumber();
    CHECK_FALSE(controller.repeatable());
    CHECK(controller.previewEdit(fileAsk).isEmpty());
    controller.decide(fileAsk, false, true);
    REQUIRE(waitUntil([&] { return !controller.busy(); }));
    CHECK(controller.requestNumber() == 0);

    // 2. A new chat resets conversation permission; stop while an ask is pending clears state.
    controller.newChat();
    const auto revBeforeStop = score->editRevision();
    server.responses = {
        toolCallSse("c6", "edit", R"({\"steps\":[\"roll-add 0 3 0 B3 4 string 2\"]})"),
    };
    REQUIRE(controller.send(QStringLiteral("Pending stop")));
    REQUIRE(waitUntil([&] { return controller.requestNumber() != 0; }));
    const auto pendingNumber = controller.requestNumber();
    REQUIRE_FALSE(controller.previewEdit(pendingNumber).isEmpty());
    controller.stop();
    CHECK_FALSE(controller.busy());
    CHECK(controller.requestNumber() == 0);
    CHECK(controller.previewEdit(pendingNumber).isEmpty());
    CHECK(score->editRevision() == revBeforeStop);
}
