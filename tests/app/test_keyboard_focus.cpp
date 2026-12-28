// SPDX-License-Identifier: AGPL-3.0-or-later
// Who has the keyboard: what opens takes it and keeps it, what closes gives it
// back, and the commands' keys run in every window of the app. Keys are typed
// as the system types them, shortcuts included.
#include "document_set.hpp"
#include "panel_layout.hpp"
#include "score_document.hpp"
#include "settle.hpp"
#include "tab_order.hpp"
#include "tempo_map_view.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QGuiApplication>
#include <QMetaObject>
#include <QObject>
#include <QPoint>
#include <QPointF>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QTemporaryDir>
#include <QUrl>
#include <QVariant>
#include <QWheelEvent>
#include <QWindow>
#include <catch2/catch_test_macros.hpp>

#include <memory>
#include <string>
#include <utility>

Q_IMPORT_QML_PLUGIN(Ghostnote_AppPlugin)

// What Qt's own tests type with (QTest::keyClick), exported by Qt GUI.
Q_GUI_EXPORT void qt_handleKeyEvent(QWindow* window, QEvent::Type type, int key,
                                    Qt::KeyboardModifiers modifiers, const QString& text,
                                    bool autorepeat, ushort count);
Q_GUI_EXPORT void qt_handleMouseEvent(QWindow* window, const QPointF& local, const QPointF& global,
                                      Qt::MouseButtons state, Qt::MouseButton button,
                                      QEvent::Type type, Qt::KeyboardModifiers mods, int timestamp);

namespace {

using ghostnote::app::DocumentSet;
using ghostnote::app::PanelLayout;
using ghostnote::app::ScoreDocument;
using ghostnote::app::TabOrder;
using ghostnote::app::TempoMapModel;
using ghostnote::app::testing::settle;

// Longer than any popup takes to show or to fade out.
void letPopupsFinish() {
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < 400) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
}

void type(QWindow* window, Qt::Key key, Qt::KeyboardModifiers modifiers = Qt::NoModifier,
          const QString& text = {}) {
    qt_handleKeyEvent(window, QEvent::KeyPress, key, modifiers, text, false, 1);
    qt_handleKeyEvent(window, QEvent::KeyRelease, key, modifiers, text, false, 1);
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

bool shown(const QObject* popup) {
    return popup != nullptr && popup->property("visible").toBool();
}

bool hasKeyboard(const QObject* popup) {
    return popup != nullptr && popup->property("activeFocus").toBool();
}

// Who has the keyboard, for what a failed check says.
std::string holderIn(const QQuickWindow* window) {
    const QQuickItem* item = window->activeFocusItem();
    if (item == nullptr) {
        return "nothing";
    }
    return item->objectName().isEmpty() ? item->metaObject()->className()
                                        : item->objectName().toStdString();
}

bool focused(QWindow* window) {
    window->requestActivate();
    return settle([window] { return QGuiApplication::focusWindow() == window; });
}

// The app's window with a song of one guitar, the keyboard in the score.
struct App {
    QTemporaryDir dir;
    QQmlApplicationEngine engine;
    QQuickWindow* window = nullptr;
    ScoreDocument* score = nullptr;
    QQuickItem* view = nullptr;

    App() {
        REQUIRE(dir.isValid());
        engine.setInitialProperties({
            {QStringLiteral("rememberSettings"), false},
            {QStringLiteral("windowStateFile"), dir.filePath(QStringLiteral("window.ini"))},
            {QStringLiteral("recoveryFolder"), dir.filePath(QStringLiteral("recovery"))},
        });
        engine.loadFromModule("Ghostnote.App", "Main");
        REQUIRE_FALSE(engine.rootObjects().isEmpty());
        window = qobject_cast<QQuickWindow*>(engine.rootObjects().front());
        REQUIRE(window != nullptr);
        auto* documents = window->findChild<QObject*>(QStringLiteral("documents"));
        REQUIRE(documents != nullptr);
        REQUIRE(QMetaObject::invokeMethod(documents, "newSong",
                                          Q_ARG(QString, QStringLiteral("electric-guitar"))));
        score = window->property("score").value<ScoreDocument*>();
        REQUIRE(score != nullptr);
        REQUIRE(settle([this] { return score->pageCount() > 0 && !score->busy(); }));
        view = window->findChild<QQuickItem*>(QStringLiteral("scoreView"));
        REQUIRE(view != nullptr);
        REQUIRE(focused(window));
        view->forceActiveFocus();
        REQUIRE(settle([this] { return view->hasActiveFocus(); }));
    }

    [[nodiscard]] QObject* named(const QString& name) const {
        return window->findChild<QObject*>(name);
    }

    // Adds a track, one step to undo.
    void addTrack() {
        const auto before = score->tracks().size();
        score->addTrack(QStringLiteral("electric-bass"));
        REQUIRE(settle(
            [this, before] { return score->tracks().size() == before + 1 && !score->busy(); }));
    }
};

// The item called `name` that shows under `from`: also one a list made, which
// findChild() does not reach.
QQuickItem* shownIn(const QQuickItem* from, const QString& name) {
    for (QQuickItem* child : from->childItems()) {
        if (!child->isVisible()) {
            continue;
        }
        QQuickItem* found = child->objectName() == name ? child : shownIn(child, name);
        if (found != nullptr) {
            return found;
        }
    }
    return nullptr;
}

} // namespace

TEST_CASE("Keyboard: a dialog opened from the command palette has it, and Escape closes it",
          "[app][keyboard]") {
    const App app;
    QObject* palette = app.named(QStringLiteral("commandPalette"));
    REQUIRE(palette != nullptr);
    REQUIRE(QMetaObject::invokeMethod(palette, "show",
                                      Q_ARG(QString, QStringLiteral("keyboard guide"))));
    REQUIRE(settle([&] { return palette->property("opened").toBool(); }));
    const QString undo = app.score->undoName();

    type(app.window, Qt::Key_Return);
    REQUIRE(settle([&] { return shown(app.named(QStringLiteral("keyboardGuide"))); }));
    letPopupsFinish();
    const QObject* guide = app.named(QStringLiteral("keyboardGuide"));
    CHECK_FALSE(shown(palette));
    CHECK(hasKeyboard(guide));
    CHECK_FALSE(app.view->hasActiveFocus());

    // Its lines are read with the keys.
    const auto* lines = app.window->findChild<QQuickItem*>(QStringLiteral("keyboardGuideList"));
    REQUIRE(lines != nullptr);
    const double top = lines->property("contentY").toReal();
    type(app.window, Qt::Key_PageDown);
    CHECK(lines->property("contentY").toReal() > top + 0.5 * lines->height());
    type(app.window, Qt::Key_PageUp);
    CHECK(lines->property("atYBeginning").toBool());
    CHECK(lines->property("contentY").toReal() == lines->property("originY").toReal());

    type(app.window, Qt::Key_7, Qt::NoModifier, QStringLiteral("7"));
    CHECK(app.score->undoName() == undo);
    type(app.window, Qt::Key_Escape);
    CHECK(settle([&] { return !shown(guide); }));
    CHECK(settle([&] { return app.view->hasActiveFocus(); }));
}

TEST_CASE("Command palette: All tracks among the tracks shows them all", "[app][keyboard]") {
    App app;
    app.addTrack();
    app.score->setTrack(0);
    REQUIRE(app.score->track() == 0);
    QObject* palette = app.named(QStringLiteral("commandPalette"));
    REQUIRE(palette != nullptr);
    REQUIRE(
        QMetaObject::invokeMethod(palette, "show", Q_ARG(QString, QStringLiteral("All tracks"))));
    REQUIRE(settle([&] { return palette->property("opened").toBool(); }));
    const auto chosen = [&] {
        return palette->property("chosenId").toString();
    };
    for (int step = 0; step < 10 && chosen() != QStringLiteral("track.all"); ++step) {
        type(app.window, Qt::Key_Down);
    }
    REQUIRE(chosen() == QStringLiteral("track.all"));
    type(app.window, Qt::Key_Return);
    CHECK(settle([&] { return app.score->track() == ScoreDocument::kAllTracks; }));
}

TEST_CASE("Keyboard: the commands' keys run from the main window and from a panel's own",
          "[app][keyboard]") {
    App app;
    auto* panels = app.window->findChild<PanelLayout*>(QStringLiteral("panelLayout"));
    REQUIRE(panels != nullptr);
    panels->detach(QStringLiteral("piano-roll"));
    QQuickWindow* own = nullptr;
    REQUIRE(settle([&] {
        for (QWindow* top : QGuiApplication::topLevelWindows()) {
            if (top != app.window && top->isVisible() &&
                top->property("panel").toString() == QStringLiteral("piano-roll")) {
                own = qobject_cast<QQuickWindow*>(top);
            }
        }
        return own != nullptr;
    }));

    for (QQuickWindow* from : {own, app.window}) {
        INFO((from == own ? "from the panel's window" : "from the main window"));
        app.addTrack();
        REQUIRE(app.score->tracks().size() == 2);
        REQUIRE(focused(from));
        type(from, Qt::Key_Z, Qt::ControlModifier);
        CHECK(settle([&] { return app.score->tracks().size() == 1 && !app.score->busy(); }));
        if (app.score->tracks().size() == 2) {
            app.score->undo();
        }
    }

    // What a command opens in the main window takes the keyboard there.
    REQUIRE(focused(own));
    type(own, Qt::Key_E, Qt::ControlModifier);
    const QObject* palette = app.named(QStringLiteral("commandPalette"));
    CHECK(shown(palette));
    CHECK(settle([&] { return QGuiApplication::focusWindow() == app.window; }));
    CHECK(settle([&] { return hasKeyboard(palette); }));
    panels->dock(QStringLiteral("piano-roll"));
    CHECK(settle([&] { return panels->detachedPanels().isEmpty(); }));
}

TEST_CASE("Keyboard: the list of a picker that leaves it to the score has it while open",
          "[app][keyboard]") {
    App app;
    QQmlComponent component(&app.engine);
    component.setData(R"(
        import Ghostnote.App
        Picker {
            takesFocus: false
            model: ["One", "Two"]
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    const std::unique_ptr<QObject> created(component.create());
    auto* picker = qobject_cast<QQuickItem*>(created.get());
    REQUIRE(picker != nullptr);
    picker->setParentItem(app.window->contentItem());
    app.view->forceActiveFocus();
    letPopupsFinish();
    const int first = picker->property("currentIndex").toInt();
    auto* list = picker->property("popup").value<QObject*>();
    REQUIRE(list != nullptr);
    const QString undo = app.score->undoName();

    REQUIRE(QMetaObject::invokeMethod(list, "open"));
    REQUIRE(settle([&] { return list->property("opened").toBool(); }));
    CHECK(picker->hasActiveFocus());
    type(app.window, Qt::Key_3, Qt::NoModifier, QStringLiteral("3"));
    type(app.window, Qt::Key_Delete);
    CHECK(app.score->undoName() == undo);
    type(app.window, first == 0 ? Qt::Key_Down : Qt::Key_Up);
    CHECK(picker->property("highlightedIndex").toInt() == 1 - first);
    type(app.window, Qt::Key_Escape);
    CHECK(settle([&] { return !shown(list); }));
    CHECK(app.view->hasActiveFocus());
    CHECK(picker->property("currentIndex").toInt() == first);

    // Chosen with the keyboard, the choice is the picker's and the keys the score's.
    REQUIRE(QMetaObject::invokeMethod(list, "open"));
    REQUIRE(settle([&] { return list->property("opened").toBool(); }));
    type(app.window, first == 0 ? Qt::Key_Down : Qt::Key_Up);
    type(app.window, Qt::Key_Return);
    CHECK(settle([&] { return !shown(list); }));
    CHECK(picker->property("currentIndex").toInt() == 1 - first);
    CHECK(app.view->hasActiveFocus());
}

TEST_CASE(
    "Track chip: its arrows stay where they are, and its list leaves the keyboard to the score",
    "[app][keyboard][tracks]") {
    App app;
    app.addTrack();
    app.score->setTrackName(1, QStringLiteral("A bass with a longer name"));
    app.addTrack();
    app.score->setTrackMix(1, 0.8, 0.0, true, false);
    app.view->forceActiveFocus();
    auto* chip = app.window->findChild<QQuickItem*>(QStringLiteral("trackPicker"));
    REQUIRE(chip != nullptr);
    REQUIRE(settle([&] { return chip->isVisible() && !app.score->busy(); }));
    letPopupsFinish();
    const auto part = [&](const char* name) {
        auto* item = chip->findChild<QQuickItem*>(QString::fromLatin1(name));
        REQUIRE(item != nullptr);
        return item;
    };
    auto* previous = part("pickerPreviousTrack");
    auto* next = part("pickerNextTrack");
    const auto channel = [&] {
        return chip->property("channel").toInt();
    };
    const auto places = [&] {
        return std::pair{previous->mapToScene(QPointF()), next->mapToScene(QPointF())};
    };

    // Back through every track and round to the first one again.
    const int first = channel();
    const auto stood = places();
    for (int step = 1; step <= 3; ++step) {
        REQUIRE(QMetaObject::invokeMethod(previous, "clicked"));
        CHECK(settle([&] { return channel() == (first + 3 - step) % 3; }));
        CHECK(places() == stood);
    }
    REQUIRE(QMetaObject::invokeMethod(next, "clicked"));
    CHECK(settle([&] { return channel() == (first + 1) % 3; }));

    // The list opens on the track shown, and no key of it reaches the score.
    const int before = channel();
    const QString undo = app.score->undoName();
    app.view->forceActiveFocus();
    REQUIRE(QMetaObject::invokeMethod(part("pickerTrack"), "clicked"));
    QObject* list = nullptr;
    REQUIRE(settle([&] {
        list = app.named(QStringLiteral("trackPickerMenu"));
        return list != nullptr && list->property("opened").toBool();
    }));
    CHECK(list->property("currentIndex").toInt() == before);
    // It tells the tracks that are not heard.
    for (int track = 0; track < 3; ++track) {
        QQuickItem* row = nullptr;
        REQUIRE(QMetaObject::invokeMethod(list, "itemAt", Q_RETURN_ARG(QQuickItem*, row),
                                          Q_ARG(int, track)));
        REQUIRE(row != nullptr);
        CHECK(row->property("heard").toBool() == (track != 1));
    }
    type(app.window, Qt::Key_3, Qt::NoModifier, QStringLiteral("3"));
    type(app.window, Qt::Key_Delete);
    CHECK(app.score->undoName() == undo);
    type(app.window, before == 0 ? Qt::Key_Down : Qt::Key_Up);
    type(app.window, Qt::Key_Return);
    CHECK(settle([&] { return !shown(list); }));
    CHECK(settle([&] { return channel() == (before == 0 ? 1 : before - 1); }));
    CHECK(settle([&] { return app.view->hasActiveFocus(); }));

    // The menu key on a row changes that track's icon.
    REQUIRE(QMetaObject::invokeMethod(part("pickerTrack"), "clicked"));
    REQUIRE(settle([&] { return list->property("opened").toBool(); }));
    const int row = list->property("currentIndex").toInt();
    type(app.window, Qt::Key_Menu);
    const QObject* icons = nullptr;
    REQUIRE(settle([&] {
        icons = chip->findChild<QObject*>(QStringLiteral("trackIconPicker"));
        return shown(icons);
    }));
    CHECK(icons->property("track").toInt() == row);
    CHECK_FALSE(shown(list));
}

TEST_CASE("Keyboard: Tab, Shift+Tab and Escape take it out of the chat's message",
          "[app][keyboard]") {
    const App app;
    auto* panels = app.window->findChild<PanelLayout*>(QStringLiteral("panelLayout"));
    REQUIRE(panels != nullptr);
    panels->show(QStringLiteral("chat"));
    QQuickItem* message = nullptr;
    REQUIRE(settle([&] {
        message = app.window->findChild<QQuickItem*>(QStringLiteral("chatInput"));
        return message != nullptr && message->isVisible() && message->isEnabled();
    }));
    const QString undo = app.score->undoName();
    message->forceActiveFocus(Qt::MouseFocusReason);
    REQUIRE(settle([&] { return message->hasActiveFocus(); }));
    type(app.window, Qt::Key_H, Qt::NoModifier, QStringLiteral("h"));
    REQUIRE(message->property("text").toString() == QStringLiteral("h"));

    type(app.window, Qt::Key_Tab, Qt::NoModifier, QStringLiteral("\t"));
    CHECK_FALSE(message->hasActiveFocus());
    CHECK(app.window->activeFocusItem() != nullptr);
    message->forceActiveFocus(Qt::MouseFocusReason);
    type(app.window, Qt::Key_Backtab, Qt::ShiftModifier, QStringLiteral("\t"));
    CHECK_FALSE(message->hasActiveFocus());
    message->forceActiveFocus(Qt::MouseFocusReason);
    type(app.window, Qt::Key_Escape);
    CHECK(settle([&] { return app.view->hasActiveFocus(); }));
    CHECK(message->property("text").toString() == QStringLiteral("h"));
    CHECK(app.score->undoName() == undo);
}

TEST_CASE("Keyboard: Space and Enter click the button that has it, once", "[app][keyboard]") {
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import QtQuick.Controls
        import Ghostnote.App
        ApplicationWindow {
            id: window
            property int texts: 0
            property int icons: 0
            property int plains: 0
            property int owns: 0
            property int played: 0
            property int defaults: 0
            width: 600
            height: 400
            visible: true
            Shortcut { sequence: "Space"; onActivated: ++window.played }
            WindowKeyboard { overlay: window.Overlay.overlay; home: score }
            Item { id: score; objectName: "score"; focus: true }
            Column {
                Keys.onReturnPressed: ++window.defaults
                Keys.onEnterPressed: ++window.defaults
                TextButton { objectName: "text"; text: "Save"; onClicked: ++window.texts }
                IconButton { objectName: "icon"; tip: "Close"; onClicked: ++window.icons }
                AbstractButton {
                    objectName: "plain"
                    checkable: true
                    width: 20
                    height: 20
                    onClicked: ++window.plains
                }
                AbstractButton {
                    objectName: "own"
                    width: 20
                    height: 20
                    Keys.onReturnPressed: ++window.owns
                    onClicked: window.owns += 100
                }
            }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> object(component.create());
    auto* window = qobject_cast<QQuickWindow*>(object.get());
    REQUIRE(window != nullptr);
    REQUIRE(focused(window));
    const auto go = [window](const char* name, Qt::FocusReason reason) {
        auto* item = window->findChild<QQuickItem*>(QLatin1StringView(name));
        REQUIRE(item != nullptr);
        item->forceActiveFocus(reason);
        REQUIRE(item->hasActiveFocus());
        return item;
    };
    const auto count = [window](const char* name) {
        return window->property(name).toInt();
    };

    for (const auto& [name, clicks] :
         {std::pair{"text", "texts"}, std::pair{"icon", "icons"}, std::pair{"plain", "plains"}}) {
        INFO(name);
        const QQuickItem* button = go(name, Qt::TabFocusReason);
        REQUIRE(button->property("visualFocus").toBool());
        type(window, Qt::Key_Return);
        CHECK(count(clicks) == 1);
        type(window, Qt::Key_Enter, Qt::KeypadModifier);
        CHECK(count(clicks) == 2);
        type(window, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
        CHECK(count(clicks) == 3);
    }
    CHECK(window->findChild<QQuickItem*>(QStringLiteral("plain"))->property("checked").toBool());
    CHECK(count("played") == 0);
    CHECK(count("defaults") == 0);

    // With a use of its own for Enter, that one alone.
    go("own", Qt::TabFocusReason);
    type(window, Qt::Key_Return);
    CHECK(count("owns") == 1);

    // Without the ring Enter clicks, as in a dialog that has just opened, and
    // Space plays, as it does from the score.
    go("text", Qt::PopupFocusReason);
    REQUIRE_FALSE(
        window->findChild<QQuickItem*>(QStringLiteral("text"))->property("visualFocus").toBool());
    type(window, Qt::Key_Return);
    CHECK(count("texts") == 4);
    type(window, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
    CHECK(count("played") == 1);
    CHECK(count("texts") == 4);
    go("score", Qt::OtherFocusReason);
    type(window, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
    CHECK(count("played") == 2);
}

TEST_CASE("Keyboard: going from an open menu to the next takes it along", "[app][keyboard]") {
    const App app;
    const QObject* file = app.named(QStringLiteral("fileMenu"));
    const QObject* edit = app.named(QStringLiteral("editMenu"));
    REQUIRE(file != nullptr);
    REQUIRE(edit != nullptr);
    auto* title = file->property("parent").value<QQuickItem*>();
    REQUIRE(title != nullptr);
    REQUIRE(QMetaObject::invokeMethod(title, "triggered"));
    REQUIRE(settle([&] { return file->property("opened").toBool(); }));
    const QString undo = app.score->undoName();

    type(app.window, Qt::Key_Right);
    REQUIRE(settle([&] { return shown(edit); }));
    letPopupsFinish();
    CHECK_FALSE(shown(file));
    CHECK(hasKeyboard(edit));
    type(app.window, Qt::Key_7, Qt::NoModifier, QStringLiteral("7"));
    CHECK(app.score->undoName() == undo);
    type(app.window, Qt::Key_Escape);
    CHECK(settle([&] { return !shown(edit); }));
    CHECK(settle([&] { return app.view->hasActiveFocus(); }));
}

TEST_CASE("Keyboard: a dialog keeps it when the card that opened it has faded out",
          "[app][keyboard]") {
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import QtQuick.Controls
        import Ghostnote.App
        ApplicationWindow {
            id: window
            width: 600
            height: 400
            visible: true
            TextInput { objectName: "under"; focus: true }
            Sheet { id: card; objectName: "card"; focus: true }
            AppDialog { id: dialog; objectName: "dialog"; title: "Dialog"; standardButtons: Dialog.Close }
            WindowKeyboard { overlay: window.Overlay.overlay }
            function showCard() { card.open(); }
            function goOn() {
                card.close();
                dialog.open();
            }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> object(component.create());
    auto* window = qobject_cast<QQuickWindow*>(object.get());
    REQUIRE(window != nullptr);
    REQUIRE(focused(window));
    auto* under = window->findChild<QQuickItem*>(QStringLiteral("under"));
    const auto* card = window->findChild<QObject*>(QStringLiteral("card"));
    const auto* dialog = window->findChild<QObject*>(QStringLiteral("dialog"));
    REQUIRE(under != nullptr);
    under->forceActiveFocus();
    REQUIRE(QMetaObject::invokeMethod(window, "showCard"));
    REQUIRE(settle([&] { return hasKeyboard(card); }));

    REQUIRE(QMetaObject::invokeMethod(window, "goOn"));
    letPopupsFinish();
    CHECK_FALSE(shown(card));
    CHECK(hasKeyboard(dialog));
    CHECK_FALSE(under->hasActiveFocus());
    type(window, Qt::Key_Escape);
    CHECK(settle([&] { return !shown(dialog); }));
    CHECK(settle([&] { return under->hasActiveFocus(); }));
}

namespace {

// A small window with one of each kind of popup over an item that is its home,
// as the score is the main window's, and a field beside it that can be hidden.
struct SmallWindow {
    QQmlEngine engine;
    std::unique_ptr<QObject> object;
    QQuickWindow* window = nullptr;
    QQuickItem* home = nullptr;
    QQuickItem* field = nullptr;

    SmallWindow() {
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import Ghostnote.App
            ApplicationWindow {
                id: window
                width: 600
                height: 400
                visible: true
                Item { id: under; objectName: "home"; width: 300; height: 400 }
                Item {
                    objectName: "side"
                    x: 300
                    width: 300
                    height: 400
                    TextInput { objectName: "field"; y: 340; width: 300; height: 40 }
                }
                Sheet {
                    objectName: "card"
                    parent: under
                    width: 100
                    height: 100
                    focus: true
                    closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutsideParent
                }
                Sheet { objectName: "note"; y: 120; width: 100; height: 60; focus: true }
                AppDialog { objectName: "dialog"; title: "Dialog"; standardButtons: Dialog.Close }
                AppMenu { objectName: "menu"; Action { text: "One" } }
                component Steps: Row {
                    id: steps
                    required property string prefix
                    TextButton { objectName: steps.prefix + "Stay"; text: "Stay" }
                    TextButton { objectName: steps.prefix + "Go"; text: "Go"; onClicked: visible = false }
                    TextButton { objectName: steps.prefix + "Next"; text: "Next" }
                }
                AppDialog { objectName: "asking"; title: "Asking"; Steps { prefix: "asking" } }
                Sheet { objectName: "telling"; focus: true; Steps { prefix: "telling" } }
                WindowKeyboard {
                    objectName: "keyboard"
                    overlay: window.Overlay.overlay
                    home: under
                }
            }
        )",
                          QUrl());
        INFO(component.errorString().toStdString());
        REQUIRE(component.isReady());
        object.reset(component.create());
        window = qobject_cast<QQuickWindow*>(object.get());
        REQUIRE(window != nullptr);
        home = window->findChild<QQuickItem*>(QStringLiteral("home"));
        field = window->findChild<QQuickItem*>(QStringLiteral("field"));
        REQUIRE(home != nullptr);
        REQUIRE(field != nullptr);
        REQUIRE(focused(window));
    }

    [[nodiscard]] QObject* popup(const char* name) const {
        auto* found = window->findChild<QObject*>(QString::fromLatin1(name));
        REQUIRE(found != nullptr);
        return found;
    }

    // Opens it and waits until it has the keyboard.
    [[nodiscard]] QObject* open(const char* name) const {
        QObject* found = popup(name);
        REQUIRE(QMetaObject::invokeMethod(found, "open"));
        REQUIRE(
            settle([found] { return found->property("opened").toBool() && hasKeyboard(found); }));
        return found;
    }
};

// With nothing drawn or run after it.
void click(QWindow* window, const QPointF& at) {
    const QPointF global = window->mapToGlobal(at);
    qt_handleMouseEvent(window, at, global, Qt::LeftButton, Qt::LeftButton,
                        QEvent::MouseButtonPress, Qt::NoModifier, 0);
    qt_handleMouseEvent(window, at, global, Qt::NoButton, Qt::LeftButton,
                        QEvent::MouseButtonRelease, Qt::NoModifier, 0);
}

void pressAt(QWindow* window, const QPointF& at) {
    click(window, at);
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

QPointF sceneCentre(const QQuickItem* item) {
    return item->mapToScene(QPointF(item->width() / 2.0, item->height() / 2.0));
}

void press(QWindow* window, const QQuickItem* item) {
    pressAt(window, sceneCentre(item));
}

} // namespace

TEST_CASE("Keyboard: a popup gives it back to what had it, however it closes", "[app][keyboard]") {
    const SmallWindow tiny;
    for (const char* name : {"card", "dialog", "menu"}) {
        for (QQuickItem* holder : {tiny.home, tiny.field}) {
            for (const bool escape : {true, false}) {
                INFO(name << " over " << holder->objectName().toStdString()
                          << (escape ? ", Escape" : ", closed by a command"));
                holder->forceActiveFocus();
                REQUIRE(settle([&] { return holder->hasActiveFocus(); }));
                QObject* popup = tiny.open(name);
                const auto* keyboard = tiny.popup("keyboard");
                CHECK(keyboard->property("inPopup").toBool());
                if (escape) {
                    type(tiny.window, Qt::Key_Escape);
                } else {
                    REQUIRE(QMetaObject::invokeMethod(popup, "close"));
                }
                letPopupsFinish();
                INFO("the keyboard is with " << holderIn(tiny.window));
                CHECK_FALSE(shown(popup));
                CHECK(holder->hasActiveFocus());
                CHECK_FALSE(keyboard->property("inPopup").toBool());
            }
        }
    }
}

TEST_CASE("Keyboard: a field pressed while a card or a menu is open keeps it", "[app][keyboard]") {
    const SmallWindow tiny;
    for (const char* name : {"card", "menu"}) {
        INFO(name);
        tiny.home->forceActiveFocus();
        const QObject* popup = tiny.open(name);
        press(tiny.window, tiny.field);
        letPopupsFinish();
        INFO("the keyboard is with " << holderIn(tiny.window));
        CHECK_FALSE(shown(popup));
        CHECK(tiny.field->hasActiveFocus());
    }
}

TEST_CASE("Keyboard: a popup that fades out takes it from no other", "[app][keyboard]") {
    const SmallWindow tiny;
    tiny.home->forceActiveFocus();
    QObject* card = tiny.open("card");
    for (const char* next : {"note", "dialog"}) {
        INFO(next);
        REQUIRE(QMetaObject::invokeMethod(card, "close"));
        QObject* other = tiny.popup(next);
        REQUIRE(QMetaObject::invokeMethod(other, "open"));
        letPopupsFinish();
        INFO("the keyboard is with " << holderIn(tiny.window));
        CHECK_FALSE(shown(card));
        CHECK(hasKeyboard(other));
        REQUIRE(QMetaObject::invokeMethod(other, "close"));
        letPopupsFinish();
        INFO("the keyboard is with " << holderIn(tiny.window));
        CHECK(tiny.home->hasActiveFocus());
        card = tiny.open("card");
    }
}

TEST_CASE("Keyboard: a field gone to as a popup ends its fade keeps it", "[app][keyboard]") {
    const SmallWindow tiny;
    for (const char* name : {"card", "dialog"}) {
        for (const bool homeMeanwhile : {true, false}) {
            INFO(name << (homeMeanwhile ? ", the home with it as it fades" : ""));
            tiny.home->forceActiveFocus();
            QObject* popup = tiny.open(name);
            // Once Qt has given it back and before anything queued runs.
            const auto once =
                QObject::connect(popup, SIGNAL(closed()), tiny.field, SLOT(forceActiveFocus()));
            REQUIRE(once);
            REQUIRE(QMetaObject::invokeMethod(popup, "close"));
            if (homeMeanwhile) {
                tiny.home->forceActiveFocus();
            }
            letPopupsFinish();
            QObject::disconnect(once);
            INFO("the keyboard is with " << holderIn(tiny.window));
            CHECK_FALSE(shown(popup));
            CHECK(tiny.field->hasActiveFocus());
        }
    }
}

TEST_CASE("Keyboard: a modal dialog keeps it from what is under it", "[app][keyboard]") {
    const SmallWindow tiny;
    tiny.field->forceActiveFocus();
    const QObject* dialog = tiny.open("dialog");
    tiny.home->forceActiveFocus();
    CHECK(settle([&] { return hasKeyboard(dialog); }));
    CHECK_FALSE(tiny.home->hasActiveFocus());
}

TEST_CASE("Keyboard: a dialog and a card keep it when the button pressed in them goes",
          "[app][keyboard]") {
    for (const char* name : {"asking", "telling"}) {
        INFO(name);
        const SmallWindow tiny;
        tiny.home->forceActiveFocus();
        const QObject* popup = tiny.open(name);
        const auto button = [&](const char* which) {
            auto* found = tiny.window->findChild<QQuickItem*>(QString::fromLatin1(name) +
                                                              QString::fromLatin1(which));
            REQUIRE(found != nullptr);
            return found;
        };
        button("Go")->forceActiveFocus(Qt::TabFocusReason);
        type(tiny.window, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
        REQUIRE_FALSE(button("Go")->isVisible());
        CHECK(settle([&] { return button("Stay")->hasActiveFocus(); }));
        CHECK(button("Stay")->property("visualFocus").toBool());

        // With the one before it gone too, the one after has it; with none
        // left, the popup itself, which Escape closes.
        button("Stay")->setVisible(false);
        CHECK(settle([&] { return button("Next")->hasActiveFocus(); }));
        button("Next")->setVisible(false);
        letPopupsFinish();
        INFO("the keyboard is with " << holderIn(tiny.window));
        CHECK(hasKeyboard(popup));
        CHECK_FALSE(button("Next")->hasActiveFocus());
        type(tiny.window, Qt::Key_Escape);
        CHECK(settle([&] { return !shown(popup); }));
        CHECK(settle([&] { return tiny.home->hasActiveFocus(); }));
    }
}

TEST_CASE("Keyboard: Tab from the score shows the control of the page it reaches",
          "[app][keyboard]") {
    const App app;
    app.score->setMeasureCount(400);
    type(app.window, Qt::Key_5, Qt::NoModifier, QStringLiteral("5"));
    REQUIRE(QMetaObject::invokeMethod(app.view, "setZoom", Q_ARG(double, 1.2)));
    auto* pages = app.view->findChild<QQuickItem*>(QStringLiteral("pages"));
    REQUIRE(pages != nullptr);
    REQUIRE(settle([&] {
        return !app.score->busy() && !app.view->property("settling").toBool() &&
               pages->property("contentHeight").toReal() > 2.0 * pages->height();
    }));
    pages->setProperty("contentY", 0.7 * pages->height());
    letPopupsFinish();
    app.view->forceActiveFocus();
    type(app.window, Qt::Key_Tab);
    const QQuickItem* reached = app.window->activeFocusItem();
    INFO("the keyboard is with " << holderIn(app.window));
    REQUIRE(reached != nullptr);
    REQUIRE(reached->objectName() == QStringLiteral("fillVoiceGap"));
    CHECK(settle([&] {
        const double top = reached->mapToItem(app.view, QPointF()).y();
        return top >= 0.0 && top + reached->height() <= app.view->height();
    }));
}

TEST_CASE("Keyboard: a panel keeps it when what had it there goes", "[app][keyboard]") {
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import QtQuick.Controls
        import Ghostnote.App
        ApplicationWindow {
            id: window
            width: 600
            height: 400
            visible: true
            Item { id: under; objectName: "home"; width: 300; height: 400 }
            FocusScope {
                id: panel
                objectName: "panel"
                property bool shown: true
                property int cards: 2
                property bool aside: true
                readonly property Item keyboardRest: rest
                x: 300
                width: 300
                height: 400
                Item { id: rest; objectName: "rest" }
                Loader {
                    active: panel.shown
                    sourceComponent: Item { objectName: "view"; width: 10; height: 10 }
                }
                ListView {
                    y: 100
                    width: 300
                    height: 100
                    model: panel.cards
                    delegate: Item {
                        required property int index
                        objectName: "card" + index
                        width: 300
                        height: 20
                    }
                }
                Item { objectName: "aside"; visible: panel.aside; width: 10; height: 10 }
            }
            WindowKeyboard {
                overlay: window.Overlay.overlay
                home: under
            }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> object(component.create());
    auto* window = qobject_cast<QQuickWindow*>(object.get());
    REQUIRE(window != nullptr);
    REQUIRE(focused(window));
    auto* panel = window->findChild<QQuickItem*>(QStringLiteral("panel"));
    const auto* rest = window->findChild<QQuickItem*>(QStringLiteral("rest"));
    auto* home = window->findChild<QQuickItem*>(QStringLiteral("home"));
    REQUIRE(panel != nullptr);
    REQUIRE(rest != nullptr);
    REQUIRE(home != nullptr);

    const auto inPanel = [](auto self, QQuickItem* from, const QString& name) -> QQuickItem* {
        for (QQuickItem* child : from->childItems()) {
            if (child->objectName() == name) {
                return child;
            }
            if (QQuickItem* found = self(self, child, name)) {
                return found;
            }
        }
        return nullptr;
    };
    struct Leaving {
        const char* item;
        const char* property;
        QVariant gone;
    };
    for (const Leaving& leaving : {Leaving{.item = "view", .property = "shown", .gone = false},
                                   Leaving{.item = "card1", .property = "cards", .gone = 0},
                                   Leaving{.item = "aside", .property = "aside", .gone = false}}) {
        INFO(leaving.item);
        QQuickItem* holder = inPanel(inPanel, panel, QString::fromLatin1(leaving.item));
        REQUIRE(holder != nullptr);
        holder->forceActiveFocus();
        letPopupsFinish();
        REQUIRE(holder->hasActiveFocus());
        REQUIRE(panel->setProperty(leaving.property, leaving.gone));
        letPopupsFinish();
        INFO("the keyboard is with " << holderIn(window));
        CHECK(rest->hasActiveFocus());
    }
    // With the panel itself gone, the window's home has it.
    panel->setVisible(false);
    CHECK(settle([home] { return home->hasActiveFocus(); }));
}

TEST_CASE("Keyboard: a lane of the piano roll hidden with the keys leaves it in the panel",
          "[app][keyboard]") {
    const App app;
    app.window->setHeight(1000); // room for the lane to be open, not folded
    type(app.window, Qt::Key_F3);
    QQuickItem* content = app.window->contentItem();
    const QString hideName = QStringLiteral("lowerHideLane_dynamics");
    QQuickItem* tab = nullptr;
    QQuickItem* hide = nullptr;
    REQUIRE(settle([&] {
        tab = shownIn(content, QStringLiteral("lowerTabPianoRoll"));
        hide = shownIn(content, hideName);
        return tab != nullptr && hide != nullptr;
    }));
    const QString undo = app.score->undoName();
    hide->forceActiveFocus(Qt::TabFocusReason);
    letPopupsFinish();
    REQUIRE(hide->hasActiveFocus());
    type(app.window, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
    letPopupsFinish();
    REQUIRE(shownIn(content, hideName) == nullptr);
    INFO("the keyboard is with " << holderIn(app.window));
    CHECK(tab->hasActiveFocus());
    type(app.window, Qt::Key_7, Qt::NoModifier, QStringLiteral("7"));
    CHECK(app.score->undoName() == undo);
}

TEST_CASE("Keyboard: a track removed from its panel's menu leaves the keyboard in the panel",
          "[app][keyboard]") {
    App app;
    app.addTrack();
    auto* panels = app.window->findChild<PanelLayout*>(QStringLiteral("panelLayout"));
    REQUIRE(panels != nullptr);
    panels->show(QStringLiteral("track"));
    QQuickItem* content = app.window->contentItem();
    QQuickItem* more = nullptr;
    REQUIRE(settle([&] {
        more = shownIn(content, QStringLiteral("trackMenuButton"));
        return more != nullptr;
    }));
    more->forceActiveFocus(Qt::TabFocusReason);
    letPopupsFinish();
    REQUIRE(more->hasActiveFocus());
    type(app.window, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
    QObject* menu = nullptr;
    REQUIRE(settle([&] {
        menu = app.window->findChild<QObject*>(QStringLiteral("trackPaneMenu"));
        return menu != nullptr && menu->property("opened").toBool();
    }));
    QObject* remove = menu->findChild<QObject*>(QStringLiteral("trackRowRemove"));
    REQUIRE(remove != nullptr);
    REQUIRE(QMetaObject::invokeMethod(remove, "triggered"));
    REQUIRE(QMetaObject::invokeMethod(menu, "close"));
    REQUIRE(settle([&] { return app.score->tracks().size() == 1 && !app.score->busy(); }));
    letPopupsFinish();
    INFO("the keyboard is with " << holderIn(app.window));
    CHECK_FALSE(app.view->hasActiveFocus());
    const QString undo = app.score->undoName();
    type(app.window, Qt::Key_7, Qt::NoModifier, QStringLiteral("7"));
    CHECK(app.score->undoName() == undo);
}

TEST_CASE("Keyboard: a symbol taken off by its chip leaves it in the field that finds them",
          "[app][keyboard]") {
    const App app;
    app.window->resize(1300, 860);
    type(app.window, Qt::Key_5, Qt::NoModifier, QStringLiteral("5"));
    type(app.window, Qt::Key_P, Qt::NoModifier, QStringLiteral("p"));
    QQuickItem* off = nullptr;
    REQUIRE(settle([&] {
        off = shownIn(app.window->contentItem(), QStringLiteral("chipOff-palm-mute"));
        return off != nullptr;
    }));
    off->forceActiveFocus(Qt::TabFocusReason);
    letPopupsFinish();
    REQUIRE(off->hasActiveFocus());
    type(app.window, Qt::Key_Space, Qt::NoModifier, QStringLiteral(" "));
    CHECK(settle([&] {
        const QQuickItem* now = app.window->activeFocusItem();
        return now != nullptr && now->objectName() == QStringLiteral("findSymbol");
    }));
    INFO("the keyboard is in " << holderIn(app.window));
    CHECK(shownIn(app.window->contentItem(), QStringLiteral("chipOff-palm-mute")) == nullptr);
}

TEST_CASE("Keyboard: F2 on a track in view is its name's, not the note effects'",
          "[app][keyboard]") {
    const App app;
    app.window->resize(1300, 860);
    const auto* layout = app.window->findChild<PanelLayout*>(QStringLiteral("panelLayout"));
    REQUIRE(layout != nullptr);
    const auto effectsOpen = [&] {
        return layout->noteEffects()->property("open").toBool();
    };
    REQUIRE(QMetaObject::invokeMethod(app.window, "togglePanel",
                                      Q_ARG(QString, QStringLiteral("sight"))));
    QQuickItem* row = nullptr;
    REQUIRE(settle([&] {
        row = shownIn(app.window->contentItem(), QStringLiteral("sightRow"));
        return row != nullptr;
    }));
    letPopupsFinish();
    const bool before = effectsOpen();
    row->forceActiveFocus(Qt::TabFocusReason);
    REQUIRE(row->hasActiveFocus());
    type(app.window, Qt::Key_F2);
    CHECK(settle([&] {
        const QQuickItem* now = app.window->activeFocusItem();
        return now != nullptr && now->objectName() == QStringLiteral("sightRowNameField");
    }));
    INFO("the keyboard is with " << holderIn(app.window));
    CHECK(effectsOpen() == before);
}

TEST_CASE("Keyboard: Undo in a field is the song's until something is typed in it",
          "[app][keyboard]") {
    const App app;
    type(app.window, Qt::Key_I, Qt::ControlModifier);
    QQuickItem* field = nullptr;
    REQUIRE(settle([&] {
        field = shownIn(app.window->contentItem(), QStringLiteral("songArtist"));
        return field != nullptr;
    }));
    const auto text = [field] {
        return field->property("text").toString();
    };
    field->forceActiveFocus(Qt::TabFocusReason);
    REQUIRE(field->hasActiveFocus());
    const auto undo = [&app] {
        type(app.window, Qt::Key_Z, Qt::ControlModifier);
    };

    // Typed and not written yet: the field's own.
    type(app.window, Qt::Key_A, Qt::ShiftModifier, QStringLiteral("A"));
    REQUIRE(text() == QStringLiteral("A"));
    undo();
    CHECK(text().isEmpty());
    CHECK(app.score->artist().isEmpty());

    // Written by Enter: the song's, and the field follows.
    type(app.window, Qt::Key_A, Qt::ShiftModifier, QStringLiteral("A"));
    type(app.window, Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"));
    REQUIRE(settle([&] { return app.score->artist() == QStringLiteral("A"); }));
    letPopupsFinish();
    undo();
    CHECK(settle([&] { return app.score->artist().isEmpty(); }));
    CHECK(settle([&] { return text().isEmpty(); }));
    CHECK(app.score->canRedo());
    CHECK(field->hasActiveFocus());
    type(app.window, Qt::Key_Y, Qt::ControlModifier);
    CHECK(settle([&] { return app.score->artist() == QStringLiteral("A"); }));
    CHECK(settle([&] { return text() == QStringLiteral("A"); }));

    // What is typed after that is the field's again.
    type(app.window, Qt::Key_B, Qt::NoModifier, QStringLiteral("b"));
    REQUIRE(text() == QStringLiteral("Ab"));
    undo();
    CHECK(text() == QStringLiteral("A"));
    CHECK(app.score->artist() == QStringLiteral("A"));
    // Undone back to what the Enter wrote, the next is the song's.
    undo();
    CHECK(settle([&] { return app.score->artist().isEmpty(); }));
    REQUIRE(app.score->canRedo());

    // Redo leaves alone what is typed and not written.
    REQUIRE(settle([&] { return text().isEmpty(); }));
    type(app.window, Qt::Key_X, Qt::NoModifier, QStringLiteral("x"));
    type(app.window, Qt::Key_Y, Qt::ControlModifier);
    letPopupsFinish();
    CHECK(text() == QStringLiteral("x"));
    CHECK(app.score->artist().isEmpty());

    // What was deleted comes back, also when that left the field as it was.
    type(app.window, Qt::Key_A, Qt::ControlModifier);
    type(app.window, Qt::Key_Delete);
    REQUIRE(text().isEmpty());
    undo();
    CHECK(text() == QStringLiteral("x"));

    // Written by leaving the field: the song's, once back in it.
    const auto leaveAndComeBack = [&] {
        type(app.window, Qt::Key_Tab, Qt::NoModifier, QStringLiteral("\t"));
        REQUIRE_FALSE(field->hasActiveFocus());
        field->forceActiveFocus(Qt::TabFocusReason);
        REQUIRE(field->hasActiveFocus());
    };
    leaveAndComeBack();
    REQUIRE(app.score->artist() == QStringLiteral("x"));
    undo();
    CHECK(settle([&] { return app.score->artist().isEmpty(); }));
    CHECK(settle([&] { return text().isEmpty(); }));

    // Redo goes where the last Undo went, and not to what was given up here.
    type(app.window, Qt::Key_Y, Qt::ControlModifier);
    REQUIRE(settle([&] { return text() == QStringLiteral("x"); }));
    type(app.window, Qt::Key_B, Qt::NoModifier, QStringLiteral("b"));
    undo();
    REQUIRE(text() == QStringLiteral("x"));
    undo();
    REQUIRE(settle([&] { return app.score->artist().isEmpty(); }));
    type(app.window, Qt::Key_Y, Qt::ControlModifier);
    CHECK(settle([&] { return app.score->artist() == QStringLiteral("x"); }));
    CHECK(settle([&] { return text() == QStringLiteral("x"); }));
}

TEST_CASE("Keyboard: Undo in a field of another edit leaves what was typed in it given up",
          "[app][keyboard]") {
    const App app;
    app.score->typeDigit(5);
    REQUIRE(settle([&] { return !app.score->busy(); }));
    type(app.window, Qt::Key_I, Qt::ControlModifier);
    QQuickItem* field = nullptr;
    REQUIRE(settle([&] {
        field = shownIn(app.window->contentItem(), QStringLiteral("songArtist"));
        return field != nullptr;
    }));
    field->forceActiveFocus(Qt::TabFocusReason);
    type(app.window, Qt::Key_B, Qt::NoModifier, QStringLiteral("b"));
    type(app.window, Qt::Key_Z, Qt::ControlModifier); // the field's
    REQUIRE(field->property("text").toString().isEmpty());
    REQUIRE_FALSE(app.score->canRedo());
    type(app.window, Qt::Key_Z, Qt::ControlModifier); // the fret
    REQUIRE(settle([&] { return app.score->canRedo(); }));
    type(app.window, Qt::Key_Y, Qt::ControlModifier);
    CHECK(settle([&] { return !app.score->canRedo(); }));
    CHECK(field->property("text").toString().isEmpty());
    type(app.window, Qt::Key_Tab, Qt::NoModifier, QStringLiteral("\t"));
    CHECK(app.score->artist().isEmpty());
}

TEST_CASE("Keyboard: Escape in a field of the song gives up what was typed", "[app][keyboard]") {
    const App app;
    app.score->setArtist(QStringLiteral("A"));
    type(app.window, Qt::Key_I, Qt::ControlModifier);
    const auto field = [&](const char* name) {
        QQuickItem* found = nullptr;
        INFO(name);
        REQUIRE(settle([&] {
            found = shownIn(app.window->contentItem(), QString::fromLatin1(name));
            return found != nullptr;
        }));
        return found;
    };
    const auto giveUp = [&](QQuickItem* in) {
        const QString before = in->property("text").toString();
        in->forceActiveFocus(Qt::TabFocusReason);
        REQUIRE(in->hasActiveFocus());
        type(app.window, Qt::Key_B, Qt::NoModifier, QStringLiteral("b"));
        REQUIRE(in->property("text").toString() != before);
        type(app.window, Qt::Key_Escape);
        CHECK(in->property("text").toString() == before);
        app.view->forceActiveFocus();
        letPopupsFinish();
        CHECK(in->property("text").toString() == before);
    };
    QQuickItem* artist = field("songArtist");
    giveUp(artist);
    CHECK(app.score->artist() == QStringLiteral("A"));
    // It goes on following the song.
    app.score->setArtist(QStringLiteral("C"));
    CHECK(artist->property("text").toString() == QStringLiteral("C"));

    field("songNotesPart")->setProperty("open", true);
    giveUp(field("songNotes"));
    CHECK(app.score->credits().value(8).isEmpty());
}

TEST_CASE("Keyboard: what is typed in a field goes into the song with a command and as it closes",
          "[app][keyboard]") {
    const App app;
    auto* documents = app.window->findChild<DocumentSet*>(QStringLiteral("documents"));
    REQUIRE(documents != nullptr);
    type(app.window, Qt::Key_I, Qt::ControlModifier);
    QQuickItem* field = nullptr;
    REQUIRE(settle([&] {
        field = shownIn(app.window->contentItem(), QStringLiteral("songArtist"));
        return field != nullptr;
    }));
    field->forceActiveFocus(Qt::TabFocusReason);
    type(app.window, Qt::Key_A, Qt::NoModifier, QStringLiteral("a"));
    REQUIRE(app.score->artist().isEmpty());

    // The key of a command, which leaves the field the keyboard.
    type(app.window, Qt::Key_0, Qt::ControlModifier);
    CHECK(app.score->artist() == QStringLiteral("a"));
    CHECK(field->hasActiveFocus());

    // Saved with its key.
    documents->saveTo(app.score,
                      QUrl::fromLocalFile(app.dir.filePath(QStringLiteral("typed.ghost"))));
    REQUIRE(settle([&] { return app.score->savesInPlace() && !app.score->modified(); }));
    REQUIRE(field->hasActiveFocus());
    auto* bar = app.window->findChild<QObject*>(QStringLiteral("commandBar"));
    REQUIRE(bar != nullptr);
    CHECK_FALSE(bar->property("unsaved").toBool());
    type(app.window, Qt::Key_B, Qt::NoModifier, QStringLiteral("b"));
    CHECK(bar->property("unsaved").toBool());
    type(app.window, Qt::Key_S, Qt::ControlModifier);
    CHECK(app.score->artist() == QStringLiteral("ab"));
    CHECK(settle([&] { return !app.score->modified() && !app.score->saving(); }));
    CHECK_FALSE(bar->property("unsaved").toBool());

    // The window closed asks first.
    type(app.window, Qt::Key_C, Qt::NoModifier, QStringLiteral("c"));
    app.window->close();
    CHECK(app.window->isVisible());
    CHECK(app.score->artist() == QStringLiteral("abc"));
    CHECK(settle([&] { return shown(app.named(QStringLiteral("unsavedDialog"))); }));
}

TEST_CASE("Keyboard: a number typed goes into its song before its card or its song goes",
          "[app][keyboard]") {
    const App app;
    auto* documents = app.window->findChild<DocumentSet*>(QStringLiteral("documents"));
    REQUIRE(documents != nullptr);
    documents->newSong(QStringLiteral("electric-guitar"));
    ScoreDocument* score = documents->current();
    REQUIRE(score != app.score);
    REQUIRE(settle([&] { return score->pageCount() > 0 && !score->busy(); }));
    type(app.window, Qt::Key_I, Qt::ControlModifier);
    const auto item = [&](const char* name) {
        QQuickItem* found = nullptr;
        INFO(name);
        REQUIRE(settle([&] {
            found = shownIn(app.window->contentItem(), QString::fromLatin1(name));
            return found != nullptr;
        }));
        return found;
    };
    item("songTempoTile");
    letPopupsFinish(); // the panel slides in
    const auto typeTempo = [&](const char* number) {
        press(app.window, item("songTempoTile"));
        item("songTempo");
        for (const char* digit = number; *digit != 0; ++digit) {
            type(app.window, static_cast<Qt::Key>(*digit), Qt::NoModifier,
                 QString(QLatin1Char(*digit)));
        }
    };
    // Its card is under the tiles from the start: until the next frame, a press on
    // another tile would be taken for one in the box.
    const QQuickItem* tile = item("songTempoTile");
    click(app.window, sceneCentre(tile));
    const QQuickItem* box = shownIn(app.window->contentItem(), QStringLiteral("songTempo"));
    REQUIRE(box != nullptr);
    CHECK(box->mapToScene(QPointF()).y() >= tile->mapToScene(QPointF(0, tile->height())).y());
    press(app.window, tile);
    // Another tile, which changes the card, and its own, which closes it.
    typeTempo("137");
    press(app.window, item("songTimeTile"));
    CHECK(score->tempo() == 137.0);
    typeTempo("93");
    press(app.window, item("songTempoTile"));
    CHECK(shownIn(app.window->contentItem(), QStringLiteral("songTempo")) == nullptr);
    CHECK(score->tempo() == 93.0);
    // Escape gives it up.
    typeTempo("150");
    type(app.window, Qt::Key_Escape);
    CHECK(score->tempo() == 93.0);
    // The key of another song.
    typeTempo("88");
    type(app.window, Qt::Key_Tab, Qt::ControlModifier);
    REQUIRE(documents->current() == app.score);
    CHECK(score->tempo() == 88.0);
    CHECK(app.score->tempo() == 120.0);
}

TEST_CASE("Keyboard: what is typed in a field is written before what is pressed beside it",
          "[app][keyboard]") {
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import QtQuick.Controls
        import Ghostnote.App
        ApplicationWindow {
            id: window
            property string name: "Intro"
            property string log
            width: 400
            height: 300
            visible: true
            Column {
                Field {
                    objectName: "writes"
                    text: window.name
                    writesOnLeaving: true
                    onEditingFinished: window.log += "wrote " + text + ";"
                    Keys.onEscapePressed: text = Qt.binding(() => window.name)
                }
                Field {
                    objectName: "asks"
                    onEditingFinished: window.log += "asked;"
                }
                TextButton {
                    objectName: "next"
                    text: "Next"
                    onClicked: {
                        window.log += "pressed;";
                        window.name = window.name === "Verse" ? "Coda" : "Verse";
                    }
                }
            }
            WindowKeyboard { overlay: window.Overlay.overlay }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> object(component.create());
    auto* window = qobject_cast<QQuickWindow*>(object.get());
    REQUIRE(window != nullptr);
    REQUIRE(focused(window));
    const auto named = [window](const char* name) {
        auto* item = window->findChild<QQuickItem*>(QLatin1StringView(name));
        REQUIRE(item != nullptr);
        return item;
    };
    // What happened since it was last asked.
    const auto log = [window] {
        const QString all = window->property("log").toString();
        window->setProperty("log", QString());
        return all;
    };
    auto* field = named("writes");
    const auto* next = named("next");
    field->forceActiveFocus(Qt::TabFocusReason);
    type(window, Qt::Key_End);
    type(window, Qt::Key_1, Qt::NoModifier, QStringLiteral("1"));
    const QString typed = field->property("text").toString();
    REQUIRE(typed.endsWith(QLatin1Char('1')));

    // A press in it only moves its cursor.
    press(window, field);
    CHECK(log().isEmpty());
    press(window, next);
    CHECK(log() == QStringLiteral("wrote %1;pressed;").arg(typed));
    CHECK(field->property("text").toString() == QStringLiteral("Verse"));
    CHECK(field->hasActiveFocus());
    // Once in the field again, so that two presses are no double click.
    press(window, field);
    press(window, next);
    CHECK(log() == QStringLiteral("pressed;"));

    // Given up with Escape, there is nothing to write.
    type(window, Qt::Key_2, Qt::NoModifier, QStringLiteral("2"));
    REQUIRE(field->property("text").toString() != QStringLiteral("Coda"));
    type(window, Qt::Key_Escape);
    press(window, field);
    press(window, next);
    CHECK(log() == QStringLiteral("pressed;"));

    // Nor has one that does not write as it is left.
    press(window, named("asks"));
    log();
    type(window, Qt::Key_3, Qt::NoModifier, QStringLiteral("3"));
    press(window, next);
    CHECK(log() == QStringLiteral("pressed;"));
}

TEST_CASE("Keyboard: Undo in a written field goes to the card that takes it", "[app][keyboard]") {
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import QtQuick.Controls
        import Ghostnote.App
        ApplicationWindow {
            id: window
            property int undone: 0
            property int redone: 0
            width: 400
            height: 300
            visible: true
            FocusScope {
                anchors.fill: parent
                Keys.onShortcutOverride: event => event.accepted = event.matches(StandardKey.Undo)
                                                                   || event.matches(StandardKey.Redo)
                Keys.onPressed: event => {
                    if (event.matches(StandardKey.Undo))
                        ++window.undone;
                    else if (event.matches(StandardKey.Redo))
                        ++window.redone;
                }
                Field {
                    objectName: "writes"
                    writesOnLeaving: true
                }
                Field { objectName: "refused" }
                Field {
                    objectName: "own"
                    property int asked: 0
                    Keys.onPressed: event => {
                        event.accepted = event.matches(StandardKey.Undo)
                                         || event.matches(StandardKey.Redo);
                        if (event.accepted)
                            ++asked;
                    }
                }
            }
            WindowKeyboard { overlay: window.Overlay.overlay }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> object(component.create());
    auto* window = qobject_cast<QQuickWindow*>(object.get());
    REQUIRE(window != nullptr);
    REQUIRE(focused(window));
    auto* field = window->findChild<QQuickItem*>(QStringLiteral("writes"));
    REQUIRE(field != nullptr);
    field->forceActiveFocus(Qt::TabFocusReason);

    // Typed and not written yet: the field's own.
    type(window, Qt::Key_9, Qt::NoModifier, QStringLiteral("9"));
    type(window, Qt::Key_Z, Qt::ControlModifier);
    CHECK(field->property("text").toString().isEmpty());
    CHECK(window->property("undone").toInt() == 0);

    type(window, Qt::Key_9, Qt::NoModifier, QStringLiteral("9"));
    type(window, Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"));
    letPopupsFinish();
    type(window, Qt::Key_Z, Qt::ControlModifier);
    CHECK(window->property("undone").toInt() == 1);
    type(window, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
    CHECK(window->property("redone").toInt() == 1);
    CHECK(field->property("text").toString() == QStringLiteral("9"));

    // One that writes only with its Enter, which may have been refused: its text.
    auto* refused = window->findChild<QQuickItem*>(QStringLiteral("refused"));
    REQUIRE(refused != nullptr);
    refused->forceActiveFocus(Qt::TabFocusReason);
    type(window, Qt::Key_9, Qt::NoModifier, QStringLiteral("9"));
    type(window, Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"));
    letPopupsFinish();
    type(window, Qt::Key_Z, Qt::ControlModifier);
    CHECK(refused->property("text").toString().isEmpty());

    // One with a use of its own for the keys, as the lyrics have.
    auto* own = window->findChild<QQuickItem*>(QStringLiteral("own"));
    REQUIRE(own != nullptr);
    own->forceActiveFocus(Qt::TabFocusReason);
    type(window, Qt::Key_Z, Qt::ControlModifier);
    type(window, Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
    CHECK(own->property("asked").toInt() == 2);
    CHECK(window->property("undone").toInt() == 1);
    CHECK(window->property("redone").toInt() == 1);
}

TEST_CASE("Keyboard: a tempo typed far down the list is written and the row pressed is that row",
          "[app][keyboard]") {
    ScoreDocument document;
    document.newSong(QStringLiteral("electric-guitar"));
    document.setMeasureCount(12);
    for (int measure = 1; measure < 12; ++measure) {
        document.setTempoFrom(measure, 100.0 + measure);
    }
    REQUIRE(settle([&] { return !document.busy(); }));
    TempoMapModel map;
    map.setDocument(&document);
    map.setActive(true);
    REQUIRE(map.rowCount() == 12);

    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import QtQuick.Controls
        import Ghostnote.App
        ApplicationWindow {
            id: window
            required property TempoMapModel map
            width: 600
            height: 400
            visible: true
            TempoPointList { width: 560; map: window.map; expanded: true }
            WindowKeyboard { overlay: window.Overlay.overlay }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> object(component.createWithInitialProperties(
        {{QStringLiteral("map"), QVariant::fromValue(&map)}}));
    auto* window = qobject_cast<QQuickWindow*>(object.get());
    REQUIRE(window != nullptr);
    REQUIRE(focused(window));
    auto* table = window->findChild<QQuickItem*>(QStringLiteral("tempoMapTable"));
    REQUIRE(table != nullptr);
    REQUIRE(settle([&] { return table->property("count").toInt() == 12 && table->height() > 0; }));
    REQUIRE(QMetaObject::invokeMethod(table, "positionViewAtEnd"));
    letPopupsFinish();
    const auto* rows = table->property("contentItem").value<QQuickItem*>();
    REQUIRE(rows != nullptr);
    const auto rowOf = [rows](int index) -> QQuickItem* {
        for (QQuickItem* row : rows->childItems()) {
            const QVariant at = row->property("index");
            if (at.isValid() && at.toInt() == index && row->isVisible()) {
                return row;
            }
        }
        return nullptr;
    };
    QQuickItem* edited = rowOf(8);
    REQUIRE(edited != nullptr);
    REQUIRE(rowOf(10) != nullptr);
    const auto* bin = shownIn(rowOf(10), QStringLiteral("tempoMapRemoveRow"));
    REQUIRE(bin != nullptr);

    REQUIRE(QMetaObject::invokeMethod(edited, "editBpm"));
    type(window, Qt::Key_7, Qt::NoModifier, QStringLiteral("7"));
    type(window, Qt::Key_7, Qt::NoModifier, QStringLiteral("7"));
    press(window, bin);
    REQUIRE(settle([&] { return map.rowCount() == 11 && !document.busy(); }));
    const auto valueOf = [&map](int row, int role) {
        return map.data(map.index(row, 0), role);
    };
    CHECK(valueOf(8, TempoMapModel::WrittenBpmTextRole).toString() == QStringLiteral("77"));
    CHECK(valueOf(9, TempoMapModel::MeasureIndexRole).toInt() == 9);
    CHECK(valueOf(10, TempoMapModel::MeasureIndexRole).toInt() == 11);
}

TEST_CASE("Keyboard: a number typed in place gives it back with the ring it had",
          "[app][keyboard]") {
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import QtQuick.Controls
        import Ghostnote.App
        ApplicationWindow {
            id: window
            width: 300
            height: 200
            visible: true
            MixValue {
                objectName: "value"
                width: 60
                height: 24
                value: 0.8
                tint: "red"
            }
            WindowKeyboard { overlay: window.Overlay.overlay }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> object(component.create());
    auto* window = qobject_cast<QQuickWindow*>(object.get());
    REQUIRE(window != nullptr);
    REQUIRE(focused(window));
    auto* value = window->findChild<QQuickItem*>(QStringLiteral("value"));
    const auto* input = window->findChild<QQuickItem*>(QStringLiteral("editVolumeValue"));
    REQUIRE(value != nullptr);
    REQUIRE(input != nullptr);
    for (const bool ring : {true, false}) {
        for (const Qt::Key key : {Qt::Key_Return, Qt::Key_Escape}) {
            INFO("ring " << ring << ", key " << key);
            value->setFocus(false);
            value->forceActiveFocus(ring ? Qt::TabFocusReason : Qt::OtherFocusReason);
            REQUIRE(value->property("visualFocus").toBool() == ring);
            REQUIRE(QMetaObject::invokeMethod(value, "edit"));
            REQUIRE(input->hasActiveFocus());
            type(window, key);
            letPopupsFinish();
            CHECK(value->hasActiveFocus());
            CHECK(value->property("visualFocus").toBool() == ring);
        }
    }
}

TEST_CASE("Keyboard: Undo in the notes of the song is theirs, whatever Enter adds",
          "[app][keyboard]") {
    const App app;
    app.score->typeDigit(5);
    REQUIRE(settle([&] { return !app.score->busy(); }));
    REQUIRE(app.score->canUndo());
    type(app.window, Qt::Key_I, Qt::ControlModifier);
    QQuickItem* part = nullptr;
    REQUIRE(settle([&] {
        part = shownIn(app.window->contentItem(), QStringLiteral("songNotesPart"));
        return part != nullptr;
    }));
    part->setProperty("open", true);
    QQuickItem* notes = nullptr;
    REQUIRE(settle([&] {
        notes = shownIn(app.window->contentItem(), QStringLiteral("songNotes"));
        return notes != nullptr;
    }));
    const auto text = [notes] {
        return notes->property("text").toString();
    };
    notes->forceActiveFocus(Qt::TabFocusReason);
    REQUIRE(notes->hasActiveFocus());
    type(app.window, Qt::Key_A, Qt::NoModifier, QStringLiteral("a"));
    type(app.window, Qt::Key_Return, Qt::NoModifier, QStringLiteral("\r"));
    REQUIRE(text() == QStringLiteral("a\n"));
    letPopupsFinish();
    type(app.window, Qt::Key_Z, Qt::ControlModifier);
    letPopupsFinish();
    CHECK(text() != QStringLiteral("a\n"));
    CHECK_FALSE(app.score->canRedo()); // the fret stays
    CHECK(app.score->canUndo());

    // Until they are left, which writes them.
    type(app.window, Qt::Key_B, Qt::NoModifier, QStringLiteral("b"));
    const QString written = text();
    type(app.window, Qt::Key_Tab, Qt::ShiftModifier);
    REQUIRE_FALSE(notes->hasActiveFocus());
    notes->forceActiveFocus(Qt::TabFocusReason);
    REQUIRE(text() == written);
    type(app.window, Qt::Key_Z, Qt::ControlModifier);
    CHECK(settle([&] { return app.score->canRedo(); }));
    CHECK(settle([&] { return text() != written; }));
}

TEST_CASE("Keyboard: Tab walks a list's rows in their order, those without a place yet last",
          "[app][keyboard]") {
    QQuickItem list;
    const auto add = [&list](double y, double z) {
        auto* item = new QQuickItem(&list); // the list's, which deletes it
        item->setY(y);
        item->setZ(z);
        return item;
    };
    QQuickItem* const making = add(0.0, 1.0);
    QQuickItem* const second = add(60.0, 1.0);
    QQuickItem* const heading = add(0.0, 2.0);
    QQuickItem* const first = add(30.0, 1.0);
    // Made before the row that has no place yet.
    heading->stackBefore(making);
    // What lights the second row up is under it, at its place.
    QQuickItem* const light = add(60.0, 0.0);
    light->stackBefore(second);

    TabOrder().byPosition(&list);
    CHECK(list.childItems() == QList<QQuickItem*>({heading, first, light, second, making}));

    // Placed, it goes where it stands.
    making->setY(45.0);
    TabOrder().byPosition(&list);
    CHECK(list.childItems() == QList<QQuickItem*>({heading, first, making, light, second}));
}

TEST_CASE("Keyboard: Undo's key gives back what is dragged also with nothing to undo",
          "[app][keyboard]") {
    const App app;
    app.score->typeDigit(5);
    REQUIRE(settle([&] { return !app.score->busy(); }));
    app.score->undo();
    REQUIRE_FALSE(app.score->canUndo());
    REQUIRE(app.score->canRedo());
    // What holds a drag gives it up when told (HeldDrag).
    int told = 0;
    const QObject scope;
    QObject::connect(app.score, &ScoreDocument::historyStepping, &scope, [&told] { ++told; });
    type(app.window, Qt::Key_Z, Qt::ControlModifier);
    CHECK(told == 1);
    CHECK(app.score->canRedo());
}

TEST_CASE("Keyboard: Space, Enter and Down open the menu Tab reached on the menu bar",
          "[app][keyboard]") {
    const App app;
    const auto fileMenu = [&app] {
        const QObject* menu = app.named(QStringLiteral("fileMenu"));
        REQUIRE(menu != nullptr);
        return menu->property("visible").toBool();
    };
    // The bar's first menu.
    QQuickItem* item = nullptr;
    const auto find = [&item](const auto& self, const QQuickItem* from) -> void {
        for (QQuickItem* child : from->childItems()) {
            if (item == nullptr && child->inherits("QQuickMenuBarItem")) {
                item = child;
            }
            self(self, child);
        }
    };
    find(find, app.window->contentItem());
    if (item == nullptr) {
        find(find, app.window->contentItem()->parentItem());
    }
    REQUIRE(item != nullptr);
    item->forceActiveFocus(Qt::TabFocusReason);
    letPopupsFinish();
    // Closed, it gives the keyboard back to its name with the ring.
    for (const auto& [key, text] :
         {std::pair{Qt::Key_Space, QStringLiteral(" ")},
          std::pair{Qt::Key_Return, QStringLiteral("\r")}, std::pair{Qt::Key_Down, QString()}}) {
        INFO("key " << static_cast<int>(key));
        REQUIRE(item->hasActiveFocus());
        REQUIRE_FALSE(fileMenu());
        type(app.window, key, Qt::NoModifier, text);
        CHECK(settle([&] { return fileMenu(); }));
        type(app.window, Qt::Key_Escape);
        CHECK(settle([&] { return !fileMenu(); }));
        letPopupsFinish();
        CHECK(item->hasActiveFocus());
        CHECK(item->property("visualFocus").toBool());
    }
}

TEST_CASE("Lower panel: a narrow one keeps its tabs, its tools and its own buttons in view",
          "[app][lower-panel]") {
    const App app;
    app.window->resize(760, 700);
    type(app.window, Qt::Key_F3);
    const QQuickItem* content = app.window->contentItem();
    REQUIRE(settle([&] {
        const QQuickItem* head = shownIn(content, QStringLiteral("lowerHead"));
        return head != nullptr && app.window->width() == 760 && head->width() > 0;
    }));
    for (const char* name : {"lowerTabTracks", "lowerTabEffects", "rollShowButton", "lowerFold",
                             "lowerPanelMenuButton"}) {
        INFO(name);
        const QQuickItem* button = shownIn(content, QString::fromLatin1(name));
        REQUIRE(button != nullptr);
        CHECK(button->mapToItem(content, QPointF()).x() >= 0.0);
        CHECK(button->mapToItem(content, QPointF(button->width(), 0)).x() <= 760.0);
    }
}

TEST_CASE("Panel menu: asked for on a panel, it has only what no drag does", "[app][panels]") {
    const App app;
    type(app.window, Qt::Key_F3);
    const QQuickItem* content = app.window->contentItem();
    QQuickItem* button = nullptr;
    REQUIRE(settle([&] {
        button = shownIn(content, QStringLiteral("lowerPanelMenuButton"));
        return button != nullptr;
    }));
    QObject* menu = app.named(QStringLiteral("panelMenu"));
    const QObject* state = app.named(QStringLiteral("lowerPanelState"));
    REQUIRE((menu != nullptr && state != nullptr));
    // Its rows that show, by name.
    const auto rows = [menu] {
        QList<QQuickItem*> found;
        for (int at = 0; at < menu->property("count").toInt(); ++at) {
            QQuickItem* row = nullptr;
            QMetaObject::invokeMethod(menu, "itemAt", Q_RETURN_ARG(QQuickItem*, row),
                                      Q_ARG(int, at));
            if (row != nullptr && row->isVisible() && !row->objectName().isEmpty()) {
                found << row;
            }
        }
        return found;
    };
    const auto names = [&rows] {
        QStringList found;
        for (const QQuickItem* row : rows()) {
            found << row->objectName();
        }
        return found;
    };
    REQUIRE(QMetaObject::invokeMethod(button, "clicked"));
    REQUIRE(settle([&] { return shown(menu); }));
    REQUIRE(names() == QStringList{QStringLiteral("panelMenuWindow"),
                                   QStringLiteral("panelMenuWide"), QStringLiteral("panelMenuTall"),
                                   QStringLiteral("panelMenuSettings")});
    // The lower panel spans the window until told otherwise.
    CHECK(rows()[1]->property("chosen").toBool());
    QQuickItem* tall = rows()[2];
    REQUIRE(QMetaObject::invokeMethod(tall, "triggered"));
    CHECK(state->property("overScore").toBool());
    CHECK(tall->property("chosen").toBool());
    REQUIRE(QMetaObject::invokeMethod(tall, "triggered"));
    CHECK_FALSE(state->property("overScore").toBool());
    REQUIRE(QMetaObject::invokeMethod(menu, "close"));
    REQUIRE(settle([&] { return !shown(menu); }));

    // A side panel's, from its button on the rail.
    REQUIRE(QMetaObject::invokeMethod(app.window, "openPanelMenu",
                                      Q_ARG(QString, QStringLiteral("song")),
                                      Q_ARG(QQuickItem*, button)));
    REQUIRE(settle([&] { return shown(menu); }));
    CHECK(names() ==
          QStringList{QStringLiteral("panelMenuWindow"), QStringLiteral("panelMenuReset")});
}

TEST_CASE("Keyboard: what is hidden or cannot be used loses it to the window's home",
          "[app][keyboard]") {
    const SmallWindow tiny;
    auto* side = tiny.window->findChild<QQuickItem*>(QStringLiteral("side"));
    REQUIRE(side != nullptr);
    tiny.field->forceActiveFocus();
    letPopupsFinish();
    side->setVisible(false);
    CHECK(settle([&] { return tiny.home->hasActiveFocus(); }));
    side->setVisible(true);

    tiny.field->forceActiveFocus();
    letPopupsFinish();
    side->setEnabled(false);
    CHECK(settle([&] { return tiny.home->hasActiveFocus(); }));

    // Hidden while a popup has it, it is not given back.
    side->setEnabled(true);
    tiny.field->forceActiveFocus();
    QObject* card = tiny.open("card");
    side->setVisible(false);
    REQUIRE(QMetaObject::invokeMethod(card, "close"));
    CHECK(settle([&] { return tiny.home->hasActiveFocus(); }));
}

TEST_CASE("Keyboard: the score's cards leave it with a field gone to as they close",
          "[app][keyboard]") {
    const App app;
    const QQuickItem* field = nullptr;
    REQUIRE(settle([&] {
        field = app.window->findChild<QQuickItem*>(QStringLiteral("findSymbol"));
        return field != nullptr && field->isVisible();
    }));
    REQUIRE(QMetaObject::invokeMethod(app.window, "findSymbol"));
    REQUIRE(settle([&] { return field->hasActiveFocus(); }));

    app.view->forceActiveFocus();
    REQUIRE(QMetaObject::invokeMethod(app.view, "openMeasurePopupAtCaret"));
    QObject* card = app.named(QStringLiteral("measurePopup"));
    REQUIRE(card != nullptr);
    REQUIRE(settle([&] { return card->property("opened").toBool(); }));
    CHECK(hasKeyboard(card));

    REQUIRE(QMetaObject::invokeMethod(card, "close"));
    REQUIRE(QMetaObject::invokeMethod(app.window, "findSymbol"));
    letPopupsFinish();
    INFO("the keyboard is with " << holderIn(app.window));
    CHECK_FALSE(shown(card));
    CHECK(field->hasActiveFocus());

    // Opened from that field, the card gives it to the score, whose caret it is about.
    REQUIRE(QMetaObject::invokeMethod(app.view, "openMeasurePopupAtCaret"));
    REQUIRE(settle([&] { return hasKeyboard(card); }));
    type(app.window, Qt::Key_Escape);
    CHECK(settle([&] { return app.view->hasActiveFocus(); }));
}

TEST_CASE("Keyboard: a click on the score closes a card of the caret", "[app][keyboard]") {
    const App app;
    REQUIRE(QMetaObject::invokeMethod(app.view, "openMeasurePopupAtCaret"));
    const QObject* card = app.named(QStringLiteral("measurePopup"));
    REQUIRE(card != nullptr);
    REQUIRE(settle([&] { return card->property("opened").toBool() && hasKeyboard(card); }));

    // Beside it: the view is far wider than the card.
    const double left = card->property("x").toDouble();
    const double right = left + card->property("width").toDouble();
    const double x = left > app.view->width() - right ? left / 2 : (right + app.view->width()) / 2;
    pressAt(app.window, app.view->mapToScene(QPointF(x, app.view->height() / 2)));
    letPopupsFinish();
    INFO("the keyboard is with " << holderIn(app.window));
    CHECK_FALSE(shown(card));
    CHECK(app.view->hasActiveFocus());
}

TEST_CASE("Keyboard: a list that opens under a still pointer goes on from the choice it has",
          "[app][keyboard]") {
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import QtQuick.Controls
        import Ghostnote.App
        ApplicationWindow {
            width: 300
            height: 400
            visible: true
            Picker { objectName: "beats"; x: 40; y: 180; model: 32; currentIndex: 3 }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> object(component.create());
    auto* window = qobject_cast<QQuickWindow*>(object.get());
    REQUIRE(window != nullptr);
    REQUIRE(focused(window));
    auto* picker = window->findChild<QQuickItem*>(QStringLiteral("beats"));
    REQUIRE(picker != nullptr);
    const auto pointAt = [window](const QPointF& at) {
        qt_handleMouseEvent(window, at, window->mapToGlobal(at), Qt::NoButton, Qt::NoButton,
                            QEvent::MouseMove, Qt::NoModifier, 0);
        letPopupsFinish();
    };
    const QPointF middle =
        picker->mapToScene(QPointF(picker->width() / 2.0, picker->height() / 2.0));
    const auto highlighted = [picker] {
        return picker->property("highlightedIndex").toInt();
    };

    pointAt(middle);
    press(window, picker);
    letPopupsFinish();
    REQUIRE(picker->property("popup").value<QObject*>()->property("opened").toBool());
    pointAt(middle);
    CHECK(highlighted() == 3);
    type(window, Qt::Key_Up);
    CHECK(highlighted() == 2);

    pointAt(middle + QPointF(0, 40));
    pointAt(middle + QPointF(0, 42));
    CHECK(highlighted() > 3);
}

TEST_CASE("Keyboard: a view scrolls to what Tab reaches, and not to what is pressed",
          "[app][keyboard]") {
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import QtQuick.Controls
        import Ghostnote.App
        ApplicationWindow {
            width: 300
            height: 200
            visible: true
            Flickable {
                objectName: "view"
                anchors.fill: parent
                contentHeight: 600
                ScrollBar.vertical: Scroll {}
                Item { objectName: "top"; width: 20; height: 20 }
                Rectangle {
                    objectName: "handle"
                    y: 180; width: 100; height: 60
                    MouseArea {
                        anchors.fill: parent
                        onPressed: parent.forceActiveFocus(Qt.MouseFocusReason)
                    }
                }
            }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> object(component.create());
    auto* window = qobject_cast<QQuickWindow*>(object.get());
    REQUIRE(window != nullptr);
    REQUIRE(focused(window));
    const auto item = [window](const char* name) {
        auto* found = window->findChild<QQuickItem*>(QString::fromLatin1(name));
        REQUIRE(found != nullptr);
        return found;
    };
    const QQuickItem* view = item("view");
    item("top")->forceActiveFocus(Qt::TabFocusReason);

    // The handle is cut by the edge: it stays where the pointer is.
    pressAt(window, QPointF(50, 190));
    REQUIRE(item("handle")->hasActiveFocus());
    CHECK(view->property("contentY").toReal() == 0.0);

    item("top")->forceActiveFocus(Qt::BacktabFocusReason);
    item("handle")->forceActiveFocus(Qt::TabFocusReason);
    CHECK(view->property("contentY").toReal() >= 40.0);
}

TEST_CASE("Keyboard: a view shows what Tab reaches clear of its heading, and with less room",
          "[app][keyboard]") {
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import QtQuick.Controls
        import Ghostnote.App
        ApplicationWindow {
            width: 300
            height: 200
            visible: true
            Flickable {
                objectName: "view"
                width: parent.width
                height: 200
                contentHeight: 600
                ScrollBar.vertical: Scroll { head: 40 }
                Item { objectName: "first"; y: 60; width: 20; height: 20 }
                Item { objectName: "second"; y: 300; width: 20; height: 30 }
            }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> object(component.create());
    auto* window = qobject_cast<QQuickWindow*>(object.get());
    REQUIRE(window != nullptr);
    REQUIRE(focused(window));
    const auto item = [window](const char* name) {
        auto* found = window->findChild<QQuickItem*>(QString::fromLatin1(name));
        REQUIRE(found != nullptr);
        return found;
    };
    QQuickItem* view = item("view");
    const auto at = [view] {
        return view->property("contentY").toReal();
    };
    item("second")->forceActiveFocus(Qt::TabFocusReason);
    CHECK(at() == 138.0); // 330 and 8 more at the foot

    // What takes room under it leaves it in sight.
    view->setHeight(150);
    CHECK(at() == 188.0);
    // Scrolled from there by hand, it is left alone.
    view->setProperty("contentY", 100.0);
    view->setHeight(120);
    CHECK(at() == 100.0);

    // Going back, it stands under the heading and not behind it.
    item("first")->forceActiveFocus(Qt::BacktabFocusReason);
    CHECK(at() == 12.0);
}

TEST_CASE("Keyboard: a panel's own window takes it from what is hidden", "[app][keyboard]") {
    QQmlEngine engine;
    QQmlComponent component(&engine);
    component.setData(R"(
        import QtQuick
        import Ghostnote.App
        PanelWindow {
            panel: "song"
            TextInput { objectName: "field"; y: 60; width: 200; height: 30 }
        }
    )",
                      QUrl());
    INFO(component.errorString().toStdString());
    REQUIRE(component.isReady());
    const std::unique_ptr<QObject> object(component.create());
    auto* window = qobject_cast<QQuickWindow*>(object.get());
    REQUIRE(window != nullptr);
    REQUIRE(focused(window));
    auto* field = window->findChild<QQuickItem*>(QStringLiteral("field"));
    const auto* slot = window->findChild<QQuickItem*>(QStringLiteral("panelWindowSlot"));
    REQUIRE(field != nullptr);
    REQUIRE(slot != nullptr);
    field->forceActiveFocus();
    letPopupsFinish();
    REQUIRE(field->hasActiveFocus());

    field->setVisible(false);
    CHECK(settle([&] { return slot->hasActiveFocus(); }));
    CHECK_FALSE(window->property("popupHasKeyboard").toBool());
}
