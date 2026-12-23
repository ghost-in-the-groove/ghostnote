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

Q_IMPORT_QML_PLUGIN(Ghostnote_AppPlugin)

// What Qt's own tests type with (QTest::keyClick), exported by Qt GUI.
Q_GUI_EXPORT void qt_handleKeyEvent(QWindow* window, QEvent::Type type, int key,
                                    Qt::KeyboardModifiers modifiers, const QString& text,
                                    bool autorepeat, ushort count);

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
    letPopupsFinish(); // it shows the track a moment after the song has it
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
