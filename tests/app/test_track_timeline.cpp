// SPDX-License-Identifier: AGPL-3.0-or-later
#include "meter_hub.hpp"
#include "score_document.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <catch2/catch_test_macros.hpp>

#include <memory>

namespace {

std::unique_ptr<QObject> watchScrollbar(QQmlEngine& engine, QQuickItem* scrollBar) {
    QQmlComponent watcherComponent(&engine);
    watcherComponent.setData("import QtQuick\n"
                             "Connections {\n"
                             "  property int flashes: 0\n"
                             "  function onSizeChanged() {\n"
                             "    if (target && target.size < 1.0 - 1e-8) flashes += 1;\n"
                             "  }\n"
                             "}\n",
                             QUrl());
    REQUIRE(watcherComponent.isReady());
    std::unique_ptr<QObject> watcher(watcherComponent.createWithInitialProperties(
        {{QStringLiteral("target"), QVariant::fromValue(scrollBar)}}));
    REQUIRE(watcher);
    return watcher;
}

} // namespace

TEST_CASE("Track timeline: fit every resize before the next frame and preserve manual zoom") {
    QQmlEngine engine;
    ghostnote::app::ScoreDocument score;
    score.newSong(QStringLiteral("electric-guitar"));
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "TrackTimeline");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> object(component.createWithInitialProperties(
        {{QStringLiteral("document"), QVariant::fromValue(&score)},
         {QStringLiteral("width"), 640},
         {QStringLiteral("height"), 180},
         {QStringLiteral("position"), 0},
         {QStringLiteral("speed"), 1},
         {QStringLiteral("playing"), false},
         {QStringLiteral("rowHeight"), 64},
         {QStringLiteral("scroll"), 0},
         {QStringLiteral("header"), 28},
         {QStringLiteral("count"), 1}}));
    auto* timeline = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(timeline);
    auto* axis = timeline->findChild<QObject*>(QStringLiteral("tracksAxis"));
    REQUIRE(axis);
    const double duration = axis->property("duration").toDouble();
    REQUIRE(duration > 0);
    // Find the horizontal scrollbar and verify it never flashes while fitted.
    QQuickItem* scrollBar = nullptr;
    for (QQuickItem* child : timeline->childItems()) {
        if (child->inherits("QQuickScrollBar")) {
            scrollBar = child;
            break;
        }
    }
    REQUIRE(scrollBar != nullptr);
    const auto watcher = watchScrollbar(engine, scrollBar);
    for (int width : {601, 539, 328, 152, 301, 640}) {
        timeline->setWidth(width);
        CHECK(axis->property("span").toDouble() >= duration - 1e-8);
        CHECK(scrollBar->property("size").toDouble() == 1.0);
    }
    CHECK(watcher->property("flashes").toInt() == 0);
    timeline->setProperty("fitted", false);
    REQUIRE(QMetaObject::invokeMethod(axis, "zoomIn"));
    timeline->setWidth(580);
    CHECK(axis->property("span").toDouble() < duration);
    CHECK(scrollBar->property("size").toDouble() < 1.0);
}

TEST_CASE(
    "Tracks pane: PS-06 no transient scrollbars across threshold and keeps selected track in view",
    "[app][tracks]") {
    QQmlEngine engine;
    ghostnote::app::ScoreDocument score;
    score.newSong(QStringLiteral("electric-guitar"));
    for (int i = 0; i < 6; ++i) {
        score.addTrack(QStringLiteral("acoustic-guitar"));
    }
    ghostnote::app::MeterHub meters;

    QQmlComponent settingsComponent(&engine);
    settingsComponent.setData("import QtQuick\n"
                              "QtObject {\n"
                              "  property bool timeline: true\n"
                              "  property bool compact: false\n"
                              "  property bool folded: false\n"
                              "  property int side: 442\n"
                              "}\n",
                              QUrl());
    REQUIRE(settingsComponent.isReady());
    std::unique_ptr<QObject> settings(settingsComponent.create());
    REQUIRE(settings);

    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "TracksPane");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> object(component.createWithInitialProperties(
        {{QStringLiteral("document"), QVariant::fromValue(&score)},
         {QStringLiteral("meters"), QVariant::fromValue(&meters)},
         {QStringLiteral("settings"), QVariant::fromValue(settings.get())},
         {QStringLiteral("position"), 0.0},
         {QStringLiteral("speed"), 1.0},
         {QStringLiteral("playing"), false},
         {QStringLiteral("width"), 900},
         {QStringLiteral("height"), 620}}));
    auto* pane = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(pane);

    QQuickWindow window;
    window.resize(900, 620);
    window.show();
    pane->setParentItem(window.contentItem());
    QCoreApplication::processEvents();

    auto* list = pane->findChild<QQuickItem*>(QStringLiteral("lowerTracksList"));
    REQUIRE(list);
    QQuickItem* vbar = nullptr;
    for (QQuickItem* child : list->childItems()) {
        if (child->inherits("QQuickScrollBar")) {
            vbar = child;
            break;
        }
    }
    REQUIRE(vbar != nullptr);

    // Fitting height: crossing between timeline (>= 460) and table (< 460) never shows a scrollbar.
    const auto watcher = watchScrollbar(engine, vbar);
    for (int w : {900, 520, 461, 460, 459, 360, 460, 720, 900}) {
        pane->setWidth(w);
        QCoreApplication::processEvents();
        CHECK(vbar->property("size").toDouble() == 1.0);
    }
    CHECK(watcher->property("flashes").toInt() == 0);

    // Overflowing height: remains scrollable and keeps the selected track in view.
    pane->setHeight(180);
    QCoreApplication::processEvents();
    CHECK(vbar->property("size").toDouble() < 1.0);
    score.focusTrack(6);
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < 1000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        const double contentY = list->property("contentY").toDouble();
        const double rowHeight = pane->property("rowHeight").toDouble();
        if (7.0 * rowHeight <= contentY + list->height() + 1.0) {
            break;
        }
    }
    const double contentY = list->property("contentY").toDouble();
    const double rowHeight = pane->property("rowHeight").toDouble();
    const double listHeight = list->height();
    const double trackTop = 6.0 * rowHeight;
    const double trackBottom = 7.0 * rowHeight;
    CAPTURE(contentY, listHeight, rowHeight, pane->property("activeIndex").toInt(),
            list->property("count").toInt());
    CHECK(trackTop >= contentY - 1.0);
    CHECK(trackBottom <= contentY + listHeight + 1.0);
}
