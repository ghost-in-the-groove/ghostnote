// SPDX-License-Identifier: AGPL-3.0-or-later
// The mixing console under the hand: a drag, a click and a double click of a
// fader or a pan are each one edit at most, and a value typed leaves the
// keyboard on its fader. Mouse and keys are sent to the window.
#include <ghostnote/audio/meters.hpp>
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include "channel_mix.hpp"
#include "effect_chain_editor.hpp"
#include "meter_hub.hpp"
#include "score_document.hpp"
#include "settle.hpp"
#include "songs_to_edit.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QJSValue>
#include <QKeyEvent>
#include <QList>
#include <QMetaObject>
#include <QMetaType>
#include <QMouseEvent>
#include <QPoint>
#include <QPointF>
#include <QPointer>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStyleHints>
#include <QUrl>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <QWheelEvent>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <cstddef>
#include <memory>

// What Qt's own tests type with (QTest::keyClick), exported by Qt GUI.
Q_GUI_EXPORT void qt_handleKeyEvent(QWindow* window, QEvent::Type type, int key,
                                    Qt::KeyboardModifiers modifiers, const QString& text,
                                    bool autorepeat, ushort count);
Q_GUI_EXPORT bool qt_sendShortcutOverrideEvent(QObject* o, ulong timestamp, int k,
                                               Qt::KeyboardModifiers mods, const QString& text,
                                               bool autorep, ushort count);

namespace {

using Catch::Approx;
using ghostnote::app::EffectChainEditor;
using ghostnote::app::MeterHub;
using ghostnote::app::testing::settle;
using ghostnote::app::testing::SongToEdit;

QQuickItem* shownItem(QQuickItem* item, const QString& name) {
    if (item->objectName() == name) {
        return item;
    }
    const QList<QQuickItem*> children = item->childItems();
    for (QQuickItem* child : children) {
        if (QQuickItem* found = shownItem(child, name)) {
            return found;
        }
    }
    return nullptr;
}

QList<QQuickItem*> itemsCalled(QQuickItem* item, const QString& name) {
    QList<QQuickItem*> found;
    if (item->objectName() == name) {
        found.push_back(item);
    }
    const QList<QQuickItem*> children = item->childItems();
    for (QQuickItem* child : children) {
        found += itemsCalled(child, name);
    }
    return found;
}

/// The console of a song, in a window of its own.
struct Desk {
    SongToEdit song;
    ghostnote::app::ScoreDocument& score = song.score;
    EffectChainEditor chain;
    MeterHub hub;
    QQmlEngine engine;
    QQuickWindow window;
    std::unique_ptr<QObject> panel;
    std::unique_ptr<QObject> made;
    QQuickItem* console = nullptr;
    quint64 time = 1000; ///< of the last mouse event, in milliseconds

    explicit Desk(const char* source = "new") : song(source) {
        chain.setDocument(&score);
        QQmlComponent stand(&engine);
        stand.setData("import QtQuick\n"
                      "QtObject {\n"
                      "  property bool playing: false\n"
                      "  property bool atBottom: false\n"
                      "  property bool docked: false\n"
                      "  readonly property bool folds: atBottom && docked\n"
                      "  property real height: 600\n"
                      "  property real cursorSeconds: 0\n"
                      "  property real cursorSpeed: 0\n"
                      "  property real asked: 0\n"
                      "  signal heightChosen(real chosen)\n"
                      "  onHeightChosen: chosen => asked = chosen\n"
                      "  signal revealPartRequested()\n"
                      "  signal seekRequested(real seconds)\n"
                      "}\n",
                      QUrl());
        panel.reset(stand.create());
        REQUIRE(panel != nullptr);

        open();
        REQUIRE(settle([this] {
            const QQuickItem* fader = shownItem(console, QStringLiteral("consoleVolume0"));
            const QQuickItem* pan = shownItem(console, QStringLiteral("consolePan0"));
            return fader != nullptr && fader->height() > 100 && pan != nullptr && pan->width() > 20;
        }));
    }

    /// Makes the console, again when it was there: as the lower panel does
    /// each time its Effects tab is chosen.
    void open() {
        made.reset();
        QQmlComponent component(&engine);
        component.loadFromModule("Ghostnote.App", "EffectsConsole");
        INFO(component.errorString().toStdString());
        REQUIRE(component.isReady());
        made.reset(component.createWithInitialProperties(
            {{QStringLiteral("panel"), QVariant::fromValue(panel.get())},
             {QStringLiteral("editor"), QVariant::fromValue(&chain)},
             {QStringLiteral("meters"), QVariant::fromValue(&hub)},
             {QStringLiteral("width"), 1000.0},
             {QStringLiteral("height"), 600.0}}));
        console = qobject_cast<QQuickItem*>(made.get());
        REQUIRE(console != nullptr);
        window.resize(1000, 600);
        console->setParentItem(window.contentItem());
        window.show();
        window.requestActivate();
        REQUIRE(settle([this] { return QGuiApplication::focusWindow() == &window; }));
        QCoreApplication::processEvents();
    }

    [[nodiscard]] QQuickItem* item(const char* name) const {
        QQuickItem* found = shownItem(console, QString::fromLatin1(name));
        REQUIRE(found != nullptr);
        return found;
    }

    [[nodiscard]] ghostnote::core::TrackMix mix() const { return score.song()->track(0).mix(); }

    void mouse(QEvent::Type type, const QPointF& at) {
        time += 10;
        QMouseEvent event(
            type, at, at, at, type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
            type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        event.setTimestamp(time);
        QCoreApplication::sendEvent(&window, &event);
        QCoreApplication::processEvents();
    }
    // Far enough from the click before not to make a double click of the two.
    void click(const QPointF& at) {
        time += 2000;
        mouse(QEvent::MouseButtonPress, at);
        mouse(QEvent::MouseButtonRelease, at);
    }
    void doubleClick(const QPointF& at) {
        click(at);
        mouse(QEvent::MouseButtonPress, at);
        mouse(QEvent::MouseButtonDblClick, at);
        mouse(QEvent::MouseButtonRelease, at);
    }
    void key(Qt::Key code, const QString& text = {},
             Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        // What a gesture before left to delete, as the app's event loop does.
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        // The window's shortcuts first, as for a key typed.
        if (!qt_sendShortcutOverrideEvent(&window, 0, code, modifiers, text, false, 1)) {
            qt_handleKeyEvent(&window, QEvent::KeyPress, code, modifiers, text, false, 1);
        }
        qt_handleKeyEvent(&window, QEvent::KeyRelease, code, modifiers, text, false, 1);
        QCoreApplication::processEvents();
    }
    /// Lets a click that could have been the first of two be kept.
    void waitForSecondClick() const {
        QElapsedTimer clock;
        clock.start();
        const int wait = QGuiApplication::styleHints()->mouseDoubleClickInterval() + 200;
        while (clock.elapsed() < wait) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
    }
};

QPointF within(const QQuickItem* item, double across, double down) {
    return item->mapToScene(QPointF(item->width() * across, item->height() * down));
}

QPointF onHandle(const QQuickItem* slider) {
    const auto* handle = slider->property("handle").value<QQuickItem*>();
    REQUIRE(handle != nullptr);
    return within(handle, 0.5, 0.5);
}

} // namespace

TEST_CASE("console: a drag is one edit whatever key is let go under it", "[app][effects][mix]") {
    Desk desk;
    QQuickItem* fader = desk.item("consoleVolume0");
    const double initial = desk.mix().volume;
    const QPointF start = onHandle(fader);

    desk.mouse(QEvent::MouseButtonPress, start);
    desk.mouse(QEvent::MouseMove, start + QPointF(0, 30));
    desk.key(Qt::Key_Shift);
    CHECK(fader->property("pressed").toBool());
    desk.mouse(QEvent::MouseMove, start + QPointF(0, 50));
    desk.mouse(QEvent::MouseMove, start + QPointF(0, 70));
    desk.mouse(QEvent::MouseButtonRelease, start + QPointF(0, 70));

    CHECK(desk.mix().volume < initial);
    desk.score.undo();
    CHECK(desk.mix().volume == initial);
    CHECK_FALSE(desk.score.canUndo());
}

TEST_CASE("console: an undo under the hand drops the drag and keeps the redo",
          "[app][effects][mix]") {
    Desk desk("band.gp");
    const auto first = desk.mix();
    const auto other = desk.score.song()->track(1).mix();
    desk.score.setTrackMix(1, other.volume, other.pan, !other.mute, other.solo);
    QQuickItem* fader = desk.item("consoleVolume0");
    const QPointF start = onHandle(fader);

    desk.mouse(QEvent::MouseButtonPress, start);
    desk.mouse(QEvent::MouseMove, start + QPointF(0, 30));
    desk.score.undo();
    desk.mouse(QEvent::MouseMove, start + QPointF(0, 50));
    desk.mouse(QEvent::MouseButtonRelease, start + QPointF(0, 50));

    CHECK(desk.mix() == first);
    CHECK(desk.score.song()->track(1).mix() == other);
    CHECK(desk.score.canRedo());
    CHECK(fader->property("value").toDouble() == Approx(first.volume));
}

TEST_CASE("console: Escape under the hand gives the fader and the pan back",
          "[app][effects][mix]") {
    Desk desk;
    const auto initial = desk.mix();
    for (const char* name : {"consoleVolume0", "consolePan0"}) {
        CAPTURE(name);
        QQuickItem* slider = desk.item(name);
        const double shown = slider->property("value").toDouble();
        const QPointF start = onHandle(slider);

        desk.mouse(QEvent::MouseButtonPress, start);
        desk.mouse(QEvent::MouseMove, start + QPointF(20, 30));
        REQUIRE(slider->property("value").toDouble() != Approx(shown));
        desk.key(Qt::Key_Escape);
        CHECK(slider->property("value").toDouble() == Approx(shown));
        desk.mouse(QEvent::MouseMove, start + QPointF(25, 50));
        CHECK(slider->property("value").toDouble() == Approx(shown));
        desk.mouse(QEvent::MouseButtonRelease, start + QPointF(25, 50));

        CHECK(desk.mix() == initial);
        CHECK_FALSE(desk.score.canUndo());
        desk.time += 2000; // no double click of the two presses
    }
}

TEST_CASE("console: an insert keeps the keyboard as its chain changes",
          "[app][effects][keyboard]") {
    Desk desk;
    REQUIRE(desk.chain.add(QStringLiteral("compressor")));
    REQUIRE(desk.chain.add(QStringLiteral("eq")));
    QCoreApplication::processEvents();
    QQuickItem* insert = desk.item("consoleInsert0_0");
    // The switch before its name.
    QQuickItem* power = insert->parentItem()->childItems().constFirst();
    REQUIRE(power != insert);
    power->forceActiveFocus(Qt::BacktabFocusReason);
    REQUIRE(power->hasActiveFocus());
    const auto off = [&desk](std::size_t row) {
        return desk.score.song()->effects(ghostnote::core::ChainPlace::ofTrack(0)).at(row).bypassed;
    };

    desk.key(Qt::Key_Space, QStringLiteral(" "));
    CHECK(off(0));
    CHECK(power->hasActiveFocus());
    desk.key(Qt::Key_Space, QStringLiteral(" "));
    CHECK_FALSE(off(0));

    // Another added, and this one moved behind it: the same insert, one row on.
    REQUIRE(desk.chain.add(QStringLiteral("limiter")));
    desk.chain.move(0, 1);
    QCoreApplication::processEvents();
    CHECK(power->hasActiveFocus());
    CHECK(desk.item("consoleInsert0_1") == insert);
    desk.key(Qt::Key_Space, QStringLiteral(" "));
    CHECK_FALSE(off(0));
    CHECK(off(1));
}

TEST_CASE("console: a click on a groove is one edit, a double click only the default",
          "[app][effects][mix]") {
    Desk desk;
    QQuickItem* fader = desk.item("consoleVolume0");
    QQuickItem* pan = desk.item("consolePan0");
    const auto initial = desk.mix();

    desk.doubleClick(within(fader, 0.5, 0.9));
    desk.doubleClick(within(pan, 0.1, 0.5));
    desk.waitForSecondClick();
    CHECK(desk.mix() == initial);
    CHECK_FALSE(desk.score.canUndo());
    CHECK_FALSE(desk.score.modified());

    // Heard at once, kept once no second click can come.
    desk.click(within(fader, 0.5, 0.9));
    CHECK_FALSE(desk.score.canUndo());
    CHECK(settle([&] { return desk.score.canUndo(); }));
    CHECK(desk.mix().volume < initial.volume);
    desk.score.undo();
    CHECK(desk.mix() == initial);
    CHECK_FALSE(desk.score.canUndo());

    // Asked for before then, undo finds the click kept.
    desk.click(within(pan, 0.1, 0.5));
    desk.score.undo();
    CHECK(desk.mix() == initial);
    CHECK(desk.score.canRedo());
}

TEST_CASE("console: a value typed leaves the keyboard on its fader", "[app][effects][mix]") {
    Desk desk;
    QQuickItem* fader = desk.item("consoleVolume0");
    QQuickItem* field = desk.item("consoleDecibels0");
    const double initial = desk.mix().volume;

    REQUIRE(QMetaObject::invokeMethod(field->parentItem(), "click"));
    REQUIRE(field->isVisible());
    desk.key(Qt::Key_Minus, QStringLiteral("-"));
    desk.key(Qt::Key_9, QStringLiteral("9"));
    desk.key(Qt::Key_Return, QStringLiteral("\r"));
    CHECK_FALSE(field->isVisible());
    CHECK(desk.window.activeFocusItem() == fader);
    const double typed = desk.mix().volume;
    CHECK(typed < initial);
    desk.key(Qt::Key_Up);
    CHECK(desk.mix().volume > typed);

    REQUIRE(QMetaObject::invokeMethod(field->parentItem(), "click"));
    REQUIRE(field->isVisible());
    desk.key(Qt::Key_Escape);
    CHECK_FALSE(field->isVisible());
    CHECK(desk.window.activeFocusItem() == fader);
}

TEST_CASE("console: a number left as it was writes nothing, also after undo",
          "[app][effects][mix]") {
    Desk desk;
    const auto initial = desk.mix();
    desk.score.setTrackMix(0, 0.787, -0.205, false, false);
    const auto set = desk.mix();
    REQUIRE(set != initial);
    // The number's field, opened as its button does.
    const bool decibels = GENERATE(false, true);
    CAPTURE(decibels);
    QQuickItem* field = decibels ? desk.item("consoleDecibels0")
                                 : shownItem(desk.item("consolePan0")->parentItem(),
                                             QStringLiteral("editPanValue"));
    REQUIRE(field != nullptr);
    const auto open = [&] {
        REQUIRE(QMetaObject::invokeMethod(field->parentItem(), decibels ? "click" : "edit"));
        REQUIRE(field->isVisible());
    };

    for (const Qt::Key leaving : {Qt::Key_Return, Qt::Key_Tab}) {
        open();
        desk.key(leaving);
        CHECK(desk.mix() == set);
    }

    // Undone while it is open, it says the value of now.
    open();
    const QString before = field->property("text").toString();
    desk.score.undo();
    QCoreApplication::processEvents();
    CHECK(field->property("text").toString() != before);
    desk.key(Qt::Key_Tab);
    CHECK(desk.mix() == initial);
    CHECK(desk.score.canRedo());
}

TEST_CASE("track view: a value's field left as it was, or undone, writes nothing",
          "[app][effects]") {
    Desk desk;
    REQUIRE(desk.chain.add(QStringLiteral("compressor")));
    desk.chain.setCurrent(0);
    REQUIRE(QMetaObject::invokeMethod(desk.console, "changeMode", Q_ARG(int, 1)));
    REQUIRE(desk.chain.open() == 0);
    QQuickItem* field = nullptr;
    REQUIRE(settle([&] {
        QQuickItem* bar = shownItem(desk.console, QStringLiteral("effectBar0"));
        field = bar != nullptr ? shownItem(bar, QStringLiteral("effectBarField")) : nullptr;
        return field != nullptr && bar->width() > 60;
    }));
    const auto threshold = [&desk] {
        return desk.score.song()->track(0).effects().at(0).values.at(0);
    };
    // Written with one decimal.
    desk.chain.commit(0, -18.04);
    REQUIRE(threshold() == -18.04);

    REQUIRE(QMetaObject::invokeMethod(field, "edit"));
    desk.key(Qt::Key_Return, QStringLiteral("\r"));
    CHECK_FALSE(field->isVisible());
    CHECK(threshold() == -18.04);

    desk.chain.commit(0, -40.0);
    REQUIRE(QMetaObject::invokeMethod(field, "edit"));
    desk.score.undo();
    QCoreApplication::processEvents();
    CHECK_FALSE(field->isVisible());
    CHECK(threshold() == -18.04);
    CHECK(desk.score.canRedo());
}

TEST_CASE("console: an insert is dragged past the one after it", "[app][effects][mix]") {
    Desk desk;
    REQUIRE(desk.chain.add(QStringLiteral("compressor")));
    REQUIRE(desk.chain.add(QStringLiteral("saturation")));
    // Made, and put one under the other.
    REQUIRE(settle([&] {
        const QQuickItem* first = shownItem(desk.console, QStringLiteral("consoleInsert0_0"));
        const QQuickItem* second = shownItem(desk.console, QStringLiteral("consoleInsert0_1"));
        return first != nullptr && second != nullptr && second->width() > 20 &&
               within(second, 0.5, 0.0).y() > within(first, 0.5, 1.0).y();
    }));
    const QPointF from = within(desk.item("consoleInsert0_0"), 0.5, 0.5);
    const QPointF to = within(desk.item("consoleInsert0_1"), 0.5, 0.8);

    desk.mouse(QEvent::MouseButtonPress, from);
    for (int step = 1; step <= 6; ++step) {
        desk.mouse(QEvent::MouseMove, from + (to - from) * (step / 6.0));
    }
    desk.mouse(QEvent::MouseButtonRelease, to);

    const auto chain = [&] {
        return desk.score.song()->track(0).effects();
    };
    CHECK(settle([&] { return chain().front().kind == ghostnote::core::EffectKind::Saturation; }));
    CHECK(chain().size() == 2);
}

TEST_CASE("console: a channel moves past a hidden one in one step", "[app][effects][mix]") {
    Desk desk;
    desk.score.addTrack(QStringLiteral("electric-guitar"));
    desk.score.addTrack(QStringLiteral("electric-guitar"));
    REQUIRE(desk.song.laidOut());
    desk.console->setProperty("hidden", QVariantList{1});
    desk.chain.setPinnedTrack(2);
    REQUIRE(QMetaObject::invokeMethod(desk.console, "moveChannel", Q_ARG(int, -1)));
    QVariant order = desk.console->property("order");
    if (order.metaType() == QMetaType::fromType<QJSValue>()) {
        order = order.value<QJSValue>().toVariant();
    }
    CHECK(order.toList() == QVariantList{2, 0, 1});
}

TEST_CASE("console: the channels that stay are not made again", "[app][effects][performance]") {
    Desk desk;
    for (int i = 0; i < 3; ++i) {
        desk.score.addTrack(QStringLiteral("electric-guitar"));
        REQUIRE(desk.song.laidOut());
    }
    const auto strip = [&desk](int channel) -> QQuickItem* {
        return shownItem(desk.console, QStringLiteral("consoleChannel%1").arg(channel));
    };
    // A strip out of the list may be kept aside, to be used again.
    const auto count = [&desk] {
        return desk.item("consoleTracks")->property("count").toInt();
    };
    REQUIRE(settle([&] { return count() == 4 && strip(2) != nullptr; }));
    const QList<QPointer<QQuickItem>> kept{strip(0), strip(1), strip(2)};
    const auto stay = [&] {
        return !kept.contains(QPointer<QQuickItem>());
    };

    // A track goes and comes back.
    desk.score.removeTrack(1);
    REQUIRE(desk.song.laidOut());
    REQUIRE(settle([&] { return count() == 3; }));
    CHECK(stay());
    desk.score.undo();
    REQUIRE(desk.song.laidOut());
    REQUIRE(settle([&] { return count() == 4; }));
    CHECK(stay());

    // Moved, they stand in their new order.
    desk.chain.setPinnedTrack(2);
    REQUIRE(QMetaObject::invokeMethod(desk.console, "moveChannel", Q_ARG(int, -1)));
    REQUIRE(settle([&] { return kept[2]->x() < kept[1]->x(); }));
    CHECK(strip(2) == kept[2].data());
    CHECK(strip(1) == kept[1].data());

    // Hidden, only that one goes.
    desk.console->setProperty("hidden", QVariantList{3});
    REQUIRE(settle([&] { return count() == 3; }));
    CHECK(stay());
    desk.console->setProperty("hidden", QVariantList{});
    REQUIRE(settle([&] { return count() == 4; }));
    CHECK(stay());
}

TEST_CASE("console: channels are made a few at a time, and out of sight not at all",
          "[app][effects][performance]") {
    constexpr int kTracks = 24;
    constexpr int kLongMs = 60000; // a channel takes half a second in a debug build under load
    Desk desk;
    desk.window.resize(1400, 600);
    desk.console->setWidth(1400);
    const auto* list = desk.item("consoleTracks");
    const auto made = [&] {
        int strips = 0;
        for (const QQuickItem* each :
             list->property("contentItem").value<QQuickItem*>()->childItems()) {
            strips += each->objectName().startsWith(QStringLiteral("consoleChannel")) ? 1 : 0;
        }
        return strips;
    };
    const auto inSight = [&](int channel) {
        return shownItem(desk.console, QStringLiteral("consoleChannel%1").arg(channel)) != nullptr;
    };
    REQUIRE(settle([&] { return made() == 1 && inSight(0); }));

    // Out of sight, the tracks that come wait.
    desk.console->setVisible(false);
    for (int i = 1; i < kTracks; ++i) {
        desk.score.addTrack(QStringLiteral("electric-guitar"));
        REQUIRE(desk.song.laidOut());
    }
    QCoreApplication::processEvents();
    CHECK(made() == 1);

    // Shown, they come a few in each frame until the panel is full.
    desk.chain.setPinnedTrack(0);
    desk.console->setVisible(true);
    CHECK(list->property("partial").toBool());
    const int first = made(); // as many as the machine makes in one turn
    REQUIRE(settle([&] { return !list->property("partial").toBool(); }, kLongMs));
    const int full = made();
    CHECK(first < full);
    CHECK(full > 10);
    CHECK(full < kTracks);
    CHECK(list->property("count").toInt() == kTracks);

    // The last one is reached with those there are, not with as many again.
    desk.chain.setPinnedTrack(kTracks - 1);
    REQUIRE(settle([&] { return inSight(kTracks - 1); }));
    CHECK(made() <= full + 6);

    // Back in sight, it is where it was left.
    REQUIRE(QMetaObject::invokeMethod(desk.console, "reveal"));
    desk.item("consoleTracks")->setProperty("contentX", 0.0);
    QCoreApplication::processEvents();
    desk.console->setVisible(false);
    QCoreApplication::processEvents();
    desk.console->setVisible(true);
    QCoreApplication::processEvents();
    CHECK(list->property("contentX").toReal() == 0.0);

    // Made while it shows, as when it comes back from one track, a few at a time too.
    REQUIRE(QMetaObject::invokeMethod(desk.console, "changeMode", Q_ARG(int, 1)));
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    REQUIRE(QMetaObject::invokeMethod(desk.console, "changeMode", Q_ARG(int, 0)));
    list = desk.item("consoleTracks");
    CHECK(list->property("partial").toBool());
    CHECK(made() < full);
    REQUIRE(settle([&] { return !list->property("partial").toBool(); }, kLongMs));

    // Out of sight, those that go do so at once, and those that come wait for
    // the window to be still.
    desk.console->setVisible(false);
    desk.chain.setPinnedTrack(0);
    for (int i = kTracks - 1; i > 1; --i) {
        desk.score.removeTrack(i);
        REQUIRE(desk.song.laidOut());
    }
    REQUIRE(settle([&] { return list->property("count").toInt() == 2; }));
    desk.score.undo();
    REQUIRE(desk.song.laidOut());
    QCoreApplication::processEvents();
    CHECK(list->property("count").toInt() == 2);
    const auto more = [&] {
        bool left = false;
        REQUIRE(QMetaObject::invokeMethod(desk.console, "makeMore", Q_RETURN_ARG(bool, left)));
        return left;
    };
    CHECK(more());
    CHECK(list->property("count").toInt() == 3);
    while (more()) {
    }
    CHECK_FALSE(list->property("partial").toBool());
}

TEST_CASE("console: a double click on the number selects all of it", "[app][effects][mix]") {
    Desk desk;
    QQuickItem* field = desk.item("consoleDecibels0");

    desk.doubleClick(within(field->parentItem(), 0.5, 0.5));
    REQUIRE(field->isVisible());
    CHECK(field->property("selectedText").toString() == field->property("text").toString());
}

TEST_CASE("console: choosing a channel takes the keyboard from the last one's controls",
          "[app][effects][mix]") {
    Desk desk("band.gp");
    QQuickItem* pan = desk.item("consolePan0");
    pan->forceActiveFocus(Qt::MouseFocusReason);
    REQUIRE(pan->hasActiveFocus());
    REQUIRE(QMetaObject::invokeMethod(desk.console, "chooseTrack", Q_ARG(int, 1),
                                      Q_ARG(QVariant, false)));
    CHECK_FALSE(pan->hasActiveFocus());
    CHECK(desk.console->hasActiveFocus());
    const double before = desk.score.song()->track(0).mix().pan;
    desk.key(Qt::Key_Left);
    CHECK(desk.score.caretTrack() == 0);
    CHECK(desk.score.song()->track(0).mix().pan == before);
}

TEST_CASE("console: R asks for the height a channel's effects need beside it", "[app][effects]") {
    Desk desk;
    // A few pixels short of it: its effects would open out of sight.
    desk.panel->setProperty("atBottom", true);
    desk.panel->setProperty("docked", true);
    desk.panel->setProperty("height", 293);
    desk.console->setHeight(253);
    desk.console->forceActiveFocus();
    REQUIRE(settle([&] { return !desk.console->property("sidesVisible").toBool(); }));
    desk.key(Qt::Key_R, QStringLiteral("r"));
    const double asked = desk.panel->property("asked").toDouble();
    CHECK(asked > 293);
    desk.panel->setProperty("height", asked);
    desk.console->setHeight(asked - 40);
    CHECK(settle([&] { return desk.console->property("currentSide").toBool(); }));
}

TEST_CASE("console: a double click on a channel opens its inspector", "[app][effects]") {
    Desk desk("band.gp");
    REQUIRE(desk.chain.add(QStringLiteral("compressor")));
    REQUIRE(settle([&] { return desk.chain.count() == 1; }));
    REQUIRE_FALSE(desk.console->property("inspecting").toBool());
    desk.doubleClick(within(desk.item("consoleSelect0"), 0.4, 0.5));
    CHECK(desk.console->property("inspecting").toBool());
    CHECK(desk.console->property("channel").toInt() == 0);
    CHECK(desk.chain.open() == 0);
}

TEST_CASE("track view: an undo drops what a track sends, turned from the return",
          "[app][effects][mix]") {
    Desk desk;
    ghostnote::app::ChannelMix hand;
    hand.setDocument(&desk.score);
    hand.setChannel(0);
    hand.commit(QStringLiteral("reverb"), 0.6);
    hand.commit(QStringLiteral("reverb"), 0.35);
    desk.chain.setChain(QStringLiteral("reverb"));
    REQUIRE(QMetaObject::invokeMethod(desk.console, "changeMode", Q_ARG(int, 1)));
    QQuickItem* input = nullptr;
    REQUIRE(settle([&] {
        input = shownItem(desk.console, QStringLiteral("consoleInput0"));
        return input != nullptr && input->width() > 100 &&
               input->property("value").toDouble() == Approx(0.35);
    }));
    const QPointF start = within(input, 0.35, 0.5);

    desk.mouse(QEvent::MouseButtonPress, start);
    desk.mouse(QEvent::MouseMove, start + QPointF(30, 0));
    desk.mouse(QEvent::MouseMove, start + QPointF(50, 0));
    desk.score.undo();
    desk.mouse(QEvent::MouseButtonRelease, start + QPointF(50, 0));
    CHECK(desk.score.song()->track(0).sends().reverb == Approx(0.6));
    CHECK(desk.score.canRedo());
    CHECK(settle([&] { return input->property("value").toDouble() == Approx(0.6); }));

    // Back on the track, its output shows what it sends.
    desk.chain.setChain(QStringLiteral("track"));
    CHECK(settle([&] {
        auto* output = shownItem(desk.console, QStringLiteral("trackOutput"));
        const auto* send =
            output == nullptr ? nullptr : shownItem(output, QStringLiteral("consoleSend0_reverb"));
        return send != nullptr && send->property("value").toDouble() == Approx(0.6);
    }));
}

TEST_CASE("track view: a narrow panel keeps a channel's output, with effects or without",
          "[app][effects]") {
    Desk desk;
    REQUIRE(QMetaObject::invokeMethod(desk.console, "changeMode", Q_ARG(int, 1)));
    desk.console->setWidth(500);
    desk.console->setHeight(300);
    const auto shows = [&](const char* name) {
        return settle([&] {
            const QQuickItem* found = shownItem(desk.console, QString::fromLatin1(name));
            return found != nullptr && found->width() > 100;
        });
    };
    CHECK(shows("effectsEmpty"));
    CHECK(shows("consoleSend0_reverb"));

    // A long chain is scrolled to the effect chosen, and a shorter one is not
    // left past its end.
    for (int count = 0; count < 5; ++count) {
        REQUIRE(desk.chain.add(QStringLiteral("compressor")));
    }
    auto* cards = desk.item("effectCards");
    desk.chain.setCurrent(4);
    desk.chain.setOpenId(desk.chain.currentId());
    CHECK(settle([&] { return cards->property("contentY").toDouble() > 100; }));
    for (int count = 0; count < 5; ++count) {
        desk.chain.remove(0);
    }
    CHECK(settle([&] {
        return cards->property("contentY").toDouble() <=
               std::max(0.0, cards->property("contentHeight").toDouble() - cards->height());
    }));
    CHECK(shows("consoleSend0_reverb"));

    desk.chain.setChain(QStringLiteral("reverb"));
    CHECK(shows("consoleInput0"));
}

TEST_CASE("track view: a tall panel shows the master's loudness under its output",
          "[app][effects]") {
    Desk desk;
    REQUIRE(QMetaObject::invokeMethod(desk.console, "changeMode", Q_ARG(int, 1)));
    // A track's level is in its own bar: nothing else is said of it.
    REQUIRE(settle([&] { return shownItem(desk.console, QStringLiteral("trackOutput")); }));
    CHECK(shownItem(desk.console, QStringLiteral("effectMeters")) == nullptr);
    desk.chain.setChain(QStringLiteral("master"));
    QQuickItem* meters = nullptr;
    REQUIRE(settle([&] {
        meters = shownItem(desk.console, QStringLiteral("effectMeters"));
        return meters != nullptr && meters->isVisible();
    }));
    CHECK(itemsCalled(meters, QStringLiteral("levelMeter")).size() == 1);

    // The numbers of the decibel scale stand beside their own ticks, one above
    // the other without touching: an id named like an Item's own property once
    // put them all at the top.
    const QQuickItem* scale = shownItem(meters, QStringLiteral("meterScale"));
    REQUIRE(scale != nullptr);
    const QList<QQuickItem*> labels = itemsCalled(meters, QStringLiteral("meterScaleLabel"));
    REQUIRE(labels.size() >= 2);
    const QVariantList ticks = scale->property("ticks").toList();
    const QQuickItem* above = nullptr;
    for (const QQuickItem* label : labels) {
        double at = -1.0;
        for (const QVariant& tick : ticks) {
            const QVariantMap each = tick.toMap();
            if (each.value(QStringLiteral("label")).toString() ==
                label->property("text").toString()) {
                at = each.value(QStringLiteral("at")).toDouble();
            }
        }
        CHECK(at >= 0.0);
        CHECK(label->y() + (label->height() / 2) == Approx(scale->y() + at).margin(1.0));
        CHECK((above == nullptr || label->y() >= above->y() + above->height()));
        above = label;
    }
}

TEST_CASE("track view: the effect chosen comes into sight before a frame is drawn",
          "[app][effects]") {
    // The tiles take their places with a frame, which on a slow machine comes
    // after the list was asked to move.
    const bool stacked = GENERATE(true, false);
    const char* const side = stacked ? "contentY" : "contentX";
    CAPTURE(stacked);
    Desk desk;
    REQUIRE(QMetaObject::invokeMethod(desk.console, "changeMode", Q_ARG(int, 1)));
    desk.console->setWidth(stacked ? 500 : 1000);
    desk.console->setHeight(300);
    for (int count = 0; count < 12; ++count) {
        REQUIRE(desk.chain.add(QStringLiteral("compressor")));
    }
    desk.chain.setCurrent(0);
    desk.chain.setOpenId(desk.chain.currentId());
    auto* cards = desk.item("effectCards");
    REQUIRE(settle([&] { return cards->property(side).toDouble() < 1; }));

    desk.window.hide(); // no frame while it is out of sight
    desk.chain.setCurrent(11);
    desk.chain.setOpenId(desk.chain.currentId());
    CHECK_FALSE(settle([] { return false; }, 200));
    desk.window.show();
    CHECK(settle([&] { return cards->property(side).toDouble() > 100; }));
}

TEST_CASE("track view: an effect is always chosen, and its bars turn it", "[app][effects]") {
    Desk desk;
    REQUIRE(desk.chain.add(QStringLiteral("compressor")));
    REQUIRE(desk.chain.add(QStringLiteral("reverb")));
    desk.chain.setCurrent(0);
    REQUIRE(QMetaObject::invokeMethod(desk.console, "changeMode", Q_ARG(int, 1)));
    REQUIRE(desk.chain.open() == 0);
    QQuickItem* threshold = nullptr;
    REQUIRE(settle([&] {
        threshold = shownItem(desk.console, QStringLiteral("effectBar0"));
        return threshold != nullptr && threshold->width() > 60;
    }));
    const auto value = [&desk] {
        return desk.score.song()->track(0).effects().at(0).values.at(0);
    };
    // Where it stands once the tiles have taken their widths.
    QPointF start;
    REQUIRE(settle([&] {
        threshold = shownItem(desk.console, QStringLiteral("effectBar0"));
        const QPointF last = start;
        start = threshold != nullptr ? within(threshold, 0.5, 0.5) : QPointF();
        return !start.isNull() && start == last;
    }));
    CAPTURE(start.x(), start.y(), threshold->width(), threshold->height());
    const double initial = value();
    const QString before = desk.score.undoName();
    desk.mouse(QEvent::MouseButtonPress, start);
    desk.mouse(QEvent::MouseMove, start + QPointF(-20, 0));
    desk.mouse(QEvent::MouseMove, start + QPointF(-40, 0));
    CHECK(value() == initial); // heard, not written
    desk.mouse(QEvent::MouseButtonRelease, start + QPointF(-40, 0));
    CHECK(value() < initial);
    desk.score.undo();
    CHECK(value() == initial);
    CHECK(desk.score.undoName() == before);

    // Right goes to the next one, Delete takes it out, and the one left is chosen.
    QQuickItem* card = desk.item("effectCard");
    card->forceActiveFocus(Qt::TabFocusReason);
    desk.key(Qt::Key_Right);
    CHECK(desk.chain.open() == 1);
    desk.key(Qt::Key_Delete);
    CHECK(desk.chain.count() == 1);
    CHECK(settle([&] { return desk.chain.open() == 0; }));
}

TEST_CASE("track view: what the wheel turned is kept before another effect opens",
          "[app][effects]") {
    Desk desk;
    REQUIRE(desk.chain.add(QStringLiteral("compressor")));
    REQUIRE(desk.chain.add(QStringLiteral("compressor")));
    desk.chain.setCurrent(0);
    REQUIRE(QMetaObject::invokeMethod(desk.console, "changeMode", Q_ARG(int, 1)));
    REQUIRE(desk.chain.open() == 0);
    QPointF at;
    REQUIRE(settle([&] {
        const auto* threshold = shownItem(desk.console, QStringLiteral("effectBar0"));
        const QPointF last = at;
        at = threshold != nullptr && threshold->width() > 60 ? within(threshold, 0.5, 0.5)
                                                             : QPointF();
        return !at.isNull() && at == last;
    }));
    const auto threshold = [&desk](std::size_t effect) {
        return desk.score.song()->track(0).effects().at(effect).values.at(0);
    };
    const double initial = threshold(0);
    QWheelEvent wheel(at, at, QPoint(), QPoint(0, 1200), Qt::NoButton, Qt::NoModifier,
                      Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(&desk.window, &wheel);
    CHECK(threshold(0) == initial); // heard, and kept after a pause
    desk.chain.setCurrent(1);
    desk.chain.setOpenId(desk.chain.currentId());
    CHECK(threshold(0) > initial);
    CHECK(threshold(1) == initial);
}

TEST_CASE("track view: what the wheel turned of a closed effect stays in its song",
          "[app][effects]") {
    SongToEdit other("new");
    Desk desk;
    REQUIRE(desk.chain.add(QStringLiteral("compressor")));
    REQUIRE(desk.chain.add(QStringLiteral("reverb")));
    REQUIRE(QMetaObject::invokeMethod(desk.console, "changeMode", Q_ARG(int, 1)));
    REQUIRE(desk.chain.open() == 1);
    // The threshold of the compressor, whose tile is closed.
    QPointF at;
    REQUIRE(settle([&] {
        const QPointF last = at;
        const auto* closed = shownItem(desk.console, QStringLiteral("effectBar0"));
        at = closed != nullptr && closed->property("label").toString().isEmpty()
                 ? within(closed, 0.5, 0.5)
                 : QPointF();
        return !at.isNull() && at == last;
    }));
    const auto values = [](const SongToEdit& song) {
        return song.score.song()->track(0).effects();
    };
    const double initial = values(desk.song).at(0).values.at(0);
    QWheelEvent wheel(at, at, QPoint(), QPoint(0, 1200), Qt::NoButton, Qt::NoModifier,
                      Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(&desk.window, &wheel);
    REQUIRE(values(desk.song).at(0).values.at(0) == initial);
    desk.chain.setDocument(&other.score);
    CHECK(values(desk.song).at(0).values.at(0) > initial);
    CHECK(values(other).empty());
}

TEST_CASE("track view: a tile that stays through a change of song keeps its controls",
          "[app][effects]") {
    // Two songs with the same chain, whose tiles stay.
    SongToEdit other("new");
    EffectChainEditor there;
    there.setDocument(&other.score);
    REQUIRE(there.add(QStringLiteral("compressor")));
    REQUIRE(there.add(QStringLiteral("reverb")));
    Desk desk;
    REQUIRE(desk.chain.add(QStringLiteral("compressor")));
    REQUIRE(desk.chain.add(QStringLiteral("reverb")));
    REQUIRE(QMetaObject::invokeMethod(desk.console, "changeMode", Q_ARG(int, 1)));
    REQUIRE(desk.chain.open() == 1);
    // Each tile that is closed has an editor of its own, on its effect.
    const auto shown = [&desk] {
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        const QList<QQuickItem*> cards = itemsCalled(desk.console, QStringLiteral("effectCard"));
        return cards.size() == 2 && std::ranges::all_of(cards, [](const QQuickItem* card) {
                   const auto* own = card->findChild<EffectChainEditor*>();
                   return card->property("chosen").toBool() ||
                          (own != nullptr && own->pinnedTrack() == 0 &&
                           own->open() == card->property("index").toInt());
               });
    };
    REQUIRE(settle(shown));
    // Each song has a view of its own: this one too.
    desk.chain.setDocument(&other.score);
    REQUIRE(QMetaObject::invokeMethod(desk.console, "changeMode", Q_ARG(int, 1)));
    REQUIRE(settle(shown));
    desk.chain.setDocument(&desk.score);
    CHECK(settle(shown));
}

TEST_CASE("console: its inspector shows the effect of the next song too", "[app][effects]") {
    SongToEdit other("new");
    EffectChainEditor there;
    there.setDocument(&other.score);
    REQUIRE(there.add(QStringLiteral("eq")));
    Desk desk;
    REQUIRE(desk.chain.add(QStringLiteral("compressor")));
    REQUIRE(desk.console->property("desked").toBool());
    REQUIRE(desk.console->setProperty("inspecting", true));
    REQUIRE(settle([&] { return desk.chain.open() == 0; }));
    desk.chain.setDocument(&other.score);
    CHECK(settle([&] { return desk.chain.open() == 0; }));
}

TEST_CASE("track view: a whole chain offered to an empty one is the one it says",
          "[app][effects]") {
    Desk desk;
    REQUIRE(QMetaObject::invokeMethod(desk.console, "changeMode", Q_ARG(int, 1)));
    REQUIRE(settle([&] { return shownItem(desk.console, QStringLiteral("effectsEmpty")); }));
    auto* offered = shownItem(desk.console, QStringLiteral("effectsEmptyChain1"));
    REQUIRE(offered != nullptr);
    const QString title = offered->property("title").toString();
    REQUIRE_FALSE(title.isEmpty());
    CHECK_FALSE(offered->property("says").toString().isEmpty());
    // A search in the list of them meanwhile numbers them again.
    CHECK(desk.chain.chainPresetList(QStringLiteral("no such chain")).isEmpty());
    REQUIRE(QMetaObject::invokeMethod(offered, "click"));
    CHECK(desk.chain.count() > 0);
    ghostnote::app::EffectChainEditor other;
    SongToEdit second("new");
    other.setDocument(&second.score);
    for (const QVariant& each : other.chainPresetList()) {
        if (each.toMap().value(QStringLiteral("title")).toString() == title) {
            REQUIRE(other.chooseChainPreset(each.toMap().value(QStringLiteral("row")).toInt()));
        }
    }
    REQUIRE(other.count() == desk.chain.count());
    CHECK(second.score.song()->track(0).effects().at(0).kind ==
          desk.score.song()->track(0).effects().at(0).kind);
}

TEST_CASE("track view: an empty chain offers what suits the song and the sound it shows now",
          "[app][effects]") {
    Desk desk;
    REQUIRE(QMetaObject::invokeMethod(desk.console, "changeMode", Q_ARG(int, 1)));
    const auto offers = [&](const char* family) {
        return settle([&] {
            const auto* empty = shownItem(desk.console, QStringLiteral("effectsEmpty"));
            return empty != nullptr && empty->property("start").toMap().value(
                                           QStringLiteral("family")) == QString::fromUtf8(family);
        });
    };
    REQUIRE(offers("guitar"));
    desk.score.setTrackProgram(0, 33);
    CHECK(offers("bass"));
    // Another song in the same view, whose first track has no effects either,
    // and back.
    SongToEdit other("new");
    desk.chain.setDocument(&other.score);
    REQUIRE(QMetaObject::invokeMethod(desk.console, "changeMode", Q_ARG(int, 1)));
    CHECK(offers("guitar"));
    desk.chain.setDocument(&desk.score);
    CHECK(offers("bass"));
}

TEST_CASE("track view: an empty return offers the effects most used on one, a click each",
          "[app][effects]") {
    Desk desk;
    REQUIRE(QMetaObject::invokeMethod(desk.console, "changeMode", Q_ARG(int, 1)));
    desk.chain.setChain(QStringLiteral("delay"));
    while (desk.chain.count() > 0) {
        desk.chain.remove(0);
    }
    QQuickItem* offered = nullptr;
    REQUIRE(settle([&] {
        offered = shownItem(desk.console, QStringLiteral("effectsEmptyKind0"));
        return offered != nullptr;
    }));
    CHECK(shownItem(desk.console, QStringLiteral("effectsEmptyChain0")) == nullptr);
    REQUIRE(QMetaObject::invokeMethod(offered, "click"));
    CHECK(desk.chain.count() == 1);
}

TEST_CASE("track view: an effect is found by what it does and goes where it was asked for",
          "[app][effects]") {
    Desk desk;
    REQUIRE(desk.chain.add(QStringLiteral("compressor")));
    REQUIRE(desk.chain.add(QStringLiteral("limiter")));
    QObject* menu = nullptr;
    REQUIRE(QMetaObject::invokeMethod(desk.console, "addAt", Q_ARG(int, 0),
                                      Q_ARG(QQuickItem*, desk.console), Q_ARG(QVariant, 1)));
    REQUIRE(settle([&] {
        menu = desk.console->findChild<QObject*>(QStringLiteral("effectAddMenu"));
        return menu != nullptr && menu->property("opened").toBool();
    }));
    auto* search = menu->findChild<QQuickItem*>(QStringLiteral("effectAddSearch"));
    REQUIRE(search != nullptr);
    REQUIRE(settle([&] { return search->hasActiveFocus(); }));
    // By another word than its name.
    search->setProperty("text", QStringLiteral("LESLIE"));
    CHECK(menu->property("groups").value<QJSValue>().property("length").toInt() == 0);
    search->setProperty("text", QStringLiteral("Échó"));
    CHECK(menu->property("groups").value<QJSValue>().property("length").toInt() == 1);
    search->setProperty("text", QStringLiteral("organ"));
    desk.key(Qt::Key_Return);
    const auto& chain = desk.score.song()->track(0).effects();
    REQUIRE(chain.size() == 3);
    CHECK(chain.at(1).kind == ghostnote::core::EffectKind::Rotary);
}

TEST_CASE("track view: the sheet of an effect closes without closing the effect",
          "[app][effects]") {
    Desk desk;
    REQUIRE(desk.chain.add(QStringLiteral("compressor")));
    REQUIRE(QMetaObject::invokeMethod(desk.console, "changeMode", Q_ARG(int, 1)));
    REQUIRE(
        settle([&] { return shownItem(desk.console, QStringLiteral("effectCard")) != nullptr; }));
    desk.item("effectCard")->forceActiveFocus(Qt::TabFocusReason);
    desk.key(Qt::Key_Return);
    QObject* sheet = nullptr;
    REQUIRE(settle([&] {
        sheet = desk.console->findChild<QObject*>(QStringLiteral("effectSheet"));
        return sheet != nullptr && sheet->property("opened").toBool();
    }));
    desk.key(Qt::Key_Escape);
    CHECK(settle([&] { return !sheet->property("visible").toBool(); }));
    CHECK(desk.chain.open() == 0);
}

TEST_CASE("Console gestures: how it was left stays with the song and its tracks",
          "[app][effects]") {
    Desk desk("band.gp");
    REQUIRE(desk.score.trackNames().size() >= 4);
    const auto list = [&desk](const char* name) {
        QList<int> tracks;
        // Chosen in the console, or given back by its memory.
        QVariant kept = desk.console->property(name);
        if (kept.metaType() == QMetaType::fromType<QJSValue>()) {
            kept = kept.value<QJSValue>().toVariant();
        }
        const QVariantList each = kept.toList();
        for (const QVariant& track : each) {
            tracks.append(track.toInt());
        }
        return tracks;
    };
    REQUIRE(QMetaObject::invokeMethod(desk.console, "toggleSide", Q_ARG(int, 2)));
    REQUIRE(QMetaObject::invokeMethod(desk.console, "moveChannel", Q_ARG(int, -1)));
    desk.console->setProperty("automating", true);
    const QList<int> order = list("order");
    REQUIRE(order.first(3) == QList<int>{0, 2, 1});
    REQUIRE(list("sideTracks") == QList<int>{2});

    desk.open();
    CHECK(desk.console->property("automating").toBool());
    CHECK(list("sideTracks") == QList<int>{2});
    REQUIRE(list("order") == order);
    REQUIRE(QMetaObject::invokeMethod(desk.console, "toggleSide", Q_ARG(int, 1)));
    CHECK(list("sideTracks") == QList<int>{2, 1});

    // An effect asked for from elsewhere opens in the view that showed.
    REQUIRE(desk.chain.add(QStringLiteral("eq")));
    REQUIRE(QMetaObject::invokeMethod(desk.console, "changeMode", Q_ARG(int, 1)));
    desk.chain.setProperty("openId", desk.chain.property("currentId"));
    desk.open();
    CHECK(desk.console->property("mode").toInt() == 1);
    CHECK(desk.chain.property("open").toInt() >= 0);
    REQUIRE(QMetaObject::invokeMethod(desk.console, "changeMode", Q_ARG(int, 1)));
    desk.open();
    CHECK(desk.console->property("mode").toInt() == 1);
    REQUIRE(QMetaObject::invokeMethod(desk.console, "changeMode", Q_ARG(int, 0)));
    desk.score.undo();

    // The racks are the tracks', wherever the tracks are.
    desk.score.removeTrack(0);
    REQUIRE(settle([&] { return desk.score.trackNames().size() == order.size() - 1; }));
    CHECK(list("sideTracks") == QList<int>{1, 0});
    CHECK(list("order") == QList<int>{1, 0, 2});
    desk.score.undo();
    REQUIRE(settle([&] { return desk.score.trackNames().size() == order.size(); }));
    CHECK(list("sideTracks") == QList<int>{2, 1});
    CHECK(list("order") == order);

    // Another song has its own.
    ghostnote::app::testing::SongToEdit other("band.gp");
    desk.chain.setDocument(&other.score);
    CHECK(list("sideTracks").isEmpty());
    CHECK_FALSE(desk.console->property("automating").toBool());
    desk.chain.setDocument(&desk.score);
    CHECK(list("sideTracks") == QList<int>{2, 1});
    CHECK(desk.console->property("automating").toBool());

    // The console or one track too, and no effect unfolded by another's number.
    REQUIRE(QMetaObject::invokeMethod(desk.console, "changeMode", Q_ARG(int, 1)));
    desk.console->setProperty("expanded", 1);
    desk.chain.setDocument(&other.score);
    CHECK(desk.console->property("mode").toInt() == 0);
    CHECK(desk.console->property("expanded").toInt() == 0);
    desk.chain.setPinnedTrack(1);
    desk.chain.setDocument(&desk.score);
    CHECK(desk.console->property("mode").toInt() == 1);
    desk.chain.setDocument(&other.score);
    CHECK(desk.console->property("mode").toInt() == 0);
}

TEST_CASE("console: its automation offers what the song shown has", "[app][effects]") {
    Desk desk("band.gp");
    ghostnote::app::testing::SongToEdit other("band.gp");
    REQUIRE(desk.chain.add(QStringLiteral("eq")));
    const auto offered = [&desk] {
        QVariant choices = desk.item("consoleAutomation")->property("choices");
        if (choices.metaType() == QMetaType::fromType<QJSValue>()) {
            choices = choices.value<QJSValue>().toVariant();
        }
        return choices.toList().size();
    };
    desk.console->setProperty("automating", true);
    const auto own = offered();
    desk.chain.setDocument(&other.score);
    desk.console->setProperty("automating", true);
    const auto others = offered();
    CHECK(others < own);
    desk.chain.setDocument(&desk.score);
    CHECK(offered() == own);
}

// Docked, the panel hides without a song; in a window of its own it stays.
TEST_CASE("console: without a song it offers no effect to add", "[app][effects]") {
    Desk desk;
    const auto* add = desk.item("consoleAdd-3"); // the master's
    REQUIRE(add->isEnabled());
    desk.chain.setDocument(nullptr);
    CHECK(settle([&] { return !desk.item("consoleAdd-3")->isEnabled(); }));
}
