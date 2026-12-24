// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chat_socket.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#include <QTimer>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <limits>

namespace {

using namespace ghostnote;

struct TestHost final : chat::Host {
    core::Song open;
    int calls = 0;
    chat::Reply window(std::string_view, std::string_view) override {
        ++calls;
        return {"Done"};
    }
    const core::Song& song() const override { return open; }
    void apply(std::unique_ptr<core::Command>, std::span<const steps::MeasureSpan>) override {
        FAIL("No edit expected");
    }
};

template <typename Done>
bool waitFor(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents();
    }
    return done();
}

TEST_CASE("chat: the local server drops a wrong token without a reply") {
    TestHost host;
    app::ChatSocket server(host);
    CHECK_FALSE(server.listening());
    REQUIRE(server.start());
    const auto token = server.token();
    REQUIRE(token.size() == 64);
    QLocalSocket client;
    client.connectToServer(server.name());
    REQUIRE(client.waitForConnected());
    client.write(QByteArray(64, 'x') + "\n{}\n");
    REQUIRE(waitFor([&] { return client.state() == QLocalSocket::UnconnectedState; }));
    CHECK(client.readAll().isEmpty());
    server.stop();
    CHECK_FALSE(server.listening());
    REQUIRE(server.start());
    CHECK(server.token() != token);
}

TEST_CASE("chat: cancelled and disconnected socket requests retire only their own prompts") {
    TestHost host;
    QStringList asked;
    QStringList retired;
    app::ChatSocket server(host);
    server.setAsk([&](const QString& id, const chat::ToolRequest&) {
        asked.append(id);
        return true;
    });
    server.setRetire([&](const QString& id) {
        CHECK_FALSE(server.pending(id));
        retired.append(id);
    });
    REQUIRE(server.start());
    const auto connectClient = [&](QLocalSocket& client) {
        client.connectToServer(server.name());
        REQUIRE(client.waitForConnected());
        client.write(server.token().toUtf8() + '\n');
        client.write(
            R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25"}})"
            "\n");
        REQUIRE(waitFor([&] { return client.canReadLine(); }));
        REQUIRE(
            QJsonDocument::fromJson(client.readLine()).object().contains(QStringLiteral("result")));
    };
    constexpr auto ask =
        R"({"jsonrpc":"2.0","id":2,"method":"tools/call","params":{"name":"file","arguments":{"action":"save"}}})"
        "\n";
    QLocalSocket first;
    QLocalSocket second;
    connectClient(first);
    connectClient(second);
    first.write(ask);
    REQUIRE(waitFor([&] { return asked.size() == 1; }));
    second.write(ask);
    REQUIRE(waitFor([&] { return asked.size() == 2; }));
    CHECK(server.pending(asked[0]));
    CHECK(server.pending(asked[1]));
    first.write(R"({"jsonrpc":"2.0","method":"notifications/cancelled","params":{"requestId":2}})"
                "\n");
    first.write(ask);
    REQUIRE(waitFor([&] { return asked.size() == 3; }));
    REQUIRE(retired == QStringList{asked[0]});
    CHECK_FALSE(server.answer(asked[0], true));
    CHECK(server.pending(asked[2]));
    second.abort();
    REQUIRE(waitFor([&] { return retired.size() == 2; }));
    CHECK(retired[1] == asked[1]);
    CHECK_FALSE(server.answer(asked[1], true));
    CHECK(host.calls == 0);
    CHECK(server.answer(asked[2], true));
    CHECK_FALSE(server.pending(asked[2]));
    CHECK_FALSE(server.answer(asked[2], true));
    CHECK(host.calls == 1);
    REQUIRE(waitFor([&] { return first.canReadLine(); }));
    CHECK(first.readLine().contains("Done"));

    first.write(ask);
    REQUIRE(waitFor([&] { return asked.size() == 4; }));
    server.denyPending();
    REQUIRE(retired.size() == 3);
    CHECK(retired.back() == asked[3]);
    CHECK_FALSE(server.answer(asked[3], true));
    REQUIRE(waitFor([&] { return first.canReadLine(); }));
    CHECK(first.readLine().contains("Permission denied"));
    first.write(ask);
    REQUIRE(waitFor([&] { return asked.size() == 5; }));
    server.stop();
    REQUIRE(retired.size() == 4);
    CHECK(retired.back() == asked[4]);
    CHECK_FALSE(server.answer(asked[4], true));
    CHECK(host.calls == 1);
}

TEST_CASE("chat: the real relay keeps a connection for repeated calls and stops with it") {
    TestHost host;
    app::ChatSocket server(host);
    REQUIRE(server.start());
    QProcess relay;
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("GHOSTNOTE_MCP_SOCKET"), server.name());
    env.insert(QStringLiteral("GHOSTNOTE_MCP_TOKEN"), server.token());
    relay.setProcessEnvironment(env);
    relay.start(QStringLiteral(GHOSTNOTE_CHAT_CLI), {QStringLiteral("mcp")});
    REQUIRE(relay.waitForStarted());
    // Both endpoints need the event dispatcher. Wait on the actual pipe
    // notifications instead of spinning while the relay needs the CPU.
    QEventLoop events;
    QTimer timeout;
    timeout.setSingleShot(true);
    QObject::connect(&timeout, &QTimer::timeout, &events, &QEventLoop::quit);
    QObject::connect(&relay, &QProcess::finished, &events, &QEventLoop::quit);
    QObject::connect(&relay, &QProcess::readyReadStandardOutput, &events, [&] {
        if (relay.canReadLine()) {
            events.quit();
        }
    });
    const auto receive = [&] {
        if (!relay.canReadLine() && relay.state() == QProcess::Running) {
            timeout.start(5000);
            events.exec();
            timeout.stop();
        }
        return relay.canReadLine() ? relay.readLine() : QByteArray{};
    };
    relay.write(
        R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25"}})"
        "\n");
    REQUIRE(QJsonDocument::fromJson(receive()).object().contains(QStringLiteral("result")));
    relay.write(R"({"jsonrpc":"2.0","method":"notifications/initialized"})"
                "\n");
    const auto ping = [&] {
        relay.write(R"({"jsonrpc":"2.0","id":9,"method":"ping"})"
                    "\n");
        const auto answer = QJsonDocument::fromJson(receive()).object();
        REQUIRE(answer.value(QStringLiteral("id")).toInt() == 9);
        REQUIRE(answer.contains(QStringLiteral("result")));
    };
    ping();
    // The fastest call: the others also wait for what else the machine runs.
    qint64 fastest = std::numeric_limits<qint64>::max();
    for (int i = 0; i < 100; ++i) {
        QElapsedTimer clock;
        clock.start();
        ping();
        fastest = std::min(fastest, clock.nsecsElapsed());
    }
    CAPTURE(fastest);
    CHECK(fastest < 1000000);
    SECTION("The window closes while the relay is reading stdin") {
        server.stop();
    }
    SECTION("The caller closes stdin while the relay is reading the pipe") {
        relay.closeWriteChannel();
    }
    if (relay.state() != QProcess::NotRunning) {
        timeout.start(5000);
        events.exec();
    }
    REQUIRE(relay.state() == QProcess::NotRunning);
    CHECK(relay.exitStatus() == QProcess::NormalExit);
    CHECK(relay.exitCode() == 0);
}

TEST_CASE("chat: external discovery is opt-in and removed on shutdown") {
    TestHost host;
    QTemporaryDir directory;
    REQUIRE(directory.isValid());
    const auto file = directory.filePath(QStringLiteral("mcp"));
    app::ChatSocket server(host);
    REQUIRE(server.start());
    CHECK_FALSE(QFile::exists(file));
    REQUIRE(server.setExternal(true, file));
    QFile discovery(file);
    REQUIRE(discovery.open(QIODevice::ReadOnly));
    CHECK(discovery.readLine().trimmed() == server.name().toUtf8());
    CHECK(discovery.readLine().trimmed() == server.token().toUtf8());
#ifndef Q_OS_WIN
    CHECK_FALSE(discovery.permissions().testFlag(QFileDevice::ReadOther));
    CHECK_FALSE(discovery.permissions().testFlag(QFileDevice::ReadGroup));
#endif
    discovery.close();
    REQUIRE(server.setExternal(false));
    CHECK_FALSE(QFile::exists(file));
    REQUIRE(server.setExternal(true, file));
    server.stop();
    CHECK_FALSE(QFile::exists(file));
}

} // namespace
