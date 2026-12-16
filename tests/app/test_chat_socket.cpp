// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chat_socket.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTemporaryDir>
#include <catch2/catch_test_macros.hpp>

namespace {

using namespace ghostnote;

struct TestHost final : chat::Host {
    core::Song open;
    const core::Song& song() const override { return open; }
    void apply(std::unique_ptr<core::Command>, std::span<const steps::MeasureSpan>) override {
        FAIL("No edit expected");
    }
};

template <typename Done>
bool waitFor(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 5000) {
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
    relay.write(
        R"({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"protocolVersion":"2025-11-25"}})"
        "\n");
    REQUIRE(waitFor([&] { return relay.canReadLine(); }));
    REQUIRE(QJsonDocument::fromJson(relay.readLine()).object().contains(QStringLiteral("result")));
    relay.write(R"({"jsonrpc":"2.0","method":"notifications/initialized"})"
                "\n");
    const auto ping = [&] {
        relay.write(R"({"jsonrpc":"2.0","id":9,"method":"ping"})"
                    "\n");
        REQUIRE(waitFor([&] { return relay.canReadLine(); }));
        const auto answer = QJsonDocument::fromJson(relay.readLine()).object();
        REQUIRE(answer.value(QStringLiteral("id")).toInt() == 9);
        REQUIRE(answer.contains(QStringLiteral("result")));
    };
    ping();
    QElapsedTimer clock;
    clock.start();
    constexpr int kCalls = 100;
    for (int i = 0; i < kCalls; ++i) {
        ping();
    }
    const auto average = clock.nsecsElapsed() / kCalls;
    CAPTURE(average);
    CHECK(average < 1000000);
    SECTION("The window closes while the relay is reading stdin") {
        server.stop();
    }
    SECTION("The caller closes stdin while the relay is reading the pipe") {
        relay.closeWriteChannel();
    }
    REQUIRE(waitFor([&] { return relay.state() == QProcess::NotRunning; }));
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
