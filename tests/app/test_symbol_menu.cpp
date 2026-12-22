// SPDX-License-Identifier: AGPL-3.0-or-later
// The menu of a guitar's symbol (ADR-0476): what a right click on a mark finds,
// what it changes on the note, and what in every symbol of its kind.
#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/song.hpp>
#include <ghostnote/notation/display_list.hpp>

#include "caret_editor.hpp"
#include "note_symbols.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include "window_state.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPointF>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlError>
#include <QQuickItem>
#include <QQuickWindow>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <optional>
#include <utility>

namespace {

using ghostnote::app::NoteSymbols;
using ghostnote::app::ScoreDocument;
using ghostnote::app::WindowState;
using ghostnote::app::testing::SongToEdit;
using ghostnote::core::BendForm;
using ghostnote::core::Caret;
using ghostnote::core::NoteEffect;
using ghostnote::notation::DisplayList;
using ghostnote::notation::Role;

template <typename Done>
bool settle(Done done) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < 5000) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

// Four notes on string 3 of the first measure, the caret on the first.
void writeNotes(ScoreDocument& score) {
    for (int beat = 0; beat < 4; ++beat) {
        score.caretToNote(0, 0, 0, 0, beat, 3);
        score.typeDigit(beat % 2 == 0 ? 5 : 7);
    }
    score.caretToNote(0, 0, 0, 0, 0, 3);
    REQUIRE(settle([&] { return !score.busy() && score.pageCount() > 0; }));
}

// A point on what page 0 draws with `role`.
std::optional<QPointF> inkOf(const ScoreDocument& score, Role role) {
    const auto page = score.page(0);
    REQUIRE(page);
    for (const auto& text : page->texts) {
        if (text.role == role) {
            return QPointF(text.origin.x, text.origin.y - 0.3);
        }
    }
    for (const auto& line : page->lines) {
        if (line.role == role) {
            return QPointF((line.from.x + line.to.x) / 2.0, (line.from.y + line.to.y) / 2.0);
        }
    }
    for (const auto& curve : page->curves) {
        if (curve.role == role) {
            return QPointF((curve.from.x + curve.to.x) / 2.0,
                           (curve.control1.y + curve.from.y) / 2.0);
        }
    }
    for (const auto& glyph : page->glyphs) {
        if (glyph.role == role) {
            return QPointF(glyph.origin.x + 0.2, glyph.origin.y);
        }
    }
    return std::nullopt;
}

QVariantMap form(const NoteSymbols& symbols, int group) {
    return symbols.forms().value(group).toMap();
}

QVariantMap choice(const NoteSymbols& symbols, int group, int index) {
    return form(symbols, group).value(QStringLiteral("choices")).toList().value(index).toMap();
}

bool isOn(const NoteSymbols& symbols, int group, int index) {
    return choice(symbols, group, index).value(QStringLiteral("on")).toBool();
}

} // namespace

TEST_CASE("Symbol menu: what it says of the note and changes on it", "[app][symbols]") {
    SongToEdit song("new");
    writeNotes(song.score);
    NoteSymbols symbols;
    symbols.setDocument(&song.score);
    CHECK(symbols.symbols().isEmpty());
    CHECK(symbols.symbol().isEmpty());
    CHECK(symbols.title().isEmpty());
    CHECK(symbols.forms().isEmpty());
    symbols.choose(0, 0); // nothing to change
    symbols.remove();

    song.editor.setVibrato(1);
    song.editor.setBend(static_cast<int>(BendForm::BendRelease), 200);
    CHECK(symbols.symbols() == QStringList{QStringLiteral("vibrato"), QStringLiteral("bend")});
    CHECK(symbols.symbol() == QStringLiteral("vibrato"));
    CHECK(symbols.title() == QStringLiteral("Vibrato"));
    CHECK(symbols.measure() == 1);
    CHECK(symbols.passage() == 0);
    CHECK(isOn(symbols, 0, 0));
    symbols.choose(0, 1);
    CHECK(song.editor.caretVibrato() == 2);
    CHECK(symbols.title() == QStringLiteral("Wide vibrato"));
    CHECK(isOn(symbols, 0, 1));

    // The amount of a bend, its shape kept.
    symbols.setSymbol(QStringLiteral("bend"));
    CHECK(symbols.symbol() == QStringLiteral("bend"));
    CHECK(choice(symbols, 0, 3).value(QStringLiteral("name")).toString() == QStringLiteral("1"));
    CHECK(isOn(symbols, 0, 3));
    symbols.choose(0, 0);
    CHECK(song.editor.caretBendCents() == 50);
    CHECK(song.editor.caretBendForm() == static_cast<int>(BendForm::BendRelease));
    symbols.remove();
    CHECK(song.editor.caretBendForm() == 0);
    CHECK(symbols.symbol() == QStringLiteral("vibrato")); // the one left
    song.score.undo();
    CHECK(song.editor.caretBendCents() == 50);
    CHECK(symbols.symbol() == QStringLiteral("bend"));

    // More than one accent may be on; one that is on goes off.
    song.score.caretToNote(0, 0, 0, 0, 1, 3);
    song.editor.toggleEffect(static_cast<int>(NoteEffect::Accent));
    CHECK(form(symbols, 0).value(QStringLiteral("many")).toBool());
    symbols.choose(0, 2);
    CHECK(isOn(symbols, 0, 0));
    CHECK(isOn(symbols, 0, 2));
    symbols.choose(0, 0);
    CHECK_FALSE(isOn(symbols, 0, 0));
    CHECK(isOn(symbols, 0, 2));

    // A hammer-on and a pull-off are told apart by the fret before.
    song.editor.toggleEffect(static_cast<int>(NoteEffect::Legato));
    symbols.setSymbol(QStringLiteral("legato"));
    CHECK(symbols.title() == QStringLiteral("Hammer-on"));
    song.score.caretToNote(0, 0, 0, 0, 2, 3);
    song.editor.toggleEffect(static_cast<int>(NoteEffect::Legato));
    CHECK(symbols.title() == QStringLiteral("Pull-off"));
    CHECK(symbols.forms().isEmpty());

    // A palm mute is one passage: it goes whole.
    for (int beat = 1; beat < 4; ++beat) {
        song.score.caretToNote(0, 0, 0, 0, beat, 3);
        song.editor.toggleEffect(static_cast<int>(NoteEffect::PalmMute));
    }
    symbols.setSymbol(QStringLiteral("palm-mute"));
    CHECK(symbols.passage() == 3);
    symbols.remove();
    CHECK(symbols.passage() == 0);
    song.score.caretToNote(0, 0, 0, 0, 1, 3);
    CHECK_FALSE(symbols.symbols().contains(QStringLiteral("palm-mute")));
}

TEST_CASE("Symbol menu: a click on a mark finds the note it is written for", "[app][symbols]") {
    SongToEdit song("new");
    writeNotes(song.score);
    song.score.caretToNote(0, 0, 0, 0, 2, 3);
    song.editor.setBend(static_cast<int>(BendForm::Bend), 200);
    song.score.caretToNote(0, 0, 0, 0, 0, 3);
    REQUIRE(song.laidOut());

    const std::optional<QPointF> bend = inkOf(song.score, Role::Bend);
    REQUIRE(bend);
    const QVariantMap found = song.score.pickGuitarSymbol(0, bend->x(), bend->y());
    CHECK(found.value(QStringLiteral("kind")).toString() == QStringLiteral("bend"));
    CHECK(found.value(QStringLiteral("rect")).toRectF().adjusted(-1, -1, 1, 1).contains(*bend));
    CHECK(song.score.session().caret() == Caret{.beat = 2, .string = 3});

    song.score.caretToNote(0, 0, 0, 0, 0, 3);
    CHECK(song.score.pickGuitarSymbol(0, 0.2, 0.2).isEmpty());
    CHECK(song.score.pickGuitarSymbol(7, bend->x(), bend->y()).isEmpty());
    CHECK(song.score.session().caret() == Caret{.string = 3}); // where it was
}

namespace {

struct ViewWithSettings {
    SongToEdit song{"new"};
    WindowState state;
    QQmlEngine engine;
    QStringList warnings;
    QQuickWindow window;
    std::unique_ptr<QObject> host;
    QQuickItem* view = nullptr;

    ViewWithSettings() {
        QObject::connect(&engine, &QQmlEngine::warnings, &engine,
                         [this](const QList<QQmlError>& list) {
                             for (const QQmlError& error : list) {
                                 const QString text = error.toString();
                                 if (!text.contains(QStringLiteral("does not support"))) {
                                     warnings.append(text);
                                 }
                             }
                         });
        writeNotes(song.score);
        song.score.caretToNote(0, 0, 0, 0, 2, 3);
        song.editor.setVibrato(1);
        song.score.caretToNote(0, 0, 0, 0, 0, 3);
        REQUIRE(song.laidOut());
        window.resize(1100, 900);
        window.show();
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import Ghostnote.App

            Item {
                id: host
                required property ScoreDocument document
                required property CaretEditor editor
                required property WindowState state_
                property string asked

                width: 1100
                height: 900

                ScoreView {
                    objectName: "scoreView"
                    anchors.fill: parent
                    document: host.document
                    editor: host.editor
                    settings: host.state_
                    onSymbolSettingsRequested: symbol => host.asked = symbol
                }
            }
        )",
                          QUrl());
        INFO(component.errorString().toStdString());
        REQUIRE(component.isReady());
        host.reset(component.createWithInitialProperties(
            {{QStringLiteral("document"), QVariant::fromValue(&song.score)},
             {QStringLiteral("editor"), QVariant::fromValue(&song.editor)},
             {QStringLiteral("state_"), QVariant::fromValue(&state)}}));
        auto* item = qobject_cast<QQuickItem*>(host.get());
        REQUIRE(item != nullptr);
        item->setParentItem(window.contentItem());
        view = item->findChild<QQuickItem*>(QStringLiteral("scoreView"));
        REQUIRE(view != nullptr);
        REQUIRE(settle([this] { return !view->property("settling").toBool() && paper(); }));
    }

    // The item of page 0, which its light is on.
    [[nodiscard]] QQuickItem* paper() const {
        QQuickItem* light = child(view, QStringLiteral("symbolHighlight"));
        return light != nullptr ? light->parentItem() : nullptr;
    }
    [[nodiscard]] static QQuickItem* child(QQuickItem* root, const QString& name) {
        if (root == nullptr || root->objectName() == name) {
            return root;
        }
        for (QQuickItem* next : root->childItems()) {
            if (QQuickItem* found = child(next, name)) {
                return found;
            }
        }
        return nullptr;
    }
    [[nodiscard]] QObject* popup(const char* name) const {
        auto* found = view->findChild<QObject*>(QLatin1String(name));
        return found != nullptr && found->property("opened").toBool() ? found : nullptr;
    }
    [[nodiscard]] QQuickItem* inMenu(const QString& name) const {
        QObject* menu = popup("symbolMenu");
        return menu == nullptr ? nullptr
                               : child(menu->property("contentItem").value<QQuickItem*>(), name);
    }
    void rightClick(QPointF at) {
        const double scale = view->property("unit").toDouble() *
                             view->property("shownZoom").toDouble();
        const QPointF scene = paper()->mapToScene(at * scale);
        for (const QEvent::Type type :
             {QEvent::MouseButtonPress, QEvent::MouseButtonRelease}) {
            QMouseEvent event(type, scene, scene, window.mapToGlobal(scene), Qt::RightButton,
                              type == QEvent::MouseButtonPress ? Qt::RightButton : Qt::NoButton,
                              Qt::NoModifier);
            QCoreApplication::sendEvent(&window, &event);
        }
        QCoreApplication::processEvents();
    }
    void press(Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
        for (const QEvent::Type type : {QEvent::KeyPress, QEvent::KeyRelease}) {
            QKeyEvent event(type, key, modifiers);
            QCoreApplication::sendEvent(&window, &event);
        }
        QCoreApplication::processEvents();
    }
    void click(const QString& name) {
        QQuickItem* item = inMenu(name);
        INFO(name.toStdString());
        REQUIRE(item != nullptr);
        REQUIRE(item->isVisible());
        REQUIRE(QMetaObject::invokeMethod(item, "click"));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
};

} // namespace

TEST_CASE("Symbol menu: opens on the mark, on this note above and on every one below",
          "[app][symbols][score_view]") {
    ViewWithSettings fx;
    const std::optional<QPointF> wave = inkOf(fx.song.score, Role::Vibrato);
    REQUIRE(wave);
    fx.rightClick(*wave);
    REQUIRE(settle([&] { return fx.popup("symbolMenu") != nullptr; }));
    CHECK(fx.popup("measurePopup") == nullptr);
    CHECK(fx.song.score.session().caret() == Caret{.beat = 2, .string = 3});
    const auto text = [&](const char* name) {
        QQuickItem* item = fx.inMenu(QLatin1String(name));
        REQUIRE(item != nullptr);
        return item->property("text").toString();
    };
    CHECK(text("symbolMenuTitle") == QStringLiteral("Vibrato"));
    CHECK(text("symbolMenuAll") == QStringLiteral("All vibratos"));
    CHECK(fx.inMenu(QStringLiteral("symbolMenuPassage"))->isVisible() == false);

    // The note: an edit of the song.
    fx.click(QStringLiteral("symbolMenuForm-0-1"));
    CHECK(fx.song.editor.caretVibrato() == 2);
    CHECK(text("symbolMenuTitle") == QStringLiteral("Wide vibrato"));
    CHECK(fx.state.symbolDrawings().isEmpty());

    // Every one: a preference, the song untouched.
    fx.song.score.undo();
    REQUIRE(fx.song.laidOut());
    fx.click(QStringLiteral("symbolDrawing-vibrato-above"));
    CHECK(fx.state.symbolDrawings() == QStringLiteral("vibrato=above"));
    fx.click(QStringLiteral("symbolColour-vibrato-blue"));
    CHECK(fx.state.symbolColours() == QStringLiteral("vibrato=blue"));
    CHECK(fx.song.editor.caretVibrato() == 1);
    fx.click(QStringLiteral("symbolMenuReset"));
    CHECK(fx.state.symbolDrawings().isEmpty());
    CHECK(fx.state.symbolColours().isEmpty());

    fx.click(QStringLiteral("symbolMenuSettings"));
    CHECK(fx.host->property("asked").toString() == QStringLiteral("vibrato"));
    CHECK(settle([&] { return fx.popup("symbolMenu") == nullptr; }));

    // By the keyboard, on the caret's note; taking the last symbol off closes it.
    fx.press(Qt::Key_F10, Qt::ShiftModifier);
    REQUIRE(settle([&] { return fx.popup("symbolMenu") != nullptr; }));
    fx.click(QStringLiteral("symbolMenuRemove"));
    CHECK(fx.song.editor.caretVibrato() == 0);
    CHECK(settle([&] { return fx.popup("symbolMenu") == nullptr; }));

    // Anywhere else the menu is the measure's, by the keys too.
    fx.press(Qt::Key_Menu);
    REQUIRE(settle([&] { return fx.popup("measurePopup") != nullptr; }));
    CHECK(fx.popup("symbolMenu") == nullptr);
    CHECK(fx.warnings.join(QLatin1Char('\n')).toStdString().empty());
}
