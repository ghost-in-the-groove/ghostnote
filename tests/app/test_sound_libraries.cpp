// SPDX-License-Identifier: AGPL-3.0-or-later
#include "audio_controller.hpp"
#include "sound_libraries.hpp"
#include <QCoreApplication>
#include <QDeadlineTimer>
#include <QFile>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QTemporaryDir>
#include <QThread>
#include <QUrl>
#include <catch2/catch_test_macros.hpp>

#include <memory>

TEST_CASE("The sound library panel can open with a transient audio controller") {
    ghostnote::app::AudioController audio;
    QQmlEngine engine;
    QQmlComponent panel(&engine);
    panel.loadFromModule("Ghostnote.App", "SoundLibraries");
    INFO(panel.errorString().toStdString());
    REQUIRE(panel.isReady());
    const std::unique_ptr<QObject> view(panel.createWithInitialProperties(
        {{QStringLiteral("playback"), QVariant::fromValue(&audio)}}));
    REQUIRE(view != nullptr);
    const auto* discovery = view->findChild<ghostnote::app::SoundLibraries*>();
    REQUIRE(discovery != nullptr);
    CHECK(discovery->folders().isEmpty());
}

TEST_CASE("Library discovery is lazy and forgetting a folder leaves its files alone") {
    QTemporaryDir root;
    REQUIRE(root.isValid());
    QFile sample(root.filePath(QStringLiteral("library-test.SFZ")));
    REQUIRE(sample.open(QIODevice::WriteOnly));
    sample.close();
    ghostnote::app::SoundLibraries libraries;
    REQUIRE_FALSE(libraries.busy());
    REQUIRE(libraries.entries().isEmpty());
    auto wait = [&] {
        QDeadlineTimer deadline(10000);
        while (libraries.busy() && !deadline.hasExpired()) {
            QCoreApplication::processEvents();
            QThread::msleep(1);
        }
        REQUIRE_FALSE(libraries.busy());
    };
    libraries.addFolder(QUrl::fromLocalFile(root.path()));
    wait();
    REQUIRE(libraries.folders().size() == 1);
    auto containsSample = [&] {
        for (const auto& entry : libraries.entries()) {
            if (entry.toMap().value(QStringLiteral("path")).toString() == sample.fileName()) {
                return true;
            }
        }
        return false;
    };
    CHECK(containsSample());
    libraries.addFolder(QUrl::fromLocalFile(root.path()));
    libraries.addFolder(QUrl(QStringLiteral("https://example.org")));
    CHECK(libraries.folders().size() == 1);
    libraries.rescan();
    libraries.forgetFolder(root.path());
    wait();
    CHECK(libraries.folders().isEmpty());
    CHECK_FALSE(containsSample());
    CHECK(sample.exists());
}
