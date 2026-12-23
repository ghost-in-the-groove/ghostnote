// SPDX-License-Identifier: AGPL-3.0-or-later
#include <ghostnote/core/instrument.hpp>
#include <ghostnote/core/song.hpp>

#include "recovery_store.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QJSValue>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <catch2/catch_test_macros.hpp>

Q_IMPORT_QML_PLUGIN(Ghostnote_AppPlugin)

namespace {

template <typename Done>
bool waitFor(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 10000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

} // namespace

TEST_CASE("Recovery dialog: a damaged copy is told as one that can only be discarded",
          "[app][recovery]") {
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString folder = dir.filePath(QStringLiteral("recovery"));
    QString path;
    {
        ghostnote::app::RecoveryStore writer(folder);
        ghostnote::core::Song song;
        song.addTrack(ghostnote::core::Track::fromPreset(
            *ghostnote::core::findInstrumentPreset("electric-guitar")));
        song.appendMeasures(1);
        REQUIRE(writer.write(song, {}, QStringLiteral("Riff"), writer.removals()));
        path = writer.copyFile();
    }
    {
        QFile damaged(path);
        REQUIRE(damaged.open(QIODevice::WriteOnly | QIODevice::Truncate));
        REQUIRE(damaged.write("not a song") == 10);
    }

    QQmlApplicationEngine engine;
    engine.setInitialProperties({
        {QStringLiteral("rememberSettings"), false},
        {QStringLiteral("windowStateFile"), dir.filePath(QStringLiteral("window.ini"))},
        {QStringLiteral("recoveryFolder"), folder},
    });
    engine.loadFromModule("Ghostnote.App", "Main");
    REQUIRE_FALSE(engine.rootObjects().isEmpty());
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().front());
    REQUIRE(window);
    QObject* dialog = nullptr;
    REQUIRE(waitFor([&] {
        dialog = window->findChild<QObject*>(QStringLiteral("recoveryDialog"));
        return dialog != nullptr && dialog->property("count").toInt() == 1;
    }));

    REQUIRE(QMetaObject::invokeMethod(dialog, "recover", Q_ARG(int, 0)));
    REQUIRE(waitFor([&] { return !dialog->property("problem").toString().isEmpty(); }));
    CHECK(dialog->property("problem").toString().contains(QStringLiteral("damaged")));
    CHECK(dialog->property("count").toInt() == 1);
}

TEST_CASE("Recovery dialog: more copies than there is room for scroll above its foot",
          "[app][recovery]") {
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString folder = dir.filePath(QStringLiteral("recovery"));
    constexpr int kCopies = 14;
    for (int i = 0; i < kCopies; ++i) {
        ghostnote::app::RecoveryStore writer(folder);
        ghostnote::core::Song song;
        song.addTrack(ghostnote::core::Track::fromPreset(
            *ghostnote::core::findInstrumentPreset("electric-guitar")));
        song.appendMeasures(1);
        REQUIRE(writer.write(song, {}, QStringLiteral("Riff"), writer.removals()));
    }

    QQmlApplicationEngine engine;
    engine.setInitialProperties({
        {QStringLiteral("rememberSettings"), false},
        {QStringLiteral("windowStateFile"), dir.filePath(QStringLiteral("window.ini"))},
        {QStringLiteral("recoveryFolder"), folder},
    });
    engine.loadFromModule("Ghostnote.App", "Main");
    REQUIRE_FALSE(engine.rootObjects().isEmpty());
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().front());
    REQUIRE(window);
    window->resize(1100, 700);
    QObject* dialog = nullptr;
    QObject* rows = nullptr;
    REQUIRE(waitFor([&] {
        dialog = window->findChild<QObject*>(QStringLiteral("recoveryDialog"));
        if (dialog == nullptr || dialog->property("count").toInt() != kCopies) {
            return false;
        }
        rows = dialog->findChild<QObject*>(QStringLiteral("recoveryRows"));
        return rows != nullptr && dialog->property("opened").toBool() && window->height() == 700 &&
               rows->property("height").toDouble() > 0.0;
    }));
    CHECK(waitFor([&] { return dialog->property("height").toDouble() <= 700.0 - 48.0; }));
    CHECK(rows->property("contentHeight").toDouble() > rows->property("height").toDouble());

    // The question about a copy at the foot of the list comes whole into view.
    CHECK(rows->property("contentY").toDouble() == 0.0);
    QVariant offered = dialog->property("copies");
    if (offered.canConvert<QJSValue>()) {
        offered = offered.value<QJSValue>().toVariant();
    }
    const QVariantList copies = offered.toList();
    REQUIRE(copies.size() == kCopies);
    REQUIRE(dialog->setProperty("confirmingFile", copies.back().toMap()[QStringLiteral("file")]));
    CHECK(waitFor([&] {
        return rows->property("contentY").toDouble() + rows->property("height").toDouble() >
               rows->property("contentHeight").toDouble() - 1.0;
    }));
}
