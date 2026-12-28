// SPDX-License-Identifier: AGPL-3.0-or-later
// Settings (ADR-0490): every option with its row, its words and its drawing;
// the search, the keyboard, what was changed, and that the menus and the window
// tell the same. None of it marks the song modified.
#include <ghostnote/audio/output_device.hpp>

#include "accessible_controls.hpp"
#include "audio_controller.hpp"
#include "document_set.hpp"
#include "key_map.hpp"
#include "preferences.hpp"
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
#include <QJSValue>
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
bool settle(Done done, int timeoutMs = 15000) {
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

// What a QML function returned, out of its JavaScript value.
QVariant plain(const QVariant& value) {
    return value.metaType() == QMetaType::fromType<QJSValue>() ? value.value<QJSValue>().toVariant()
                                                               : value;
}

/// Settings in a window of the app, driven as its user would.
struct SettingsWindow {
    QTemporaryDir dir;
    QQuickWindow* window = nullptr;
    std::unique_ptr<QQmlApplicationEngine> engine;
    QObject* dialog = nullptr;

    SettingsWindow() {
        REQUIRE(dir.isValid());
        engine = loadMainWindow(dir, window);
    }

    void open() {
        QObject* menuItem = findCommandItem(window, QStringLiteral("edit.preferences"));
        REQUIRE(menuItem != nullptr);
        REQUIRE(QMetaObject::invokeMethod(menuItem, "triggered"));
        waitOpen();
    }

    void waitOpen() {
        REQUIRE(settle([&] {
            dialog = window->findChild<QObject*>(QStringLiteral("preferencesDialog"));
            return dialog != nullptr && dialog->property("opened").toBool();
        }));
    }

    void close() {
        REQUIRE(QMetaObject::invokeMethod(dialog, "close"));
        REQUIRE(settle([&] { return !dialog->property("visible").toBool(); }));
    }

    ScoreDocument* newSong() {
        auto* documents = window->findChild<QObject*>(QStringLiteral("documents"));
        REQUIRE(documents != nullptr);
        REQUIRE(QMetaObject::invokeMethod(documents, "newSong",
                                          Q_ARG(QString, QStringLiteral("electric-guitar"))));
        auto* score = window->property("score").value<ScoreDocument*>();
        REQUIRE(score != nullptr);
        REQUIRE(settle([&] { return score->pageCount() > 0 && !score->busy(); }));
        return score;
    }

    [[nodiscard]] QQuickItem* item(const QString& name) const {
        return visualChild(window->contentItem(), name);
    }

    void category(const QString& id) {
        REQUIRE(QMetaObject::invokeMethod(dialog, "selectCategory", Q_ARG(QString, id)));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        CHECK(dialog->property("category").toString() == id);
    }

    QQuickItem* click(const QString& name) {
        CAPTURE(name.toStdString());
        QQuickItem* target = item(name);
        REQUIRE(target != nullptr);
        REQUIRE(target->isEnabled());
        REQUIRE(QMetaObject::invokeMethod(target, "click"));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        return target;
    }

    void search(const QString& text) {
        QQuickItem* field = item(QStringLiteral("preferencesSearch"));
        REQUIRE(field != nullptr);
        field->setProperty("text", text);
        REQUIRE(QMetaObject::invokeMethod(dialog, "find", Q_ARG(QString, text)));
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }

    /// The options in the list, top to bottom. The sound of the program is left
    /// out: another test puts one beside it for a while, which these do not open.
    [[nodiscard]] QStringList rows() const {
        QStringList ids;
        for (const QVariant& line : plain(dialog->property("lines")).toList()) {
            const QString id = line.toMap().value(QStringLiteral("prefId")).toString();
            if (!id.isEmpty() && id != QStringLiteral("soundFont")) {
                ids.append(id);
            }
        }
        return ids;
    }

    [[nodiscard]] bool keyboardIn(const QString& name) const {
        const QQuickItem* holder = item(name);
        const QQuickItem* focused = window->activeFocusItem();
        return holder != nullptr && focused != nullptr &&
               (focused == holder || holder->isAncestorOf(focused));
    }
};

/// Settings alone in a small window, over objects of the test.
std::unique_ptr<QObject> settingsAlone(QQmlEngine& engine, WindowState& state, Updates& updates,
                                       AudioController& audio, ScoreDocument& document) {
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
        {QStringLiteral("document"), QVariant::fromValue(&document)},
    }));
    REQUIRE(root != nullptr);
    return root;
}

void checkQuiet() {
    INFO(heardWarnings().join(QLatin1Char('\n')).toStdString());
    CHECK(heardWarnings().isEmpty());
}

} // namespace

TEST_CASE("Settings: opens from the menu, the gear and the palette, and changes with the window",
          "[app][preferences]") {
    const WarningScope warnings;
    SettingsWindow app;
    // Nothing of it is made before it is first opened.
    CHECK(app.window->findChild<QObject*>(QStringLiteral("preferencesDialog")) == nullptr);
    auto* keyMap = app.engine->singletonInstance<KeyMap*>(QStringLiteral("Ghostnote.App"),
                                                          QStringLiteral("KeyMap"));
    auto* themes = app.engine->singletonInstance<Themes*>(QStringLiteral("Ghostnote.App"),
                                                          QStringLiteral("Themes"));
    REQUIRE(keyMap != nullptr);
    REQUIRE(themes != nullptr);
    CHECK(findCommandItem(app.window, QStringLiteral("edit.preferences"))
              ->property("keys")
              .toString() == keyMap->label(QStringLiteral("Ctrl+,")));

    QQuickItem* gear = app.click(QStringLiteral("settingsButton"));
    app.waitOpen();
    CHECK(gear->property("checked").toBool());
    REQUIRE(settle([&] { return app.keyboardIn(QStringLiteral("preferencesSearch")); }));
    app.close();
    CHECK_FALSE(gear->property("checked").toBool());

    auto* palette = app.window->findChild<QObject*>(QStringLiteral("commandPalette"));
    REQUIRE(palette != nullptr);
    REQUIRE(QMetaObject::invokeMethod(palette, "show",
                                      Q_ARG(QString, QStringLiteral("metr\u00f3nomo"))));
    REQUIRE(settle([&] { return palette->property("opened").toBool(); }));
    CHECK(palette->property("chosenId").toString().startsWith(QStringLiteral("pref:metronome")));
    REQUIRE(QMetaObject::invokeMethod(palette, "runChosen", Q_ARG(bool, false)));
    app.waitOpen();
    CHECK(app.dialog->property("category").toString() == QStringLiteral("playback"));
    CHECK(app.dialog->property("onStage").toString().startsWith(QStringLiteral("metronome")));

    // With no song the options that are the song's say so.
    QQuickItem* click = app.item(QStringLiteral("prefControl-metronome"));
    REQUIRE(click != nullptr);
    CHECK_FALSE(click->isEnabled());
    ScoreDocument* score = app.newSong();
    CHECK(settle([&] { return click->isEnabled(); }));

    // The menus and Settings tell the same.
    app.category(QStringLiteral("editor"));
    const QString longer = QStringLiteral("prefReset-secondDigit"); // there while changed
    CHECK(app.item(longer) == nullptr);
    REQUIRE(QMetaObject::invokeMethod(
        findCommandItem(app.window, QStringLiteral("edit.secondDigitLong")), "triggered"));
    CHECK(settle([&] { return app.item(longer) != nullptr; }));
    CHECK(score->secondDigitTime() == 1500);
    app.click(longer);
    CHECK(score->secondDigitTime() == 700);
    CHECK(app.item(longer) == nullptr);

    app.category(QStringLiteral("score"));
    REQUIRE(QMetaObject::invokeMethod(
        findCommandItem(app.window, QStringLiteral("view.continuous")), "triggered"));
    CHECK(score->continuous());
    app.click(QStringLiteral("prefChoice-continuous-0"));
    CHECK_FALSE(score->continuous());

    app.category(QStringLiteral("appearance"));
    app.click(QStringLiteral("prefChoice-appearance-2"));
    CHECK(themes->appearance() == QStringLiteral("dark"));
    app.click(QStringLiteral("prefChoice-lightTheme-1")); // chosen, it shows
    CHECK_FALSE(themes->dark());
    app.click(QStringLiteral("prefChoice-lightTheme-0"));
    app.click(QStringLiteral("prefChoice-themePalette-1"));
    CHECK_FALSE(themes->palette().isEmpty());
    app.click(QStringLiteral("prefReset-themePalette"));
    CHECK(themes->palette().isEmpty());

    CHECK_FALSE(score->modified());
    app.close();
    checkQuiet();
}

TEST_CASE("Settings: every option has its row, its words and a drawing for each value",
          "[app][preferences]") {
    const WarningScope warnings;
    SettingsWindow app;
    app.newSong();
    app.open();
    app.dialog->setProperty("unfolded", true);
    auto* values = app.dialog->property("values").value<QObject*>();
    auto* catalog = app.engine->singletonInstance<QObject*>(QStringLiteral("Ghostnote.App"),
                                                            QStringLiteral("PreferencesCatalog"));
    QQuickItem* preview = app.item(QStringLiteral("prefPreview"));
    REQUIRE(values != nullptr);
    REQUIRE(catalog != nullptr);
    REQUIRE(preview != nullptr);

    QString shown;
    for (const QVariant& each : plain(catalog->property("entries")).toList()) {
        const QVariantMap entry = each.toMap();
        const QString id = entry.value(QStringLiteral("prefId")).toString();
        CAPTURE(id.toStdString());
        CHECK_FALSE(entry.value(QStringLiteral("title")).toString().isEmpty());
        CHECK_FALSE(entry.value(QStringLiteral("description")).toString().isEmpty());
        CHECK_FALSE(entry.value(QStringLiteral("keywords")).toString().isEmpty());
        const QString category = entry.value(QStringLiteral("categoryId")).toString();
        if (category != shown) {
            shown = category;
            app.category(category);
            AccessibleControls controls;
            controls.walk(app.window->contentItem());
            INFO(controls.problems().join(QLatin1Char('\n')).toStdString());
            CHECK(controls.problems().isEmpty());
        }
        CHECK(app.item(QStringLiteral("prefControl-") + id) != nullptr);
        const QString kind = entry.value(QStringLiteral("kind")).toString();
        if (kind != QStringLiteral("action") && kind != QStringLiteral("info") &&
            !id.startsWith(QStringLiteral("symbol-"))) {
            QVariant value;
            REQUIRE(QMetaObject::invokeMethod(values, "read", Q_RETURN_ARG(QVariant, value),
                                              Q_ARG(QString, id)));
            CHECK(value.isValid()); // else its control shows and changes nothing
        }

        app.dialog->setProperty("onStage", id);
        app.dialog->setProperty("trial", QVariant());
        QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
        CHECK(preview->property("item").value<QObject*>() != nullptr);
        QVariant choices;
        REQUIRE(QMetaObject::invokeMethod(values, "choices", Q_RETURN_ARG(QVariant, choices),
                                          Q_ARG(QVariant, each)));
        QVariantList tries;
        for (const QVariant& choice : plain(choices).toList()) {
            tries.append(choice.toMap().value(QStringLiteral("value")));
            CHECK_FALSE(choice.toMap().value(QStringLiteral("name")).toString().isEmpty());
        }
        // What the dialog offers is what the table takes.
        if (const auto* row = ghostnote::app::preferences::find(id.toStdString())) {
            for (const QVariant& offered : std::as_const(tries)) {
                CAPTURE(offered.toString().toStdString());
                CHECK(ghostnote::app::preferences::readBack(*row, offered) == offered);
            }
        }
        if (entry.value(QStringLiteral("kind")) == QStringLiteral("switch")) {
            tries = {true, false};
        } else if (entry.contains(QStringLiteral("unit"))) {
            tries = {entry.value(QStringLiteral("min")), entry.value(QStringLiteral("max"))};
        }
        for (const QVariant& value : tries) {
            app.dialog->setProperty("trial", value);
            QCoreApplication::processEvents(QEventLoop::AllEvents, 5);
            CHECK(preview->height() > 0.0);
        }
    }
    CHECK(app.item(QStringLiteral("prefControl-rowDensity"))->isVisible());

    // In a narrow window the stage goes under the list.
    app.dialog->setProperty("trial", QVariant());
    app.window->setWidth(800);
    QQuickItem* stage = app.item(QStringLiteral("prefStage"));
    QQuickItem* list = app.item(QStringLiteral("preferencesList"));
    REQUIRE(stage != nullptr);
    REQUIRE(list != nullptr);
    CHECK(settle([&] { return stage->y() >= list->y() + list->height(); }));
    CHECK(list->height() > 100.0);
    app.close();
    checkQuiet();
}

TEST_CASE("Settings: the search forgives, offers the value named and clears before it closes",
          "[app][preferences]") {
    const WarningScope warnings;
    SettingsWindow app;
    app.newSong();
    app.open();

    // Mistyped, in either language, and by what it is for.
    app.search(QStringLiteral("metronmo"));
    CHECK(app.rows().contains(QStringLiteral("metronome")));
    app.search(QStringLiteral("latencia"));
    REQUIRE_FALSE(app.rows().isEmpty());
    CHECK(app.rows().front() == QStringLiteral("bufferSize"));
    // The value looked for is on the stage without being chosen.
    app.search(QStringLiteral("sepia"));
    REQUIRE_FALSE(app.rows().isEmpty());
    CHECK(app.rows().front() == QStringLiteral("lightTheme"));
    CHECK(app.dialog->property("trial").toString() == QStringLiteral("sepia"));
    // What is somewhere else is told, and a category goes to its first hit.
    app.search(QStringLiteral("metronome"));
    QQuickItem* playback = app.click(QStringLiteral("prefCategory-playback"));
    CHECK_FALSE(playback->property("current").toBool());
    CHECK(app.keyboardIn(QStringLiteral("prefRow-") + app.dialog->property("onStage").toString()));
    app.search(QStringLiteral("zzzz"));
    CHECK(app.rows().isEmpty());
    CHECK_FALSE(app.item(QStringLiteral("prefCategory-playback"))->isEnabled());

    // A letter more leaves the rows that stay as they were made.
    app.search(QStringLiteral("metro"));
    const QQuickItem* kept = app.item(QStringLiteral("prefRow-metronome"));
    REQUIRE(kept != nullptr);
    app.search(QStringLiteral("metron"));
    CHECK(app.item(QStringLiteral("prefRow-metronome")) == kept);

    // Down goes into the list and from row to row; Up comes back.
    app.search(QStringLiteral("metronome"));
    const QStringList rows = app.rows();
    REQUIRE(rows.size() > 1);
    app.item(QStringLiteral("preferencesSearch"))->forceActiveFocus();
    sendKey(app.window, Qt::Key_Down);
    CHECK(app.keyboardIn(QStringLiteral("prefRow-") + rows[0]));
    sendKey(app.window, Qt::Key_Down);
    CHECK(app.keyboardIn(QStringLiteral("prefRow-") + rows[1]));
    sendKey(app.window, Qt::Key_Up);
    sendKey(app.window, Qt::Key_Up);
    CHECK(app.keyboardIn(QStringLiteral("preferencesSearch")));

    sendKey(app.window, Qt::Key_Escape);
    CHECK(app.dialog->property("opened").toBool());
    CHECK(app.item(QStringLiteral("preferencesSearch"))->property("text").toString().isEmpty());
    sendKey(app.window, Qt::Key_Escape);
    CHECK(settle([&] { return !app.dialog->property("visible").toBool(); }));
    checkQuiet();
}

TEST_CASE("Settings: the rows of a category stay, and those of the others can be made ahead",
          "[app][preferences][performance]") {
    SettingsWindow app;
    app.newSong();
    app.open();
    // The one shown is made at once; the rest, which nobody has asked for yet,
    // one by one as they are asked to be made, until none is left.
    REQUIRE(app.item(QStringLiteral("prefRow-language")) != nullptr);
    CHECK(app.item(QStringLiteral("prefRow-atomicSaving")) == nullptr);
    int made = 0;
    for (bool more = true; more && made < 50; made += more ? 1 : 0) {
        REQUIRE(QMetaObject::invokeMethod(app.dialog, "makeMore", Q_RETURN_ARG(bool, more)));
    }
    CHECK(made > 5);
    CHECK(settle([&] { return app.item(QStringLiteral("prefRow-atomicSaving")) != nullptr; }));
    CHECK_FALSE(app.item(QStringLiteral("prefRow-atomicSaving"))->isVisible());

    app.category(QStringLiteral("score"));
    const QQuickItem* row = app.item(QStringLiteral("prefRow-zoomFit"));
    REQUIRE(row != nullptr);
    CHECK(row->isVisible());
    app.category(QStringLiteral("editor"));
    CHECK_FALSE(row->isVisible());
    app.category(QStringLiteral("score"));
    CHECK(app.item(QStringLiteral("prefRow-zoomFit")) == row);
    CHECK(row->isVisible());
}

TEST_CASE("Settings: what was changed is together, and goes back at once if confirmed",
          "[app][preferences]") {
    const WarningScope warnings;
    SettingsWindow app;
    ScoreDocument* score = app.newSong();
    app.open();
    auto* state = app.dialog->property("windowSettings").value<WindowState*>();
    REQUIRE(state != nullptr);
    app.category(QStringLiteral("changed"));
    CHECK(app.rows().isEmpty());

    state->setDimInactiveVoices(!state->dimInactiveVoices());
    state->setSecondDigit(0);
    app.category(QStringLiteral("changed"));
    CHECK(app.rows() ==
          QStringList{QStringLiteral("secondDigit"), QStringLiteral("dimInactiveVoices")});
    // A row put back by its arrow leaves the list.
    app.click(QStringLiteral("prefReset-secondDigit"));
    CHECK(app.rows() == QStringList{QStringLiteral("dimInactiveVoices")});
    CHECK(state->secondDigit() == 700);

    REQUIRE(
        QMetaObject::invokeMethod(app.dialog, "act", Q_ARG(QString, QStringLiteral("resetAll"))));
    CHECK(app.dialog->property("asking").toBool());
    REQUIRE(settle([&] { return app.keyboardIn(QStringLiteral("prefResetAllConfirm")); }));
    sendKey(app.window, Qt::Key_Escape); // refused: nothing changes
    CHECK_FALSE(app.dialog->property("asking").toBool());
    CHECK(app.rows().size() == 1);
    REQUIRE(
        QMetaObject::invokeMethod(app.dialog, "act", Q_ARG(QString, QStringLiteral("resetAll"))));
    app.click(QStringLiteral("prefResetAllConfirm"));
    CHECK(app.rows().isEmpty());
    CHECK(state->dimInactiveVoices());
    CHECK_FALSE(score->modified());
    app.close();
    checkQuiet();
}

TEST_CASE("Settings: an option put back is kept for the next run and the others with it",
          "[app][preferences]") {
    const WarningScope warnings;
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString iniFile = dir.filePath(QStringLiteral("settings.ini"));
    SongToEdit song("new");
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
        const auto root = settingsAlone(engine, state, updates, audio, song.score);
        auto* window = qobject_cast<QQuickWindow*>(root.get());
        auto* dialog = window->findChild<QObject*>(QStringLiteral("preferencesDialog"));
        REQUIRE(settle([&] { return dialog->property("opened").toBool(); }));
        REQUIRE(QMetaObject::invokeMethod(dialog, "selectCategory",
                                          Q_ARG(QString, QStringLiteral("editor"))));
        auto* reset = visualChild(window->contentItem(), QStringLiteral("prefReset-secondDigit"));
        REQUIRE(reset != nullptr);
        REQUIRE(QMetaObject::invokeMethod(reset, "click"));
        CHECK(state.secondDigit() == 700);
        CHECK_FALSE(state.dimInactiveVoices());
        CHECK(state.interfaceScale() == 120);
        CHECK(state.continuous());
        CHECK_FALSE(updates.checkAtStart());
        state.save();
    }
    WindowState next;
    next.setSettingsFile(iniFile);
    next.setRemember(true);
    CHECK(next.secondDigit() == 700);
    CHECK_FALSE(next.dimInactiveVoices());
    CHECK(next.interfaceScale() == 120);
    CHECK(next.continuous());
    Updates nextUpdates;
    nextUpdates.setSettingsFile(iniFile);
    nextUpdates.setRemember(true);
    CHECK_FALSE(nextUpdates.checkAtStart());
    CHECK_FALSE(song.score.modified());
    checkQuiet();
}

TEST_CASE("Settings: the built-in General sound leaves the guitar and bass sounds",
          "[app][preferences]") {
    const WarningScope warnings;
    SongToEdit song("new");
    WindowState state;
    Updates updates;
    AudioController audio;
    audio.setDocument(&song.score);
    audio.setSoundFont(QString::fromUtf8(GHOSTNOTE_TEST_SOUNDFONT));
    audio.setSfz(QStringLiteral("guitars"), QString::fromUtf8(GHOSTNOTE_TEST_SFZ));
    audio.setSfz(QStringLiteral("basses"), QString::fromUtf8(GHOSTNOTE_TEST_SFZ));
    REQUIRE(settle([&] { return !audio.loadingSoundFont(); }));
    REQUIRE_FALSE(audio.soundFont().isEmpty());

    QQmlEngine engine;
    const auto root = settingsAlone(engine, state, updates, audio, song.score);
    auto* window = qobject_cast<QQuickWindow*>(root.get());
    auto* dialog = window->findChild<QObject*>(QStringLiteral("preferencesDialog"));
    REQUIRE(settle([&] { return dialog->property("opened").toBool(); }));
    auto* values = dialog->property("values").value<QObject*>();
    REQUIRE(values != nullptr);
    REQUIRE(QMetaObject::invokeMethod(values, "write", Q_ARG(QString, QStringLiteral("soundFont")),
                                      Q_ARG(QVariant, QStringLiteral("builtin"))));
    CHECK(audio.soundFont().isEmpty());
    CHECK_FALSE(audio.guitarSfz().isEmpty());
    CHECK_FALSE(audio.bassSfz().isEmpty());
    checkQuiet();
}

TEST_CASE("Settings: an output unplugged is told, another is chosen and tried",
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
    AudioController audio([] { return std::make_unique<FakeAudioDevice>(); });
    audio.setDocument(&song.score);
    audio.setOutputDevice(QStringLiteral("Fake"), QStringLiteral("MissingInterface"));
    audio.playTestTone(440.0, 0.5);
    REQUIRE(settle([&] { return !audio.openingDevice() && !audio.errorMessage().isEmpty(); }));

    QQmlEngine engine;
    const auto root = settingsAlone(engine, state, updates, audio, song.score);
    auto* window = qobject_cast<QQuickWindow*>(root.get());
    auto* dialog = window->findChild<QObject*>(QStringLiteral("preferencesDialog"));
    REQUIRE(settle([&] { return dialog->property("opened").toBool(); }));
    REQUIRE(QMetaObject::invokeMethod(dialog, "selectCategory",
                                      Q_ARG(QString, QStringLiteral("audio"))));
    REQUIRE(
        settle([&] { return !audio.listingOutputDevices() && !audio.outputDevices().isEmpty(); }));

    const auto item = [&](const char* name) {
        QQuickItem* found = visualChild(window->contentItem(), QString::fromLatin1(name));
        CAPTURE(name);
        REQUIRE(found != nullptr);
        return found;
    };
    QQuickItem* notice = item("prefNotice");
    CHECK(dialog->property("onStage").toString() == QStringLiteral("outputDevice"));
    CHECK(notice->isVisible());
    CHECK(notice->property("text").toString().contains(QStringLiteral("MissingInterface")));

    REQUIRE(QMetaObject::invokeMethod(item("prefControl-outputDevice"), "choose",
                                      Q_ARG(QVariant, QStringLiteral("Fake\nSpeakers"))));
    REQUIRE(settle([&] {
        return audio.outputDeviceName() == QStringLiteral("Speakers") &&
               audio.errorMessage().isEmpty();
    }));
    CHECK_FALSE(notice->isVisible());
    REQUIRE(QMetaObject::invokeMethod(item("prefListen"), "click"));
    REQUIRE(settle([&] { return audio.playing() && !audio.deviceDescription().isEmpty(); }));

    // What the device gives is told where the buffer is chosen.
    dialog->setProperty("onStage", QStringLiteral("bufferSize"));
    CHECK(notice->property("text").toString().contains(QStringLiteral("256 samples")));
    REQUIRE(QMetaObject::invokeMethod(dialog, "close"));
    REQUIRE(settle([&] { return !dialog->property("visible").toBool(); }));
    checkQuiet();
}

TEST_CASE("Settings: the symbols of the score, drawn and coloured one by one or by palette",
          "[app][preferences][symbols]") {
    const WarningScope warnings;
    SettingsWindow app;
    app.open();
    auto* state = app.dialog->property("windowSettings").value<QObject*>();
    REQUIRE(state != nullptr);
    app.category(QStringLiteral("score"));
    CHECK(app.item(QStringLiteral("prefRow-symbol-palm-mute")) == nullptr); // folded
    app.close();

    // A symbol's menu opens it at its row, in view.
    REQUIRE(QMetaObject::invokeMethod(app.dialog, "openSymbol",
                                      Q_ARG(QString, QStringLiteral("palm-mute"))));
    app.waitOpen();
    const QString row = QStringLiteral("prefRow-symbol-palm-mute");
    QQuickItem* list = app.item(QStringLiteral("preferencesList"));
    REQUIRE(list != nullptr);
    CHECK(settle([&] {
        const QQuickItem* line = app.item(row);
        const double top = line != nullptr ? line->mapToItem(list, QPointF(0.0, 0.0)).y() : -1.0;
        return app.keyboardIn(row) && top >= 0.0 && top + line->height() <= list->height() + 1.0;
    }));

    // A click chooses a drawing and the arrows go on from it.
    const auto drawn = [&] {
        return state->property("symbolDrawings").toString();
    };
    QQuickItem* second = app.click(QStringLiteral("prefChoice-symbol-palm-mute-1"));
    CHECK(drawn().startsWith(QStringLiteral("palm-mute=")));
    CHECK(second->property("current").toBool());
    CHECK(app.item(QStringLiteral("prefChoice-symbol-palm-mute-1")) == second); // the tiles stay
    second->forceActiveFocus(Qt::TabFocusReason);
    sendKey(app.window, Qt::Key_Left);
    CHECK(drawn().isEmpty());
    CHECK(app.keyboardIn(QStringLiteral("prefChoice-symbol-palm-mute-0")));

    // Its colour, a palette, and one of the reader's own.
    app.click(QStringLiteral("prefTone-palm-mute"));
    app.click(QStringLiteral("symbolColour-palm-mute-amber"));
    CHECK(state->property("symbolColours").toString() == QStringLiteral("palm-mute=amber"));
    CHECK(app.item(QStringLiteral("prefReset-symbol-palm-mute"))->isVisible());
    app.dialog->setProperty("onStage", QStringLiteral("symbols"));
    QQuickItem* name = app.item(QStringLiteral("symbolPaletteName"));
    REQUIRE(name != nullptr);
    CHECK(name->isVisible());
    name->setProperty("text", QStringLiteral("Mine"));
    app.click(QStringLiteral("symbolPaletteKeep"));
    CHECK_FALSE(name->isVisible());
    app.click(QStringLiteral("symbolPaletteRemove"));
    CHECK(name->isVisible());
    CHECK(state->property("symbolColours").toString() == QStringLiteral("palm-mute=amber"));
    app.click(QStringLiteral("prefReset-symbol-palm-mute"));
    CHECK(state->property("symbolColours").toString().isEmpty());
    app.close();
    checkQuiet();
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
