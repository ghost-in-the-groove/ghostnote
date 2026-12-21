// SPDX-License-Identifier: AGPL-3.0-or-later
#include "score_document.hpp"
#include "song_profile.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <catch2/catch_test_macros.hpp>

#include <memory>

TEST_CASE("Entry layout keeps all voices and shows the dynamic choices in one row", "[app]") {
    ghostnote::app::ScoreDocument document;
    document.newSong(QStringLiteral("electric-guitar"));
    QStringList warnings;
    QQmlEngine engine;
    QObject::connect(&engine, &QQmlEngine::warnings, &engine, [&](const QList<QQmlError>& list) {
        for (const auto& item : list) {
            warnings.push_back(item.toString());
        }
    });
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import QtQuick.Controls
        import Ghostnote.App
        ApplicationWindow {
            id: window
            width: 1100
            height: 480
            visible: true
            required property ScoreDocument document
            CaretEditor { id: caret; document: window.document }
            EntryBar {
                objectName: "entry"
                document: window.document
                editor: caret
            }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> window(component.createWithInitialProperties(
        {{QStringLiteral("document"), QVariant::fromValue(&document)}}));
    REQUIRE(window);
    QCoreApplication::processEvents();
    auto* entry = window->findChild<QQuickItem*>(QStringLiteral("entry"));
    REQUIRE(entry);
    const auto full = entry->implicitWidth();
    CHECK(full > 500.);
    entry->setProperty("small", true);
    CHECK(entry->implicitWidth() < full);
    auto* tool = entry->findChild<QQuickItem*>(QStringLiteral("dynamicTool"));
    REQUIRE(tool);
    REQUIRE(QMetaObject::invokeMethod(tool, "clicked"));
    QCoreApplication::processEvents();
    auto* picker = entry->findChild<QObject*>(QStringLiteral("entryDynamics"));
    REQUIRE(picker);
    REQUIRE(picker->property("visible").toBool());
    auto* content = picker->property("contentItem").value<QQuickItem*>();
    REQUIRE(content);
    int count = 0;
    for (const auto* row : content->childItems()) {
        double left = -1;
        for (const auto* child : row->childItems()) {
            if (child->objectName().startsWith(QStringLiteral("dynamicLevel"))) {
                CHECK(child->x() > left);
                left = child->x();
                ++count;
            }
        }
    }
    CHECK(count == 8);
    REQUIRE(QMetaObject::invokeMethod(picker, "close"));
    REQUIRE(entry->findChild<QQuickItem*>(QStringLiteral("allVoicesBtn")));
    INFO(warnings.join(QStringLiteral("\n")).toStdString());
    CHECK(warnings.empty());
}

TEST_CASE("SongString samples sequenced attacks and leaves silence empty", "[app]") {
    ghostnote::app::ScoreDocument document;
    document.newSong(QStringLiteral("electric-guitar"));
    ghostnote::app::SongProfile profile;
    REQUIRE(profile.sample(nullptr, 8).empty());
    const auto empty = profile.sample(&document, 128);
    REQUIRE(empty.size() == 128);
    CHECK(empty.front() == 0.);
    document.typeDigit(3);
    document.endTyping();
    QElapsedTimer timer;
    timer.start();
    while (document.busy() && timer.elapsed() < 5000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    REQUIRE_FALSE(document.busy());
    const auto played = profile.sample(&document, 128);
    REQUIRE(played.size() == 128);
    CHECK(played.front() > 0.);
    CHECK(played.front() <= 1.);
    CHECK(played.back() == 0.);
    CHECK(profile.sample(&document, 100000).size() == 8192);
}
