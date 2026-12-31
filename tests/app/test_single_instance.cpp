// SPDX-License-Identifier: AGPL-3.0-or-later
// A later start hands its files to the Ghostnote that runs (ADR-0519), and has
// a window of its own whenever that one is not there to take them.
#include "settle.hpp"
#include "single_instance.hpp"
#include <QDir>
#include <QList>
#include <QLocalSocket>
#include <QString>
#include <QUrl>
#include <QUuid>
#include <QtConcurrentRun>
#include <catch2/catch_test_macros.hpp>

#include <memory>

namespace {

using ghostnote::app::SingleInstance;
using ghostnote::app::testing::settle;
using Files = QList<QUrl>;

QString freshName() {
    return QStringLiteral("ghostnote-test-") + QUuid::createUuid().toString(QUuid::Id128);
}

// What a start of another process does, on a thread of its own: this one's event
// loop is the one that answers.
bool startsAndHandsOver(const QString& name, const Files& files) {
    auto handed = QtConcurrent::run([name, files] { return SingleInstance(name).handOver(files); });
    REQUIRE(settle([&handed] { return handed.isFinished(); }));
    return handed.result();
}

} // namespace

TEST_CASE("single instance: a later start's files open in the one that runs", "[app][start]") {
    const QString name = freshName();
    // A name with what a line of text could trip on.
    const Files songs{QUrl::fromLocalFile(QDir::temp().filePath(QStringLiteral("año 100 %.ghost"))),
                      QUrl::fromLocalFile(QDir::temp().filePath(QStringLiteral("#2\u266d, b.gp")))};
    SingleInstance running(name);
    REQUIRE_FALSE(running.handOver({}));

    // One that comes while the window opens waits for it.
    CHECK(startsAndHandsOver(name, songs));
    QList<Files> asked;
    running.listen([&asked](const Files& files) { asked.append(files); });
    REQUIRE(asked.size() == 1);
    CHECK(asked.front() == songs);

    CHECK(startsAndHandsOver(name, songs.mid(1)));
    CHECK(startsAndHandsOver(name, {})); // no file: only the window is asked for
    REQUIRE(asked.size() == 3);
    CHECK(asked[1] == songs.mid(1));
    CHECK(asked[2].isEmpty());

    // Only files of this computer are opened.
    CHECK(startsAndHandsOver(name, {QUrl(QStringLiteral("https://example.com/a.gp")), songs[0]}));
    CHECK(asked.back() == songs.mid(0, 1));
}

TEST_CASE("single instance: a start opens its own window when no other answers", "[app][start]") {
    const QString name = freshName();
    auto running = std::make_unique<SingleInstance>(name);
    REQUIRE_FALSE(running->handOver({}));

    SECTION("the one that ran ended") {
        running.reset();
        SingleInstance next(name);
        CHECK_FALSE(next.handOver({}));
        next.listen([](const Files&) {});
        CHECK(startsAndHandsOver(name, {})); // and it is the one that runs now
    }
    SECTION("the one that runs hangs") {
        // Its event loop, this thread's, does not turn while the other waits.
        SingleInstance next(name);
        CHECK_FALSE(next.handOver({}));
    }
    SECTION("another program's start is no start of it") {
        SingleInstance other(freshName());
        CHECK_FALSE(other.handOver({}));
    }
}
