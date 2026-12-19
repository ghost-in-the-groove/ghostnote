// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chat_log.hpp"
#include <QTemporaryDir>
#include <catch2/catch_test_macros.hpp>
using ghostnote::app::ChatLog;

TEST_CASE("Chat history is private to its folder and streaming updates share a row",
          "[app][chat]") {
    QTemporaryDir root;
    REQUIRE(root.isValid());
    ChatLog log(root.path());
    log.append(QStringLiteral("player"), QStringLiteral("Write four measures"));
    int changes = 0;
    QObject::connect(&log, &QAbstractItemModel::dataChanged, &log, [&] { ++changes; });
    for (int i = 0; i < 1000; ++i) {
        log.stream(QStringLiteral("a"));
    }
    log.flush();
    CHECK(changes <= 1);
    CHECK(log.rowCount() == 2);
    log.stream(QStringLiteral("Reading "), true);
    log.stream(QStringLiteral("sections"), true);
    log.stream(QStringLiteral("Done"));
    log.flush();
    ChatLog reopened(root.path());
    REQUIRE(reopened.titles().size() == 1);
    CHECK_FALSE(reopened.load(-1));
    REQUIRE(reopened.load(0));
    REQUIRE(reopened.rowCount() == 4);
    const auto time = log.data(log.index(1), ChatLog::Time).toString();
    REQUIRE(time.size() == 5);
    CHECK(reopened.data(reopened.index(1), ChatLog::Time).toString() == time);
    CHECK(reopened.data(reopened.index(2), ChatLog::Details).toString() ==
          QStringLiteral("Reading sections"));
    CHECK(reopened.data(reopened.index(3), ChatLog::Body).toString() == QStringLiteral("Done"));
    CHECK(reopened.data(reopened.index(1), ChatLog::Body).toString().size() == 1000);
    reopened.erase(0);
    CHECK(reopened.titles().empty());
}
