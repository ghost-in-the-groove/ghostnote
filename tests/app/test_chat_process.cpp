// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chat_process.hpp"
#include "chat_socket.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTimer>
#include <catch2/catch_test_macros.hpp>

namespace {
using namespace ghostnote;

struct Score final : chat::Host {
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
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return done();
}

app::ChatProgram recording() {
    app::ChatProgram program;
    program.name = QStringLiteral("Recorded");
    program.executable = QStringLiteral(GHOSTNOTE_RECORDED_ACP);
    return program;
}

TEST_CASE("chat: discovery starts no process and custom arguments are kept separate") {
    const auto programs = app::ChatProcess::programs();
    REQUIRE(programs.size() == 4);
    CHECK(programs.at(1).install.endsWith(QStringLiteral("@agentclientprotocol/codex-acp")));
    for (const auto& program : programs) {
        CHECK_FALSE(program.install.isEmpty());
        CHECK_FALSE(program.tools.isEmpty());
    }
    const auto custom = app::ChatProcess::custom(QStringLiteral(R"(some-tool --acp "two words")"));
    CHECK(custom.executable == QStringLiteral("some-tool"));
    CHECK(custom.arguments.size() == 2);
    CHECK(custom.arguments.last() == QStringLiteral("two words"));
    CHECK(custom.tools.isEmpty());
}

TEST_CASE("chat: the first message starts a process and the real relay, idle stops both") {
    Score host;
    app::ChatSocket socket(host);
    app::ChatProcess process(socket);
    process.configure(recording(), {}, QStringLiteral(GHOSTNOTE_CHAT_CLI));
    REQUIRE_FALSE(process.running());
    REQUIRE_FALSE(socket.listening());
    QString failure;
    QString text;
    int turns = 0;
    QObject::connect(&process, &app::ChatProcess::failed,
                     [&](const QString& why) { failure = why; });
    QObject::connect(&process, &app::ChatProcess::updated, [&](const chat::AcpEvent& event) {
        if (event.kind == "message") {
            text += QString::fromStdString(event.text);
        } else if (event.kind == "permission") {
            process.answer(QString::fromStdString(event.id), false);
        } else if (event.kind == "done") {
            ++turns;
        }
    });
    process.start({}, QStringLiteral("Read"));
    REQUIRE(waitFor([&] { return turns || !failure.isEmpty(); }));
    INFO(failure.toStdString());
    REQUIRE(failure.isEmpty());
    REQUIRE(text == QStringLiteral("score read"));
    REQUIRE(process.running());
    process.setOption(QStringLiteral("model"), QStringLiteral("second"));
    process.start({}, QStringLiteral("Again"));
    REQUIRE(waitFor([&] { return turns == 2 || !failure.isEmpty(); }));
    REQUIRE(failure.isEmpty());
    auto* idle = process.findChild<QTimer*>();
    REQUIRE(idle);
    REQUIRE(idle->isSingleShot());
    CHECK(idle->interval() == 600000);
    idle->start(1);
    REQUIRE(waitFor([&] { return !process.running(); }));
    CHECK_FALSE(socket.listening());
}

TEST_CASE("chat: cancelling an unanswered request ends even if the peer stalls") {
    Score host;
    app::ChatSocket socket(host);
    app::ChatProcess process(socket);
    auto program = recording();
    program.arguments << QStringLiteral("--stall");
    process.configure(program, {}, QStringLiteral(GHOSTNOTE_CHAT_CLI));
    bool requested = false;
    QObject::connect(&process, &app::ChatProcess::updated,
                     [&](const chat::AcpEvent& event) { requested |= event.kind == "permission"; });
    process.start({}, QStringLiteral("Read"));
    REQUIRE(waitFor([&] { return requested; }));
    process.cancel();
    REQUIRE(waitFor([&] { return !process.running(); }));
    CHECK_FALSE(socket.listening());
}

TEST_CASE("chat: unexpected exit closes the listener and reports failure") {
    Score host;
    app::ChatSocket socket(host);
    app::ChatProcess process(socket);
    auto program = recording();
    program.arguments << QStringLiteral("--exit");
    process.configure(program);
    QString failure;
    QObject::connect(&process, &app::ChatProcess::failed,
                     [&](const QString& why) { failure = why; });
    process.start({}, QStringLiteral("Read"));
    REQUIRE(waitFor([&] { return !failure.isEmpty(); }));
    CHECK_FALSE(process.running());
    CHECK_FALSE(socket.listening());
}

TEST_CASE("chat: closing the window stops a running conversation") {
    Score host;
    app::ChatSocket socket(host);
    {
        app::ChatProcess process(socket);
        process.configure(recording(), {}, QStringLiteral(GHOSTNOTE_CHAT_CLI));
        bool ready = false;
        QObject::connect(&process, &app::ChatProcess::updated,
                         [&](const chat::AcpEvent& event) { ready |= event.kind == "ready"; });
        process.start({}, QStringLiteral("Read"));
        REQUIRE(waitFor([&] { return ready; }));
        REQUIRE(socket.listening());
    }
    CHECK_FALSE(socket.listening());
}
} // namespace
