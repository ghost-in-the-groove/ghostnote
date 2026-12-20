// SPDX-License-Identifier: AGPL-3.0-or-later
#include "audio_controller.hpp"
#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QFile>
#include <QTemporaryDir>
#include <QThread>
#include <catch2/catch_test_macros.hpp>

TEST_CASE("A broken GP bank leaves the current instrument selected") {
    QTemporaryDir root;
    REQUIRE(root.isValid());
    const QString file = root.filePath(QStringLiteral("broken.gp7bank"));
    QFile broken(file);
    REQUIRE(broken.open(QIODevice::WriteOnly));
    broken.close();
    AudioController audio;
    const auto previous = audio.guitarSfz();
    audio.setSfz(QStringLiteral("guitars"), file);
    QDeadlineTimer deadline(10000);
    while (audio.loadingSoundFont() && !deadline.hasExpired()) {
        QCoreApplication::processEvents();
        QThread::msleep(1);
    }
    REQUIRE_FALSE(audio.loadingSoundFont());
    CHECK(audio.guitarSfz() == previous);
    CHECK(audio.errorMessage().contains(QStringLiteral("Guitar Pro")));
    CHECK(broken.size() == 0);
}
