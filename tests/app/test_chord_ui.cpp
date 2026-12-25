// SPDX-License-Identifier: AGPL-3.0-or-later
#include "chord_input.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QQmlApplicationEngine>
#include <QQmlExtensionPlugin>
#include <QQmlListReference>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <catch2/catch_test_macros.hpp>
Q_IMPORT_QML_PLUGIN(Ghostnote_AppPlugin)

namespace {
template <typename Done>
bool waitFor(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 15000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}
} // namespace

TEST_CASE("Chord explorer loads from the menu and inserts the original shape", "[app][chord]") {
    QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QQmlApplicationEngine engine;
    engine.setInitialProperties({
        {QStringLiteral("rememberSettings"), false},
        {QStringLiteral("windowStateFile"), dir.filePath(QStringLiteral("window.ini"))},
        {QStringLiteral("recoveryFolder"), dir.filePath(QStringLiteral("recovery"))},
    });
    engine.loadFromModule("Ghostnote.App", "Main");
    REQUIRE_FALSE(engine.rootObjects().isEmpty());
    auto* window = qobject_cast<QQuickWindow*>(engine.rootObjects().front());
    REQUIRE(window);
    auto* docs = window->findChild<QObject*>(QStringLiteral("documents"));
    REQUIRE(QMetaObject::invokeMethod(docs, "newSong",
                                      Q_ARG(QString, QStringLiteral("electric-guitar"))));
    auto* score = window->property("score").value<ghostnote::app::ScoreDocument*>();
    REQUIRE(waitFor([&] { return score && score->pageCount() > 0 && !score->busy(); }));
    const QQmlListReference commands(window, "commandItems");
    for (qsizetype i = 0; i < commands.count(); ++i) {
        auto* item = commands.at(i);
        if (item->property("command").toString() == QStringLiteral("edit.chord")) {
            REQUIRE(QMetaObject::invokeMethod(item, "triggered"));
            break;
        }
    }
    auto* quick = window->findChild<QObject*>(QStringLiteral("chordPopup"));
    REQUIRE(quick);
    auto* explore = quick->findChild<QObject*>(QStringLiteral("exploreChordButton"));
    REQUIRE(explore);
    REQUIRE(QMetaObject::invokeMethod(explore, "clicked"));
    auto* popup = window->findChild<QObject*>(QStringLiteral("chordExplorer"));
    REQUIRE(popup);
    REQUIRE(waitFor([&] { return popup->property("ready").toBool(); }));
    REQUIRE(popup->property("symbol").toString() == QStringLiteral("C"));
    REQUIRE_FALSE(popup->property("shape").toString().isEmpty());
    popup->setProperty("mode", 2);
    popup->setProperty("keys", QVariantList{60, 64, 67});
    REQUIRE(QMetaObject::invokeMethod(popup, "identify"));
    REQUIRE(popup->property("symbol").toString() == QStringLiteral("C"));
    popup->setProperty("mode", 1);
    auto* field = popup->findChild<QObject*>(QStringLiteral("chordFrets"));
    REQUIRE(field);
    field->setProperty("text", QStringLiteral("x32010"));
    REQUIRE(QMetaObject::invokeMethod(field, "textEdited"));
    REQUIRE(popup->property("symbol").toString() == QStringLiteral("C"));
    REQUIRE(popup->property("shape").toString() == QStringLiteral("x32010"));
    ghostnote::app::ChordInput input;
    static_cast<void>(input.begin(score));
    const QList<int> expected{48, 52, 55, 60, 64};
    CHECK(input.soundingKeys(QStringLiteral("x32010")) == expected);
    CHECK(input.parse(QStringLiteral("x32099x")).isEmpty());
    REQUIRE_FALSE(score->modified());
    auto* insert = popup->findChild<QObject*>(QStringLiteral("insertDiagram"));
    REQUIRE(insert);
    REQUIRE(QMetaObject::invokeMethod(insert, "clicked"));
    REQUIRE(score->modified());
    score->undo();
    CHECK_FALSE(score->modified());
    // A symbol spelt another way has its positions too, and goes in as typed.
    REQUIRE(QMetaObject::invokeMethod(popup, "start", Q_ARG(QString, QStringLiteral("CM7"))));
    REQUIRE(waitFor([&] { return popup->property("ready").toBool(); }));
    CHECK(popup->property("symbol").toString() == QStringLiteral("CM7"));
    REQUIRE(QMetaObject::invokeMethod(insert, "clicked"));
    CHECK(score->modified());
}
