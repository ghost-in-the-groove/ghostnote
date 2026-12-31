// SPDX-License-Identifier: AGPL-3.0-or-later
#include "accessible_controls.hpp"
#include "audio_controller.hpp"
#include "lower_panel.hpp"
#include "meter_hub.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include "track_overview.hpp"
#include "window.hpp"
#include "window_state.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>

namespace {

using ghostnote::app::testing::findItem;

QList<QQuickItem*> findItems(QQuickItem* item, const QString& name) {
    QList<QQuickItem*> found;
    if (item == nullptr) {
        return found;
    }
    if (item->objectName() == name) {
        found.append(item);
    }
    for (QQuickItem* child : item->childItems()) {
        found.append(findItems(child, name));
    }
    return found;
}

bool turnUntil(const std::function<bool()>& done, int most) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < most) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
    }
    return done();
}

/// Whether the pane's list of tracks got all its rows, which come a few in each frame.
bool rowsCome(const QQuickItem* pane) {
    const auto* list = pane->findChild<QQuickItem*>(QStringLiteral("lowerTracksList"));
    return list != nullptr &&
           turnUntil([&] { return std::isinf(list->property("reach").toDouble()); }, 15000);
}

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
         {QStringLiteral("floor"), 160},
         {QStringLiteral("count"), 1}}));
    auto* timeline = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(timeline);
    auto* axis = timeline->findChild<QObject*>(QStringLiteral("tracksAxis"));
    REQUIRE(axis);
    const double duration = axis->property("duration").toDouble();
    REQUIRE(duration > 0);
    // The map of the whole song is there only once zoomed in.
    const auto mapped = [timeline] {
        return findItem(timeline, QStringLiteral("tracksMap")) != nullptr;
    };
    for (int width : {601, 539, 328, 152, 301, 640}) {
        timeline->setWidth(width);
        CHECK(axis->property("span").toDouble() >= duration - 1e-8);
        CHECK_FALSE(mapped());
    }
    REQUIRE(QMetaObject::invokeMethod(timeline, "zoom", Q_ARG(double, 1.5), Q_ARG(double, 0.0)));
    timeline->setWidth(580);
    CHECK(axis->property("span").toDouble() < duration);
    REQUIRE(mapped());
    auto* frame = findItem(timeline, QStringLiteral("tracksMapFrame"));
    REQUIRE(frame);
    CHECK(std::abs(frame->width() - 580 * axis->property("span").toDouble() / duration) < 1.0);
    // Zoomed out to the whole song, it is fitted again.
    REQUIRE(QMetaObject::invokeMethod(timeline, "zoom", Q_ARG(double, 0.5), Q_ARG(double, 0.0)));
    CHECK(timeline->property("fitted").toBool());
    CHECK_FALSE(mapped());

    // While an edge moves the whole song is stretched to the room, to its last
    // pixel, and painted at the width it ends with.
    auto* overview = findItem(timeline, QStringLiteral("tracksOverview"));
    REQUIRE(overview);
    const auto end = [&] {
        return overview->mapToItem(timeline, QPointF(overview->width(), 0)).x();
    };
    const double painted = overview->width();
    for (int width : {575, 560, 545}) {
        timeline->setWidth(width);
        CHECK(overview->width() == painted);
        CHECK(std::abs(end() - width) < 0.01);
    }
    CHECK(turnUntil([&] { return overview->width() == 545.0; }, 5000));
    CHECK(std::abs(end() - 545) < 0.01);
    CHECK(axis->property("width").toDouble() == 545.0);
    // Too far from what is painted to stretch it, it is painted there.
    timeline->setWidth(480);
    CHECK(overview->width() == 480.0);
}

TEST_CASE("Track timeline: a track's clips are the measures it plays in", "[app][tracks]") {
    using ghostnote::app::TrackOverview;
    ghostnote::app::testing::SongToEdit song("new");
    ghostnote::app::ScoreDocument& score = song.score;
    ghostnote::app::TimeAxis axis;
    const auto follow = [&] {
        axis.setSequence(score.sequence(), score.sequenceSong());
    };
    QObject::connect(&score, &ghostnote::app::ScoreDocument::sequenceChanged, &axis, follow);
    follow();
    TrackOverview overview;
    overview.setAxis(&axis);
    CHECK(overview.clips(0).empty()); // rests alone

    // The first two measures of eight, and the fourth: two clips.
    for (const int measure : {0, 1, 3}) {
        score.caretToMeasure(measure);
        score.typeDigit(5);
        REQUIRE(song.laidOut());
    }
    const auto clips = overview.clips(0);
    REQUIRE(clips.size() == 2);
    const double measure = clips[1].end - clips[1].start;
    CHECK(clips[0].start == 0.0);
    CHECK(std::abs(clips[0].end - 2 * measure) < 1e-6);
    CHECK(std::abs(clips[1].start - 3 * measure) < 1e-6);
    CHECK(overview.clips(9).empty());

    // A hand that lets go of a whole note a little late does not hold it into the next.
    for (int more = 0; more < 8; ++more) {
        score.insertMeasure(true);
    }
    for (const int held : {3, 5, 7, 9, 11, 13}) {
        score.caretToMeasure(held);
        score.setInputValue(1);
        score.typeDigit(5);
        REQUIRE(song.laidOut());
    }
    score.setHumanTouch(0, true);
    REQUIRE(song.laidOut());
    CHECK(std::ranges::any_of(score.sequence()->notes(), [&](const auto& note) {
        return note.end > static_cast<double>(note.pass + 1) * measure;
    }));
    CHECK(overview.clips(0).size() == 7);
}

TEST_CASE("Track timeline: the caret's measure and the selection move without painting the notes",
          "[app][tracks]") {
    using ghostnote::app::TrackOverview;
    using ghostnote::app::TrackWashes;
    QQmlEngine engine;
    ghostnote::app::ScoreDocument score;
    const auto never = [] {
        return false;
    };
    score.newSong(QStringLiteral("electric-guitar"));
    REQUIRE(turnUntil([&] { return score.sequence() != nullptr && !score.busy(); }, 30000));
    QQuickWindow window;
    window.resize(640, 180);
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
         {QStringLiteral("floor"), 160},
         {QStringLiteral("count"), 1}}));
    auto* timeline = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(timeline);
    timeline->setParentItem(window.contentItem());
    window.show();
    auto* notes =
        qobject_cast<TrackOverview*>(findItem(timeline, QStringLiteral("tracksOverview")));
    auto* washes = qobject_cast<TrackWashes*>(findItem(timeline, QStringLiteral("tracksWashes")));
    REQUIRE(notes);
    REQUIRE(washes);
    REQUIRE(turnUntil([&] { return notes->paints() > 0; }, 5000));
    turnUntil(never, 100);
    const int painted = notes->paints();

    // The caret's measure, the fourth of eight as long, over every track.
    score.caretToMeasure(3);
    REQUIRE(washes->washes().size() == 1);
    const QRectF fourth = washes->washes().front().area;
    CHECK(std::abs(fourth.left() - 3 * fourth.width()) < 0.01);
    CHECK(fourth.height() == washes->height());

    // The selection, as one stretch over it.
    score.extendSelection(2);
    REQUIRE(washes->washes().size() == 2);
    const QRectF range = washes->washes().back().area;
    CHECK(std::abs(range.left() - fourth.left()) < 0.01);
    CHECK(std::abs(range.width() - 3 * fourth.width()) < 0.01);
    CHECK(washes->washes().front().area.left() > fourth.left());
    turnUntil(never, 100);
    CHECK(notes->paints() == painted);

    score.clearSelection();
    CHECK(washes->washes().size() == 1);

    // A note is painted.
    score.typeDigit(5);
    CHECK(turnUntil([&] { return notes->paints() > painted; }, 5000));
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
                              "  property int rowHeight: 44\n"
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
    REQUIRE(rowsCome(pane));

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

    // Fitting height: crossing between the mix and its strip of icons (< 480) shows no scrollbar.
    const auto watcher = watchScrollbar(engine, vbar);
    for (int w : {900, 520, 481, 480, 479, 360, 480, 720, 900}) {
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

TEST_CASE("Tracks pane: shown, it makes its rows a few in each frame, down to the chosen track",
          "[app][tracks][performance]") {
    QQmlEngine engine;
    ghostnote::app::ScoreDocument first;
    ghostnote::app::ScoreDocument second;
    for (auto* score : {&first, &second}) {
        score->newSong(QStringLiteral("electric-guitar"));
        for (int i = 0; i < 39; ++i) {
            score->addTrack(QStringLiteral("acoustic-guitar"));
        }
    }
    first.focusTrack(3);
    second.focusTrack(33);
    ghostnote::app::MeterHub meters;
    QQmlComponent settingsComponent(&engine);
    settingsComponent.setData("import QtQuick\n"
                              "QtObject {\n"
                              "  property bool timeline: true\n"
                              "  property int rowHeight: 30\n"
                              "  property int side: 442\n"
                              "}\n",
                              QUrl());
    const std::unique_ptr<QObject> settings(settingsComponent.create());
    REQUIRE(settings);

    QQuickWindow window;
    window.resize(900, 620);
    window.show();
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "TracksPane");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> pane(component.createWithInitialProperties(
        {{QStringLiteral("parent"), QVariant::fromValue(window.contentItem())},
         {QStringLiteral("document"), QVariant::fromValue(&first)},
         {QStringLiteral("meters"), QVariant::fromValue(&meters)},
         {QStringLiteral("settings"), QVariant::fromValue(settings.get())},
         {QStringLiteral("position"), 0.0},
         {QStringLiteral("speed"), 1.0},
         {QStringLiteral("playing"), false},
         {QStringLiteral("width"), 900},
         {QStringLiteral("height"), 620}}));
    REQUIRE(pane);
    auto* list = pane->findChild<QQuickItem*>(QStringLiteral("lowerTracksList"));
    REQUIRE(list);
    const auto rows = [list] {
        return findItems(list, QStringLiteral("lowerTrackRow")).size();
    };
    const auto whole = [&] {
        return list->height() == pane->property("rowsHeight").toDouble();
    };
    const auto scrolled = [list] {
        return list->property("contentY").toDouble() - list->property("originY").toDouble();
    };

    CHECK(rows() < 4);
    REQUIRE(turnUntil(whole, 15000));
    CHECK(rows() > 15);
    // One that shows from the top leaves it there.
    CHECK(scrolled() == 0.0);

    // Another song, in the same pane.
    pane->setProperty("document", QVariant::fromValue(&second));
    CHECK(rows() < 4);
    REQUIRE(turnUntil(whole, 15000));
    CHECK(rows() > 15);
    CHECK(33 * 30.0 >= scrolled());
    CHECK(34 * 30.0 <= scrolled() + list->height());

    // Gone and back it is as it was.
    list->setProperty("contentY", 0.0);
    pane->setProperty("visible", false);
    QCoreApplication::processEvents();
    pane->setProperty("visible", true);
    CHECK(whole());
    CHECK(rows() > 15);
    CHECK(scrolled() == 0.0);
}

TEST_CASE("Tracks pane: a right click on a track's icon opens its colours alone", "[app][tracks]") {
    const bool timeline = GENERATE(true, false);
    CAPTURE(timeline);
    QQmlEngine engine;
    ghostnote::app::ScoreDocument score;
    score.newSong(QStringLiteral("electric-guitar"));
    ghostnote::app::MeterHub meters;
    QQmlComponent settingsComponent(&engine);
    settingsComponent.setData("import QtQuick\n"
                              "QtObject {\n"
                              "  property bool timeline: true\n"
                              "  property int rowHeight: 44\n"
                              "  property int side: 442\n"
                              "}\n",
                              QUrl());
    const std::unique_ptr<QObject> settings(settingsComponent.create());
    REQUIRE(settings);
    settings->setProperty("timeline", timeline);
    QQuickWindow window;
    window.resize(900, 620);
    window.show();
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "TracksPane");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> pane(component.createWithInitialProperties(
        {{QStringLiteral("parent"), QVariant::fromValue(window.contentItem())},
         {QStringLiteral("document"), QVariant::fromValue(&score)},
         {QStringLiteral("meters"), QVariant::fromValue(&meters)},
         {QStringLiteral("settings"), QVariant::fromValue(settings.get())},
         {QStringLiteral("position"), 0.0},
         {QStringLiteral("speed"), 1.0},
         {QStringLiteral("playing"), false},
         {QStringLiteral("width"), 900},
         {QStringLiteral("height"), 620}}));
    REQUIRE(pane);
    auto* item = qobject_cast<QQuickItem*>(pane.get());
    const auto tile = [item] {
        return findItem(item, QStringLiteral("lowerTrackColourTile"));
    };
    REQUIRE((!timeline || rowsCome(item)));
    REQUIRE(turnUntil([&] { return tile() != nullptr && tile()->width() > 0; }, 15000));
    const auto rightClick = [&window](QPointF at) {
        for (const auto type : {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
            QMouseEvent click(type, at, window.mapToGlobal(at), Qt::RightButton,
                              type == QEvent::MouseButtonPress ? Qt::RightButton : Qt::NoButton,
                              Qt::NoModifier);
            QCoreApplication::sendEvent(&window, &click);
        }
    };
    const auto made = [&pane](const char* name) {
        return pane->findChild<QObject*>(QString::fromLatin1(name));
    };
    // Each is made the first time it opens.
    CHECK(made("trackColourPopup") == nullptr);

    rightClick(tile()->mapToScene(QPointF(tile()->width() / 2, tile()->height() / 2)));
    auto* colours = made("trackColourPopup");
    REQUIRE(colours);
    CHECK(turnUntil([&] { return colours->property("opened").toBool(); }, 15000));
    CHECK(made("lowerRowMenu") == nullptr);
    REQUIRE(QMetaObject::invokeMethod(colours, "close"));
    REQUIRE(turnUntil([&] { return !colours->property("visible").toBool(); }, 15000));

    // Beside it, the row's menu.
    rightClick(tile()->mapToScene(QPointF(tile()->width() + 4, 2)));
    auto* menu = made("lowerRowMenu");
    REQUIRE(menu);
    CHECK(turnUntil([&] { return menu->property("opened").toBool(); }, 15000));
    CHECK_FALSE(colours->property("visible").toBool());
}

TEST_CASE("Tracks pane: master position follows the available toolbar space",
          "[app][tracks][master]") {
    QQmlEngine engine;
    ghostnote::app::ScoreDocument score;
    ghostnote::app::MeterHub meters;
    score.newSong(QStringLiteral("electric-guitar"));
    QQuickWindow window;
    window.resize(1600, 360);
    window.show();
    QQmlComponent component(&engine);
    component.loadFromModule("Ghostnote.App", "LowerPanel");
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    std::unique_ptr<QObject> object(component.createWithInitialProperties(
        {{QStringLiteral("activeTab"), QStringLiteral("tracks")},
         {QStringLiteral("document"), QVariant::fromValue(&score)},
         {QStringLiteral("meters"), QVariant::fromValue(&meters)},
         {QStringLiteral("width"), 1600},
         {QStringLiteral("height"), 360}}));
    auto* panel = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(panel);
    panel->setParentItem(window.contentItem());
    QCoreApplication::processEvents();
    auto* pane = findItem(panel, QStringLiteral("tracksPane"));
    auto* master = findItem(panel, QStringLiteral("tracksMaster"));
    auto* list = findItem(panel, QStringLiteral("lowerTracksList"));
    auto* overview = findItem(panel, QStringLiteral("tracksOverview"));
    REQUIRE(pane);
    REQUIRE(master);
    REQUIRE(list);
    REQUIRE(overview);
    QKeyEvent openMenu(QEvent::KeyPress, Qt::Key_Menu, Qt::NoModifier);
    QCoreApplication::sendEvent(master, &openMenu);
    QCoreApplication::processEvents();
    auto* menu = panel->findChild<QObject*>(QStringLiteral("masterPositionMenu"));
    REQUIRE(menu);
    CHECK(menu->property("count").toInt() == 5);
    CHECK(menu->property("visible").toBool());
    REQUIRE(QMetaObject::invokeMethod(menu, "close"));
    // Beside the ruler, over the mix, it takes no row.
    REQUIRE(panel->property("masterPosition").toString() == QStringLiteral("corner"));
    CHECK(master->y() == 0);
    CHECK(master->height() == list->y());
    CHECK(master->width() == pane->property("side").toDouble());
    const auto cornerHeight = list->height();
    panel->setProperty("masterPosition", QStringLiteral("bottom"));
    QCoreApplication::processEvents();
    CHECK(master->y() + master->height() == pane->height());
    CHECK(master->width() == pane->width());
    const auto initialHeight = list->height();
    CHECK(initialHeight < cornerHeight);
    panel->setProperty("masterPosition", QStringLiteral("top"));
    QCoreApplication::processEvents();
    CHECK(master->y() + master->height() <= list->y());
    CHECK(overview->mapToItem(pane, QPointF()).y() == list->y());
    // Beside the tabs and the tools with all their words, which are wide
    // without the system's fonts.
    panel->setWidth(3000);
    panel->setProperty("masterPosition", QStringLiteral("header"));
    QCoreApplication::processEvents();
    CHECK(list->height() > initialHeight);
    CHECK(master->mapToItem(pane, QPointF(0, master->height())).y() <= 0);
    CHECK(master->isVisible());
    panel->setWidth(500);
    QCoreApplication::processEvents();
    auto* button = findItem(panel, QStringLiteral("masterButton"));
    REQUIRE(button);
    CHECK(button->isVisible());
    CHECK(button->mapToItem(panel, QPointF(button->width(), 0)).x() <= panel->width());
    CHECK_FALSE(master->isVisible());
    REQUIRE(QMetaObject::invokeMethod(button, "clicked"));
    QCoreApplication::processEvents();
    CHECK(master->isVisible());
    panel->setWidth(3000);
    QCoreApplication::processEvents();
    CHECK_FALSE(button->isVisible());
    CHECK(master->isVisible());
    panel->setProperty("masterPosition", QStringLiteral("button"));
    QCoreApplication::processEvents();
    CHECK(button->isVisible());
    CHECK_FALSE(master->isVisible());
}

TEST_CASE("Tracks pane: UX-05 the master stays in reach as the pane folds, scrolls, shortens "
          "and goes to a window",
          "[app][tracks][master]") {
    QQmlEngine engine;
    QList<QQmlError> qmlWarnings;
    QObject::connect(&engine, &QQmlEngine::warnings, &engine,
                     [&](const QList<QQmlError>& warnings) { qmlWarnings.append(warnings); });

    ghostnote::app::ScoreDocument score;
    score.newSong(QStringLiteral("electric-guitar"));
    for (int i = 0; i < 7; ++i) {
        score.addTrack(QStringLiteral("acoustic-guitar"));
    }

    AudioController audio;
    ghostnote::app::MeterHub meters;
    meters.setTransport(&audio);

    QQmlComponent settingsComponent(&engine);
    settingsComponent.setData("import QtQuick\n"
                              "QtObject {\n"
                              "  property bool timeline: true\n"
                              "  property int rowHeight: 44\n"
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
         {QStringLiteral("height"), 300}}));
    auto* pane = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(pane);

    QQuickWindow window;
    window.resize(900, 300);
    window.show();
    pane->setParentItem(window.contentItem());
    REQUIRE(rowsCome(pane));

    auto* list = pane->findChild<QQuickItem*>(QStringLiteral("lowerTracksList"));
    auto* master = pane->findChild<QQuickItem*>(QStringLiteral("tracksMaster"));
    auto* masterVolume = pane->findChild<QQuickItem*>(QStringLiteral("masterVolume"));
    auto* splitter = pane->findChild<QQuickItem*>(QStringLiteral("trackSplitter"));
    REQUIRE(list);
    REQUIRE(master);
    REQUIRE(masterVolume);
    REQUIRE(splitter);
    auto* masterPeak = findItem(masterVolume, QStringLiteral("trackMeterFaderPeak"));
    REQUIRE(masterPeak);
    const auto inReach = [&] {
        CHECK(master->isVisible());
        CHECK(master->x() == 0.0);
        CHECK(master->y() >= 0.0);
        CHECK(master->y() + master->height() <= pane->height());
        CHECK(masterVolume->isVisible());
        CHECK(masterVolume->width() > 0.0);
        CHECK(masterPeak->width() > 0.0);
        CHECK(masterPeak->property("stereo").toBool());
    };
    const auto press = [&](int key) {
        QKeyEvent event(QEvent::KeyPress, key, Qt::NoModifier);
        QCoreApplication::sendEvent(splitter, &event);
        QCoreApplication::processEvents();
    };

    // 1. In the corner beside the ruler, as wide as the mix, whatever that is.
    inReach();
    CHECK(master->y() == 0.0);
    CHECK(master->height() == list->y());
    for (int key : {Qt::Key_Home, Qt::Key_End}) {
        press(key);
        CHECK(master->width() == pane->property("side").toDouble());
        inReach();
    }

    // 2. A click on the ruler seeks and chooses no track.
    QQmlComponent seekWatcherComponent(&engine);
    seekWatcherComponent.setData("import QtQuick\n"
                                 "Connections {\n"
                                 "  property int count: 0\n"
                                 "  function onSeekRequested(seconds) { count += 1; }\n"
                                 "}\n",
                                 QUrl());
    REQUIRE(seekWatcherComponent.isReady());
    std::unique_ptr<QObject> seekWatcher(seekWatcherComponent.createWithInitialProperties(
        {{QStringLiteral("target"), QVariant::fromValue(pane)}}));
    REQUIRE(seekWatcher);
    score.focusTrack(1);
    QCoreApplication::processEvents();
    const QPointF onRuler = pane->mapToScene(QPointF(pane->width() - 60.0, 10.0));
    QMouseEvent rulerPress(QEvent::MouseButtonPress, onRuler, onRuler, QPointF(), Qt::LeftButton,
                           Qt::LeftButton, Qt::NoModifier);
    QMouseEvent rulerRelease(QEvent::MouseButtonRelease, onRuler, onRuler, QPointF(),
                             Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &rulerPress);
    QCoreApplication::sendEvent(&window, &rulerRelease);
    QCoreApplication::processEvents();
    CHECK(seekWatcher->property("count").toInt() >= 1);
    CHECK(score.caretTrack() == 1);

    // 3. Master cannot be mistaken for a selectable instrument track.
    CHECK(list->property("count").toInt() == 8); // only the 8 instrument tracks
    const QPointF masterCenter = master->mapToScene(QPointF(16.0, master->height() * 0.5));
    QMouseEvent masterPress(QEvent::MouseButtonPress, masterCenter, masterCenter, QPointF(),
                            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent masterRelease(QEvent::MouseButtonRelease, masterCenter, masterCenter, QPointF(),
                              Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &masterPress);
    QCoreApplication::sendEvent(&window, &masterRelease);
    QCoreApplication::processEvents();
    CHECK(score.caretTrack() == 1);

    // 4. Scrolling tracks keeps master visible, unclipped, and master volume interactive.
    list->setProperty("contentY", 250.0);
    QCoreApplication::processEvents();
    inReach();

    // Master volume via keyboard Return -> exact % popup updates AudioController::masterVolume.
    masterVolume->forceActiveFocus(Qt::TabFocusReason);
    QKeyEvent enter(QEvent::KeyPress, Qt::Key_Return, Qt::NoModifier);
    QCoreApplication::sendEvent(masterVolume, &enter);
    QCoreApplication::processEvents();
    auto* masterPercent = findItem(window.contentItem(), QStringLiteral("masterVolumePercent"));
    REQUIRE(masterPercent != nullptr);
    CHECK(masterPercent->isVisible());
    masterPercent->setProperty("text", QStringLiteral("65"));
    QMetaObject::invokeMethod(masterPercent, "accepted");
    QCoreApplication::processEvents();
    CHECK(audio.masterVolume() == 0.65);

    // 5. With the mix down to a strip of icons, it has a band of its own under the tracks.
    press(Qt::Key_Home);
    press(Qt::Key_Left);
    CHECK(pane->property("folded").toBool());
    CHECK(master->width() == pane->width());
    CHECK(master->y() + master->height() == pane->height());
    CHECK(list->y() + list->height() <= master->y() + 0.5);
    inReach();

    // 6. The lowest panel keeps it, folded or not.
    pane->setHeight(ghostnote::app::WindowState::kLowestLanes - 40);
    QCoreApplication::processEvents();
    inReach();
    press(Qt::Key_Right);
    CHECK_FALSE(pane->property("folded").toBool());
    CHECK(pane->property("side").toInt() == pane->property("minimum").toInt());
    inReach();

    // 7. A pane too narrow for both keeps the icons beside the song; then a window of its own.
    pane->setHeight(240);
    pane->setWidth(240);
    QCoreApplication::processEvents();
    CHECK(pane->property("folded").toBool());
    inReach();
    settings->setProperty("timeline", false);
    QCoreApplication::processEvents();
    inReach();
    settings->setProperty("timeline", true);

    QQmlComponent panelWinComponent(&engine);
    panelWinComponent.loadFromModule("Ghostnote.App", "PanelWindow");
    INFO(panelWinComponent.errorString().toStdString());
    REQUIRE(panelWinComponent.isReady());
    std::unique_ptr<QObject> winObj(panelWinComponent.createWithInitialProperties(
        {{QStringLiteral("panel"), QStringLiteral("tracks")}}));
    auto* panelWin = qobject_cast<QQuickWindow*>(winObj.get());
    REQUIRE(panelWin);
    auto* slot = panelWin->findChild<QQuickItem*>(QStringLiteral("panelWindowSlot"));
    REQUIRE(slot);
    QElapsedTimer waitTimer;
    waitTimer.start();
    while (waitTimer.elapsed() < 2000 && (slot->width() < 240.0 || slot->height() < 120.0)) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    REQUIRE(slot->width() >= 240.0);
    pane->setParentItem(slot);
    pane->setWidth(slot->width());
    pane->setHeight(slot->height());
    QCoreApplication::processEvents();
    inReach();

    pane->setParentItem(window.contentItem());
    panelWin->close();
    winObj.reset();

    QStringList warningStrings;
    for (const QQmlError& err : qmlWarnings) {
        if (!err.toString().contains(
                QStringLiteral("The current style does not support customization"))) {
            warningStrings << err.toString();
        }
    }
    INFO("QML warnings (" << warningStrings.size()
                          << "): " << warningStrings.join(QStringLiteral(" | ")).toStdString());
    CHECK(warningStrings.isEmpty());
}

TEST_CASE("Tracks pane: UX-04 rows share the height, continuous row resize, alignment, and "
          "virtualization",
          "[app][tracks][ux04]") {
    QQmlEngine engine;
    QList<QQmlError> qmlWarnings;
    QObject::connect(&engine, &QQmlEngine::warnings, &engine,
                     [&](const QList<QQmlError>& warnings) { qmlWarnings.append(warnings); });

    ghostnote::app::ScoreDocument score;
    score.newSong(QStringLiteral("electric-guitar"));
    for (int i = 0; i < 3; ++i) {
        score.addTrack(QStringLiteral("acoustic-guitar"));
    }
    ghostnote::app::MeterHub meters;

    // 1. The rows share the panel's height out until one is chosen.
    QQmlComponent lowerComponent(&engine);
    lowerComponent.loadFromModule("Ghostnote.App", "LowerPanel");
    INFO(lowerComponent.errorString().toStdString());
    REQUIRE(lowerComponent.isReady());
    std::unique_ptr<QObject> lowerObj(lowerComponent.createWithInitialProperties(
        {{QStringLiteral("activeTab"), QStringLiteral("tracks")},
         {QStringLiteral("document"), QVariant::fromValue(&score)},
         {QStringLiteral("meters"), QVariant::fromValue(&meters)},
         {QStringLiteral("width"), 900},
         {QStringLiteral("height"), 280}}));
    auto* lowerPanel = qobject_cast<QQuickItem*>(lowerObj.get());
    REQUIRE(lowerPanel);
    QCoreApplication::processEvents();
    auto* lowerTracks = findItem(lowerPanel, QStringLiteral("tracksPane"));
    REQUIRE(lowerTracks);
    REQUIRE(rowsCome(lowerTracks));
    auto* lowerList = findItem(lowerTracks, QStringLiteral("lowerTracksList"));
    REQUIRE(lowerList);
    CHECK(lowerTracks->property("rowHeight").toInt() ==
          std::clamp(static_cast<int>(lowerList->height() / 4), 30, 92));
    QQmlComponent heightWatcherComp(&engine);
    heightWatcherComp.setData("import QtQuick\n"
                              "Connections {\n"
                              "  property int chosen: 0\n"
                              "  function onTracksRowHeightChosen(h) { chosen = h; }\n"
                              "}\n",
                              QUrl());
    REQUIRE(heightWatcherComp.isReady());
    std::unique_ptr<QObject> heightWatcher(heightWatcherComp.createWithInitialProperties(
        {{QStringLiteral("target"), QVariant::fromValue(lowerPanel)}}));
    REQUIRE(heightWatcher);
    lowerPanel->setProperty("tracksRowHeight", 66);
    QCoreApplication::processEvents();
    CHECK(lowerTracks->property("rowHeight").toInt() == 66);
    auto* lowerBoundary = findItem(lowerTracks, QStringLiteral("trackRowBoundary"));
    REQUIRE(lowerBoundary);
    lowerBoundary->forceActiveFocus(Qt::TabFocusReason);
    QKeyEvent lowerGrow(QEvent::KeyPress, Qt::Key_Down, Qt::NoModifier);
    QCoreApplication::sendEvent(lowerBoundary, &lowerGrow);
    QCoreApplication::processEvents();
    CHECK(lowerTracks->property("rowHeight").toInt() == 70);
    CHECK(heightWatcher->property("chosen").toInt() == 70);
    heightWatcher.reset();
    lowerObj.reset();

    // 2. Draggable row boundary in TracksPane: continuous resize, double-click reset, keyboard
    //    resize, and independence from master & horizontal divider.
    QQmlComponent settingsComponent(&engine);
    settingsComponent.setData("import QtQuick\n"
                              "QtObject {\n"
                              "  property bool timeline: true\n"
                              "  property int rowHeight: 0\n"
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
         {QStringLiteral("height"), 300}}));
    auto* pane = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(pane);

    QQuickWindow window;
    window.resize(900, 300);
    window.show();
    pane->setParentItem(window.contentItem());
    REQUIRE(rowsCome(pane));

    auto* list = findItem(pane, QStringLiteral("lowerTracksList"));
    auto* master = findItem(pane, QStringLiteral("tracksMaster"));
    auto* splitter = findItem(pane, QStringLiteral("trackSplitter"));
    auto* boundary = findItem(pane, QStringLiteral("trackRowBoundary"));
    auto* overview = findItem(pane, QStringLiteral("tracksOverview"));
    REQUIRE(list);
    REQUIRE(master);
    REQUIRE(splitter);
    REQUIRE(boundary);
    REQUIRE(overview);

    const double initialSide = pane->property("side").toDouble();
    const double initialMasterY = master->y();
    const double initialMasterH = master->height();
    const int shared = pane->property("rowHeight").toInt();
    CHECK(shared == static_cast<int>(list->height() / 4));
    settings->setProperty("rowHeight", 44);
    QCoreApplication::processEvents();

    const auto dragAt = [&](const QPointF& start, double dy) {
        QMouseEvent press(QEvent::MouseButtonPress, start, start, QPointF(), Qt::LeftButton,
                          Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &press);
        const QPointF mid(start.x(), start.y() + dy * 0.5);
        QMouseEvent move1(QEvent::MouseMove, mid, mid, QPointF(), Qt::NoButton, Qt::LeftButton,
                          Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &move1);
        const QPointF end(start.x(), start.y() + dy);
        QMouseEvent move2(QEvent::MouseMove, end, end, QPointF(), Qt::NoButton, Qt::LeftButton,
                          Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &move2);
        QMouseEvent release(QEvent::MouseButtonRelease, end, end, QPointF(), Qt::LeftButton,
                            Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &release);
        QCoreApplication::processEvents();
    };

    const auto doubleClickAt = [&](const QPointF& pos) {
        QMouseEvent press1(QEvent::MouseButtonPress, pos, pos, QPointF(), Qt::LeftButton,
                           Qt::LeftButton, Qt::NoModifier);
        QMouseEvent rel1(QEvent::MouseButtonRelease, pos, pos, QPointF(), Qt::LeftButton,
                         Qt::NoButton, Qt::NoModifier);
        QMouseEvent press2(QEvent::MouseButtonPress, pos, pos, QPointF(), Qt::LeftButton,
                           Qt::LeftButton, Qt::NoModifier);
        QMouseEvent dbl(QEvent::MouseButtonDblClick, pos, pos, QPointF(), Qt::LeftButton,
                        Qt::LeftButton, Qt::NoModifier);
        QMouseEvent rel2(QEvent::MouseButtonRelease, pos, pos, QPointF(), Qt::LeftButton,
                         Qt::NoButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &press1);
        QCoreApplication::sendEvent(&window, &rel1);
        QCoreApplication::sendEvent(&window, &press2);
        QCoreApplication::sendEvent(&window, &dbl);
        QCoreApplication::sendEvent(&window, &rel2);
        QCoreApplication::processEvents();
    };

    // Continuous drag down on boundary in timeline mode (+7 -> 51, then +11 -> 62).
    dragAt(boundary->mapToScene(QPointF(100.0, boundary->height() * 0.5)), 7.0);
    CHECK(pane->property("rowHeight").toInt() == 51);
    CHECK(pane->property("side").toDouble() == initialSide);
    CHECK(master->y() == initialMasterY);
    CHECK(master->height() == initialMasterH);

    // Dragging on the timeline side of a row boundary also resizes continuously without seeking.
    score.focusTrack(0);
    QCoreApplication::processEvents();
    const double timelineX = initialSide + 80.0;
    dragAt(boundary->mapToScene(QPointF(timelineX, boundary->height() * 0.5)), 11.0);
    CHECK(pane->property("rowHeight").toInt() == 62);
    CHECK(score.track() == 0);

    // Double-click on row boundary shares the height out again.
    doubleClickAt(boundary->mapToScene(QPointF(timelineX, boundary->height() * 0.5)));
    CHECK(pane->property("rowHeight").toInt() == shared);
    settings->setProperty("rowHeight", 44);
    QCoreApplication::processEvents();

    // Dragging row 1's boundary on the timeline side resizes continuously and double-click resets.
    const double row1BottomY = list->y() + 2.0 * pane->property("rowHeight").toDouble();
    dragAt(QPointF(timelineX, row1BottomY), 20.0);
    CHECK(pane->property("rowHeight").toInt() == 54);
    doubleClickAt(QPointF(timelineX, list->y() + 2.0 * pane->property("rowHeight").toDouble()));
    CHECK(pane->property("rowHeight").toInt() == shared);
    settings->setProperty("rowHeight", 44);
    QCoreApplication::processEvents();

    // Keyboard resize: Down/Plus/Up/Minus/Home/End/0.
    boundary->forceActiveFocus(Qt::TabFocusReason);
    const auto sendKey = [&](int key) {
        QKeyEvent ev(QEvent::KeyPress, key, Qt::NoModifier);
        QCoreApplication::sendEvent(boundary, &ev);
        QCoreApplication::processEvents();
    };
    sendKey(Qt::Key_Down);
    CHECK(pane->property("rowHeight").toInt() == 48);
    sendKey(Qt::Key_Plus);
    CHECK(pane->property("rowHeight").toInt() == 52);
    sendKey(Qt::Key_Up);
    CHECK(pane->property("rowHeight").toInt() == 48);
    sendKey(Qt::Key_Minus);
    CHECK(pane->property("rowHeight").toInt() == 44);
    sendKey(Qt::Key_End);
    CHECK(pane->property("rowHeight").toInt() == ghostnote::app::WindowState::kMaxTracksRowHeight);
    sendKey(Qt::Key_Home);
    CHECK(pane->property("rowHeight").toInt() == 30);
    sendKey(Qt::Key_0);
    CHECK(pane->property("rowHeight").toInt() == shared);
    CHECK(settings->property("rowHeight").toInt() == 0);

    // Horizontal splitter remains independent of rowHeight.
    QKeyEvent splitMove(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
    QCoreApplication::sendEvent(splitter, &splitMove);
    QCoreApplication::processEvents();
    CHECK(pane->property("side").toDouble() == initialSide + 16.0);
    CHECK(pane->property("rowHeight").toInt() == shared);
    settings->setProperty("side", 442);
    QCoreApplication::processEvents();

    // 3. The table writes out what each track is set to and compares it down a column.
    settings->setProperty("timeline", false);
    QCoreApplication::processEvents();
    const auto tableRows = findItems(pane, QStringLiteral("tracksTableRow"));
    REQUIRE(tableRows.size() == 4);
    for (QQuickItem* row : tableRows) {
        const int track = row->property("index").toInt();
        const QVariantMap info = score.tracks().at(track).toMap();
        auto* sound = findItem(row, QStringLiteral("trackSoundCell"));
        auto* tuning = findItem(row, QStringLiteral("trackTuningCell"));
        auto* effects = findItem(row, QStringLiteral("trackEffectsCell"));
        REQUIRE(sound);
        REQUIRE(tuning);
        REQUIRE(effects);
        CHECK(sound->property("text") == info.value(QStringLiteral("sound")));
        CHECK(tuning->property("text") == info.value(QStringLiteral("tuning")));
        CHECK(sound->x() < tuning->x());
        CHECK(sound->x() == findItem(tableRows.first(), QStringLiteral("trackSoundCell"))->x());
        CHECK(findItem(row, QStringLiteral("trackVolume"))->isVisible());
        CHECK(findItem(row, QStringLiteral("trackPan"))->isVisible());
    }

    // 4. Strict alignment with TrackTimeline at every row height and scroll offset.
    settings->setProperty("timeline", true);
    QCoreApplication::processEvents();
    overview = findItem(pane, QStringLiteral("tracksOverview"));
    REQUIRE(overview);
    for (int h : {30, 37, 44, 58, 84, 120}) {
        settings->setProperty("rowHeight", h);
        QCoreApplication::processEvents();
        QMetaObject::invokeMethod(list, "forceLayout");
        list->setProperty("contentY", h >= 58 ? 25.0 : 0.0);
        QCoreApplication::processEvents();
        QMetaObject::invokeMethod(list, "forceLayout");
        QCoreApplication::processEvents();
        CHECK(overview->property("rowHeight").toDouble() == static_cast<double>(h));
        const double scroll = overview->property("scroll").toDouble();
        CHECK(overview->mapToItem(pane, QPointF(0, 0)).y() == list->y());
        for (QQuickItem* row : findItems(list, QStringLiteral("lowerTrackRow"))) {
            const int idx = row->property("index").toInt();
            const double expectedY = list->y() + idx * static_cast<double>(h) - scroll;
            CHECK(std::abs(row->mapToItem(pane, QPointF(0, 0)).y() - expectedY) <= 0.5);
        }
    }

    // AccessibleControls compliance across timeline and table modes at min/default/max heights.
    ghostnote::app::AccessibleControls accessible;
    for (bool tl : {true, false}) {
        settings->setProperty("timeline", tl);
        for (int h : {30, 44, 120}) {
            settings->setProperty("rowHeight", h);
            QCoreApplication::processEvents();
            accessible.walk(pane);
        }
    }
    INFO(accessible.problems().join(QStringLiteral(" | ")).toStdString());
    CHECK(accessible.problems().isEmpty());

    // 5. Long track list virtualization: only visible rows are instantiated.
    settings->setProperty("timeline", true);
    for (int i = 0; i < 56; ++i) {
        score.addTrack(QStringLiteral("acoustic-guitar"));
    }
    REQUIRE(list->property("count").toInt() == 60);
    for (int h : {30, 44, 80}) {
        settings->setProperty("rowHeight", h);
        QCoreApplication::processEvents();
        QMetaObject::invokeMethod(list, "forceLayout");
        list->setProperty("contentY", 0.0);
        QCoreApplication::processEvents();
        QMetaObject::invokeMethod(list, "forceLayout");
        QCoreApplication::processEvents();
        const qsizetype visibleRows = findItems(list, QStringLiteral("lowerTrackRow")).size();
        CAPTURE(h, visibleRows, list->height());
        CHECK(visibleRows > 0);
        CHECK(visibleRows <= static_cast<int>(std::ceil(list->height() / h)) + 2);
        CHECK(visibleRows < 16);
    }

    QStringList warningStrings;
    for (const QQmlError& err : qmlWarnings) {
        if (!err.toString().contains(
                QStringLiteral("The current style does not support customization"))) {
            warningStrings << err.toString();
        }
    }
    INFO("QML warnings (" << warningStrings.size()
                          << "): " << warningStrings.join(QStringLiteral(" | ")).toStdString());
    CHECK(warningStrings.isEmpty());
}
