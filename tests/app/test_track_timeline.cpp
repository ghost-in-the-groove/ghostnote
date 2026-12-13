// SPDX-License-Identifier: AGPL-3.0-or-later
#include "score_document.hpp"
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <catch2/catch_test_macros.hpp>

#include <memory>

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
    for (int width : {601, 539, 328, 152, 301, 640}) {
        timeline->setWidth(width);
        CHECK(axis->property("span").toDouble() >= duration - 1e-8);
    }
    timeline->setProperty("fitted", false);
    REQUIRE(QMetaObject::invokeMethod(axis, "zoomIn"));
    timeline->setWidth(580);
    CHECK(axis->property("span").toDouble() < duration);
}
