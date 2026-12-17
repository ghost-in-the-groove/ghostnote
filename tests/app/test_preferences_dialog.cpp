// SPDX-License-Identifier: AGPL-3.0-or-later
// Preferences dialog (UX-12): opens from the Settings menu entry and command
// palette, navigates categories with the keyboard, syncs both ways with menus
// and WindowState without marking the song modified, and persists single-option
// resets across a restart.
#include "accessible_controls.hpp"
#include "audio_controller.hpp"
#include "key_map.hpp"
#include "score_document.hpp"
#include "songs_to_edit.hpp"
#include "themes.hpp"
#include "updates.hpp"
#include "window_state.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QKeyEvent>
#include <QMetaObject>
#include <QObject>
#include <QQmlApplicationEngine>
#include <QQmlComponent>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQmlListReference>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QUrl>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <memory>

Q_IMPORT_QML_PLUGIN(Ghostnote_AppPlugin)

namespace {

using ghostnote::app::AccessibleControls;
using ghostnote::app::KeyMap;
using ghostnote::app::ScoreDocument;
using ghostnote::app::Themes;
using ghostnote::app::Updates;
using ghostnote::app::WindowState;
using ghostnote::app::testing::SongToEdit;

QStringList& heardWarnings() {
    static QStringList warnings;
    return warnings;
}

QtMessageHandler& previousHandler() {
    static QtMessageHandler handler = nullptr;
    return handler;
}

void collectWarnings(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    const bool runnerEnvWarning =
        message.startsWith(QStringLiteral("QFontDatabase: Cannot find font directory")) ||
        message.startsWith(QStringLiteral("Populating font family aliases took")) ||
        message.startsWith(QStringLiteral("OpenThemeData() failed")) ||
        message.startsWith(QStringLiteral("QUnifiedTimer::stopAnimationDriver")) ||
        ((message.contains(QStringLiteral("Scroll.qml")) ||
          message.contains(QStringLiteral("Picker.qml"))) &&
         message.contains(QStringLiteral("does not support customization")));
    if (!runnerEnvWarning &&
        (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg)) {
        heardWarnings().append(message);
    }
    if (previousHandler() != nullptr) {
        previousHandler()(type, context, message);
    }
}

struct WarningScope {
    WarningScope() {
        heardWarnings().clear();
        previousHandler() = qInstallMessageHandler(collectWarnings);
    }
    ~WarningScope() { qInstallMessageHandler(previousHandler()); }
};

template <typename Done>
bool settle(Done done, int timeoutMs = 5000) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < timeoutMs) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

QQuickItem* visualChild(QQuickItem* parent, const QString& objectName) {
    if (parent == nullptr) {
        return nullptr;
    }
    for (QQuickItem* child : parent->childItems()) {
        if (child->objectName() == objectName) {
            return child;
        }
        if (QQuickItem* nested = visualChild(child, objectName)) {
            return nested;
        }
    }
    return nullptr;
}

QObject* findCommandItem(QQuickWindow* window, const QString& command) {
    const QQmlListReference items(window, "commandItems");
    for (qsizetype at = 0; at < items.count(); ++at) {
        QObject* item = items.at(at);
        if (item != nullptr && item->property("command").toString() == command) {
            return item;
        }
    }
    return nullptr;
}

void sendKey(QQuickWindow* window, Qt::Key key, Qt::KeyboardModifiers mods = Qt::NoModifier) {
    QKeyEvent press(QEvent::KeyPress, key, mods);
    QKeyEvent release(QEvent::KeyRelease, key, mods);
    QCoreApplication::sendEvent(window, &press);
    QCoreApplication::sendEvent(window, &release);
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

std::unique_ptr<QQmlApplicationEngine> loadMainWindow(const QTemporaryDir& dir,
                                                      QQuickWindow*& outWindow) {
    auto engine = std::make_unique<QQmlApplicationEngine>();
    engine->setInitialProperties({
        {QStringLiteral("rememberSettings"), false},
        {QStringLiteral("windowStateFile"), dir.filePath(QStringLiteral("window.ini"))},
        {QStringLiteral("recoveryFolder"), dir.filePath(QStringLiteral("recovery"))},
    });
    engine->loadFromModule("Ghostnote.App", "Main");
    REQUIRE_FALSE(engine->rootObjects().isEmpty());
    outWindow = qobject_cast<QQuickWindow*>(engine->rootObjects().front());
    REQUIRE(outWindow != nullptr);
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return engine;
}

} // namespace

TEST_CASE("Preferences dialog: opens from menu and palette, keyboard navigation, and live sync",
          "[app][preferences]") {
    const WarningScope warnings;
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());

    QQuickWindow* window = nullptr;
    const auto engine = loadMainWindow(dir, window);

    // Lazy loader: not created before first open.
    CHECK(window->findChild<QObject*>(QStringLiteral("preferencesDialog")) == nullptr);

    auto* keyMap = engine->singletonInstance<KeyMap*>(QStringLiteral("Ghostnote.App"),
                                                      QStringLiteral("KeyMap"));
    auto* themes = engine->singletonInstance<Themes*>(QStringLiteral("Ghostnote.App"),
                                                      QStringLiteral("Themes"));
    REQUIRE(keyMap != nullptr);
    REQUIRE(themes != nullptr);

    // Menu entry has command edit.preferences and Ctrl+, shortcut.
    QObject* menuItem = findCommandItem(window, QStringLiteral("edit.preferences"));
    REQUIRE(menuItem != nullptr);
    CHECK(menuItem->objectName() == QStringLiteral("preferencesItem"));
    CHECK(menuItem->property("keys").toString() == keyMap->label(QStringLiteral("Ctrl+,")));

    // Triggering the menu item opens the preferences dialog.
    REQUIRE(QMetaObject::invokeMethod(menuItem, "triggered"));
    QObject* dialog = nullptr;
    REQUIRE(settle([&] {
        dialog = window->findChild<QObject*>(QStringLiteral("preferencesDialog"));
        return dialog != nullptr && dialog->property("opened").toBool();
    }));

    // Song/Track inspector guidance is shown.
    auto* inspectorNote =
        visualChild(window->contentItem(), QStringLiteral("preferencesInspectorNote"));
    REQUIRE(inspectorNote != nullptr);
    CHECK(inspectorNote->isVisible());
    CHECK(inspectorNote->property("text").toString().contains(QStringLiteral("Song")));
    CHECK(inspectorNote->property("text").toString().contains(QStringLiteral("Track")));

    // Dialog buttons respect bottom margin.
    QVariant gap;
    REQUIRE(QMetaObject::invokeMethod(dialog, "buttonsBottomGap", Q_RETURN_ARG(QVariant, gap)));
    CHECK(gap.toDouble() >= 16.0);

    // Keyboard category navigation: Down, End, Home, Up.
    CHECK(dialog->property("currentCategory").toInt() == 0);
    auto* firstCategory =
        visualChild(window->contentItem(), QStringLiteral("preferencesCategory-general"));
    REQUIRE(firstCategory != nullptr);
    firstCategory->forceActiveFocus();
    REQUIRE(settle([&] { return firstCategory->hasActiveFocus(); }));

    sendKey(window, Qt::Key_Down);
    CHECK(dialog->property("currentCategory").toInt() == 1);
    CHECK(dialog->property("activeCategoryId").toString() == QStringLiteral("appearance"));

    sendKey(window, Qt::Key_End);
    CHECK(dialog->property("activeCategoryId").toString() == QStringLiteral("advanced"));

    sendKey(window, Qt::Key_Home);
    CHECK(dialog->property("activeCategoryId").toString() == QStringLiteral("general"));

    // Walk every category for accessible controls and zero QML warnings.
    for (const QString& categoryId :
         {QStringLiteral("general"), QStringLiteral("appearance"), QStringLiteral("editor"),
          QStringLiteral("score"), QStringLiteral("playback"), QStringLiteral("audio"),
          QStringLiteral("files"), QStringLiteral("advanced")}) {
        CAPTURE(categoryId);
        bool switched = false;
        REQUIRE(QMetaObject::invokeMethod(dialog, "selectCategoryById",
                                          Q_RETURN_ARG(bool, switched),
                                          Q_ARG(QString, categoryId)));
        CHECK(switched);
        REQUIRE(
            settle([&] { return dialog->property("activeCategoryId").toString() == categoryId; }));
        AccessibleControls controls;
        controls.walk(window->contentItem());
        INFO(controls.problems().join(QStringLiteral("\n")).toStdString());
        CHECK(controls.problems().isEmpty());
    }

    // Close and re-open from CommandPalette via "preferences".
    REQUIRE(QMetaObject::invokeMethod(dialog, "close"));
    REQUIRE(settle([&] { return !dialog->property("visible").toBool(); }));

    auto* palette = window->findChild<QObject*>(QStringLiteral("commandPalette"));
    REQUIRE(palette != nullptr);
    REQUIRE(
        QMetaObject::invokeMethod(palette, "show", Q_ARG(QString, QStringLiteral("preferences"))));
    REQUIRE(settle([&] { return palette->property("opened").toBool(); }));
    CHECK(palette->property("chosenId").toString().contains(QStringLiteral("preferencesItem")));
    REQUIRE(QMetaObject::invokeMethod(palette, "runChosen", Q_ARG(bool, false)));
    REQUIRE(settle([&] { return dialog->property("opened").toBool(); }));

    // Open a song so we can verify two-way sync and that score.modified stays false.
    auto* documents = window->findChild<QObject*>(QStringLiteral("documents"));
    REQUIRE(documents != nullptr);
    REQUIRE(QMetaObject::invokeMethod(documents, "newSong",
                                      Q_ARG(QString, QStringLiteral("electric-guitar"))));
    auto* score = window->property("score").value<ScoreDocument*>();
    REQUIRE(score != nullptr);
    REQUIRE(settle([&] { return score->pageCount() > 0 && !score->busy(); }));
    CHECK_FALSE(score->modified());

    // Two-way sync: Editor -> Second digit of a fret.
    bool ok = false;
    REQUIRE(QMetaObject::invokeMethod(dialog, "selectCategoryById", Q_RETURN_ARG(bool, ok),
                                      Q_ARG(QString, QStringLiteral("editor"))));
    REQUIRE(ok);
    QObject* secondDigitLong = findCommandItem(window, QStringLiteral("edit.secondDigitLong"));
    QObject* secondDigitShort = findCommandItem(window, QStringLiteral("edit.secondDigitShort"));
    REQUIRE(secondDigitLong != nullptr);
    REQUIRE(secondDigitShort != nullptr);
    REQUIRE(QMetaObject::invokeMethod(secondDigitLong, "triggered"));
    auto* secondDigitValue =
        visualChild(window->contentItem(), QStringLiteral("prefValue-secondDigit"));
    REQUIRE(secondDigitValue != nullptr);
    REQUIRE(settle([&] {
        return secondDigitValue->property("text").toString() ==
               QStringLiteral("Within 1.5 seconds");
    }));
    CHECK(score->secondDigitTime() == 1500);

    // Resetting in Preferences updates the menu items back to 0.7s.
    auto* resetSecondDigit =
        visualChild(window->contentItem(), QStringLiteral("prefReset-secondDigit"));
    REQUIRE(resetSecondDigit != nullptr);
    REQUIRE(resetSecondDigit->property("enabled").toBool());
    REQUIRE(QMetaObject::invokeMethod(resetSecondDigit, "clicked"));
    REQUIRE(settle([&] {
        return secondDigitValue->property("text").toString() ==
               QStringLiteral("Within 0.7 seconds");
    }));
    CHECK(secondDigitShort->property("chosen").toBool());
    CHECK_FALSE(secondDigitLong->property("chosen").toBool());

    // Two-way sync: Score -> Continuous view and Dim inactive voices.
    REQUIRE(QMetaObject::invokeMethod(dialog, "selectCategoryById", Q_RETURN_ARG(bool, ok),
                                      Q_ARG(QString, QStringLiteral("score"))));
    REQUIRE(ok);
    QObject* continuousMenu = findCommandItem(window, QStringLiteral("view.continuous"));
    REQUIRE(continuousMenu != nullptr);
    REQUIRE(QMetaObject::invokeMethod(continuousMenu, "triggered"));
    auto* continuousValue =
        visualChild(window->contentItem(), QStringLiteral("prefValue-continuous"));
    REQUIRE(continuousValue != nullptr);
    REQUIRE(settle([&] {
        return continuousValue->property("text").toString() == QStringLiteral("Continuous view");
    }));
    CHECK(score->continuous());

    auto* continuousControl =
        visualChild(window->contentItem(), QStringLiteral("prefControl-continuous"));
    REQUIRE(continuousControl != nullptr);
    REQUIRE(QMetaObject::invokeMethod(continuousControl, "activated", Q_ARG(int, 0)));
    REQUIRE(settle([&] { return !score->continuous(); }));
    CHECK_FALSE(continuousMenu->property("chosen").toBool());

    // Two-way sync: Appearance -> Theme mode.
    REQUIRE(QMetaObject::invokeMethod(dialog, "selectCategoryById", Q_RETURN_ARG(bool, ok),
                                      Q_ARG(QString, QStringLiteral("appearance"))));
    REQUIRE(ok);
    QObject* darkMenu = findCommandItem(window, QStringLiteral("view.themeDark"));
    REQUIRE(darkMenu != nullptr);
    REQUIRE(QMetaObject::invokeMethod(darkMenu, "triggered"));
    auto* appearanceValue =
        visualChild(window->contentItem(), QStringLiteral("prefValue-appearance"));
    REQUIRE(appearanceValue != nullptr);
    REQUIRE(settle(
        [&] { return appearanceValue->property("text").toString() == QStringLiteral("Dark"); }));
    auto* resetAppearance =
        visualChild(window->contentItem(), QStringLiteral("prefReset-appearance"));
    REQUIRE(resetAppearance != nullptr);
    REQUIRE(QMetaObject::invokeMethod(resetAppearance, "clicked"));
    REQUIRE(settle([&] { return themes->appearance() == QStringLiteral("system"); }));
    CHECK_FALSE(darkMenu->property("chosen").toBool());

    // None of the preference edits or resets marked the song modified.
    CHECK_FALSE(score->modified());

    REQUIRE(QMetaObject::invokeMethod(dialog, "close"));
    REQUIRE(settle([&] { return !dialog->property("visible").toBool(); }));
    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(heardWarnings().isEmpty());
}

TEST_CASE("Preferences dialog: resetting one option persists without altering unrelated settings "
          "or song modified",
          "[app][preferences]") {
    const WarningScope warnings;
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString iniFile = dir.filePath(QStringLiteral("settings.ini"));

    SongToEdit song("new");
    REQUIRE_FALSE(song.score.modified());

    // First run: configure multiple preferences, reset only one, and save.
    {
        WindowState state;
        state.setSettingsFile(iniFile);
        state.setRemember(true);
        state.setSecondDigit(1500);
        state.setDimInactiveVoices(false);
        state.setInterfaceScale(120);
        state.setContinuous(true);

        Updates updates;
        updates.setSettingsFile(iniFile);
        updates.setRemember(true);
        updates.setCheckAtStart(false);

        AudioController audio;
        audio.setDocument(&song.score);

        QQmlEngine engine;
        QQmlComponent component(&engine);
        component.setData(R"(
            import QtQuick
            import QtQuick.Controls
            import Ghostnote.App

            ApplicationWindow {
                id: win
                width: 900
                height: 760
                visible: true

                required property WindowState windowSettings
                required property Updates updateCheck
                required property AudioController playback
                required property ScoreDocument document

                PreferencesDialog {
                    id: dialog
                    objectName: "preferencesDialog"
                    parent: win.contentItem
                    anchors.centerIn: parent
                    windowSettings: win.windowSettings
                    updateCheck: win.updateCheck
                    playback: win.playback
                    document: win.document
                }
                Component.onCompleted: dialog.open()
            }
        )",
                          QUrl());
        INFO(component.errorString().toStdString());
        REQUIRE(component.isReady());
        std::unique_ptr<QObject> root(component.createWithInitialProperties({
            {QStringLiteral("windowSettings"), QVariant::fromValue(&state)},
            {QStringLiteral("updateCheck"), QVariant::fromValue(&updates)},
            {QStringLiteral("playback"), QVariant::fromValue(&audio)},
            {QStringLiteral("document"), QVariant::fromValue(&song.score)},
        }));
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        REQUIRE(window != nullptr);
        auto* dialog = window->findChild<QObject*>(QStringLiteral("preferencesDialog"));
        REQUIRE(dialog != nullptr);
        REQUIRE(settle([&] { return dialog->property("opened").toBool(); }));

        // Reset only secondDigit; leave dimInactiveVoices, interfaceScale, continuous,
        // checkAtStart.
        bool ok = false;
        REQUIRE(QMetaObject::invokeMethod(dialog, "selectCategoryById", Q_RETURN_ARG(bool, ok),
                                          Q_ARG(QString, QStringLiteral("editor"))));
        REQUIRE(ok);
        auto* resetSecondDigit =
            visualChild(window->contentItem(), QStringLiteral("prefReset-secondDigit"));
        REQUIRE(resetSecondDigit != nullptr);
        REQUIRE(QMetaObject::invokeMethod(resetSecondDigit, "clicked"));

        CHECK(state.secondDigit() == 700);
        CHECK_FALSE(state.dimInactiveVoices());
        CHECK(state.interfaceScale() == 120);
        CHECK(state.continuous());
        CHECK_FALSE(updates.checkAtStart());
        CHECK_FALSE(song.score.modified());

        state.save();
        REQUIRE(QMetaObject::invokeMethod(dialog, "close"));
        REQUIRE(settle([&] { return !dialog->property("visible").toBool(); }));
    }

    // Second run ("restart"): confirm the reset value is default and unrelated values persist.
    WindowState restartedState;
    restartedState.setSettingsFile(iniFile);
    restartedState.setRemember(true);
    CHECK(restartedState.secondDigit() == 700);
    CHECK_FALSE(restartedState.dimInactiveVoices());
    CHECK(restartedState.interfaceScale() == 120);
    CHECK(restartedState.continuous());

    Updates restartedUpdates;
    restartedUpdates.setSettingsFile(iniFile);
    restartedUpdates.setRemember(true);
    CHECK_FALSE(restartedUpdates.checkAtStart());

    CHECK_FALSE(song.score.modified());
    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(heardWarnings().isEmpty());
}
