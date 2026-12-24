// SPDX-License-Identifier: AGPL-3.0-or-later
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QHostAddress>
#include <QMap>
#include <QSettings>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>
#include <chat_keys.hpp>
#include <chat_server.hpp>

#include <functional>
#include <memory>

namespace {
using namespace ghostnote;

bool waitUntil(const std::function<bool()>& done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

class LocalServer : public QObject {
public:
    QTcpServer listener;
    QList<QByteArray> requests;
    QList<QByteArray> responses;
    LocalServer() {
        REQUIRE(listener.listen(QHostAddress::LocalHost));
        connect(&listener, &QTcpServer::newConnection, this, [this] {
            while (auto* socket = listener.nextPendingConnection()) {
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, this, [this, socket] { read(socket); });
                // A loopback client can have sent its request before we accept.
                if (socket->bytesAvailable() > 0) {
                    read(socket);
                }
            }
        });
    }

    std::string address() const {
        return "http://127.0.0.1:" + std::to_string(listener.serverPort()) + "/v1/chat/completions";
    }

private:
    void read(QTcpSocket* socket) {
        // Leave partial headers and bodies buffered until the whole request arrives.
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
        auto answer = responses.takeFirst();
        if (!answer.startsWith("HTTP/")) {
            // Frame the body explicitly. The client can finish the stream
            // without racing the peer's close against its last read.
            answer = "HTTP/1.1 200 OK\r\nContent-Type: text/event-stream\r\nContent-Length: " +
                     QByteArray::number(answer.size()) + "\r\nConnection: close\r\n\r\n" + answer;
        }
        socket->write(answer);
        socket->disconnectFromHost();
    }
};

TEST_CASE("A chat request streams and resumes only with the host's reply") {
    LocalServer local;
    local.responses = {
        R"(data: {"choices":[{"delta":{"tool_calls":[{"index":0,"id":"a","function":{"name":"read","arguments":"{}"}}]},"finish_reason":"tool_calls"}]}

data: [DONE]

)",
        R"(data: {"choices":[{"delta":{"content":"Done"},"finish_reason":"stop"}]}

data: [DONE]

)"};
    const bool endMarker = GENERATE(true, false);
    if (!endMarker) {
        // The last tool event can also end at EOF, without a newline.
        auto& first = local.responses.front();
        first.truncate(first.indexOf('\n'));
    }
    auto keys = std::make_shared<app::ChatKeys>(false);
    app::ChatServer server(nullptr, keys);
    server.configure({local.address(), "small", 8192, {}});
    QString answer;
    bool asked = false;
    bool done = false;
    bool keyStored = false;
    int submitted = 0;
    QString failure;
    QObject::connect(&server, &app::ChatServer::keyStored, &server, [&] { keyStored = true; });
    QObject::connect(&server, &app::ChatServer::sent, &server, [&] { ++submitted; });
    QObject::connect(&server, &app::ChatServer::failed, &server,
                     [&](const QString& reason) { failure = reason; });
    QObject::connect(&server, &app::ChatServer::updated, &server,
                     [&](const chat::LoopUpdate& update) {
                         answer += QString::fromStdString(update.text);
                         if (update.call) {
                             asked = update.call->name == "read";
                             server.reply({"C major"});
                         }
                         done |= update.done;
                     });
    server.setKey("test-header");
    CHECK(local.requests.empty());
    server.start("Measure 1", "Explain");
    const bool finished = waitUntil([&] { return done || !failure.isEmpty(); });
    CAPTURE(endMarker, keyStored, submitted, local.requests.size(), asked, done);
    INFO(failure.toStdString());
    REQUIRE(finished);
    REQUIRE(failure.isEmpty());
    REQUIRE(done);
    CHECK(asked);
    CHECK(answer == "Done");
    REQUIRE(local.requests.size() == 2);
    CHECK(local.requests.front().toLower().contains("authorization: bearer test-header"));
    CHECK_FALSE(local.requests.front().split('\n').last().contains("test-header"));
    CHECK(local.requests.back().contains("C major"));
}

TEST_CASE("A redirect never receives the key or the song") {
    LocalServer local;
    LocalServer target;
    local.responses = {QByteArray("HTTP/1.1 307 Temporary Redirect\r\nLocation: ") +
                       QByteArray::fromStdString(target.address()) +
                       "\r\nConnection: close\r\nContent-Length: 0\r\n\r\n"};
    app::ChatServer server(nullptr, std::make_shared<app::ChatKeys>(false));
    server.configure({local.address(), "small", 8192, {}});
    QString error;
    QObject::connect(&server, &app::ChatServer::failed, &server,
                     [&](const QString& why) { error = why; });
    server.setKey("redirect-key");
    server.start({}, "Explain");
    REQUIRE(waitUntil([&] { return !error.isEmpty(); }));
    REQUIRE(local.requests.size() == 1);
    CHECK_FALSE(error.contains("redirect-key"));
    CHECK(target.requests.empty());
    server.configure({"http://example.org/v1", "small", 8192, {}});
    error.clear();
    server.start({}, "Never sent");
    CHECK_FALSE(error.isEmpty());
}

TEST_CASE("Cancellation ignores late callbacks and permits another turn") {
    LocalServer local;
    app::ChatServer server(nullptr, std::make_shared<app::ChatKeys>(false));
    server.configure({local.address(), "small", 8192, {}});
    int failures = 0;
    QObject::connect(&server, &app::ChatServer::failed, &server, [&] { ++failures; });
    server.start({}, "Discard");
    REQUIRE(waitUntil([&] { return !local.requests.empty(); }));
    server.cancel();
    server.start({}, "Next");
    REQUIRE(waitUntil([&] { return local.requests.size() == 2; }));
    CHECK_FALSE(local.requests.back().contains("Discard"));
    server.cancel();
    CHECK(failures == 0);
}

TEST_CASE("Local servers are probed only by the picker and without a key") {
    LocalServer local;
    local.responses = {R"({"data":[{"id":"small","context_length":4096},{"id":"manual"}]})"};
    app::ChatServer server(nullptr, std::make_shared<app::ChatKeys>(false));
    QMap<QString, int> models;
    QObject::connect(&server, &app::ChatServer::found, &server,
                     [&](const QString&, const QString&, const QString& id, int tokens) {
                         models[id] = tokens;
                     });
    server.configure({local.address(), "small", 8192, {}});
    server.setKey("probe-key");
    QCoreApplication::processEvents();
    CHECK(local.requests.empty());
    server.discover({0, 0, local.listener.serverPort()});
    REQUIRE(waitUntil([&] { return models.size() == 2; }));
    CHECK(models.value("small") == 4096);
    CHECK(models.value("manual") == 0);
    REQUIRE(local.requests.size() == 1);
    CHECK(local.requests.first().startsWith("GET /v1/models "));
    CHECK_FALSE(local.requests.first().contains("probe-key"));
}

TEST_CASE("The session fallback keeps keys per endpoint and out of settings") {
    QTemporaryDir directory;
    REQUIRE(directory.isValid());
    QSettings settings(directory.filePath("session.ini"), QSettings::IniFormat);
    settings.setValue("chat/address", "https://example.org/v1");
    app::ChatKeys keys(false);
    CHECK_FALSE(keys.store("https://example.org/v1", "never-written"));
    CHECK(keys.load("https://example.org/v1") == "never-written");
    CHECK(keys.load("https://example.org/v2").isEmpty());
    CHECK(keys.erase("https://example.org/v1"));
    CHECK(keys.load("https://example.org/v1").isEmpty());
    settings.sync();
    QFile ini(settings.fileName());
    REQUIRE(ini.open(QIODevice::ReadOnly));
    CHECK_FALSE(ini.readAll().contains("never-written"));
}
} // namespace
