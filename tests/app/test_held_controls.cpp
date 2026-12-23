// SPDX-License-Identifier: AGPL-3.0-or-later
// A control held outside the mixing console lets go when an undo or a redo is
// asked for: it shows the song's value again, the end of the drag keeps
// nothing and the redo is there. Mouse and keys are sent to the window.
#include <ghostnote/core/mix_effects.hpp>
#include <ghostnote/core/song.hpp>

#include "channel_mix.hpp"
#include "effect_chain_editor.hpp"
#include "meter_hub.hpp"
#include "rig_editor.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include "symbol_panel.hpp"
#include <QColor>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QGuiApplication>
#include <QList>
#include <QMetaObject>
#include <QMouseEvent>
#include <QPointF>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <QVariant>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <memory>
#include <vector>

// What Qt's own tests type with (QTest::keyClick), exported by Qt GUI.
Q_GUI_EXPORT void qt_handleKeyEvent(QWindow* window, QEvent::Type type, int key,
                                    Qt::KeyboardModifiers modifiers, const QString& text,
                                    bool autorepeat, ushort count);
Q_GUI_EXPORT bool qt_sendShortcutOverrideEvent(QObject* o, ulong timestamp, int k,
                                               Qt::KeyboardModifiers mods, const QString& text,
                                               bool autorep, ushort count);

namespace {

using Catch::Approx;
using ghostnote::app::ChannelMix;
using ghostnote::app::EffectChainEditor;
using ghostnote::app::MeterHub;
using ghostnote::app::RigEditor;
using ghostnote::app::ScoreDocument;
using ghostnote::app::SymbolPanel;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::ChainPlace;

template <typename Done>
bool settle(Done done, int timeoutMs = 5000) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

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

/// The first knob of a parameter (not of a macro) that stands in the window.
QQuickItem* knobDialIn(QQuickItem* item, const QSizeF& window) {
    if (item->objectName() == QLatin1String("knobDial") && item->isVisible()) {
        const QPointF middle = item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
        if (item->width() > 0 && QRectF(QPointF(), window).contains(middle) &&
            !item->parentItem()->property("isMacro").toBool()) {
            return item;
        }
    }
    const QList<QQuickItem*> children = item->childItems();
    for (QQuickItem* child : children) {
        if (QQuickItem* found = knobDialIn(child, window)) {
            return found;
        }
    }
    return nullptr;
}

/// A window of its own for one of the app's controls, with the mouse.
struct Stage {
    QQmlEngine engine;
    QQuickWindow window;
    std::unique_ptr<QObject> made;
    QQuickItem* root = nullptr;
    quint64 time = 1000; ///< of the last mouse event, in milliseconds

    void show(const char* type, const QVariantMap& properties, int width, int height) {
        QQmlComponent component(&engine);
        component.loadFromModule("Ghostnote.App", type);
        INFO(component.errorString().toStdString());
        REQUIRE(component.isReady());
        made.reset(component.createWithInitialProperties(properties));
        root = qobject_cast<QQuickItem*>(made.get());
        REQUIRE(root != nullptr);
        window.resize(width, height);
        root->setParentItem(window.contentItem());
        window.show();
        window.requestActivate();
        REQUIRE(settle([this] { return QGuiApplication::focusWindow() == &window; }));
    }

    void mouse(QEvent::Type type, const QPointF& at) {
        time += 10;
        QMouseEvent event(
            type, at, at, at, type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
            type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton, Qt::NoModifier);
        event.setTimestamp(time);
        QCoreApplication::sendEvent(&window, &event);
        QCoreApplication::processEvents();
    }
    void key(Qt::Key code) {
        // What a gesture before left to delete, as the app's event loop does: its
        // Escape would make this one ambiguous.
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        // The window's shortcuts first, as for a key typed.
        if (!qt_sendShortcutOverrideEvent(&window, 0, code, Qt::NoModifier, {}, false, 1)) {
            qt_handleKeyEvent(&window, QEvent::KeyPress, code, Qt::NoModifier, {}, false, 1);
        }
        qt_handleKeyEvent(&window, QEvent::KeyRelease, code, Qt::NoModifier, {}, false, 1);
        QCoreApplication::processEvents();
    }
};

QPointF middleOf(const QQuickItem* item) {
    return item->mapToScene(QPointF(item->width() / 2, item->height() / 2));
}

} // namespace

TEST_CASE("held controls: an undo drops the song panel's fader and pan and keeps the redo",
          "[app][mix]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    MeterHub hub;
    const auto initial = score.song()->track(0).mix();
    score.setTrackMix(0, 0.5, 0.25, false, false);
    const auto edited = score.song()->track(0).mix();
    REQUIRE(edited != initial);

    Stage stage;
    stage.show("SongPane",
               {{QStringLiteral("document"), QVariant::fromValue(&score)},
                {QStringLiteral("meters"), QVariant::fromValue(&hub)},
                {QStringLiteral("tab"), 1},
                {QStringLiteral("width"), 320.0},
                {QStringLiteral("height"), 900.0}},
               320, 900);

    for (const char* name : {"songTrackVolume", "songTrackPan"}) {
        CAPTURE(name);
        QQuickItem* control = nullptr;
        REQUIRE(settle([&] {
            control = shownItem(stage.root, QString::fromLatin1(name));
            return control != nullptr && control->width() > 20 && control->height() > 0;
        }));
        const bool pan = QString::fromLatin1(name) == QLatin1String("songTrackPan");
        const QPointF start = middleOf(control);

        stage.mouse(QEvent::MouseButtonPress, start);
        stage.mouse(QEvent::MouseMove, start + QPointF(30, 0));
        score.undo();
        CHECK(settle([&] {
            return control->property("value").toDouble() ==
                   Approx(pan ? initial.pan : initial.volume);
        }));
        stage.mouse(QEvent::MouseMove, start + QPointF(50, 0));
        stage.mouse(QEvent::MouseButtonRelease, start + QPointF(50, 0));

        CHECK(score.song()->track(0).mix() == initial);
        CHECK(score.canRedo());
        score.redo();
        CHECK(score.song()->track(0).mix() == edited);
        stage.time += 2000; // no double click of the two presses
    }
}

TEST_CASE("held controls: an undo drops a knob's drag and keeps what its keys turned",
          "[app][effects]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("compressor")));
    chain.setOpenId(chain.currentId());
    const auto values = [&score] {
        return score.song()->effects(ChainPlace::ofTrack(0))[0].values;
    };
    const std::vector<double> added = values();
    chain.commit(static_cast<int>(ghostnote::core::CompressorParameter::kThreshold), -12.0);
    int previewed = 0;
    QObject::connect(&score, &ScoreDocument::effectPreviewed, [&previewed] { ++previewed; });

    Stage stage;
    stage.show("EffectView",
               {{QStringLiteral("editor"), QVariant::fromValue(&chain)},
                {QStringLiteral("width"), 900.0},
                {QStringLiteral("height"), 520.0}},
               900, 520);
    QQuickItem* dial = nullptr;
    REQUIRE(settle([&] {
        dial = knobDialIn(stage.root, QSizeF(900, 520));
        return dial != nullptr;
    }));
    QQuickItem* knob = dial->parentItem();
    // Towards the side of its travel that has room: down is positive.
    const double way = dial->property("to").toDouble() > 0.5 ? 1.0 : -1.0;
    const QPointF start = middleOf(dial);

    stage.mouse(QEvent::MouseButtonPress, start);
    stage.mouse(QEvent::MouseMove, start + QPointF(0, 5 * way));
    stage.mouse(QEvent::MouseMove, start + QPointF(0, 45 * way));
    REQUIRE(previewed > 0);
    score.undo();
    CHECK(knob->property("shown").toDouble() == Approx(knob->property("value").toDouble()));
    stage.mouse(QEvent::MouseMove, start + QPointF(0, 60 * way));
    stage.mouse(QEvent::MouseButtonRelease, start + QPointF(0, 60 * way));
    CHECK(values() == added);
    CHECK(score.canRedo());

    // What the keys turned and has not rested is what an undo takes back.
    knob->forceActiveFocus();
    stage.key(way > 0 ? Qt::Key_Down : Qt::Key_Up);
    REQUIRE(knob->property("held").toBool());
    score.undo();
    CHECK_FALSE(knob->property("held").toBool());
    CHECK(values() == added);
    REQUIRE(score.canRedo());
    score.redo();
    CHECK(values() != added);
}

TEST_CASE("held controls: an undo or Escape drops a rig's dial", "[app][rig]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    RigEditor editor;
    editor.setDocument(&score);
    REQUIRE(editor.loadBuiltin(QStringLiteral("crunch")));
    int block = 0;
    for (int row = 0; row < editor.count(); ++row) {
        if (editor.data(editor.index(row), RigEditor::KindRole).toString() ==
            QLatin1String("amp")) {
            block = editor.data(editor.index(row), RigEditor::EffectIdRole).toInt();
        }
    }
    REQUIRE(block > 0);
    editor.setOpenId(block);
    // A knob of the amp's own, not one a macro of the rig drives.
    const auto ownControl = [&editor, block] {
        const QVariantList controls =
            editor.surfaceFace(block).value(QStringLiteral("controls")).toList();
        for (const QVariant& control : controls) {
            if (!control.toMap().contains(QStringLiteral("macro"))) {
                return control.toMap();
            }
        }
        return QVariantMap{};
    };
    REQUIRE_FALSE(ownControl().isEmpty());
    const int place = ownControl().value(QStringLiteral("place")).toInt();
    const auto values = [&score, block] {
        for (const auto& held : score.song()->track(0).rigs().front().blocks) {
            if (static_cast<int>(held.id) == block) {
                return held.effect.values;
            }
        }
        return std::vector<double>{};
    };
    const std::vector<double> loaded = values();
    editor.commit(place, editor.valueAt(place, 0.2));
    REQUIRE(values() != loaded);

    Stage stage;
    stage.show("RigDial",
               {{QStringLiteral("editor"), QVariant::fromValue(&editor)},
                {QStringLiteral("block"), block},
                {QStringLiteral("control"), ownControl()},
                {QStringLiteral("skin"), QStringLiteral("bloom")},
                {QStringLiteral("ink"), QColor(Qt::black)},
                {QStringLiteral("head"), false},
                {QStringLiteral("cabinet"), false},
                {QStringLiteral("width"), 60.0},
                {QStringLiteral("height"), 80.0}},
               200, 200);
    stage.root->setPosition(QPointF(40, 80));
    const QPointF start = stage.root->mapToScene(QPointF(30, 20));

    stage.mouse(QEvent::MouseButtonPress, start);
    stage.mouse(QEvent::MouseMove, start - QPointF(0, 40));
    REQUIRE(score.rigPreview().value.has_value());
    score.undo();
    CHECK_FALSE(score.rigPreview().value.has_value());
    stage.mouse(QEvent::MouseMove, start - QPointF(0, 50));
    CHECK_FALSE(score.rigPreview().value.has_value());
    stage.mouse(QEvent::MouseButtonRelease, start - QPointF(0, 50));
    CHECK(values() == loaded);
    CHECK(score.canRedo());

    stage.time += 2000; // no double click of the two presses
    stage.mouse(QEvent::MouseButtonPress, start);
    stage.mouse(QEvent::MouseMove, start - QPointF(0, 40));
    REQUIRE(score.rigPreview().value.has_value());
    stage.key(Qt::Key_Escape);
    CHECK_FALSE(score.rigPreview().value.has_value());
    stage.mouse(QEvent::MouseButtonRelease, start - QPointF(0, 40));
    CHECK(values() == loaded);
    CHECK(score.canRedo());
}

TEST_CASE("held controls: Escape gives a handle on an effect's curve back", "[app][effects]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    const bool equalizer = GENERATE(false, true);
    CAPTURE(equalizer);
    REQUIRE(chain.add(equalizer ? QStringLiteral("eq") : QStringLiteral("compressor")));
    chain.setOpenId(chain.currentId());
    const auto values = [&score] {
        return score.song()->effects(ChainPlace::ofTrack(0))[0].values;
    };
    const std::vector<double> added = values();

    Stage stage;
    stage.show("EffectView",
               {{QStringLiteral("editor"), QVariant::fromValue(&chain)},
                {QStringLiteral("width"), 900.0},
                {QStringLiteral("height"), 520.0}},
               900, 520);
    // The threshold's handle, or the curve, where a press adds a band.
    QQuickItem* handle = nullptr;
    REQUIRE(settle([&] {
        handle = shownItem(stage.root, equalizer ? QStringLiteral("eqRoom")
                                                 : QStringLiteral("compressorThreshold"));
        return handle != nullptr && handle->isVisible() && handle->width() > 0 &&
               handle->height() > 0;
    }));
    const QPointF start = middleOf(handle);
    int previewed = 0;
    QObject::connect(&score, &ScoreDocument::effectPreviewed, [&previewed] { ++previewed; });

    stage.mouse(QEvent::MouseButtonPress, start);
    stage.mouse(QEvent::MouseMove, start + QPointF(-20, 30));
    REQUIRE(previewed > 0);
    stage.key(Qt::Key_Escape);
    stage.mouse(QEvent::MouseMove, start + QPointF(-30, 40));
    stage.mouse(QEvent::MouseButtonRelease, start + QPointF(-30, 40));
    CHECK(values() == added);
    CHECK(score.undoName() == ScoreDocument::tr("Add effect"));
}

TEST_CASE("held controls: an undo drops the send of the effects strip", "[app][effects][mix]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    ChannelMix hand;
    hand.setDocument(&score);
    hand.setChannel(0);
    hand.commit(QStringLiteral("reverb"), 0.6);
    hand.commit(QStringLiteral("reverb"), 0.35);
    REQUIRE(score.song()->track(0).sends().reverb == Approx(0.35));
    EffectChainEditor chain;
    chain.setDocument(&score);
    chain.setChain(QStringLiteral("reverb"));

    Stage stage;
    stage.show("EffectChain",
               {{QStringLiteral("editor"), QVariant::fromValue(&chain)},
                {QStringLiteral("width"), 800.0},
                {QStringLiteral("height"), 170.0}},
               800, 170);
    QQuickItem* fader = nullptr;
    REQUIRE(settle([&] {
        fader = shownItem(stage.root, QStringLiteral("effectsSendFader"));
        return fader != nullptr && fader->isVisible() && fader->width() > 100 &&
               fader->property("value").toDouble() == Approx(0.35);
    }));
    const QPointF start = middleOf(fader);

    stage.mouse(QEvent::MouseButtonPress, start);
    stage.mouse(QEvent::MouseMove, start + QPointF(30, 0));
    stage.mouse(QEvent::MouseMove, start + QPointF(50, 0));
    score.undo();
    stage.mouse(QEvent::MouseButtonRelease, start + QPointF(50, 0));
    CHECK(score.song()->track(0).sends().reverb == Approx(0.6));
    CHECK(score.canRedo());
    CHECK(settle([&] { return fader->property("value").toDouble() == Approx(0.6); }));
}

TEST_CASE("held controls: Escape gives the song panel's pan back", "[app][mix]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    MeterHub hub;
    score.setTrackMix(0, 0.5, 0.25, false, false);
    const auto edited = score.song()->track(0).mix();

    Stage stage;
    stage.show("SongPane",
               {{QStringLiteral("document"), QVariant::fromValue(&score)},
                {QStringLiteral("meters"), QVariant::fromValue(&hub)},
                {QStringLiteral("tab"), 1},
                {QStringLiteral("width"), 320.0},
                {QStringLiteral("height"), 900.0}},
               320, 900);
    QQuickItem* pan = nullptr;
    REQUIRE(settle([&] {
        pan = shownItem(stage.root, QStringLiteral("songTrackPan"));
        return pan != nullptr && pan->width() > 20 && pan->height() > 0;
    }));
    const QPointF start = middleOf(pan);

    stage.mouse(QEvent::MouseButtonPress, start);
    stage.mouse(QEvent::MouseMove, start + QPointF(30, 0));
    REQUIRE(pan->property("value").toDouble() != Approx(edited.pan));
    stage.key(Qt::Key_Escape);
    CHECK(pan->property("value").toDouble() == Approx(edited.pan));
    stage.mouse(QEvent::MouseMove, start + QPointF(50, 0));
    stage.mouse(QEvent::MouseButtonRelease, start + QPointF(50, 0));
    CHECK(score.song()->track(0).mix() == edited);
}

TEST_CASE("held controls: Escape or an undo drops a point of a bend's curve", "[app][symbols]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    SymbolPanel panel;
    panel.setDocument(&score);
    panel.setEditor(&song.editor);
    score.typeDigit(5);
    REQUIRE(song.laidOut());
    const QString bend = QStringLiteral("bend");
    panel.apply(bend, bend, 200);
    REQUIRE(song.laidOut());
    const QVariantList applied = panel.curve(bend);
    REQUIRE(applied.size() > 1);

    Stage stage;
    stage.show("CurveEditor",
               {{QStringLiteral("panel"), QVariant::fromValue(&panel)},
                {QStringLiteral("symbol"), QVariant::fromValue(panel.symbol(bend))},
                {QStringLiteral("width"), 300.0}},
               320, 300);
    QQuickItem* point = nullptr;
    REQUIRE(settle([&] {
        point = shownItem(stage.root, QStringLiteral("curvePoint-1"));
        return point != nullptr && point->width() > 0;
    }));
    const QPointF start = middleOf(point);

    stage.mouse(QEvent::MouseButtonPress, start);
    stage.mouse(QEvent::MouseMove, start + QPointF(8, 20));
    stage.mouse(QEvent::MouseMove, start + QPointF(24, 34));
    stage.key(Qt::Key_Escape);
    stage.mouse(QEvent::MouseMove, start + QPointF(30, 40));
    stage.mouse(QEvent::MouseButtonRelease, start + QPointF(30, 40));
    REQUIRE(song.laidOut());
    CHECK(panel.curve(bend) == applied);

    // A second step, to be undone under the hand.
    stage.time += 2000; // no double click of the two presses
    stage.mouse(QEvent::MouseButtonPress, start);
    stage.mouse(QEvent::MouseMove, start + QPointF(8, 20));
    stage.mouse(QEvent::MouseButtonRelease, start + QPointF(24, 34));
    REQUIRE(song.laidOut());
    const QVariantList dragged = panel.curve(bend);
    REQUIRE(dragged != applied);
    stage.time += 2000;
    REQUIRE(settle([&] {
        point = shownItem(stage.root, QStringLiteral("curvePoint-1"));
        return point != nullptr;
    }));
    const QPointF moved = middleOf(point);
    stage.mouse(QEvent::MouseButtonPress, moved);
    stage.mouse(QEvent::MouseMove, moved - QPointF(16, 30));
    score.undo();
    REQUIRE(song.laidOut());
    stage.mouse(QEvent::MouseButtonRelease, moved - QPointF(16, 30));
    REQUIRE(song.laidOut());
    CHECK(panel.curve(bend) == applied);
    CHECK(score.canRedo());
    score.redo();
    REQUIRE(song.laidOut());
    CHECK(panel.curve(bend) == dragged);
}
