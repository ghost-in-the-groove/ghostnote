// SPDX-License-Identifier: AGPL-3.0-or-later
#include "accessible_controls.hpp"
#include "audio_controller.hpp"
#include "meter_hub.hpp"
#include "score_document.hpp"
#include "track_overview.hpp"
#include "window_state.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QKeyEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <memory>

namespace {

QQuickItem* findItem(QQuickItem* item, const QString& name) {
    if (item == nullptr || item->objectName() == name) {
        return item;
    }
    for (QQuickItem* child : item->childItems()) {
        if (QQuickItem* found = findItem(child, name)) {
            return found;
        }
    }
    return nullptr;
}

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

TEST_CASE("Track timeline: the caret's measure and the selection move without painting the notes",
          "[app][tracks]") {
    using ghostnote::app::TrackOverview;
    using ghostnote::app::TrackWashes;
    QQmlEngine engine;
    ghostnote::app::ScoreDocument score;
    const auto turnUntil = [](const auto& done, int most) {
        QElapsedTimer clock;
        clock.start();
        while (!done() && clock.elapsed() < most) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        }
        return done();
    };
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
    auto* navigation = findItem(panel, QStringLiteral("timelineNavStrip"));
    REQUIRE(navigation);
    auto* menu = panel->findChild<QObject*>(QStringLiteral("masterPositionMenu"));
    REQUIRE(menu);
    CHECK(menu->property("count").toInt() == 4);
    QKeyEvent openMenu(QEvent::KeyPress, Qt::Key_Menu, Qt::NoModifier);
    QCoreApplication::sendEvent(master, &openMenu);
    QCoreApplication::processEvents();
    CHECK(menu->property("visible").toBool());
    REQUIRE(QMetaObject::invokeMethod(menu, "close"));
    REQUIRE(panel->property("masterPosition").toString() == QStringLiteral("bottom"));
    CHECK(master->y() + master->height() == pane->height());
    const auto initialHeight = list->height();
    panel->setProperty("masterPosition", QStringLiteral("top"));
    QCoreApplication::processEvents();
    CHECK(master->y() + master->height() <= list->y());
    CHECK(navigation->mapToItem(pane, QPointF()).y() == master->y());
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

TEST_CASE("Tracks pane: UX-05 fixed master strip alignment, folding, scrolling, short panel, and "
          "detached window",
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
         {QStringLiteral("height"), 300}}));
    auto* pane = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(pane);

    QQuickWindow window;
    window.resize(900, 300);
    window.show();
    pane->setParentItem(window.contentItem());
    QCoreApplication::processEvents();

    auto* list = pane->findChild<QQuickItem*>(QStringLiteral("lowerTracksList"));
    auto* master = pane->findChild<QQuickItem*>(QStringLiteral("tracksMaster"));
    auto* masterPeak = pane->findChild<QQuickItem*>(QStringLiteral("tracksMasterPeak"));
    auto* masterVolume = pane->findChild<QQuickItem*>(QStringLiteral("masterVolume"));
    auto* navStrip = pane->findChild<QQuickItem*>(QStringLiteral("timelineNavStrip"));
    auto* splitter = pane->findChild<QQuickItem*>(QStringLiteral("trackSplitter"));
    auto* fold = pane->findChild<QQuickItem*>(QStringLiteral("tracksFold"));
    REQUIRE(list);
    REQUIRE(master);
    REQUIRE(masterPeak);
    REQUIRE(masterVolume);
    REQUIRE(navStrip);
    REQUIRE(splitter);
    REQUIRE(fold);

    // 1. Pinned below track controls, matching side width, with timeline nav beside it.
    CHECK(master->isVisible());
    CHECK(master->x() == 0.0);
    CHECK(master->width() == pane->property("side").toDouble());
    CHECK(master->y() + master->height() == pane->height());
    CHECK(list->y() + list->height() <= master->y() + 0.5);
    CHECK(masterPeak->isVisible());
    CHECK(masterPeak->property("stereo").toBool());
    CHECK_FALSE(masterPeak->property("dots").toBool());
    CHECK(masterPeak->width() > 0.0);
    CHECK(masterPeak->height() > 0.0);
    CHECK(masterVolume->isVisible());
    CHECK(masterVolume->width() > 0.0);
    CHECK(navStrip->isVisible());
    CHECK(navStrip->mapToItem(pane, QPointF(0, 0)).x() == pane->property("side").toDouble());
    CHECK(navStrip->mapToItem(pane, QPointF(0, 0)).y() == master->y());
    CHECK(navStrip->height() == master->height());
    CHECK(navStrip->width() == pane->property("timelineWidth").toDouble() - 8.0);

    // 2. Resizing the divider preserves alignment of master and timeline nav row.
    for (int key : {Qt::Key_Home, Qt::Key_End}) {
        QKeyEvent resize(QEvent::KeyPress, key, Qt::NoModifier);
        QCoreApplication::sendEvent(splitter, &resize);
        QCoreApplication::processEvents();
        const double side = pane->property("side").toDouble();
        CHECK(master->width() == side);
        CHECK(navStrip->mapToItem(pane, QPointF(0, 0)).x() == side);
        CHECK(navStrip->width() == pane->property("timelineWidth").toDouble() - 8.0);
        CHECK(masterPeak->isVisible());
        CHECK(masterPeak->width() > 0.0);
        CHECK(masterVolume->isVisible());
        CHECK(masterVolume->width() > 0.0);
    }

    // 3. Clicking timeline navigation row seeks playback without changing track selection.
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
    const QPointF navCenter = navStrip->mapToScene(QPointF(navStrip->width() * 0.5, 4.0));
    QMouseEvent navPress(QEvent::MouseButtonPress, navCenter, navCenter, QPointF(), Qt::LeftButton,
                         Qt::LeftButton, Qt::NoModifier);
    QMouseEvent navRelease(QEvent::MouseButtonRelease, navCenter, navCenter, QPointF(),
                           Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &navPress);
    QCoreApplication::sendEvent(&window, &navRelease);
    QCoreApplication::processEvents();
    CHECK(seekWatcher->property("count").toInt() >= 1);
    CHECK(score.track() == 1);

    // 4. Master cannot be mistaken for a selectable instrument track.
    CHECK(list->property("count").toInt() == 8); // only the 8 instrument tracks
    const QPointF masterCenter = master->mapToScene(QPointF(16.0, master->height() * 0.5));
    QMouseEvent masterPress(QEvent::MouseButtonPress, masterCenter, masterCenter, QPointF(),
                            Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
    QMouseEvent masterRelease(QEvent::MouseButtonRelease, masterCenter, masterCenter, QPointF(),
                              Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
    QCoreApplication::sendEvent(&window, &masterPress);
    QCoreApplication::sendEvent(&window, &masterRelease);
    QCoreApplication::processEvents();
    CHECK(score.track() == 1);
    CHECK(score.caretTrack() == 1);

    // 5. Scrolling tracks keeps master visible, unclipped, and master volume interactive.
    list->setProperty("contentY", 250.0);
    QCoreApplication::processEvents();
    CHECK(master->isVisible());
    CHECK(master->y() + master->height() <= pane->height());
    CHECK(masterPeak->isVisible());
    CHECK(masterVolume->isVisible());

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

    // 6. Folding defines a compact master matching the folded width with stereo channels + volume.
    QMetaObject::invokeMethod(fold, "clicked");
    QCoreApplication::processEvents();
    CHECK(pane->property("folded").toBool());
    CHECK(pane->property("side").toInt() == 58);
    CHECK(master->isVisible());
    CHECK(master->width() == 58.0);
    CHECK(masterPeak->isVisible());
    CHECK(masterPeak->property("stereo").toBool());
    CHECK(masterPeak->width() > 0.0);
    CHECK(masterPeak->height() > 0.0);
    CHECK(masterVolume->isVisible());
    CHECK(masterVolume->width() > 0.0);
    CHECK(navStrip->isVisible());
    CHECK(navStrip->mapToItem(pane, QPointF(0, 0)).x() == 58.0);

    // 7. Short panel (lowest panel height minus tool row = 80px) keeps master reachable &
    // unclipped.
    pane->setHeight(ghostnote::app::WindowState::kLowestLanes - 40);
    QCoreApplication::processEvents();
    CHECK(master->isVisible());
    CHECK(master->y() >= 0.0);
    CHECK(master->y() + master->height() <= pane->height());
    CHECK(masterPeak->isVisible());
    CHECK(masterPeak->width() > 0.0);
    CHECK(masterPeak->height() > 0.0);
    CHECK(masterVolume->isVisible());

    // Unfold on short panel: master remains reachable and unclipped.
    QMetaObject::invokeMethod(fold, "clicked");
    QCoreApplication::processEvents();
    CHECK_FALSE(pane->property("folded").toBool());
    CHECK(master->isVisible());
    CHECK(master->y() + master->height() <= pane->height());
    CHECK(masterPeak->isVisible());
    CHECK(masterVolume->isVisible());

    // 8. Narrow table mode and detached PanelWindow parity.
    pane->setHeight(240);
    pane->setWidth(240);
    QCoreApplication::processEvents();
    CHECK_FALSE(pane->property("timeline").toBool());
    CHECK(master->isVisible());
    CHECK(master->width() == 240.0);
    CHECK(masterPeak->isVisible());
    CHECK(masterPeak->width() > 0.0);
    CHECK(masterVolume->isVisible());
    CHECK(masterVolume->width() > 0.0);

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
    CHECK(master->isVisible());
    CHECK(master->width() == pane->property("side").toDouble());
    CHECK(master->y() + master->height() == pane->height());
    CHECK(masterPeak->isVisible());
    CHECK(masterPeak->property("stereo").toBool());
    CHECK(masterVolume->isVisible());
    navStrip = findItem(pane, QStringLiteral("timelineNavStrip"));
    REQUIRE(navStrip != nullptr);
    CHECK(navStrip->isVisible());
    CHECK(navStrip->mapToItem(pane, QPointF(0, 0)).y() == master->y());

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

TEST_CASE("Tracks pane: UX-04 compact default, continuous row resize, density scaling, "
          "alignment, and virtualization",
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

    // 1. LowerPanel removes the old compact toggle and starts at the compact default height.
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
    CHECK(findItem(lowerPanel, QStringLiteral("tracksCompact")) == nullptr);
    auto* lowerTracks = findItem(lowerPanel, QStringLiteral("tracksPane"));
    REQUIRE(lowerTracks);
    CHECK(lowerTracks->property("rowHeight").toInt() ==
          ghostnote::app::WindowState::kTracksRowHeight);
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
                              "  property int rowHeight: 44\n"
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
         {QStringLiteral("height"), 300}}));
    auto* pane = qobject_cast<QQuickItem*>(object.get());
    REQUIRE(pane);

    QQuickWindow window;
    window.resize(900, 300);
    window.show();
    pane->setParentItem(window.contentItem());
    QCoreApplication::processEvents();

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
    CHECK(pane->property("rowHeight").toInt() == ghostnote::app::WindowState::kTracksRowHeight);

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

    // Double-click on row boundary resets to compact default (44).
    doubleClickAt(boundary->mapToScene(QPointF(timelineX, boundary->height() * 0.5)));
    CHECK(pane->property("rowHeight").toInt() == ghostnote::app::WindowState::kTracksRowHeight);

    // Dragging row 1's boundary on the timeline side resizes continuously and double-click resets.
    const double row1BottomY = list->y() + 2.0 * pane->property("rowHeight").toDouble();
    dragAt(QPointF(timelineX, row1BottomY), 20.0);
    CHECK(pane->property("rowHeight").toInt() == 54);
    doubleClickAt(QPointF(timelineX, list->y() + 2.0 * pane->property("rowHeight").toDouble()));
    CHECK(pane->property("rowHeight").toInt() == ghostnote::app::WindowState::kTracksRowHeight);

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
    CHECK(pane->property("rowHeight").toInt() == ghostnote::app::WindowState::kMinTracksRowHeight);
    sendKey(Qt::Key_0);
    CHECK(pane->property("rowHeight").toInt() == ghostnote::app::WindowState::kTracksRowHeight);

    // Horizontal splitter remains independent of rowHeight.
    QKeyEvent splitMove(QEvent::KeyPress, Qt::Key_Right, Qt::NoModifier);
    QCoreApplication::sendEvent(splitter, &splitMove);
    QCoreApplication::processEvents();
    CHECK(pane->property("side").toDouble() == initialSide + 12.0);
    CHECK(pane->property("rowHeight").toInt() == ghostnote::app::WindowState::kTracksRowHeight);
    settings->setProperty("side", 442);
    QCoreApplication::processEvents();

    // Table mode: continuous drag resize and double-click reset work identically.
    settings->setProperty("timeline", false);
    QCoreApplication::processEvents();
    REQUIRE_FALSE(pane->property("timeline").toBool());
    dragAt(boundary->mapToScene(QPointF(120.0, boundary->height() * 0.5)), 18.0);
    CHECK(pane->property("rowHeight").toInt() == 62);
    doubleClickAt(boundary->mapToScene(QPointF(120.0, boundary->height() * 0.5)));
    CHECK(pane->property("rowHeight").toInt() == ghostnote::app::WindowState::kTracksRowHeight);

    // 3. Progressive density: icon scaling, usable hit areas, and secondary details folding.
    const auto checkDensity = [&](int h, bool expectDetail, bool expectReset, double minIcon,
                                  double maxIcon) {
        settings->setProperty("rowHeight", h);
        QCoreApplication::processEvents();
        const QList<QQuickItem*> rows = findItems(list, QStringLiteral("lowerTrackRow"));
        REQUIRE_FALSE(rows.isEmpty());
        QQuickItem* row0 = rows.first();
        auto* tile = findItem(row0, QStringLiteral("lowerTrackColourTile"));
        auto* detail = findItem(row0, QStringLiteral("trackDetailLabel"));
        auto* eye = findItem(row0, QStringLiteral("trackVisibleButton"));
        auto* mute = findItem(row0, QStringLiteral("trackMuteButton"));
        auto* solo = findItem(row0, QStringLiteral("trackSoloButton"));
        auto* vol = findItem(row0, QStringLiteral("trackVolume"));
        auto* reset = findItem(vol, QStringLiteral("trackMeterFaderReset"));
        auto* pan = findItem(row0, QStringLiteral("trackPan"));
        REQUIRE(tile);
        REQUIRE(detail);
        REQUIRE(eye);
        REQUIRE(mute);
        REQUIRE(solo);
        REQUIRE(vol);
        REQUIRE(reset);
        REQUIRE(pan);

        CHECK(detail->isVisible() == expectDetail);
        CHECK(vol->property("showReset").toBool());
        CHECK(reset->isVisible());
        const double tileIcon = tile->property("iconSize").toDouble();
        CHECK(tileIcon >= minIcon);
        CHECK(tileIcon <= maxIcon);
        CHECK(tile->width() >= 24.0);
        CHECK(tile->height() >= 24.0);
        CHECK(eye->width() >= 24.0);
        CHECK(eye->height() >= 24.0);
        CHECK(mute->width() >= 22.0);
        CHECK(mute->height() >= 22.0);
        CHECK(solo->width() >= 22.0);
        CHECK(solo->height() >= 22.0);
        CHECK(vol->height() >= 26.0);
        CHECK(pan->width() >= 24.0);
        CHECK(pan->height() >= 24.0);
        CHECK(tile->height() <= h);
        CHECK(eye->height() <= h);
        CHECK(vol->height() <= h);
        CHECK(pan->height() <= h);
        (void)expectReset;
    };

    checkDensity(64, true, true, 20.0, 22.0);
    checkDensity(44, false, true, 18.0, 20.0);
    checkDensity(30, false, false, 14.0, 14.0);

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
