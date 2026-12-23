// SPDX-License-Identifier: AGPL-3.0-or-later
// Who has the keyboard: what opens takes it and keeps it, what closes gives it
// back, and the commands' keys run in every window of the app. Keys are typed
// as the system types them, shortcuts included.
#include "panel_layout.hpp"
#include "score_document.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QGuiApplication>
#include <QMetaObject>
#include <QObject>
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

using ghostnote::app::PanelLayout;
using ghostnote::app::ScoreDocument;

template <typename Done>
bool settle(Done done, int timeoutMs = 5000) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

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
    CHECK(lines->property("contentY").toReal() == top);

    type(app.window, Qt::Key_7, Qt::NoModifier, QStringLiteral("7"));
    CHECK(app.score->undoName() == undo);
    type(app.window, Qt::Key_Escape);
    CHECK(settle([&] { return !shown(guide); }));
    CHECK(settle([&] { return app.view->hasActiveFocus(); }));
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
    app.addTrack();
    app.view->forceActiveFocus();
    auto* picker = app.window->findChild<QQuickItem*>(QStringLiteral("trackPicker"));
    REQUIRE(picker != nullptr);
    REQUIRE(settle([&] { return picker->isVisible(); }));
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

    // Chosen with the keyboard, the track is the picker's and the keys the score's.
    REQUIRE(QMetaObject::invokeMethod(list, "open"));
    REQUIRE(settle([&] { return list->property("opened").toBool(); }));
    type(app.window, first == 0 ? Qt::Key_Down : Qt::Key_Up);
    type(app.window, Qt::Key_Return);
    CHECK(settle([&] { return !shown(list); }));
    CHECK(picker->property("currentIndex").toInt() == 1 - first);
    CHECK(app.view->hasActiveFocus());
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

void pressAt(QWindow* window, const QPointF& at) {
    const QPointF global = window->mapToGlobal(at);
    qt_handleMouseEvent(window, at, global, Qt::LeftButton, Qt::LeftButton,
                        QEvent::MouseButtonPress, Qt::NoModifier, 0);
    qt_handleMouseEvent(window, at, global, Qt::NoButton, Qt::LeftButton,
                        QEvent::MouseButtonRelease, Qt::NoModifier, 0);
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

void press(QWindow* window, const QQuickItem* item) {
    pressAt(window, item->mapToScene(QPointF(item->width() / 2.0, item->height() / 2.0)));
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
