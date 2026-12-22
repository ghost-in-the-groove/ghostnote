// SPDX-License-Identifier: AGPL-3.0-or-later
// Preferences dialog (UX-12): opens from the Settings menu entry and command
// palette, navigates categories with the keyboard, syncs both ways with menus
// and WindowState without marking the song modified, and persists single-option
// resets across a restart.
#include <ghostnote/audio/output_device.hpp>

#include "accessible_controls.hpp"
#include "audio_controller.hpp"
#include "document_set.hpp"
#include "key_map.hpp"
#include "recovery_store.hpp"
#include "score_document.hpp"
#include "score_style_settings.hpp"
#include "songs_to_edit.hpp"
#include "themes.hpp"
#include "updates.hpp"
#include "window_state.hpp"
#include <QCoreApplication>
#include <QDir>
#include <QElapsedTimer>
#include <QEvent>
#include <QFileInfo>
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
#include <QTranslator>
#include <QUrl>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <atomic>
#include <expected>
#include <memory>
#include <string>
#include <vector>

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

    // Keyboard category navigation: Down, End, Up, Home.
    auto* initialSearch =
        visualChild(window->contentItem(), QStringLiteral("preferencesSearchField"));
    REQUIRE(initialSearch != nullptr);
    REQUIRE(settle([&] { return initialSearch->hasActiveFocus(); }));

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

    sendKey(window, Qt::Key_Up);
    CHECK(dialog->property("activeCategoryId").toString() == QStringLiteral("files"));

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

    // Focusing the category list right as the dialog opens must not be stolen by onOpened.
    firstCategory =
        visualChild(window->contentItem(), QStringLiteral("preferencesCategory-general"));
    REQUIRE(firstCategory != nullptr);
    firstCategory->forceActiveFocus();
    REQUIRE(settle([&] { return firstCategory->hasActiveFocus(); }));
    sendKey(window, Qt::Key_Home);
    CHECK(dialog->property("activeCategoryId").toString() == QStringLiteral("general"));
    sendKey(window, Qt::Key_Down);
    CHECK(dialog->property("activeCategoryId").toString() == QStringLiteral("appearance"));
    sendKey(window, Qt::Key_End);
    CHECK(dialog->property("activeCategoryId").toString() == QStringLiteral("advanced"));
    sendKey(window, Qt::Key_Home);
    CHECK(dialog->property("activeCategoryId").toString() == QStringLiteral("general"));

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
    auto* daylightButton =
        visualChild(window->contentItem(), QStringLiteral("themeChoice-ghostnote-light"));
    REQUIRE(daylightButton != nullptr);
    REQUIRE(QMetaObject::invokeMethod(daylightButton, "clicked"));
    auto* ocean = visualChild(window->contentItem(), QStringLiteral("paletteChoice-ocean"));
    REQUIRE(ocean != nullptr);
    ocean->forceActiveFocus(Qt::TabFocusReason);
    CHECK(dialog->property("helpTitle").toString() == QStringLiteral("Ocean"));
    REQUIRE(QMetaObject::invokeMethod(ocean, "clicked"));
    CHECK(themes->palette() == QStringLiteral("ocean"));
    themes->setPalette(QString());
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

        CHECK(state.showVoiceGaps());
        state.setShowVoiceGaps(false);
        state.setExtendOnWriteAdvance(true);
        state.save();
        REQUIRE(QMetaObject::invokeMethod(dialog, "close"));
        REQUIRE(settle([&] { return !dialog->property("visible").toBool(); }));
    }

    // Second run ("restart"): confirm the reset value is default and unrelated values persist.
    WindowState restartedState;
    restartedState.setSettingsFile(iniFile);
    restartedState.setRemember(true);
    CHECK(restartedState.secondDigit() == 700);
    CHECK_FALSE(restartedState.showVoiceGaps());
    CHECK(restartedState.extendOnWriteAdvance());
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

TEST_CASE("Preferences dialog: searchable metadata index, folded sections, and command palette "
          "navigation",
          "[app][preferences]") {
    const WarningScope warnings;
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());

    QQuickWindow* window = nullptr;
    const auto engine = loadMainWindow(dir, window);

    // Create a song so playback controls like metronome are enabled and focusable.
    auto* documents = window->findChild<QObject*>(QStringLiteral("documents"));
    REQUIRE(documents != nullptr);
    REQUIRE(QMetaObject::invokeMethod(documents, "newSong",
                                      Q_ARG(QString, QStringLiteral("electric-guitar"))));
    auto* score = window->property("score").value<ScoreDocument*>();
    REQUIRE(score != nullptr);
    REQUIRE(settle([&] { return score->pageCount() > 0 && !score->busy(); }));

    QObject* menuItem = findCommandItem(window, QStringLiteral("edit.preferences"));
    REQUIRE(menuItem != nullptr);
    REQUIRE(QMetaObject::invokeMethod(menuItem, "triggered"));
    QObject* dialog = nullptr;
    REQUIRE(settle([&] {
        dialog = window->findChild<QObject*>(QStringLiteral("preferencesDialog"));
        return dialog != nullptr && dialog->property("opened").toBool();
    }));

    // Starts on "general"; off-screen category controls are NOT instantiated.
    CHECK(dialog->property("activeCategoryId").toString() == QStringLiteral("general"));
    CHECK(visualChild(window->contentItem(), QStringLiteral("prefControl-metronome")) == nullptr);
    CHECK(visualChild(window->contentItem(), QStringLiteral("prefControl-lightTheme")) == nullptr);
    CHECK(visualChild(window->contentItem(), QStringLiteral("prefControl-mixerDial")) == nullptr);

    auto* searchField =
        visualChild(window->contentItem(), QStringLiteral("preferencesSearchField"));
    REQUIRE(searchField != nullptr);
    auto* searchList = visualChild(window->contentItem(), QStringLiteral("preferencesSearchList"));
    REQUIRE(searchList != nullptr);
    auto* searchEmpty =
        visualChild(window->contentItem(), QStringLiteral("preferencesSearchEmpty"));
    REQUIRE(searchEmpty != nullptr);

    // Search "theme": matches without instantiating hidden category pages, shows path and value.
    searchField->forceActiveFocus();
    REQUIRE(settle([&] { return searchField->hasActiveFocus(); }));
    searchField->setProperty("text", QStringLiteral("theme"));
    REQUIRE(settle([&] {
        return searchList->isVisible() &&
               visualChild(window->contentItem(), QStringLiteral("prefSearchResult-lightTheme")) !=
                   nullptr;
    }));
    CHECK(visualChild(window->contentItem(), QStringLiteral("prefControl-metronome")) == nullptr);
    CHECK(visualChild(window->contentItem(), QStringLiteral("prefControl-lightTheme")) == nullptr);

    auto* lightThemePath =
        visualChild(window->contentItem(), QStringLiteral("prefSearchPath-lightTheme"));
    auto* lightThemeValue =
        visualChild(window->contentItem(), QStringLiteral("prefSearchValue-lightTheme"));
    REQUIRE(lightThemePath != nullptr);
    REQUIRE(lightThemeValue != nullptr);
    CHECK(lightThemePath->property("text").toString() == QStringLiteral("Appearance"));
    CHECK_FALSE(lightThemeValue->property("text").toString().isEmpty());

    // Keyboard traversal in search results (Down / Up).
    CHECK(dialog->property("currentSearchResult").toInt() == 0);
    sendKey(window, Qt::Key_Down);
    CHECK(dialog->property("currentSearchResult").toInt() == 1);
    sendKey(window, Qt::Key_Up);
    CHECK(dialog->property("currentSearchResult").toInt() == 0);

    // Accessible controls check while search results are visible.
    {
        AccessibleControls controls;
        controls.walk(window->contentItem());
        INFO(controls.problems().join(QStringLiteral("\n")).toStdString());
        CHECK(controls.problems().isEmpty());
    }

    // Spanish translated term "tema" matches theme preferences even in English locale.
    searchField->setProperty("text", QStringLiteral("tema"));
    REQUIRE(settle([&] {
        return visualChild(window->contentItem(), QStringLiteral("prefSearchResult-lightTheme")) !=
               nullptr;
    }));

    // Synonym "click" finds metronome and reflects live value changes.
    searchField->setProperty("text", QStringLiteral("click"));
    REQUIRE(settle([&] {
        return visualChild(window->contentItem(), QStringLiteral("prefSearchResult-metronome")) !=
               nullptr;
    }));
    auto* metronomePath =
        visualChild(window->contentItem(), QStringLiteral("prefSearchPath-metronome"));
    auto* metronomeValue =
        visualChild(window->contentItem(), QStringLiteral("prefSearchValue-metronome"));
    REQUIRE(metronomePath != nullptr);
    REQUIRE(metronomeValue != nullptr);
    CHECK(metronomePath->property("text").toString() == QStringLiteral("Playback"));
    CHECK(metronomeValue->property("text").toString() == QStringLiteral("Off"));
    score->setMetronome(true);
    REQUIRE(settle(
        [&] { return metronomeValue->property("text").toString() == QStringLiteral("On"); }));
    score->setMetronome(false);
    REQUIRE(settle(
        [&] { return metronomeValue->property("text").toString() == QStringLiteral("Off"); }));

    // Accented "metrónomo" and unaccented "metronomo" both find metronome.
    searchField->setProperty("text", QStringLiteral("metr\u00f3nomo"));
    REQUIRE(settle([&] {
        return visualChild(window->contentItem(), QStringLiteral("prefSearchResult-metronome")) !=
               nullptr;
    }));
    searchField->setProperty("text", QStringLiteral("metronomo"));
    REQUIRE(settle([&] {
        return visualChild(window->contentItem(), QStringLiteral("prefSearchResult-metronome")) !=
               nullptr;
    }));

    // Unmatched query shows empty state, and clearing restores the previous category.
    searchField->setProperty("text", QString());
    REQUIRE(settle([&] { return !dialog->property("searching").toBool(); }));
    bool switched = false;
    REQUIRE(QMetaObject::invokeMethod(dialog, "selectCategoryById", Q_RETURN_ARG(bool, switched),
                                      Q_ARG(QString, QStringLiteral("score"))));
    REQUIRE(switched);
    REQUIRE(settle([&] {
        return dialog->property("activeCategoryId").toString() == QStringLiteral("score");
    }));

    searchField->setProperty("text", QStringLiteral("theme"));
    REQUIRE(settle([&] { return searchList->isVisible(); }));
    searchField->setProperty("text", QStringLiteral("zzzznotasetting"));
    REQUIRE(settle([&] { return !searchList->isVisible() && searchEmpty->isVisible(); }));
    searchField->setProperty("text", QString());
    REQUIRE(settle([&] {
        return !dialog->property("searching").toBool() &&
               dialog->property("activeCategoryId").toString() == QStringLiteral("score");
    }));

    // Enter from search opens the target category and focuses the exact control.
    searchField->forceActiveFocus();
    REQUIRE(settle([&] { return searchField->hasActiveFocus(); }));
    searchField->setProperty("text", QStringLiteral("metronomo"));
    REQUIRE(settle([&] {
        return visualChild(window->contentItem(), QStringLiteral("prefSearchResult-metronome")) !=
               nullptr;
    }));
    sendKey(window, Qt::Key_Return);
    QQuickItem* metronomeControl = nullptr;
    REQUIRE(settle([&] {
        metronomeControl =
            visualChild(window->contentItem(), QStringLiteral("prefControl-metronome"));
        QQuickItem* focused = window->activeFocusItem();
        return !dialog->property("searching").toBool() &&
               dialog->property("activeCategoryId").toString() == QStringLiteral("playback") &&
               metronomeControl != nullptr && focused != nullptr &&
               (focused == metronomeControl || metronomeControl->isAncestorOf(focused));
    }));

    // Tab traversal into search results and Enter on a preference inside a folded section.
    REQUIRE(QMetaObject::invokeMethod(dialog, "selectCategoryById", Q_RETURN_ARG(bool, switched),
                                      Q_ARG(QString, QStringLiteral("appearance"))));
    REQUIRE(switched);
    auto* mixerDialBefore =
        visualChild(window->contentItem(), QStringLiteral("prefControl-mixerDial"));
    REQUIRE(mixerDialBefore != nullptr);
    CHECK_FALSE(mixerDialBefore->isVisible());

    searchField->forceActiveFocus();
    REQUIRE(settle([&] { return searchField->hasActiveFocus(); }));
    searchField->setProperty("text", QStringLiteral("mixer pan"));
    QQuickItem* mixerDialResult = nullptr;
    REQUIRE(settle([&] {
        mixerDialResult =
            visualChild(window->contentItem(), QStringLiteral("prefSearchResult-mixerDial"));
        return mixerDialResult != nullptr;
    }));
    auto* mixerDialPath =
        visualChild(window->contentItem(), QStringLiteral("prefSearchPath-mixerDial"));
    auto* mixerDialValue =
        visualChild(window->contentItem(), QStringLiteral("prefSearchValue-mixerDial"));
    REQUIRE(mixerDialPath != nullptr);
    REQUIRE(mixerDialValue != nullptr);
    CHECK(mixerDialPath->property("text").toString() ==
          QStringLiteral("Appearance \u203a Mixer style"));
    CHECK(mixerDialValue->property("text").toString() == QStringLiteral("Arc"));

    sendKey(window, Qt::Key_Tab);
    REQUIRE(settle([&] {
        QQuickItem* focused = window->activeFocusItem();
        return focused == mixerDialResult || mixerDialResult->isAncestorOf(focused);
    }));
    sendKey(window, Qt::Key_Return);
    QQuickItem* mixerDialAfter = nullptr;
    REQUIRE(settle([&] {
        mixerDialAfter =
            visualChild(window->contentItem(), QStringLiteral("prefControl-mixerDial"));
        QQuickItem* focused = window->activeFocusItem();
        return !dialog->property("searching").toBool() &&
               dialog->property("activeCategoryId").toString() == QStringLiteral("appearance") &&
               mixerDialAfter != nullptr && mixerDialAfter->isVisible() && focused != nullptr &&
               (focused == mixerDialAfter || mixerDialAfter->isAncestorOf(focused));
    }));

    // Accessible controls check with the folded section expanded.
    {
        AccessibleControls controls;
        controls.walk(window->contentItem());
        INFO(controls.problems().join(QStringLiteral("\n")).toStdString());
        CHECK(controls.problems().isEmpty());
    }

    // Command palette finds preference entries and opens the exact category and focused control.
    REQUIRE(QMetaObject::invokeMethod(dialog, "close"));
    REQUIRE(settle([&] { return !dialog->property("visible").toBool(); }));

    auto* palette = window->findChild<QObject*>(QStringLiteral("commandPalette"));
    REQUIRE(palette != nullptr);

    REQUIRE(QMetaObject::invokeMethod(palette, "show",
                                      Q_ARG(QString, QStringLiteral("metr\u00f3nomo"))));
    REQUIRE(settle([&] { return palette->property("opened").toBool(); }));
    CHECK(palette->property("chosenId").toString() == QStringLiteral("pref:metronome"));
    REQUIRE(QMetaObject::invokeMethod(palette, "runChosen", Q_ARG(bool, false)));
    REQUIRE(settle([&] {
        auto* control = visualChild(window->contentItem(), QStringLiteral("prefControl-metronome"));
        QQuickItem* focused = window->activeFocusItem();
        return dialog->property("opened").toBool() &&
               dialog->property("activeCategoryId").toString() == QStringLiteral("playback") &&
               control != nullptr && focused != nullptr &&
               (focused == control || control->isAncestorOf(focused));
    }));

    REQUIRE(QMetaObject::invokeMethod(dialog, "close"));
    REQUIRE(settle([&] { return !dialog->property("visible").toBool(); }));

    REQUIRE(
        QMetaObject::invokeMethod(palette, "show", Q_ARG(QString, QStringLiteral("mixer pan"))));
    REQUIRE(settle([&] { return palette->property("opened").toBool(); }));
    CHECK(palette->property("chosenId").toString() == QStringLiteral("pref:mixerDial"));
    REQUIRE(QMetaObject::invokeMethod(palette, "runChosen", Q_ARG(bool, false)));
    REQUIRE(settle([&] {
        auto* control = visualChild(window->contentItem(), QStringLiteral("prefControl-mixerDial"));
        QQuickItem* focused = window->activeFocusItem();
        return dialog->property("opened").toBool() &&
               dialog->property("activeCategoryId").toString() == QStringLiteral("appearance") &&
               control != nullptr && control->isVisible() && focused != nullptr &&
               (focused == control || control->isAncestorOf(focused));
    }));

    REQUIRE(QMetaObject::invokeMethod(dialog, "close"));
    REQUIRE(settle([&] { return !dialog->property("visible").toBool(); }));
    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(heardWarnings().isEmpty());
}

TEST_CASE("Preferences dialog: UX-14 general, appearance, editor, score, shortcuts, and mouse "
          "gestures",
          "[app][preferences]") {
    const WarningScope warnings;
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());

    QQuickWindow* window = nullptr;
    const auto engine = loadMainWindow(dir, window);

    auto* documents = window->findChild<QObject*>(QStringLiteral("documents"));
    REQUIRE(documents != nullptr);
    REQUIRE(QMetaObject::invokeMethod(documents, "newSong",
                                      Q_ARG(QString, QStringLiteral("electric-guitar"))));
    auto* score = window->property("score").value<ScoreDocument*>();
    REQUIRE(score != nullptr);
    REQUIRE(settle([&] { return score->pageCount() > 0 && !score->busy(); }));
    CHECK_FALSE(score->modified());

    auto* themes = engine->singletonInstance<Themes*>(QStringLiteral("Ghostnote.App"),
                                                      QStringLiteral("Themes"));
    REQUIRE(themes != nullptr);

    QObject* menuItem = findCommandItem(window, QStringLiteral("edit.preferences"));
    REQUIRE(menuItem != nullptr);
    REQUIRE(QMetaObject::invokeMethod(menuItem, "triggered"));
    QObject* dialog = nullptr;
    REQUIRE(settle([&] {
        dialog = window->findChild<QObject*>(QStringLiteral("preferencesDialog"));
        return dialog != nullptr && dialog->property("opened").toBool();
    }));

    auto* density = visualChild(window->contentItem(), QStringLiteral("preferencesDensity"));
    REQUIRE(density != nullptr);
    REQUIRE(QMetaObject::invokeMethod(density, "activated", Q_ARG(int, 1)));
    CHECK(dialog->property("compact").toBool());
    REQUIRE(QMetaObject::invokeMethod(density, "activated", Q_ARG(int, 0)));
    CHECK_FALSE(dialog->property("compact").toBool());
    REQUIRE(visualChild(window->contentItem(), QStringLiteral("preferencesContextHelp")) !=
            nullptr);

    // General: language info, startup check, and panel layout action.
    auto* languageValue = visualChild(window->contentItem(), QStringLiteral("prefValue-language"));
    auto* languageScope = visualChild(window->contentItem(), QStringLiteral("prefScope-language"));
    auto* resetPanels =
        visualChild(window->contentItem(), QStringLiteral("prefAction-resetPanels"));
    REQUIRE(languageValue != nullptr);
    REQUIRE(languageScope != nullptr);
    REQUIRE(resetPanels != nullptr);
    CHECK(languageValue->property("text").toString() == QStringLiteral("English"));
    CHECK(languageScope->property("text").toString() == QStringLiteral("App"));
    auto* resetLanguage = visualChild(window->contentItem(), QStringLiteral("prefReset-language"));
    CHECK((resetLanguage == nullptr || !resetLanguage->isVisible()));
    CHECK(resetPanels->property("enabled").toBool());

    // Appearance: scope note distinguishes default appearance from song/track overrides; paper
    // override and interface scale can be changed and restored.
    bool switched = false;
    REQUIRE(QMetaObject::invokeMethod(dialog, "selectCategoryById", Q_RETURN_ARG(bool, switched),
                                      Q_ARG(QString, QStringLiteral("appearance"))));
    REQUIRE(switched);
    auto* appearanceNote =
        visualChild(window->contentItem(), QStringLiteral("appearanceScopeNote"));
    REQUIRE(appearanceNote != nullptr);
    CHECK(appearanceNote->property("text").toString().contains(QStringLiteral("Layout settings")));
    CHECK(appearanceNote->property("text").toString().contains(QStringLiteral("View ▸ Track")));

    auto* lightPageControl =
        visualChild(window->contentItem(), QStringLiteral("prefControl-lightThemePage"));
    auto* resetLightPage =
        visualChild(window->contentItem(), QStringLiteral("prefReset-lightThemePage"));
    REQUIRE(lightPageControl != nullptr);
    REQUIRE(resetLightPage != nullptr);
    CHECK_FALSE(resetLightPage->property("enabled").toBool());
    REQUIRE(QMetaObject::invokeMethod(lightPageControl, "activated", Q_ARG(int, 1)));
    REQUIRE(settle([&] { return !themes->lightThemePage().isEmpty(); }));
    CHECK(resetLightPage->property("enabled").toBool());
    REQUIRE(QMetaObject::invokeMethod(resetLightPage, "clicked"));
    REQUIRE(settle([&] { return themes->lightThemePage().isEmpty(); }));

    auto* scaleControl =
        visualChild(window->contentItem(), QStringLiteral("prefControl-interfaceScale"));
    auto* scaleValue =
        visualChild(window->contentItem(), QStringLiteral("prefValue-interfaceScale"));
    auto* resetScale =
        visualChild(window->contentItem(), QStringLiteral("prefReset-interfaceScale"));
    REQUIRE(scaleControl != nullptr);
    REQUIRE(scaleValue != nullptr);
    REQUIRE(resetScale != nullptr);
    REQUIRE(QMetaObject::invokeMethod(scaleControl, "activated", Q_ARG(int, 3)));
    REQUIRE(
        settle([&] { return scaleValue->property("text").toString() == QStringLiteral("120 %"); }));
    REQUIRE(QMetaObject::invokeMethod(resetScale, "clicked"));
    REQUIRE(
        settle([&] { return scaleValue->property("text").toString() == QStringLiteral("100 %"); }));

    // Editor: insertMode and notesByClick sync both ways with menus, reset cleanly, and never
    // mark the song modified.
    REQUIRE(QMetaObject::invokeMethod(dialog, "selectCategoryById", Q_RETURN_ARG(bool, switched),
                                      Q_ARG(QString, QStringLiteral("editor"))));
    REQUIRE(switched);
    QObject* insertMenu = findCommandItem(window, QStringLiteral("edit.insertMode"));
    QObject* notesByClickMenu = findCommandItem(window, QStringLiteral("edit.notesByClick"));
    REQUIRE(insertMenu != nullptr);
    REQUIRE(notesByClickMenu != nullptr);

    auto* insertValue = visualChild(window->contentItem(), QStringLiteral("prefValue-insertMode"));
    auto* insertControl =
        visualChild(window->contentItem(), QStringLiteral("prefControl-insertMode"));
    auto* resetInsert = visualChild(window->contentItem(), QStringLiteral("prefReset-insertMode"));
    REQUIRE(insertValue != nullptr);
    REQUIRE(insertControl != nullptr);
    REQUIRE(resetInsert != nullptr);
    CHECK(insertValue->property("text").toString() == QStringLiteral("Replace"));
    REQUIRE(QMetaObject::invokeMethod(insertMenu, "triggered"));
    REQUIRE(settle(
        [&] { return insertValue->property("text").toString() == QStringLiteral("Insert"); }));
    CHECK(score->insertMode());
    REQUIRE(QMetaObject::invokeMethod(resetInsert, "clicked"));
    REQUIRE(settle([&] { return !score->insertMode(); }));
    CHECK_FALSE(insertMenu->property("chosen").toBool());

    auto* notesByClickValue =
        visualChild(window->contentItem(), QStringLiteral("prefValue-notesByClick"));
    auto* notesByClickControl =
        visualChild(window->contentItem(), QStringLiteral("prefControl-notesByClick"));
    auto* resetNotesByClick =
        visualChild(window->contentItem(), QStringLiteral("prefReset-notesByClick"));
    REQUIRE(notesByClickValue != nullptr);
    REQUIRE(notesByClickControl != nullptr);
    REQUIRE(resetNotesByClick != nullptr);
    REQUIRE(QMetaObject::invokeMethod(notesByClickControl, "activated", Q_ARG(int, 1)));
    REQUIRE(settle([&] { return window->property("notesByClick").toBool(); }));
    CHECK(notesByClickMenu->property("chosen").toBool());
    CHECK(notesByClickValue->property("text").toString() == QStringLiteral("On"));
    REQUIRE(QMetaObject::invokeMethod(resetNotesByClick, "clicked"));
    REQUIRE(settle([&] { return !window->property("notesByClick").toBool(); }));
    CHECK_FALSE(notesByClickMenu->property("chosen").toBool());

    // Searchable mouse gestures section: find by keyword, expand, verify scope/conflicts, and
    // filter inside the section.
    auto* searchField =
        visualChild(window->contentItem(), QStringLiteral("preferencesSearchField"));
    REQUIRE(searchField != nullptr);
    searchField->setProperty("text", QStringLiteral("rueda"));
    QQuickItem* gesturesResult = nullptr;
    REQUIRE(settle([&] {
        gesturesResult =
            visualChild(window->contentItem(), QStringLiteral("prefSearchResult-mouseGestures"));
        return gesturesResult != nullptr;
    }));
    auto* gesturesPath =
        visualChild(window->contentItem(), QStringLiteral("prefSearchPath-mouseGestures"));
    REQUIRE(gesturesPath != nullptr);
    CHECK(gesturesPath->property("text").toString() ==
          QStringLiteral("Editor \u203a Mouse gestures"));

    searchField->forceActiveFocus();
    REQUIRE(settle([&] { return searchField->hasActiveFocus(); }));
    sendKey(window, Qt::Key_Return);
    QQuickItem* gestureFilter = nullptr;
    REQUIRE(settle([&] {
        gestureFilter =
            visualChild(window->contentItem(), QStringLiteral("prefControl-mouseGestures"));
        return !dialog->property("searching").toBool() &&
               dialog->property("activeCategoryId").toString() == QStringLiteral("editor") &&
               gestureFilter != nullptr && gestureFilter->isVisible();
    }));

    CHECK(visualChild(window->contentItem(), QStringLiteral("mouseGesture-scoreZoomScroll")) !=
          nullptr);
    CHECK(visualChild(window->contentItem(), QStringLiteral("mouseGesture-pianoRollEdit")) !=
          nullptr);
    CHECK(visualChild(window->contentItem(), QStringLiteral("mouseGesture-timelineNav")) !=
          nullptr);

    gestureFilter->setProperty("text", QStringLiteral("piano roll"));
    REQUIRE(settle([&] {
        return visualChild(window->contentItem(), QStringLiteral("mouseGesture-pianoRollEdit")) !=
                   nullptr &&
               visualChild(window->contentItem(), QStringLiteral("mouseGesture-scoreZoomScroll")) ==
                   nullptr;
    }));
    gestureFilter->setProperty("text", QString());
    REQUIRE(settle([&] {
        return visualChild(window->contentItem(), QStringLiteral("mouseGesture-scoreZoomScroll")) !=
               nullptr;
    }));

    {
        AccessibleControls controls;
        controls.walk(window->contentItem());
        INFO(controls.problems().join(QStringLiteral("\n")).toStdString());
        CHECK(controls.problems().isEmpty());
    }

    // Score: track display (Current song scope), zoom fit, and score zoom.
    REQUIRE(QMetaObject::invokeMethod(dialog, "selectCategoryById", Q_RETURN_ARG(bool, switched),
                                      Q_ARG(QString, QStringLiteral("score"))));
    REQUIRE(switched);
    const auto laidOut = score->page(0);
    const auto layoutJobs = score->layoutWork();
    const auto sequenceJobs = score->sequenceWork();
    auto* stylePicker =
        visualChild(window->contentItem(), QStringLiteral("prefControl-scoreStyle"));
    auto* strokePicker =
        visualChild(window->contentItem(), QStringLiteral("prefControl-staffStroke"));
    auto* resetStyle = visualChild(window->contentItem(), QStringLiteral("prefReset-scoreStyle"));
    auto* resetStroke = visualChild(window->contentItem(), QStringLiteral("prefReset-staffStroke"));
    REQUIRE(stylePicker);
    REQUIRE(strokePicker);
    REQUIRE(resetStyle);
    REQUIRE(resetStroke);
    REQUIRE(QMetaObject::invokeMethod(stylePicker, "activated", Q_ARG(int, 3)));
    REQUIRE(QMetaObject::invokeMethod(strokePicker, "activated", Q_ARG(int, 2)));
    REQUIRE(settle([&] {
        return stylePicker->property("currentIndex").toInt() == 3 &&
               strokePicker->property("currentIndex").toInt() == 2;
    }));
    CHECK(stylePicker->property("currentText").toString().contains(QStringLiteral("Petaluma")));
    const auto exportStyle = ghostnote::app::ScoreStyleSettings::styleOf(score);
    CHECK(exportStyle.face == ghostnote::notation::ScoreFace::Petaluma);
    CHECK(exportStyle.stroke == ghostnote::notation::StaffStroke::Fine);
    REQUIRE(QMetaObject::invokeMethod(resetStyle, "clicked"));
    CHECK(stylePicker->property("currentIndex").toInt() == 0);
    CHECK(strokePicker->property("currentIndex").toInt() == 2);
    REQUIRE(QMetaObject::invokeMethod(resetStroke, "clicked"));
    CHECK(strokePicker->property("currentIndex").toInt() == 0);
    CHECK(score->page(0) == laidOut);
    CHECK(score->layoutWork() == layoutJobs);
    CHECK(score->sequenceWork() == sequenceJobs);
    CHECK_FALSE(score->modified());

    auto* scoreViewScope =
        visualChild(window->contentItem(), QStringLiteral("prefScope-scoreView"));
    auto* scoreViewValue =
        visualChild(window->contentItem(), QStringLiteral("prefValue-scoreView"));
    auto* scoreViewControl =
        visualChild(window->contentItem(), QStringLiteral("prefControl-scoreView"));
    auto* resetScoreView =
        visualChild(window->contentItem(), QStringLiteral("prefReset-scoreView"));
    REQUIRE(scoreViewScope != nullptr);
    REQUIRE(scoreViewValue != nullptr);
    REQUIRE(scoreViewControl != nullptr);
    REQUIRE(resetScoreView != nullptr);
    CHECK(scoreViewScope->property("text").toString() == QStringLiteral("Current song"));
    CHECK(scoreViewValue->property("text").toString() == QStringLiteral("Both"));
    REQUIRE(QMetaObject::invokeMethod(scoreViewControl, "activated", Q_ARG(int, 1)));
    REQUIRE(settle([&] {
        return scoreViewValue->property("text").toString() == QStringLiteral("Tablature") &&
               score->view() == ScoreDocument::View::Tablature;
    }));
    REQUIRE(QMetaObject::invokeMethod(resetScoreView, "clicked"));
    REQUIRE(settle([&] { return score->view() == ScoreDocument::View::Both; }));

    auto* zoomFitValue = visualChild(window->contentItem(), QStringLiteral("prefValue-zoomFit"));
    auto* zoomFitControl =
        visualChild(window->contentItem(), QStringLiteral("prefControl-zoomFit"));
    auto* zoomInButton = visualChild(window->contentItem(), QStringLiteral("prefAction-zoomIn"));
    auto* resetZoomFit = visualChild(window->contentItem(), QStringLiteral("prefReset-zoomFit"));
    REQUIRE(zoomFitValue != nullptr);
    REQUIRE(zoomFitControl != nullptr);
    REQUIRE(zoomInButton != nullptr);
    REQUIRE(resetZoomFit != nullptr);
    CHECK(zoomFitValue->property("text").toString() == QStringLiteral("Fit page"));
    REQUIRE(QMetaObject::invokeMethod(zoomFitControl, "activated", Q_ARG(int, 1)));
    REQUIRE(settle(
        [&] { return zoomFitValue->property("text").toString() == QStringLiteral("Fit width"); }));
    REQUIRE(QMetaObject::invokeMethod(zoomInButton, "clicked"));
    REQUIRE(settle([&] {
        return zoomFitValue->property("text").toString().startsWith(QStringLiteral("Custom ("));
    }));
    REQUIRE(QMetaObject::invokeMethod(resetZoomFit, "clicked"));
    REQUIRE(settle(
        [&] { return zoomFitValue->property("text").toString() == QStringLiteral("Fit page"); }));

    {
        AccessibleControls controls;
        controls.walk(window->contentItem());
        INFO(controls.problems().join(QStringLiteral("\n")).toStdString());
        CHECK(controls.problems().isEmpty());
    }

    // Editor -> Keys… opens the existing KeysDialog.
    REQUIRE(QMetaObject::invokeMethod(dialog, "selectCategoryById", Q_RETURN_ARG(bool, switched),
                                      Q_ARG(QString, QStringLiteral("editor"))));
    REQUIRE(switched);
    auto* openKeys = visualChild(window->contentItem(), QStringLiteral("prefAction-openKeys"));
    REQUIRE(openKeys != nullptr);
    REQUIRE(QMetaObject::invokeMethod(openKeys, "clicked"));
    QObject* keysDialog = nullptr;
    REQUIRE(settle([&] {
        keysDialog = window->findChild<QObject*>(QStringLiteral("keysDialog"));
        return keysDialog != nullptr && keysDialog->property("opened").toBool();
    }));
    REQUIRE(QMetaObject::invokeMethod(keysDialog, "close"));
    REQUIRE(settle([&] { return !keysDialog->property("visible").toBool(); }));

    CHECK_FALSE(score->modified());

    REQUIRE(QMetaObject::invokeMethod(dialog, "close"));
    REQUIRE(settle([&] { return !dialog->property("visible").toBool(); }));
    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(heardWarnings().isEmpty());
}

TEST_CASE("Preferences dialog: UX-15 playback, files, advanced, restart flags, search, and "
          "recovery/mix safety",
          "[app][preferences]") {
    const WarningScope warnings;
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());

    QQuickWindow* window = nullptr;
    const auto engine = loadMainWindow(dir, window);

    auto* documents = window->findChild<QObject*>(QStringLiteral("documents"));
    REQUIRE(documents != nullptr);
    REQUIRE(QMetaObject::invokeMethod(documents, "newSong",
                                      Q_ARG(QString, QStringLiteral("electric-guitar"))));
    auto* score = window->property("score").value<ScoreDocument*>();
    REQUIRE(score != nullptr);
    REQUIRE(settle([&] { return score->pageCount() > 0 && !score->busy(); }));
    REQUIRE_FALSE(score->modified());

    // Capture the song pointer and mix before touching preferences, and place a real recovery
    // file on disk in the recovery folder so we verify Preferences never deletes it.
    const auto initialSong = score->song();
    REQUIRE(initialSong != nullptr);
    const auto initialMix = initialSong->track(0).mix();
    ghostnote::app::RecoveryStore recoveryWriter(dir.filePath(QStringLiteral("recovery")));
    REQUIRE(recoveryWriter.write(*initialSong, QUrl(), QStringLiteral("Untouched Recovery"),
                                 recoveryWriter.removals()));
    const QString recoveryCopyPath = recoveryWriter.copyFile();
    REQUIRE(QFileInfo::exists(recoveryCopyPath));

    QObject* menuItem = findCommandItem(window, QStringLiteral("edit.preferences"));
    REQUIRE(menuItem != nullptr);
    REQUIRE(QMetaObject::invokeMethod(menuItem, "triggered"));
    QObject* dialog = nullptr;
    REQUIRE(settle([&] {
        dialog = window->findChild<QObject*>(QStringLiteral("preferencesDialog"));
        return dialog != nullptr && dialog->property("opened").toBool();
    }));

    // General: Language preference explicitly flags a restart requirement.
    auto* languageRestart =
        visualChild(window->contentItem(), QStringLiteral("prefRestart-language"));
    REQUIRE(languageRestart != nullptr);
    CHECK(languageRestart->isVisible());
    CHECK(languageRestart->property("text").toString().contains(QStringLiteral("restart"),
                                                                Qt::CaseInsensitive));

    // Playback: click/metronome, count-in, A-B loop, speed, follow playback, and MIDI pedal.
    bool switched = false;
    REQUIRE(QMetaObject::invokeMethod(dialog, "selectCategoryById", Q_RETURN_ARG(bool, switched),
                                      Q_ARG(QString, QStringLiteral("playback"))));
    REQUIRE(switched);

    auto* audio = dialog->property("playback").value<AudioController*>();
    auto* view = dialog->property("view").value<QQuickItem*>();
    REQUIRE(audio != nullptr);
    REQUIRE(view != nullptr);

    auto* metronomeControl =
        visualChild(window->contentItem(), QStringLiteral("prefControl-metronome"));
    auto* countInControl =
        visualChild(window->contentItem(), QStringLiteral("prefControl-countIn"));
    auto* followControl =
        visualChild(window->contentItem(), QStringLiteral("prefControl-followPlayback"));
    auto* loopControl =
        visualChild(window->contentItem(), QStringLiteral("prefControl-playbackLoop"));
    auto* loopReset = visualChild(window->contentItem(), QStringLiteral("prefReset-playbackLoop"));
    auto* loopValue = visualChild(window->contentItem(), QStringLiteral("prefValue-playbackLoop"));
    auto* speedControl =
        visualChild(window->contentItem(), QStringLiteral("prefControl-playbackSpeed"));
    auto* speedReset =
        visualChild(window->contentItem(), QStringLiteral("prefReset-playbackSpeed"));
    auto* pedalButton = visualChild(window->contentItem(), QStringLiteral("prefControl-midiPedal"));
    REQUIRE(metronomeControl != nullptr);
    REQUIRE(countInControl != nullptr);
    REQUIRE(followControl != nullptr);
    REQUIRE(loopControl != nullptr);
    REQUIRE(loopReset != nullptr);
    REQUIRE(loopValue != nullptr);
    REQUIRE(speedControl != nullptr);
    REQUIRE(speedReset != nullptr);
    REQUIRE(pedalButton != nullptr);

    // Syncs with Sound menu items and resets cleanly.
    QObject* metronomeMenu = findCommandItem(window, QStringLiteral("sound.metronome"));
    QObject* countInMenu = findCommandItem(window, QStringLiteral("sound.countIn"));
    QObject* followMenu = findCommandItem(window, QStringLiteral("sound.follow"));
    REQUIRE(metronomeMenu != nullptr);
    REQUIRE(countInMenu != nullptr);
    REQUIRE(followMenu != nullptr);

    REQUIRE(QMetaObject::invokeMethod(metronomeControl, "activated", Q_ARG(int, 1)));
    REQUIRE(settle([&] { return score->metronome(); }));
    CHECK(metronomeMenu->property("chosen").toBool());
    auto* resetMetronome =
        visualChild(window->contentItem(), QStringLiteral("prefReset-metronome"));
    REQUIRE(resetMetronome != nullptr);
    REQUIRE(QMetaObject::invokeMethod(resetMetronome, "clicked"));
    REQUIRE(settle([&] { return !score->metronome(); }));

    REQUIRE(QMetaObject::invokeMethod(countInControl, "activated", Q_ARG(int, 1)));
    REQUIRE(settle([&] { return audio->countIn(); }));
    CHECK(countInMenu->property("chosen").toBool());
    auto* resetCountIn = visualChild(window->contentItem(), QStringLiteral("prefReset-countIn"));
    REQUIRE(resetCountIn != nullptr);
    REQUIRE(QMetaObject::invokeMethod(resetCountIn, "clicked"));
    REQUIRE(settle([&] { return !audio->countIn(); }));

    CHECK(view->property("followCursor").toBool());
    REQUIRE(QMetaObject::invokeMethod(followControl, "activated", Q_ARG(int, 0)));
    REQUIRE(settle([&] { return !view->property("followCursor").toBool(); }));
    CHECK_FALSE(followMenu->property("chosen").toBool());
    auto* resetFollow =
        visualChild(window->contentItem(), QStringLiteral("prefReset-followPlayback"));
    REQUIRE(resetFollow != nullptr);
    REQUIRE(QMetaObject::invokeMethod(resetFollow, "clicked"));
    REQUIRE(settle([&] { return view->property("followCursor").toBool(); }));

    // Search reads the same command that the toolbar and Settings display.
    auto* loopMenu = findCommandItem(window, QStringLiteral("sound.loop"));
    auto* loopButton = visualChild(window->contentItem(), QStringLiteral("loopButton"));
    auto* loopAction =
        visualChild(window->contentItem(), QStringLiteral("prefControl-playbackLoop"));
    REQUIRE(loopMenu);
    REQUIRE(loopButton);
    REQUIRE(loopAction);
    const auto checkLoop = [&](const QString& name) {
        CHECK(loopMenu->property("text").toString() == name);
        CHECK(loopButton->property("text").toString() == name);
        CHECK(loopAction->property("text").toString() == name);
    };
    checkLoop(QStringLiteral("Mark loop start (A)"));
    audio->markLoop();
    checkLoop(QStringLiteral("Mark loop end (B)"));
    audio->clearLoop();
    // A-B loop mark + reset.
    audio->setLoop(1.0, 4.0);
    REQUIRE(settle([&] { return audio->looping(); }));
    checkLoop(QStringLiteral("Clear A–B loop"));
    CHECK(loopValue->property("text").toString().contains(QStringLiteral("0:01")));
    REQUIRE(loopReset->property("enabled").toBool());
    REQUIRE(QMetaObject::invokeMethod(loopReset, "clicked"));
    REQUIRE(settle([&] { return !audio->looping() && !audio->loopMarked(); }));

    // Playback speed scales and resets back to 100 %.
    speedControl->setProperty("value", 75);
    REQUIRE(QMetaObject::invokeMethod(speedControl, "valueModified"));
    REQUIRE(settle([&] { return score->speed() == 75; }));
    REQUIRE(QMetaObject::invokeMethod(speedReset, "clicked"));
    REQUIRE(settle([&] { return score->speed() == 100; }));

    // MIDI pedal button opens the existing PedalDialog.
    REQUIRE(QMetaObject::invokeMethod(pedalButton, "clicked"));
    QObject* pedalDialog = nullptr;
    REQUIRE(settle([&] {
        pedalDialog = window->findChild<QObject*>(QStringLiteral("pedalDialog"));
        return pedalDialog != nullptr && pedalDialog->property("opened").toBool();
    }));
    REQUIRE(QMetaObject::invokeMethod(pedalDialog, "close"));
    REQUIRE(settle([&] { return !pedalDialog->property("visible").toBool(); }));

    // Files: audio export format, crash-recovery autosave status, and atomic save note.
    REQUIRE(QMetaObject::invokeMethod(dialog, "selectCategoryById", Q_RETURN_ARG(bool, switched),
                                      Q_ARG(QString, QStringLiteral("files"))));
    REQUIRE(switched);
    auto* formatControl =
        visualChild(window->contentItem(), QStringLiteral("prefControl-audioFormat"));
    auto* formatReset = visualChild(window->contentItem(), QStringLiteral("prefReset-audioFormat"));
    auto* crashValue =
        visualChild(window->contentItem(), QStringLiteral("prefValue-crashRecovery"));
    auto* crashNotice =
        visualChild(window->contentItem(), QStringLiteral("prefNotice-crashRecovery"));
    auto* atomicValue =
        visualChild(window->contentItem(), QStringLiteral("prefValue-atomicSaving"));
    REQUIRE(formatControl != nullptr);
    REQUIRE(formatReset != nullptr);
    REQUIRE(crashValue != nullptr);
    REQUIRE(crashNotice != nullptr);
    REQUIRE(atomicValue != nullptr);

    CHECK(crashValue->property("text").toString() == QStringLiteral("Every 5 seconds"));
    CHECK(crashNotice->property("text").toString().contains(
        dir.filePath(QStringLiteral("recovery"))));
    CHECK(atomicValue->property("text").toString() == QStringLiteral("Atomic save"));

    REQUIRE(QMetaObject::invokeMethod(formatControl, "activated", Q_ARG(int, 3)));
    REQUIRE(settle([&] { return audio->audioFormat() == QStringLiteral("flac16"); }));
    REQUIRE(QMetaObject::invokeMethod(formatReset, "clicked"));
    REQUIRE(settle([&] { return audio->audioFormat() == QStringLiteral("wav16"); }));

    // Advanced: performance and diagnostics with restart flags.
    REQUIRE(QMetaObject::invokeMethod(dialog, "selectCategoryById", Q_RETURN_ARG(bool, switched),
                                      Q_ARG(QString, QStringLiteral("advanced"))));
    REQUIRE(switched);
    auto* layoutCacheValue =
        visualChild(window->contentItem(), QStringLiteral("prefValue-layoutCache"));
    auto* audioEngineValue =
        visualChild(window->contentItem(), QStringLiteral("prefValue-audioEngine"));
    auto* graphicsValue =
        visualChild(window->contentItem(), QStringLiteral("prefValue-graphicsBackend"));
    auto* graphicsRestart =
        visualChild(window->contentItem(), QStringLiteral("prefRestart-graphicsBackend"));
    auto* pathsRestart =
        visualChild(window->contentItem(), QStringLiteral("prefRestart-diagnosticPaths"));
    auto* buildUpdatesButton =
        visualChild(window->contentItem(), QStringLiteral("prefControl-buildUpdates"));
    REQUIRE(layoutCacheValue != nullptr);
    REQUIRE(audioEngineValue != nullptr);
    REQUIRE(graphicsValue != nullptr);
    REQUIRE(graphicsRestart != nullptr);
    REQUIRE(pathsRestart != nullptr);
    REQUIRE(buildUpdatesButton != nullptr);
    CHECK_FALSE(layoutCacheValue->property("text").toString().isEmpty());
    CHECK_FALSE(audioEngineValue->property("text").toString().isEmpty());
    CHECK_FALSE(graphicsValue->property("text").toString().isEmpty());
    CHECK(graphicsRestart->isVisible());
    CHECK(pathsRestart->isVisible());

    {
        AccessibleControls controls;
        controls.walk(window->contentItem());
        INFO(controls.problems().join(QStringLiteral("\n")).toStdString());
        CHECK(controls.problems().isEmpty());
    }

    // Searchability of UX-15 entries in English and Spanish.
    auto* searchField =
        visualChild(window->contentItem(), QStringLiteral("preferencesSearchField"));
    REQUIRE(searchField != nullptr);
    searchField->setProperty("text", QStringLiteral("bucle"));
    REQUIRE(settle([&] {
        return visualChild(window->contentItem(),
                           QStringLiteral("prefSearchResult-playbackLoop")) != nullptr;
    }));
    searchField->setProperty("text", QStringLiteral("autoguardado"));
    REQUIRE(settle([&] {
        return visualChild(window->contentItem(),
                           QStringLiteral("prefSearchResult-crashRecovery")) != nullptr;
    }));
    searchField->setProperty("text", QStringLiteral("frecuencia muestreo"));
    REQUIRE(settle([&] {
        return visualChild(window->contentItem(),
                           QStringLiteral("prefSearchResult-deviceFormat")) != nullptr;
    }));
    searchField->forceActiveFocus();
    REQUIRE(settle([&] { return searchField->hasActiveFocus(); }));
    sendKey(window, Qt::Key_Return);
    REQUIRE(settle([&] {
        auto* btn = visualChild(window->contentItem(), QStringLiteral("prefControl-deviceFormat"));
        QQuickItem* focused = window->activeFocusItem();
        return !dialog->property("searching").toBool() &&
               dialog->property("activeCategoryId").toString() == QStringLiteral("audio") &&
               btn != nullptr && focused != nullptr &&
               (focused == btn || btn->isAncestorOf(focused));
    }));

    // Verify recovery file on disk was never deleted and song mix/modified state stayed intact.
    CHECK(QFileInfo::exists(recoveryCopyPath));
    CHECK_FALSE(score->modified());
    CHECK(score->song() == initialSong);
    CHECK(score->song()->track(0).mix() == initialMix);

    REQUIRE(QMetaObject::invokeMethod(dialog, "close"));
    REQUIRE(settle([&] { return !dialog->property("visible").toBool(); }));
    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(heardWarnings().isEmpty());
}

TEST_CASE("Preferences dialog: UX-15 audio missing-device recovery and unavailable option "
          "explanations",
          "[app][preferences]") {
    const WarningScope warnings;
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString iniFile = dir.filePath(QStringLiteral("settings.ini"));

    class FakeAudioDevice final : public ghostnote::audio::OutputDevice {
    public:
        std::vector<ghostnote::audio::OutputDeviceInfo> devices{
            {.type = "Fake", .name = "Speakers", .isDefault = true},
            {.type = "Fake", .name = "Headphones", .isDefault = false},
        };

        std::expected<void, std::string>
        open(const ghostnote::audio::OutputDeviceChoice& device) override {
            if (!device.isDefault() && device.name != "Speakers" && device.name != "Headphones") {
                open_.store(false);
                rate_.store(0.0);
                description_.clear();
                return std::unexpected("no output device \"" + device.type + " / " + device.name +
                                       "\"");
            }
            const std::string resolved = device.isDefault() ? "Speakers" : device.name;
            open_.store(true);
            rate_.store(48000.0);
            description_ = "Fake / " + resolved + " @ 48000 Hz, 256 samples";
            return {};
        }

        std::vector<ghostnote::audio::OutputDeviceInfo> outputDevices() override { return devices; }
        [[nodiscard]] std::string deviceDescription() const override { return description_; }
        [[nodiscard]] double sampleRate() const override {
            return open_.load() ? rate_.load() : 0.0;
        }
        void setSource(ghostnote::audio::AudioSource*) override {}
        void playTone(double, double) noexcept override { tonePlaying_.store(true); }
        void stop() noexcept override { tonePlaying_.store(false); }
        [[nodiscard]] bool isPlaying() const noexcept override { return tonePlaying_.load(); }
        [[nodiscard]] ghostnote::audio::BlockTiming blockTiming() const override { return {}; }
        void resetBlockTiming() noexcept override {}

    private:
        std::atomic<bool> open_{false};
        std::atomic<double> rate_{0.0};
        std::atomic<bool> tonePlaying_{false};
        std::string description_;
    };

    SongToEdit song("new");
    WindowState state;
    state.setSettingsFile(iniFile);
    Updates updates;
    updates.setSettingsFile(iniFile);
    ghostnote::app::DocumentSet documentSet;
    documentSet.setRecoveryFolder(dir.filePath(QStringLiteral("recovery")));

    AudioController audio([] { return std::make_unique<FakeAudioDevice>(); });
    audio.setDocument(&song.score);

    // Pre-select a missing device and attempt to play a test tone so an error is active.
    audio.setOutputDevice(QStringLiteral("Fake"), QStringLiteral("MissingInterface"));
    audio.playTestTone(440.0, 0.5);
    REQUIRE(settle([&] { return !audio.openingDevice() && !audio.errorMessage().isEmpty(); }));
    CHECK_FALSE(audio.playing());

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
            required property DocumentSet documentSet

            PreferencesDialog {
                id: dialog
                objectName: "preferencesDialog"
                parent: win.contentItem
                anchors.centerIn: parent
                windowSettings: win.windowSettings
                updateCheck: win.updateCheck
                playback: win.playback
                document: win.document
                documentSet: win.documentSet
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
        {QStringLiteral("documentSet"), QVariant::fromValue(&documentSet)},
    }));
    auto* window = qobject_cast<QQuickWindow*>(root.get());
    REQUIRE(window != nullptr);
    auto* dialog = window->findChild<QObject*>(QStringLiteral("preferencesDialog"));
    REQUIRE(dialog != nullptr);
    REQUIRE(settle([&] { return dialog->property("opened").toBool(); }));

    bool switched = false;
    REQUIRE(QMetaObject::invokeMethod(dialog, "selectCategoryById", Q_RETURN_ARG(bool, switched),
                                      Q_ARG(QString, QStringLiteral("audio"))));
    REQUIRE(switched);
    REQUIRE(
        settle([&] { return !audio.listingOutputDevices() && !audio.outputDevices().isEmpty(); }));

    // Missing device and unavailable options explain why.
    auto* deviceNotice =
        visualChild(window->contentItem(), QStringLiteral("prefNotice-outputDevice"));
    auto* audioErrorNote = visualChild(window->contentItem(), QStringLiteral("audioErrorNote"));
    auto* devicePicker =
        visualChild(window->contentItem(), QStringLiteral("prefControl-outputDevice"));
    auto* formatValue =
        visualChild(window->contentItem(), QStringLiteral("prefValue-deviceFormat"));
    auto* testToneBtn =
        visualChild(window->contentItem(), QStringLiteral("prefControl-deviceFormat"));
    REQUIRE(deviceNotice != nullptr);
    REQUIRE(audioErrorNote != nullptr);
    REQUIRE(devicePicker != nullptr);
    REQUIRE(formatValue != nullptr);
    REQUIRE(testToneBtn != nullptr);

    CHECK(deviceNotice->isVisible());
    CHECK(deviceNotice->property("text").toString().contains(QStringLiteral("MissingInterface")));
    CHECK(audioErrorNote->isVisible());
    CHECK(formatValue->property("text").toString() == QStringLiteral("Opens on play"));

    if (audio.includedSoundFont().isEmpty()) {
        auto* useIncludedSf =
            visualChild(window->contentItem(), QStringLiteral("prefAction-useIncludedSoundFont"));
        auto* sfNotice = visualChild(window->contentItem(), QStringLiteral("prefNotice-soundFont"));
        REQUIRE(useIncludedSf != nullptr);
        REQUIRE(sfNotice != nullptr);
        CHECK_FALSE(useIncludedSf->property("enabled").toBool());
        CHECK(sfNotice->isVisible());
        CHECK(sfNotice->property("text").toString().contains(QStringLiteral("unavailable")));
    }
    if (audio.includedGuitarSfz().isEmpty()) {
        auto* useIncludedGuitar =
            visualChild(window->contentItem(), QStringLiteral("prefAction-useIncludedGuitarSfz"));
        auto* guitarNotice =
            visualChild(window->contentItem(), QStringLiteral("prefNotice-guitarSfz"));
        REQUIRE(useIncludedGuitar != nullptr);
        REQUIRE(guitarNotice != nullptr);
        CHECK_FALSE(useIncludedGuitar->property("enabled").toBool());
        CHECK(guitarNotice->isVisible());
        CHECK(guitarNotice->property("text").toString().contains(QStringLiteral("unavailable")));
    }

    // Recover from the missing device by switching to a present output device (index 1: Speakers).
    REQUIRE(QMetaObject::invokeMethod(devicePicker, "activated", Q_ARG(int, 1)));
    REQUIRE(settle([&] {
        return audio.outputDeviceName() == QStringLiteral("Speakers") &&
               audio.errorMessage().isEmpty();
    }));
    CHECK_FALSE(deviceNotice->isVisible());
    CHECK_FALSE(audioErrorNote->isVisible());

    // Play test tone succeeds on the recovered device and populates device-dependent rate/buffer.
    REQUIRE(QMetaObject::invokeMethod(testToneBtn, "clicked"));
    REQUIRE(settle([&] { return audio.playing() && !audio.deviceDescription().isEmpty(); }));
    CHECK(audio.errorMessage().isEmpty());
    CHECK(formatValue->property("text").toString() ==
          QStringLiteral("Fake / Speakers @ 48000 Hz, 256 samples"));

    REQUIRE(QMetaObject::invokeMethod(dialog, "close"));
    REQUIRE(settle([&] { return !dialog->property("visible").toBool(); }));
    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(heardWarnings().isEmpty());
}

TEST_CASE(
    "Preferences dialog: the symbols of the score, drawn and coloured one by one or by palette",
    "[app][preferences][symbols]") {
    const WarningScope warnings;
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QQuickWindow* window = nullptr;
    const auto engine = loadMainWindow(dir, window);
    QObject* menuItem = findCommandItem(window, QStringLiteral("edit.preferences"));
    REQUIRE(menuItem != nullptr);
    REQUIRE(QMetaObject::invokeMethod(menuItem, "triggered"));
    QObject* dialog = nullptr;
    REQUIRE(settle([&] {
        dialog = window->findChild<QObject*>(QStringLiteral("preferencesDialog"));
        return dialog != nullptr && dialog->property("opened").toBool();
    }));
    auto* state = dialog->property("windowSettings").value<QObject*>();
    REQUIRE(state != nullptr);

    // A symbol's menu opens the page at its row, the dialog closed before.
    REQUIRE(QMetaObject::invokeMethod(dialog, "close"));
    REQUIRE(settle([&] { return !dialog->property("visible").toBool(); }));
    REQUIRE(QMetaObject::invokeMethod(dialog, "openSymbol",
                                      Q_ARG(QString, QStringLiteral("palm-mute"))));
    const auto item = [&](const char* name) {
        return visualChild(window->contentItem(), QString::fromLatin1(name));
    };
    QQuickItem* row = nullptr;
    REQUIRE(settle([&] {
        row = item("symbolRow-palm-mute");
        return row != nullptr && row->isVisible() && row->height() > 0.0;
    }));
    QQuickItem* page = item("preferencesPageFlickable");
    REQUIRE(page != nullptr);
    const auto inView = [&] {
        const double top = row->mapToItem(page, QPointF(0.0, 0.0)).y();
        return dialog->property("opened").toBool() && top >= 0.0 &&
               top + row->height() <= page->height() + 1.0;
    };
    CHECK(settle(inView));
    // And it stays there.
    QElapsedTimer still;
    still.start();
    while (still.elapsed() < 200) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    CHECK(inView());

    // Its drawings: a click chooses one, and the arrows go on from it.
    const auto click = [&](const char* name) {
        QQuickItem* target = item(name);
        REQUIRE(target != nullptr);
        REQUIRE(QMetaObject::invokeMethod(target, "click"));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        return target;
    };
    QQuickItem* sleeve = click("symbolDrawing-palm-mute-sleeve");
    CHECK(state->property("symbolDrawings").toString() == QStringLiteral("palm-mute=sleeve"));
    CHECK(settle([&] { return sleeve->property("chosen").toBool(); }));
    CHECK(item("symbolDrawing-palm-mute-sleeve") == sleeve); // the tiles stay
    sleeve->forceActiveFocus(Qt::TabFocusReason);
    REQUIRE(settle([&] { return sleeve->hasActiveFocus(); }));
    sendKey(window, Qt::Key_Right);
    CHECK(state->property("symbolDrawings").toString().isEmpty()); // round to the first
    CHECK(item("symbolDrawing-palm-mute-bar")->hasActiveFocus());

    // Its colour, a palette, and one of the reader's own.
    CHECK(item("symbolReset-palm-mute")->isVisible() == false);
    click("symbolColour-palm-mute-amber");
    CHECK(state->property("symbolColours").toString() == QStringLiteral("palm-mute=amber"));
    CHECK(item("symbolReset-palm-mute")->isVisible());
    QQuickItem* name = item("symbolPaletteName");
    REQUIRE(name != nullptr);
    CHECK(name->isVisible());
    name->setProperty("text", QStringLiteral("Mine"));
    click("symbolPaletteKeep");
    CHECK(settle([&] { return item("symbolPalette-own:Mine") != nullptr; }));
    CHECK_FALSE(name->isVisible());
    click("symbolPalette-family");
    CHECK(state->property("symbolColours").toString().contains(QStringLiteral("let-ring=green")));
    click("symbolPalette-own:Mine");
    CHECK(state->property("symbolColours").toString() == QStringLiteral("palm-mute=amber"));
    click("symbolPaletteRemove");
    CHECK(settle([&] { return item("symbolPalette-own:Mine") == nullptr; }));
    click("symbolsResetAll");
    CHECK(state->property("symbolColours").toString().isEmpty());
    INFO(heardWarnings().join(QLatin1Char('\n')).toStdString());
    CHECK(heardWarnings().isEmpty());
}

TEST_CASE("Window notices: recovery actions and diagnostics in English and Spanish",
          "[app][ux18]") {
    bool spanish = false;
    SECTION("English") {}
    SECTION("Spanish") {
        spanish = true;
    }
    QTranslator translator;
    if (spanish) {
        REQUIRE(translator.load(QStringLiteral(GHOSTNOTE_APP_SPANISH_QM)));
        REQUIRE(QCoreApplication::installTranslator(&translator));
    }
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QQuickWindow* window = nullptr;
    const auto engine = loadMainWindow(dir, window);
    auto* documents = window->findChild<QObject*>(QStringLiteral("documents"));
    auto* toast = window->findChild<QObject*>(QStringLiteral("toast"));
    REQUIRE(documents);
    REQUIRE(toast);
    const auto message = [&] {
        return toast->property("message").toString();
    };
    REQUIRE(QMetaObject::invokeMethod(
        documents, "openTablature",
        Q_ARG(QString, QStringLiteral("Title: "
                                      "Riff\ne|--0---2---|\nB|-----------|\nG|-----------|\nD|-----"
                                      "------|\nA|-----------|\nE|-----------|\n"))));
    auto* score = window->property("score").value<ScoreDocument*>();
    REQUIRE(score);
    REQUIRE(settle([&] { return !score->busy() && !score->importWarnings().isEmpty(); }));
    CHECK(message().contains(spanish ? QStringLiteral("Revísalos") : QStringLiteral("Review")));
    CHECK(!toast->property("details").toStringList().isEmpty());
    const auto song = score->song();
    const auto undo = score->undoName();
    CHECK(score->setTrackTuning(0, QStringLiteral("invalid"), 0, true, false) == -1);
    CHECK(message().contains(spanish ? QStringLiteral("afinación") : QStringLiteral("tuning")));
    CHECK(message().contains(QStringLiteral("D2 A2")));
    CHECK(score->song() == song);
    CHECK(score->undoName() == undo);
    const auto blocked = dir.filePath(QStringLiteral("blocked.ghost"));
    REQUIRE(QDir().mkpath(blocked));
    score->save(QUrl::fromLocalFile(blocked));
    REQUIRE(settle([&] { return !score->saving(); }));
    CHECK(score->modified());
    CHECK(message().contains(spanish ? QStringLiteral("No se guardó")
                                     : QStringLiteral("was not saved")));
    CHECK(toast->property("actionText").toString() ==
          (spanish ? QStringLiteral("Guardar como…") : QStringLiteral("Save as…")));
    CHECK(toast->property("details").toStringList().join(' ').contains(
        QStringLiteral("blocked.ghost")));
    if (spanish) {
        CHECK(translator.translate("TunerPane", "Retry input") ==
              QStringLiteral("Reintentar entrada"));
        QCoreApplication::removeTranslator(&translator);
    }
}
