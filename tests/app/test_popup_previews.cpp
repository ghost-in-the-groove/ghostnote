// SPDX-License-Identifier: AGPL-3.0-or-later
#include "score_document.hpp"
#include <QCoreApplication>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <catch2/catch_test_macros.hpp>

#include <memory>

TEST_CASE("Popup previews follow keyboard selection without triggering a menu command", "[app]") {
    QQmlEngine engine;
    QQuickWindow window;
    window.resize(720, 500);
    window.show();
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import Ghostnote.App
        Item {
            property int runs: 0
            property alias result: menu.resultTitle
            property string status: [menu.currentIndex, menu.visible, menu.hasResults,
                                     menu.candidate?.enabled, menu.candidate?.previewTitle].join(" ")
            property alias menuHeight: menu.height
            AppMenu {
                id: menu
                previewTitle: "C4"
                AppMenuItem { text: "Up"; previewTitle: "C♯4"; onTriggered: runs++ }
                AppMenuItem { text: "Down"; previewTitle: "B3"; onTriggered: runs++ }
            }
            function showMenu() { menu.open(); menu.currentIndex = 0; }
            function next() { menu.currentIndex = 1; }
            function hideMenu() { menu.close(); }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> object(component.create());
    auto* host = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(host);
    host->setParentItem(window.contentItem());
    REQUIRE(QMetaObject::invokeMethod(host, "showMenu"));
    QCoreApplication::processEvents();
    INFO(host->property("status").toString().toStdString());
    INFO(host->property("result").toString().toStdString());
    CHECK(host->property("result").toString() == QStringLiteral("C♯4"));
    const auto height = host->property("menuHeight").toReal();
    REQUIRE(QMetaObject::invokeMethod(host, "next"));
    CHECK(host->property("result").toString() == QStringLiteral("B3"));
    CHECK(host->property("menuHeight").toReal() == height);
    REQUIRE(QMetaObject::invokeMethod(host, "hideMenu"));
    CHECK(host->property("runs").toInt() == 0);
}

TEST_CASE("Popup controls keep short values compact and give long choices room", "[app]") {
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import Ghostnote.App
        Item {
            PopupComboBox { id: choice; objectName: "choice"; popupWidthLimit: 390; model: ["4", "Sixteenth note triplets"] }
            Stepper { objectName: "amount"; from: 0; to: 100; value: 100 }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> object(component.create());
    REQUIRE(object);
    auto* choice = object->findChild<QQuickItem*>(QStringLiteral("choice"));
    auto* amount = object->findChild<QQuickItem*>(QStringLiteral("amount"));
    REQUIRE(choice);
    REQUIRE(amount);
    CHECK(choice->implicitWidth() < choice->implicitHeight() * 3);
    CHECK(amount->implicitWidth() < amount->implicitHeight() * 4);
    choice->setProperty("currentIndex", 1);
    CHECK(choice->implicitWidth() > amount->implicitWidth());
    CHECK(choice->implicitWidth() >= choice->property("implicitContentWidth").toReal() +
                                         choice->property("leftPadding").toReal() +
                                         choice->property("rightPadding").toReal());
}

TEST_CASE("Timeline choices preview the song without committing on dismissal", "[app]") {
    QQmlEngine engine;
    QQuickWindow window;
    window.resize(840, 500);
    window.show();
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import Ghostnote.App
        SongString { width: 800; duration: 10 }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> object(component.create());
    auto* timeline = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(timeline);
    timeline->setParentItem(window.contentItem());
    const auto findPanel = [timeline]() {
        return timeline->findChild<QObject*>(QStringLiteral("timelineOptions"));
    };
    CHECK_FALSE(findPanel());
    REQUIRE(
        QMetaObject::invokeMethod(timeline, "showOptions", Q_ARG(double, 20.), Q_ARG(double, 10.)));
    auto* panel = findPanel();
    REQUIRE(panel);
    panel->setProperty("candidateMode", 3);
    CHECK(timeline->property("displayMode").toInt() == 3);
    CHECK(timeline->property("mode").toInt() == 0);
    REQUIRE(QMetaObject::invokeMethod(panel, "close"));
    CHECK(timeline->property("displayMode").toInt() == 0);
    CHECK(timeline->property("mode").toInt() == 0);
}

TEST_CASE("Popup note preview keeps the chosen note unchanged until activation", "[app]") {
    ghostnote::app::ScoreDocument score;
    score.newSong(QStringLiteral("electric-guitar"));
    score.addRollNoteAt(0, 0, 0, 0, 0, 1, 64);
    score.selectRollNote(0, 0, 0, 0, 0, 0);
    QQmlEngine engine;
    QQuickWindow window;
    window.resize(850, 580);
    window.show();
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import Ghostnote.App
        Item {
            id: host
            property alias summary: panel.summary
            property alias candidate: panel.candidate
            required property ScoreDocument score
            NoteOptions { id: panel; document: score; editor: CaretEditor { document: score } }
            function openNote() {
                panel.present(host, 30, 30);
            }
            function dismiss() { panel.close(); }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> object(component.createWithInitialProperties(
        {{QStringLiteral("score"), QVariant::fromValue(&score)}}));
    auto* host = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(host);
    host->setParentItem(window.contentItem());
    REQUIRE(QMetaObject::invokeMethod(host, "openNote"));
    host->setProperty("candidate", QStringLiteral("pitchUp"));
    CHECK(host->property("summary").toString() == QStringLiteral("E4 → F4"));
    REQUIRE(QMetaObject::invokeMethod(host, "dismiss"));
    CHECK(score.selectedNotePreview().value(QStringLiteral("pitch")).toString() ==
          QStringLiteral("E4"));
    // The sheet writes an altered pitch with the signs the roll has, not "Eb4".
    const QString down = score.selectedNotePreview().value(QStringLiteral("pitchDown")).toString();
    CHECK((down.contains(QChar(0x266D)) || down.contains(QChar(0x266F))));
}
