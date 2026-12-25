// SPDX-License-Identifier: AGPL-3.0-or-later
// A control held outside the mixing console lets go when an undo or a redo is
// asked for: it shows the song's value again, the end of the drag keeps
// nothing and the redo is there. So it does before another song shows, which the
// rest of the drag must not edit. Mouse and keys are sent to the window.
#include <ghostnote/core/song.hpp>

#include "audio_controller.hpp"
#include "effect_chain_editor.hpp"
#include "eq_editor.hpp"
#include "meter_hub.hpp"
#include "rig_editor.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include "symbol_panel.hpp"
#include "tempo_map_view.hpp"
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
#include <optional>
#include <utility>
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
using ghostnote::app::EffectChainEditor;
using ghostnote::app::MeterHub;
using ghostnote::app::RigEditor;
using ghostnote::app::ScoreDocument;
using ghostnote::app::SymbolPanel;
using ghostnote::app::TempoMapGraph;
using ghostnote::app::TempoMapModel;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::ChainPlace;

template <typename Done>
bool settle(Done done, int timeoutMs = 15000) {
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

TEST_CASE("held controls: an undo drops a track row's fader and pan and keeps the redo",
          "[app][mix]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    MeterHub hub;
    const auto initial = score.song()->track(0).mix();
    score.setTrackMix(0, 0.5, 0.25, false, false);
    const auto edited = score.song()->track(0).mix();
    REQUIRE(edited != initial);

    Stage stage;
    stage.show("SightPane",
               {{QStringLiteral("document"), QVariant::fromValue(&score)},
                {QStringLiteral("meters"), QVariant::fromValue(&hub)},
                {QStringLiteral("width"), 320.0},
                {QStringLiteral("height"), 900.0}},
               320, 900);

    for (const char* name : {"sightVolume", "sightPan"}) {
        CAPTURE(name);
        QQuickItem* control = nullptr;
        REQUIRE(settle([&] {
            control = shownItem(stage.root, QString::fromLatin1(name));
            return control != nullptr && control->width() > 10 && control->height() > 0;
        }));
        const bool pan = QString::fromLatin1(name) == QLatin1String("sightPan");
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

TEST_CASE("held controls: Enter on a value typed over and left unchanged writes nothing",
          "[app][effects]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    const auto values = [&score] {
        return score.song()->effects(ChainPlace::ofTrack(0))[0].values;
    };
    const QVariantMap properties{{QStringLiteral("editor"), QVariant::fromValue(&chain)},
                                 {QStringLiteral("width"), 900.0},
                                 {QStringLiteral("height"), 520.0}};
    Stage stage;
    QQuickItem* field = nullptr;
    const auto enter = [&](const char* name) {
        REQUIRE(settle([&] {
            field = shownItem(stage.root, QString::fromLatin1(name));
            return field != nullptr && field->hasActiveFocus();
        }));
        const std::vector<double> before = values();
        stage.key(Qt::Key_Return);
        CHECK(values() == before);
    };

    SECTION("a knob") {
        REQUIRE(chain.add(QStringLiteral("compressor")));
        chain.setOpenId(chain.currentId());
        stage.show("EffectView", properties, 900, 520);
        QQuickItem* dial = nullptr;
        REQUIRE(settle([&] {
            dial = knobDialIn(stage.root, QSizeF(900, 520));
            return dial != nullptr;
        }));
        QQuickItem* knob = dial->parentItem();
        const int place = knob->property("place").toInt();
        // Finer than the knob writes it.
        const double way = dial->property("to").toDouble() > 0.5 ? -0.004 : 0.004;
        const double added = values()[static_cast<std::size_t>(place)];
        chain.commit(place, added + way);
        REQUIRE(values()[static_cast<std::size_t>(place)] != added);
        REQUIRE(QMetaObject::invokeMethod(knob, "openTyping"));
        enter("knobField");
    }
    SECTION("a band's frequency") {
        REQUIRE(chain.add(QStringLiteral("eq")));
        chain.setOpenId(chain.currentId());
        ghostnote::app::EqEditor eq;
        eq.setEditor(&chain);
        const int band = eq.press(0.5, 0.25);
        eq.release(band);
        REQUIRE(eq.typeFrequency(band, QStringLiteral("2034")));
        stage.show("EffectView", properties, 900, 520);
        QQuickItem* node = nullptr;
        REQUIRE(settle([&] {
            node = shownItem(stage.root, QStringLiteral("eqNode"));
            return node != nullptr && node->property("band").toInt() == band;
        }));
        REQUIRE(node->setProperty("typing", true));
        enter("eqFrequencyField");
    }
    SECTION("a crossover") {
        REQUIRE(chain.add(QStringLiteral("multiband")));
        chain.setOpenId(chain.currentId());
        chain.commit(static_cast<int>(ghostnote::core::MultibandParameter::kLowCrossover), 203.4);
        stage.show("EffectView", properties, 900, 520);
        QQuickItem* handle = nullptr;
        REQUIRE(settle([&] {
            handle = shownItem(stage.root, QStringLiteral("multibandLowCrossover"));
            return handle != nullptr && handle->isVisible();
        }));
        REQUIRE(handle->setProperty("typing", true));
        enter("crossoverField");
    }
}

TEST_CASE("held controls: another song shown drops a knob's drag and keeps what its keys turned",
          "[app][effects]") {
    // Two songs with the same effect in the same place.
    SongToEdit first("new");
    SongToEdit second("new");
    EffectChainEditor chain;
    for (ScoreDocument* score : {&second.score, &first.score}) {
        chain.setDocument(score);
        REQUIRE(chain.add(QStringLiteral("compressor")));
    }
    // The view closes with its song.
    const auto showFirst = [&] {
        chain.setDocument(&first.score);
        chain.setOpenId(
            static_cast<int>(first.score.song()->effects(ChainPlace::ofTrack(0))[0].id));
    };
    showFirst();
    const auto valuesOf = [](const SongToEdit& song) {
        return song.score.song()->effects(ChainPlace::ofTrack(0))[0].values;
    };
    const std::vector<double> added = valuesOf(first);
    REQUIRE(valuesOf(second) == added);
    int previewed = 0;
    QObject::connect(&first.score, &ScoreDocument::effectPreviewed, [&previewed] { ++previewed; });

    Stage stage;
    stage.show("EffectView",
               {{QStringLiteral("editor"), QVariant::fromValue(&chain)},
                {QStringLiteral("width"), 900.0},
                {QStringLiteral("height"), 520.0}},
               900, 520);
    QQuickItem* dial = nullptr;
    const auto dialShown = [&] {
        dial = knobDialIn(stage.root, QSizeF(900, 520));
        return dial != nullptr;
    };
    REQUIRE(settle(dialShown));
    const double way = dial->property("to").toDouble() > 0.5 ? 1.0 : -1.0;
    const QPointF start = middleOf(dial);
    stage.mouse(QEvent::MouseButtonPress, start);
    stage.mouse(QEvent::MouseMove, start + QPointF(0, 5 * way));
    stage.mouse(QEvent::MouseMove, start + QPointF(0, 45 * way));
    REQUIRE(previewed > 0);
    chain.setDocument(&second.score);
    stage.mouse(QEvent::MouseMove, start + QPointF(0, 60 * way));
    stage.mouse(QEvent::MouseButtonRelease, start + QPointF(0, 60 * way));
    CHECK(valuesOf(first) == added);
    CHECK(valuesOf(second) == added);

    // What the keys turned and has not rested stays in the song it was turned in.
    showFirst();
    REQUIRE(settle(dialShown));
    dial->parentItem()->forceActiveFocus();
    stage.key(way > 0 ? Qt::Key_Down : Qt::Key_Up);
    REQUIRE(dial->parentItem()->property("held").toBool());
    chain.setDocument(&second.score);
    CHECK(valuesOf(first) != added);
    CHECK(valuesOf(second) == added);

    // The same of a parameter as a bar of the track's view.
    showFirst();
    const std::vector<double> turned = valuesOf(first);
    Stage line;
    line.show("EffectBar",
              {{QStringLiteral("editor"), QVariant::fromValue(&chain)},
               {QStringLiteral("parameter"), chain.pageRows(0).at(0).toList().at(0)},
               {QStringLiteral("width"), 200.0}},
              200, 60);
    const QPointF middle = middleOf(line.root);
    previewed = 0;
    line.mouse(QEvent::MouseButtonPress, middle);
    line.mouse(QEvent::MouseMove, middle + QPointF(20, 0));
    line.mouse(QEvent::MouseMove, middle + QPointF(40, 0));
    REQUIRE(previewed > 0);
    chain.setDocument(&second.score);
    line.mouse(QEvent::MouseMove, middle + QPointF(50, 0));
    line.mouse(QEvent::MouseButtonRelease, middle + QPointF(50, 0));
    CHECK(valuesOf(first) == turned);
    CHECK(valuesOf(second) == added);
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

TEST_CASE("held controls: another song shown or Escape drops what is held of a rig", "[app][rig]") {
    // Two songs with the same rig: its blocks go by the same numbers.
    SongToEdit first("new");
    SongToEdit second("new");
    RigEditor editor;
    for (ScoreDocument* score : {&second.score, &first.score}) {
        editor.setDocument(score);
        REQUIRE(editor.loadBuiltin(QStringLiteral("crunch")));
    }
    const auto blocksOf = [](const SongToEdit& song) {
        return song.score.song()->track(0).rigs().front().blocks;
    };
    const auto loaded = blocksOf(first);
    REQUIRE(blocksOf(second) == loaded);
    const auto own = [&editor](int block) {
        const QVariantList controls =
            editor.surfaceFace(block).value(QStringLiteral("controls")).toList();
        for (const QVariant& control : controls) {
            if (!control.toMap().contains(QStringLiteral("macro"))) {
                return control.toMap();
            }
        }
        return QVariantMap{};
    };
    int block = 0;
    for (int row = 0; row < editor.count(); ++row) {
        if (editor.data(editor.index(row), RigEditor::KindRole).toString() ==
            QLatin1String("amp")) {
            block = editor.data(editor.index(row), RigEditor::EffectIdRole).toInt();
        }
    }
    REQUIRE(block > 0);

    Stage stage;
    QPointF from;
    QPointF by;
    SECTION("a dial, or a slider") {
        const bool slider = GENERATE(false, true);
        CAPTURE(slider);
        editor.setOpenId(block);
        stage.show("RigControl",
                   {{QStringLiteral("editor"), QVariant::fromValue(&editor)},
                    {QStringLiteral("block"), block},
                    {QStringLiteral("control"), own(block)},
                    {QStringLiteral("slider"), slider},
                    {QStringLiteral("accent"), QColor(Qt::green)},
                    {QStringLiteral("width"), 200.0},
                    {QStringLiteral("height"), 100.0}},
                   200, 100);
        from = middleOf(stage.root);
        by = slider ? QPointF(40, 0) : QPointF(0, -40);
    }
    SECTION("a card of the strip") {
        stage.show("RigStrip",
                   {{QStringLiteral("editor"), QVariant::fromValue(&editor)},
                    {QStringLiteral("width"), 1400.0},
                    {QStringLiteral("height"), 160.0}},
                   1400, 160);
        QQuickItem* card = nullptr;
        REQUIRE(settle([&] {
            card = shownItem(stage.root, QStringLiteral("rigQuickFace"));
            return card != nullptr && card->width() > 20;
        }));
        from = middleOf(card);
        by = QPointF(500, 0);
    }

    // The gesture is one that edits, let go over the same song.
    const auto drag = [&](const auto& meanwhile) {
        stage.time += 2000; // no double click of two presses
        stage.mouse(QEvent::MouseButtonPress, from);
        stage.mouse(QEvent::MouseMove, from + by / 4);
        stage.mouse(QEvent::MouseMove, from + by / 2);
        stage.mouse(QEvent::MouseMove, from + by);
        meanwhile();
        stage.mouse(QEvent::MouseMove, from + by * 1.1);
        stage.mouse(QEvent::MouseButtonRelease, from + by * 1.1);
    };
    drag([] {});
    CHECK(blocksOf(first) != loaded);
    first.score.undo();
    REQUIRE(blocksOf(first) == loaded);

    drag([&] { stage.key(Qt::Key_Escape); });
    CHECK(blocksOf(first) == loaded);
    CHECK(first.score.canRedo());

    drag([&] { editor.setDocument(&second.score); });
    CHECK(blocksOf(first) == loaded);
    CHECK(blocksOf(second) == loaded);
    CHECK_FALSE(first.score.rigPreview().value.has_value());
    CHECK_FALSE(second.score.rigPreview().value.has_value());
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

TEST_CASE("held controls: an effect's handle stays where it is pressed and follows the arrows",
          "[app][effects]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("compressor")));
    chain.setOpenId(chain.currentId());

    Stage stage;
    stage.show("EffectView",
               {{QStringLiteral("editor"), QVariant::fromValue(&chain)},
                {QStringLiteral("width"), 900.0},
                {QStringLiteral("height"), 520.0}},
               900, 520);
    QQuickItem* handle = nullptr;
    REQUIRE(settle([&] {
        handle = shownItem(stage.root, QStringLiteral("compressorThreshold"));
        return handle != nullptr && handle->isVisible() && handle->width() > 0;
    }));
    const auto shown = [handle] {
        return handle->property("valueText").toString();
    };
    const QString added = shown();

    // Pressed off its middle: it does not jump to the pointer.
    const QPointF off = middleOf(handle) + QPointF(5, 0);
    stage.mouse(QEvent::MouseButtonPress, off);
    stage.mouse(QEvent::MouseMove, off + QPointF(0, 3));
    CHECK(shown() == added);
    stage.mouse(QEvent::MouseButtonRelease, off + QPointF(0, 3));

    for (const auto& [there, back] :
         {std::pair{Qt::Key_Left, Qt::Key_Right}, std::pair{Qt::Key_Down, Qt::Key_Up}}) {
        CAPTURE(there);
        stage.key(there);
        CHECK(shown() != added);
        stage.key(back);
        CHECK(shown() == added);
    }
}

TEST_CASE("held controls: the arrows on a multiband crossover light its knob", "[app][effects]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    EffectChainEditor chain;
    chain.setDocument(&score);
    REQUIRE(chain.add(QStringLiteral("multiband")));
    chain.setOpenId(chain.currentId());

    Stage stage;
    stage.show("EffectView",
               {{QStringLiteral("editor"), QVariant::fromValue(&chain)},
                {QStringLiteral("width"), 900.0},
                {QStringLiteral("height"), 520.0}},
               900, 520);
    QQuickItem* handle = nullptr;
    REQUIRE(settle([&] {
        handle = shownItem(stage.root, QStringLiteral("multibandLowCrossover"));
        return handle != nullptr && handle->isVisible() && handle->width() > 0;
    }));
    // The view, which tells the knobs which parameter is being changed.
    QQuickItem* view = handle;
    while (view != nullptr && !view->property("touchedPlace").isValid()) {
        view = view->parentItem();
    }
    REQUIRE(view != nullptr);
    const auto touched = [view] {
        return view->property("touchedPlace").toInt();
    };
    REQUIRE(touched() == -1);

    handle->forceActiveFocus();
    stage.key(Qt::Key_Right);
    CHECK(touched() == handle->property("place").toInt());
    CHECK(settle([&] { return touched() == -1; }));
}

TEST_CASE("held controls: Escape gives a track row's pan back", "[app][mix]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    MeterHub hub;
    score.setTrackMix(0, 0.5, 0.25, false, false);
    const auto edited = score.song()->track(0).mix();

    Stage stage;
    stage.show("SightPane",
               {{QStringLiteral("document"), QVariant::fromValue(&score)},
                {QStringLiteral("meters"), QVariant::fromValue(&hub)},
                {QStringLiteral("width"), 320.0},
                {QStringLiteral("height"), 900.0}},
               320, 900);
    QQuickItem* pan = nullptr;
    REQUIRE(settle([&] {
        pan = shownItem(stage.root, QStringLiteral("sightPan"));
        return pan != nullptr && pan->width() > 10 && pan->height() > 0;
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

TEST_CASE("held controls: an undo lets go of the tempo point held, and takes no other",
          "[app][tempo]") {
    SongToEdit song("new");
    ScoreDocument& score = song.score;
    TempoMapModel map;
    map.setDocument(&score);
    map.setActive(true);
    REQUIRE(map.measureCount() > 3);
    map.addPointAt(3, 180.0);
    map.addPointAt(1, 100.0); // the step undone under the hand
    REQUIRE(song.laidOut());
    REQUIRE(map.count() == 3);

    AudioController audio;
    Stage stage;
    stage.show("TempoPlot",
               {{QStringLiteral("map"), QVariant::fromValue(&map)},
                {QStringLiteral("playback"), QVariant::fromValue(&audio)},
                {QStringLiteral("width"), 600.0}},
               640, 320);
    auto* graph =
        qobject_cast<TempoMapGraph*>(shownItem(stage.root, QStringLiteral("tempoMapGraph")));
    REQUIRE(graph != nullptr);
    std::optional<QPointF> point;
    REQUIRE(settle([&] {
        for (int x = 0; x < graph->width() && !point; x += 4) {
            for (int y = 0; y < graph->height() && !point; y += 4) {
                if (graph->pointIndexAt(x, y) == 1) {
                    point = graph->mapToScene(QPointF(x, y));
                }
            }
        }
        return point.has_value();
    }));

    stage.mouse(QEvent::MouseButtonPress, *point);
    score.undo();
    REQUIRE(song.laidOut());
    REQUIRE(map.count() == 2);
    const ghostnote::core::Song undone = *score.song();
    stage.mouse(QEvent::MouseMove, *point + QPointF(20, 20));
    stage.mouse(QEvent::MouseMove, *point + QPointF(40, 30));
    stage.mouse(QEvent::MouseButtonRelease, *point + QPointF(40, 30));
    REQUIRE(song.laidOut());
    CHECK(*score.song() == undone);
    CHECK(score.canRedo());
}
