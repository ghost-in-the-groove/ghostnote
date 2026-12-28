// SPDX-License-Identifier: AGPL-3.0-or-later
// The side panel of symbols as the window shows it: its three views, what it
// says of the caret's note, the search, the forms, the curve and its widths.
#include "accessible_controls.hpp"
#include "key_map.hpp"
#include "songs_to_edit.hpp"
#include "symbol_panel.hpp"
#include "window.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQuickItem>
#include <QQuickWindow>
#include <QVariant>
#include <QtQml/qqml.h>
#include <catch2/catch_test_macros.hpp>
#include <catch2/generators/catch_generators.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <string>
#include <string_view>

using namespace ghostnote::app;
using ghostnote::app::testing::findItem;
using ghostnote::app::testing::SongToEdit;

// What Qt's own tests type with (QTest::keyClick), exported by Qt GUI.
Q_GUI_EXPORT void qt_handleKeyEvent(QWindow* window, QEvent::Type type, int key,
                                    Qt::KeyboardModifiers modifiers, const QString& text,
                                    bool autorepeat, ushort count);
Q_GUI_EXPORT bool qt_sendShortcutOverrideEvent(QObject* o, ulong timestamp, int k,
                                               Qt::KeyboardModifiers mods, const QString& text,
                                               bool autorep, ushort count);

namespace {

constexpr int kFaded = 500; // ms, by when a popup that closes is gone

QStringList problems;

void listen(QtMsgType type, const QMessageLogContext&, const QString& text) {
    // The machine the tests run on may have no fonts of Qt's own, and Qt speaks of
    // its own timer when an animation ends off the screen.
    if (type != QtDebugMsg && type != QtInfoMsg &&
        !text.startsWith(QStringLiteral("QFontDatabase:")) &&
        !text.startsWith(QStringLiteral("Populating font family aliases took")) &&
        !text.startsWith(QStringLiteral("QUnifiedTimer::stopAnimationDriver"))) {
        problems.append(text);
    }
}

struct Palette {
    SongToEdit song{"new"};
    QQmlEngine engine;
    QQuickWindow window;
    std::unique_ptr<QQuickItem> host;
    QQuickItem* palette = nullptr;
    SymbolPanel* panel = nullptr;
    QtMessageHandler before;
    bool pressed = false; // the button
    quint64 now = 1000;   // ms, of the last event

    explicit Palette(int width = 332, int height = 860) {
        problems.clear();
        before = qInstallMessageHandler(listen);
        qputenv("QT_QUICK_CONTROLS_STYLE", "Material"); // the app's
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
        now += static_cast<quint64>(ms);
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
    // Whether it goes: a busy machine takes longer over that than settle() waits.
    [[nodiscard]] bool goes(const char* name) {
        for (int tries = 0; has(name) && tries < 40; ++tries) {
            settle();
        }
        return !has(name);
    }
    void click(const char* name) {
        REQUIRE(QMetaObject::invokeMethod(at(name), "clicked"));
        settle();
    }
    void mouse(QEvent::Type type, QPointF where) {
        pressed = type != QEvent::MouseButtonRelease && (pressed || type != QEvent::MouseMove);
        QMouseEvent event(type, where, window.mapToGlobal(where),
                          type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton,
                          pressed ? Qt::LeftButton : Qt::NoButton, Qt::NoModifier);
        event.setTimestamp(now += 20);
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
    // Escape as a person types it, the window's shortcuts first: what gives a
    // drag up is one of them.
    void escape() {
        window.requestActivate();
        settle();
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        if (!qt_sendShortcutOverrideEvent(&window, 0, Qt::Key_Escape, Qt::NoModifier, {}, false,
                                          1)) {
            qt_handleKeyEvent(&window, QEvent::KeyPress, Qt::Key_Escape, Qt::NoModifier, {}, false,
                              1);
        }
        qt_handleKeyEvent(&window, QEvent::KeyRelease, Qt::Key_Escape, Qt::NoModifier, {}, false,
                          1);
        settle();
    }
    // The points of the bend: "at:cents at:cents".
    [[nodiscard]] std::string curve() const {
        QStringList points;
        for (const QVariant& point : panel->curve(QStringLiteral("bend"))) {
            const QVariantMap at = point.toMap();
            points.append(at[QStringLiteral("at")].toString() + u':' +
                          at[QStringLiteral("cents")].toString());
        }
        return points.join(u' ').toStdString();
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

TEST_CASE("symbol palette: the symbol the pointer rests on is told, straight from another too") {
    Palette test;
    const auto over = [&](const char* name) {
        QQuickItem* card = test.at(name);
        test.mouse(QEvent::MouseMove, card->mapToScene({card->width() / 2, card->height() / 2}));
        test.settle();
        return test.at("symbolInfo")->property("symbol").value<PanelSymbolState*>();
    };
    CHECK(over("symbol-bend") == test.panel->symbol(QStringLiteral("bend")));
    CHECK(over("symbol-vibrato") == test.panel->symbol(QStringLiteral("vibrato")));
    CHECK(over("symbol-bend") == test.panel->symbol(QStringLiteral("bend")));
    test.quiet();
}

TEST_CASE("symbol palette: a symbol says its key, the one of a command that does the same too") {
    Palette test;
    const auto rest = [&](const char* name) {
        QQuickItem* cell = test.at(name);
        test.mouse(QEvent::MouseMove, cell->mapToScene({cell->width() / 2, cell->height() / 2}));
        test.settle();
        return cell;
    };
    const auto over = [&](const char* name) {
        QQuickItem* cell = rest(name);
        QQuickItem* tip = test.at("symbolTip");
        // The tip follows the cell once restTimer fires: later on a busy machine.
        for (int tries = 0; tries < 40 && tip->property("over").value<QQuickItem*>() != cell;
             ++tries) {
            test.settle();
        }
        return tip->property("key").toString();
    };
    test.panel->setView(QStringLiteral("all"));
    test.settle();
    CHECK(over("all-chord-on") == KeyMap().labels()[QStringLiteral("edit.chord")].toString());
    CHECK_FALSE(over("all-chord-on").isEmpty());
    CHECK(over("all-vibrato-slight") == QStringLiteral("V"));
    // Its key puts on the usual form, not this one.
    CHECK(over("all-vibrato-wide").isEmpty());
    // Its longest row is one line at the panel's own width.
    CHECK(test.at("all-whammy-vibrato")->mapToScene({}).y() ==
          test.at("all-bend-bend")->mapToScene({}).y());
    // What is no symbol says what it does, and its key.
    CHECK(over("allUp") == KeyMap().label(QStringLiteral("Alt+Up")));
    CHECK(test.has("symbolTip"));
    CHECK(over("all-jump").isEmpty());
    CHECK(test.has("symbolTip"));
    // A card has its name, and its key when it is one letter: only a longer one
    // is said there.
    test.panel->setView(QStringLiteral("cards"));
    test.settle();
    rest("symbol-vibrato");
    const bool gone = test.goes("symbolTip");
    INFO(test.at("symbolTip")->property("said").toStringList().join(u' ').toStdString());
    CHECK(gone);
    QQuickItem* list = test.at("symbolList");
    // Twice: what is told of the symbol under the list takes room from it.
    for (int i = 0; i < 2; ++i) {
        list->setProperty("contentY", list->property("contentHeight").toDouble() - list->height());
        test.settle();
        over("symbol-system-break");
    }
    CHECK(over("symbol-system-break") ==
          KeyMap().labels()[QStringLiteral("layout.systemBreak")].toString());
    CHECK(test.has("symbolTip"));
    list->setProperty("contentY", 0);
    test.settle();
    CHECK(test.goes("symbolTip"));
    test.quiet();
}

TEST_CASE("symbol palette: closed down to a strip, the name shows beside its symbol") {
    Palette test(48);
    for (const char* name : {"strip-palm-mute", "strip-let-ring"}) {
        INFO(name);
        const QQuickItem* sign = test.at(name);
        const QPointF middle = sign->mapToScene({sign->width() / 2, sign->height() / 2});
        test.mouse(QEvent::MouseMove, middle);
        const QQuickItem* tip = test.at("symbolTip");
        const auto beside = [&] {
            return std::abs(tip->mapToScene({0, tip->height() / 2}).y() - middle.y()) < 1.0;
        };
        // It leaves the symbol before once the pointer rests: later on a busy machine.
        for (int i = 0; i < 40 && !(tip->isVisible() && beside()); ++i) {
            test.settle();
        }
        REQUIRE(tip->isVisible());
        CHECK(tip->mapToScene({}).x() > sign->mapToScene({sign->width(), 0}).x());
        CHECK(beside());
    }
    test.quiet();
}

TEST_CASE("symbol palette: the curve under the forms opened comes into sight") {
    Palette test(332, 780);
    test.click("forms-bend");
    test.click("form-bend-bend");
    QQuickItem* graph = test.at("curveGraph");
    CHECK(graph->mapToScene({0, graph->height()}).y() <= test.at("symbolInfo")->mapToScene({}).y());
    CHECK(graph->mapToScene({}).y() >= test.at("symbolList")->mapToScene({}).y());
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

    const std::string curve = test.curve();
    REQUIRE(curve == "0:0 33:200 66:200 100:0");
    QQuickItem* point = test.at("curvePoint-1");
    QQuickItem* graph = test.at("curveGraph");
    const QPointF from = point->mapToScene({point->width() / 2, point->height() / 2});
    test.mouse(QEvent::MouseButtonPress, from);
    test.mouse(QEvent::MouseMove, from + QPointF(8, 10));
    test.mouse(QEvent::MouseMove, from + QPointF(24, 34));
    // Nothing is written until it is let go: one undo step.
    CHECK(test.curve() == curve);
    test.mouse(QEvent::MouseButtonRelease, from + QPointF(24, 34));
    test.settle();
    CHECK(test.curve() != curve);
    test.song.score.undo();
    test.settle();
    CHECK(test.curve() == curve);

    // A click in the empty part adds one; Delete takes it out.
    test.mouse(QEvent::MouseButtonPress, graph->mapToScene({graph->width() * 0.72, 14}));
    test.mouse(QEvent::MouseButtonRelease, graph->mapToScene({graph->width() * 0.72, 14}));
    test.settle();
    CHECK(std::ranges::count(test.curve(), ':') == 5);
    test.key(Qt::Key_Delete);
    CHECK(test.curve() == curve);

    // So does a double click on one.
    test.settle(kFaded);
    point = test.at("curvePoint-1");
    const QPointF on = point->mapToScene({point->width() / 2, point->height() / 2});
    test.mouse(QEvent::MouseButtonPress, on);
    test.mouse(QEvent::MouseButtonRelease, on);
    test.mouse(QEvent::MouseButtonPress, on); // as the window system sends one
    test.mouse(QEvent::MouseButtonDblClick, on);
    test.mouse(QEvent::MouseButtonRelease, on);
    test.settle();
    CHECK(test.curve() == "0:0 66:200 100:0");

    // By the keyboard: Enter adds one where the line is longest, the arrows
    // move it.
    graph->forceActiveFocus(Qt::TabFocusReason);
    test.key(Qt::Key_Return);
    CHECK(test.curve() == "0:0 33:100 66:200 100:0");
    test.key(Qt::Key_Up);
    CHECK(test.curve() == "0:0 33:150 66:200 100:0");
    test.song.score.undo();
    test.song.score.undo();
    test.song.score.undo();
    test.settle();
    CHECK(test.curve() == curve);
    test.quiet();
}

TEST_CASE("symbol palette: the curve and what is dimmed follow the note") {
    Palette test(332, 1400);
    test.click("symbol-bend");
    test.click("forms-bend");
    CHECK_FALSE(test.has("curvePoint-3"));
    test.click("form-bend-release");
    CHECK(test.has("curvePoint-3")); // up, held, and down
    test.click("form-bend-bend");
    CHECK_FALSE(test.has("curvePoint-3"));

    // Past the last beat there is no note to bend; back on it there is.
    test.panel->setView(QStringLiteral("all"));
    test.settle();
    const QQuickItem* bend = test.at("all-bend-release");
    CHECK(bend->opacity() == 1.0);
    test.song.score.moveCaret(ghostnote::app::ScoreDocument::CaretMove::NextBeat);
    test.settle();
    REQUIRE_FALSE(test.panel->refusal(QStringLiteral("bend"), QStringLiteral("release")).isEmpty());
    CHECK(bend->opacity() < 1.0);
    test.song.score.moveCaret(ghostnote::app::ScoreDocument::CaretMove::PreviousBeat);
    test.settle();
    CHECK(bend->opacity() == 1.0);
    test.quiet();
}

TEST_CASE("symbol palette: a card stays under the pointer when the note's line grows") {
    Palette test;
    const QQuickItem* card = test.at("symbol-bend");
    const QQuickItem* line = test.at("symbolNote");
    const double before = line->height();
    const QPointF first = card->mapToScene({});
    REQUIRE(first.y() + card->height() < test.at("symbolInfo")->mapToScene({}).y());
    test.mouse(QEvent::MouseMove, first + QPointF(10, 10));
    test.settle();
    // Each puts its name on the line, until it takes another row.
    const std::array names{QStringLiteral("palm-mute"), QStringLiteral("vibrato"),
                           QStringLiteral("let-ring"), QStringLiteral("staccato")};
    for (const QString& name : names) {
        test.panel->apply(name, test.panel->symbol(name)->shown());
        test.settle();
    }
    CHECK(line->height() > before);
    CHECK(std::abs(card->mapToScene({}).y() - first.y()) < 1.0);
    for (const QString& name : names) {
        test.panel->remove(name);
        test.settle();
    }
    CHECK(line->height() == before);
    CHECK(std::abs(card->mapToScene({}).y() - first.y()) < 1.0);
    test.quiet();
}

TEST_CASE("symbol palette: the forms open beside a sign, and a press elsewhere closes them") {
    Palette test;
    test.panel->setView(QStringLiteral("all"));
    test.settle();
    test.click("all-bend-bend");
    CHECK(test.has("removeSymbol"));
    // Under a drag Escape is the drag's: the box stays, and the curve too.
    test.settle(kFaded);
    const std::string drawn = test.curve();
    QQuickItem* point = test.at("curvePoint-1");
    const QPointF from = point->mapToScene({point->width() / 2, point->height() / 2});
    test.mouse(QEvent::MouseButtonPress, from);
    test.mouse(QEvent::MouseMove, from + QPointF(24, 34));
    test.escape();
    test.mouse(QEvent::MouseButtonRelease, from + QPointF(24, 34));
    test.settle();
    CHECK(test.has("removeSymbol"));
    CHECK(test.curve() == drawn);
    test.key(Qt::Key_Escape);
    test.settle(kFaded);
    CHECK_FALSE(test.has("removeSymbol"));
    test.click("all-bend-release");
    CHECK(test.has("removeSymbol"));
    test.mouse(QEvent::MouseButtonPress, {680, 840});
    test.mouse(QEvent::MouseButtonRelease, {680, 840});
    test.settle(kFaded);
    CHECK_FALSE(test.has("removeSymbol"));
    CHECK(test.panel->symbol(QStringLiteral("bend"))->form() == QStringLiteral("release"));
    test.quiet();
}

TEST_CASE("symbol palette: a chord's strum is dragged to last and to end on the beat") {
    Palette test(332, 1400);
    test.click("forms-strum");
    CHECK(test.has("spreadRefusal")); // one note alone
    test.song.score.moveCaret(ScoreDocument::CaretMove::StringDown);
    test.song.score.typeDigit(7);
    test.settle();
    CHECK_FALSE(test.has("spreadRefusal"));
    REQUIRE(test.has("form-arpeggio-down"));
    test.click("form-arpeggio-up");
    CHECK(test.panel->symbol(QStringLiteral("arpeggio"))->form() == QStringLiteral("up"));
    CHECK_FALSE(test.at("spreadSays")->property("text").toString().isEmpty());

    const auto spread = [&] {
        return test.panel->spread(QStringLiteral("strum"));
    };
    test.click("spreadFigure-120");
    CHECK(spread().value(QStringLiteral("ticks")).toInt() == 120);
    test.click("spreadFrom-100");
    CHECK(spread().value(QStringLiteral("before")).toInt() == 100);
    CHECK(test.panel->symbol(QStringLiteral("arpeggio"))->form() == QStringLiteral("up"));

    // Dragged by its middle back onto the beat: written when it is let go.
    QQuickItem* graph = test.at("spreadGraph");
    const double unit = graph->width() / 300;
    const double tick = 134.0 / spread().value(QStringLiteral("most")).toDouble();
    const QPointF from = graph->mapToScene({(150 - 60 * tick) * unit, 22 * unit});
    REQUIRE(from.y() > test.at("symbolList")->mapToScene({}).y());
    REQUIRE(from.y() < test.at("symbolInfo")->mapToScene({}).y());
    // Escape gives a drag up: nothing is written when it is let go.
    test.mouse(QEvent::MouseButtonPress, from);
    test.mouse(QEvent::MouseMove, from + QPointF(120 * tick * unit, 0));
    test.escape();
    test.mouse(QEvent::MouseButtonRelease, from + QPointF(120 * tick * unit, 0));
    test.settle();
    CHECK(spread().value(QStringLiteral("before")).toInt() == 100);
    test.mouse(QEvent::MouseButtonPress, from);
    test.mouse(QEvent::MouseMove, from + QPointF(20 * unit, 0));
    test.mouse(QEvent::MouseMove, from + QPointF(120 * tick * unit, 0));
    CHECK(spread().value(QStringLiteral("before")).toInt() == 100);
    test.mouse(QEvent::MouseButtonRelease, from + QPointF(120 * tick * unit, 0));
    test.settle();
    CHECK(spread().value(QStringLiteral("before")).toInt() == 0);
    CHECK(spread().value(QStringLiteral("ticks")).toInt() == 120);
    test.key(Qt::Key_Left);
    CHECK(spread().value(QStringLiteral("ticks")).toInt() == 60);
    test.song.score.undo();
    test.settle();
    CHECK(spread().value(QStringLiteral("ticks")).toInt() == 120);
    test.quiet();
}

TEST_CASE("symbol palette: what is typed is found, and Enter puts the first on") {
    Palette test;
    REQUIRE(QMetaObject::invokeMethod(test.palette, "find"));
    test.settle();
    auto* field = test.at("findSymbol");
    CHECK(field->hasActiveFocus());
    field->setProperty("text", QStringLiteral("vibrat"));
    test.settle();
    const QQuickItem* first = test.at("found-0");
    field->setProperty("text", QStringLiteral("vibrato"));
    test.settle();
    CHECK(test.at("found-0") == first); // the rows still found are not made again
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
    const int width = GENERATE(48, 236, 332, 524);
    const char* view = GENERATE("cards", "list", "all");
    if (width == 48 && std::string_view(view) != "cards") {
        return;
    }
    Palette test(width);
    test.panel->setView(QString::fromUtf8(view));
    // The groups out of sight take a new width once it rests, one after another.
    const std::function<bool(QQuickItem*)> settled = [&](QQuickItem* item) {
        const QList<QQuickItem*> children = item->childItems();
        const auto follows = [item](const char* held) {
            const QVariant made = item->property(held);
            return !made.isValid() || made.toReal() == item->width();
        };
        return follows("laidWidth") && follows("drawnFor") &&
               std::ranges::all_of(children, settled);
    };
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
    for (const char* preset : {"electric-guitar", "drum-kit", "piano"}) {
        INFO(width << " " << view << " " << preset);
        test.song.score.newSong(QString::fromUtf8(preset));
        test.settle();
        for (int tries = 0; tries < 200 && !settled(test.palette); ++tries) {
            test.settle(20);
        }
        test.settle(); // and they are placed with the next frame
        AccessibleControls controls;
        controls.walk(test.window.contentItem());
        INFO(controls.problems().join(QStringLiteral("\n")).toStdString());
        CHECK(controls.problems().isEmpty());
        CHECK(test.palette->property("strip").toBool() == (width == 48));
        walk(test.palette);
    }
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
