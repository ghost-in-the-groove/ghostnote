// SPDX-License-Identifier: AGPL-3.0-or-later
// The side panel of symbols as the window shows it: its three views, what it
// says of the caret's note, the search, the forms, the curve and its widths.
#include "accessible_controls.hpp"
#include "songs_to_edit.hpp"
#include "symbol_panel.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QtQml/qqml.h>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <functional>
#include <memory>
#include <string_view>

using namespace ghostnote::app;
using ghostnote::app::testing::SongToEdit;

namespace {

QStringList problems;

void listen(QtMsgType type, const QMessageLogContext&, const QString& text) {
    if (type != QtDebugMsg && type != QtInfoMsg) {
        problems.append(text);
    }
}

QQuickItem* findItem(QQuickItem* root, const QString& name) {
    if (root == nullptr || root->objectName() == name) {
        return root;
    }
    for (QQuickItem* child : root->childItems()) {
        if (QQuickItem* found = findItem(child, name)) {
            return found;
        }
    }
    return nullptr;
}

struct Palette {
    SongToEdit song{"new"};
    QQmlEngine engine;
    QQuickWindow window;
    std::unique_ptr<QQuickItem> host;
    QQuickItem* palette = nullptr;
    SymbolPanel* panel = nullptr;
    QtMessageHandler before;

    explicit Palette(int width = 332, int height = 860) {
        problems.clear();
        before = qInstallMessageHandler(listen);
        song.score.typeDigit(5);
        REQUIRE(song.laidOut());
        window.resize(700, height);
        window.show();
        QQmlComponent component(&engine);
        component.setData(R"(
import QtQuick
import Ghostnote.App
Item {
    id: root
    required property ScoreDocument document
    required property CaretEditor editor
    property int measures: 0
    property int texts: 0
    property int lyrics: 0
    width: 700
    height: 860
    EffectsPalette {
        objectName: "palette"
        width: 332
        height: parent.height
        document: root.document
        editor: root.editor
        onMeasureRequested: ++root.measures
        onTextRequested: ++root.texts
        onLyricsRequested: ++root.lyrics
    }
}
)",
                          QUrl());
        INFO(component.errorString().toStdString());
        REQUIRE(component.isReady());
        host.reset(qobject_cast<QQuickItem*>(component.createWithInitialProperties(
            {{QStringLiteral("document"), QVariant::fromValue(&song.score)},
             {QStringLiteral("editor"), QVariant::fromValue(&song.editor)}})));
        REQUIRE(host);
        host->setParentItem(window.contentItem());
        host->setHeight(height);
        palette = findItem(host.get(), QStringLiteral("palette"));
        REQUIRE(palette != nullptr);
        palette->setWidth(width);
        panel = palette->findChild<SymbolPanel*>();
        REQUIRE(panel != nullptr);
        settle();
    }
    ~Palette() {
        host.reset();
        qInstallMessageHandler(before);
    }
    Palette(const Palette&) = delete;
    Palette& operator=(const Palette&) = delete;

    void settle(int ms = 120) {
        QElapsedTimer clock;
        clock.start();
        while (clock.elapsed() < ms) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 10);
        }
        REQUIRE(song.laidOut());
    }
    QQuickItem* at(const char* name) {
        QQuickItem* item = findItem(window.contentItem(), QString::fromUtf8(name));
        INFO(name);
        REQUIRE(item != nullptr);
        return item;
    }
    [[nodiscard]] bool has(const char* name) const {
        QQuickItem* item = findItem(window.contentItem(), QString::fromUtf8(name));
        return item != nullptr && item->isVisible();
    }
    void click(const char* name) {
        REQUIRE(QMetaObject::invokeMethod(at(name), "clicked"));
        settle();
    }
    void mouse(QEvent::Type type, QPointF where) {
        QMouseEvent event(type, where, window.mapToGlobal(where), Qt::LeftButton,
                          type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton,
                          Qt::NoModifier);
        QCoreApplication::sendEvent(&window, &event);
        QCoreApplication::processEvents();
    }
    void key(int key, const QString& text = {}) {
        QKeyEvent press(QEvent::KeyPress, key, Qt::NoModifier, text);
        QKeyEvent release(QEvent::KeyRelease, key, Qt::NoModifier, text);
        QCoreApplication::sendEvent(&window, &press);
        QCoreApplication::sendEvent(&window, &release);
        settle();
    }
    void quiet() const {
        INFO(problems.join(QStringLiteral("\n")).toStdString());
        CHECK(problems.isEmpty());
    }
};

} // namespace

TEST_CASE("symbol palette: a card puts its symbol on, the note's line says so and takes it off") {
    Palette test;
    CHECK_FALSE(test.has("chip-palm-mute"));
    test.click("symbol-palm-mute");
    CHECK(test.panel->symbol(QStringLiteral("palm-mute"))->form().size() > 0);
    CHECK(test.has("chip-palm-mute"));
    test.click("chipOff-palm-mute");
    CHECK_FALSE(test.has("chip-palm-mute"));
    // Its card tells what it does, whatever the note has.
    CHECK(test.at("symbolInfo")->property("symbol").value<PanelSymbolState*>() ==
          test.panel->symbol(QStringLiteral("palm-mute")));
    test.click("raisePitchTile");
    CHECK(test.panel->fret() == 6);
    test.quiet();
}

TEST_CASE("symbol palette: the forms unfold under the card and the curve is dragged") {
    Palette test(332, 1400);
    test.click("symbol-bend");
    CHECK(test.panel->symbol(QStringLiteral("bend"))->form() == QStringLiteral("bend"));
    test.click("forms-bend");
    test.click("form-bend-release");
    CHECK(test.panel->symbol(QStringLiteral("bend"))->form() == QStringLiteral("release"));
    CHECK_FALSE(test.at("curveSays")->property("text").toString().isEmpty());

    const QVariantList curve = test.panel->curve(QStringLiteral("bend"));
    REQUIRE(curve.size() > 2);
    QQuickItem* point = test.at("curvePoint-1");
    QQuickItem* graph = test.at("curveGraph");
    const QPointF from = point->mapToScene({point->width() / 2, point->height() / 2});
    test.mouse(QEvent::MouseButtonPress, from);
    test.mouse(QEvent::MouseMove, from + QPointF(8, 10));
    test.mouse(QEvent::MouseMove, from + QPointF(24, 34));
    // Nothing is written until it is let go: one undo step.
    CHECK(test.panel->curve(QStringLiteral("bend")) == curve);
    test.mouse(QEvent::MouseButtonRelease, from + QPointF(24, 34));
    test.settle();
    CHECK(test.panel->curve(QStringLiteral("bend")) != curve);
    test.song.score.undo();
    test.settle();
    CHECK(test.panel->curve(QStringLiteral("bend")) == curve);
    CHECK(test.at("curveGraph")->parentItem()->property("written").toList() == curve);

    // A click in the empty part adds one; Delete takes it out.
    const auto count = curve.size();
    test.mouse(QEvent::MouseButtonPress, graph->mapToScene({graph->width() * 0.72, 14}));
    test.mouse(QEvent::MouseButtonRelease, graph->mapToScene({graph->width() * 0.72, 14}));
    test.settle();
    CHECK(test.panel->curve(QStringLiteral("bend")).size() == count + 1);
    CHECK(test.panel->symbol(QStringLiteral("bend"))->form() == QStringLiteral("custom"));
    test.key(Qt::Key_Delete);
    CHECK(test.panel->curve(QStringLiteral("bend")).size() == count);
    test.quiet();
}

TEST_CASE("symbol palette: the forms open beside a sign, and a press elsewhere closes them") {
    Palette test;
    test.panel->setView(QStringLiteral("all"));
    test.settle();
    test.click("all-bend-bend");
    CHECK(test.has("removeSymbol"));
    test.key(Qt::Key_Escape);
    CHECK_FALSE(test.has("removeSymbol"));
    test.click("all-bend-release");
    CHECK(test.has("removeSymbol"));
    test.mouse(QEvent::MouseButtonPress, {680, 840});
    test.mouse(QEvent::MouseButtonRelease, {680, 840});
    test.settle();
    CHECK_FALSE(test.has("removeSymbol"));
    CHECK(test.panel->symbol(QStringLiteral("bend"))->form() == QStringLiteral("release"));
    test.quiet();
}

TEST_CASE("symbol palette: what is typed is found, and Enter puts the first on") {
    Palette test;
    REQUIRE(QMetaObject::invokeMethod(test.palette, "find"));
    test.settle();
    auto* field = test.at("findSymbol");
    CHECK(field->hasActiveFocus());
    field->setProperty("text", QStringLiteral("vibrato"));
    test.settle();
    CHECK(test.has("found-0"));
    CHECK_FALSE(test.has("symbol-palm-mute"));
    test.key(Qt::Key_Return);
    CHECK_FALSE(test.panel->symbol(QStringLiteral("vibrato"))->form().isEmpty());
    test.key(Qt::Key_Escape);
    CHECK(field->property("text").toString().isEmpty());
    CHECK(test.has("symbol-palm-mute"));
    field->setProperty("text", QStringLiteral("xyzzy"));
    test.settle();
    CHECK(test.has("nothingFound"));
    test.quiet();
}

TEST_CASE("symbol palette: every view, width and instrument fits and is accessible") {
    const int width = GENERATE(48, 236, 332, 428, 524);
    const char* view = GENERATE("cards", "list", "all");
    const char* preset = GENERATE("electric-guitar", "drum-kit", "piano");
    if (width == 48 && std::string_view(view) != "cards") {
        return;
    }
    INFO(width << " " << view << " " << preset);
    Palette test(width);
    if (std::string_view(preset) != "electric-guitar") {
        test.song.score.newSong(QString::fromUtf8(preset));
    }
    test.panel->setView(QString::fromUtf8(view));
    test.settle();
    AccessibleControls controls;
    controls.walk(test.window.contentItem());
    INFO(controls.problems().join(QStringLiteral("\n")).toStdString());
    CHECK(controls.problems().isEmpty());
    CHECK(test.palette->property("strip").toBool() == (width == 48));

    // Nothing a pointer reaches is cut by the panel's right edge.
    const std::function<void(QQuickItem*)> walk = [&](QQuickItem* item) {
        if (!item->isVisible()) {
            return;
        }
        if (item->activeFocusOnTab() && item->width() > 0) {
            const double right = item->mapToItem(test.palette, QPointF(item->width(), 0)).x();
            INFO(item->objectName().toStdString());
            CHECK(
                (right <= width + 0.5 || item->objectName().startsWith(QStringLiteral("group-"))));
        }
        for (QQuickItem* child : item->childItems()) {
            walk(child);
        }
    };
    walk(test.palette);
    test.quiet();
}

TEST_CASE("symbol palette: its width settles on its stops and closes down to a strip") {
    Palette test;
    const auto settled = [&](double wanted, double most, bool free) {
        int width = 0;
        REQUIRE(QMetaObject::invokeMethod(test.palette, "widthFor", Q_RETURN_ARG(int, width),
                                          Q_ARG(double, wanted), Q_ARG(double, most),
                                          Q_ARG(bool, free)));
        return width;
    };
    CHECK(settled(338, 900, true) == 332);
    CHECK(settled(345, 900, true) == 345);
    CHECK(settled(338, 900, false) == 338);
    CHECK(settled(140, 900, true) == 48);
    CHECK(settled(180, 900, true) == 236);
    CHECK(settled(700, 900, true) == 524);
    CHECK(settled(500, 400, true) == 400);
}
