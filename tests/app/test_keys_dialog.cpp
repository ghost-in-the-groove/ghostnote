// SPDX-License-Identifier: AGPL-3.0-or-later
// Edit -> Keys... dialog (ADR-0202, ADR-0379): switching default key sets
// updates displayed keys for shared commands, player-chosen keys survive preset
// switches, Restore / Restore all return commands to the active preset's
// defaults, and remembered presets and overrides reload into the picker.
#include "accessible_controls.hpp"
#include "key_map.hpp"
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEvent>
#include <QKeyEvent>
#include <QKeySequence>
#include <QMetaObject>
#include <QObject>
#include <QPointF>
#include <QQmlApplicationEngine>
#include <QQmlEngine>
#include <QQmlExtensionPlugin>
#include <QQmlListReference>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <QTemporaryDir>
#include <QVariant>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <memory>

Q_IMPORT_QML_PLUGIN(Ghostnote_AppPlugin)

namespace {

using ghostnote::app::AccessibleControls;
using ghostnote::app::KeyMap;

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
    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    REQUIRE_FALSE(engine->rootObjects().isEmpty());
    outWindow = qobject_cast<QQuickWindow*>(engine->rootObjects().front());
    REQUIRE(outWindow != nullptr);
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return engine;
}

QObject* openKeysDialog(QQuickWindow* window) {
    auto* keysItem = window->findChild<QObject*>(QStringLiteral("keysItem"));
    REQUIRE(keysItem != nullptr);
    REQUIRE(QMetaObject::invokeMethod(keysItem, "triggered"));
    QObject* dialog = nullptr;
    REQUIRE(settle([&] {
        dialog = window->findChild<QObject*>(QStringLiteral("keysDialog"));
        return dialog != nullptr && dialog->property("opened").toBool();
    }));
    return dialog;
}

void setFilter(QQuickItem* findField, const QString& text) {
    REQUIRE(findField != nullptr);
    findField->setProperty("text", text);
    REQUIRE(QMetaObject::invokeMethod(findField, "textEdited"));
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

QQuickItem* findRow(QQuickItem* listView, const QString& command) {
    if (listView == nullptr) {
        return nullptr;
    }
    auto* content = listView->property("contentItem").value<QQuickItem*>();
    if (content == nullptr) {
        return nullptr;
    }
    for (QQuickItem* child : content->childItems()) {
        if (child->isVisible() && child->property("command").toString() == command) {
            return child;
        }
    }
    return nullptr;
}

QQuickItem* requireRow(QObject* dialog, QQuickItem* findField, QQuickItem* listView,
                       const QString& filter, const QString& command) {
    setFilter(findField, filter);
    const QVariantList rows = dialog->property("rows").toList();
    int rowIndex = -1;
    for (int i = 0; i < rows.size(); ++i) {
        if (rows.at(i).toMap().value(QStringLiteral("command")).toString() == command) {
            rowIndex = i;
            break;
        }
    }
    INFO("filter=" << filter.toStdString() << " command=" << command.toStdString()
                   << " rows=" << rows.size());
    REQUIRE(rowIndex >= 0);
    REQUIRE(QMetaObject::invokeMethod(listView, "positionViewAtIndex", Q_ARG(int, rowIndex),
                                      Q_ARG(int, 0)));
    QQuickItem* row = nullptr;
    REQUIRE(settle([&] {
        row = findRow(listView, command);
        return row != nullptr;
    }));
    return row;
}

QStringList rowKeyLabels(QQuickItem* rowItem) {
    QStringList labels;
    if (rowItem == nullptr || rowItem->childItems().isEmpty()) {
        return labels;
    }
    QQuickItem* rowLayout = rowItem->childItems().front();
    for (QQuickItem* child : rowLayout->childItems()) {
        if (!child->property("modelData").isValid() || child->childItems().isEmpty()) {
            continue;
        }
        QQuickItem* pillRow = child->childItems().front();
        for (QQuickItem* pillChild : pillRow->childItems()) {
            const QVariant text = pillChild->property("text");
            if (text.isValid() && pillChild->metaObject()->indexOfSignal("clicked()") < 0) {
                labels << text.toString();
                break;
            }
        }
    }
    return labels;
}

QQuickItem* rowButton(QQuickItem* rowItem, const QString& text) {
    if (rowItem == nullptr || rowItem->childItems().isEmpty()) {
        return nullptr;
    }
    QQuickItem* rowLayout = rowItem->childItems().front();
    for (QQuickItem* child : rowLayout->childItems()) {
        if (child->metaObject()->indexOfSignal("clicked()") >= 0 &&
            child->property("text").toString() == text) {
            return child;
        }
    }
    return nullptr;
}

void activatePreset(QQuickItem* presetPicker, KeyMap* keyMap, int index,
                    const QString& expectedId) {
    REQUIRE(presetPicker != nullptr);
    REQUIRE(QMetaObject::invokeMethod(presetPicker, "activated", Q_ARG(int, index)));
    REQUIRE(settle([&] {
        return keyMap->preset() == expectedId &&
               presetPicker->property("currentIndex").toInt() == index;
    }));
}

QStringList labelsFor(const KeyMap* keyMap, const QStringList& portableKeys) {
    QStringList out;
    out.reserve(portableKeys.size());
    for (const QString& key : portableKeys) {
        out << keyMap->label(key);
    }
    return out;
}

} // namespace

TEST_CASE("Keys dialog: preset picker switches sets, preserves player overrides, and restores to "
          "active preset",
          "[app][keys]") {
    const WarningScope warnings;
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());

    QQuickWindow* window = nullptr;
    const auto engine = loadMainWindow(dir, window);

    // Lazy loader: not instantiated before Edit -> Keys... is triggered.
    CHECK(window->findChild<QObject*>(QStringLiteral("keysDialog")) == nullptr);

    auto* keyMap = engine->singletonInstance<KeyMap*>(QStringLiteral("Ghostnote.App"),
                                                      QStringLiteral("KeyMap"));
    REQUIRE(keyMap != nullptr);

    QObject* dialog = openKeysDialog(window);
    auto* presetPicker = visualChild(window->contentItem(), QStringLiteral("keysPresetPicker"));
    auto* restoreAllBtn = visualChild(window->contentItem(), QStringLiteral("keysRestoreAll"));
    auto* findField = visualChild(window->contentItem(), QStringLiteral("keysFind"));
    auto* listView = visualChild(window->contentItem(), QStringLiteral("keysList"));
    auto* catcher = visualChild(window->contentItem(), QStringLiteral("keysCatcher"));
    REQUIRE(presetPicker != nullptr);
    REQUIRE(restoreAllBtn != nullptr);
    REQUIRE(findField != nullptr);
    REQUIRE(listView != nullptr);
    REQUIRE(catcher != nullptr);

    CHECK(presetPicker->property("presetIds").toStringList() ==
          QStringList({QStringLiteral("ghostnote"), QStringLiteral("guitar-pro"),
                       QStringLiteral("musescore"), QStringLiteral("dorico")}));
    CHECK(presetPicker->property("model").toStringList() ==
          QStringList({QStringLiteral("Ghostnote"), QStringLiteral("Guitar Pro"),
                       QStringLiteral("MuseScore"), QStringLiteral("Dorico")}));
    CHECK(presetPicker->property("currentIndex").toInt() == 0);
    CHECK(presetPicker->property("displayText").toString() == QStringLiteral("Ghostnote"));
    CHECK_FALSE(restoreAllBtn->property("enabled").toBool());

    {
        AccessibleControls controls;
        controls.walk(window->contentItem());
        INFO(controls.problems().join(QStringLiteral("\n")).toStdString());
        CHECK(controls.problems().isEmpty());
    }

    auto* measureMenuItem = findCommandItem(window, QStringLiteral("edit.measure"));
    auto* chordMenuItem = findCommandItem(window, QStringLiteral("edit.chord"));
    REQUIRE(measureMenuItem != nullptr);
    REQUIRE(chordMenuItem != nullptr);

    // 1. Switch through Guitar Pro, MuseScore, Dorico, and back to Ghostnote.
    activatePreset(presetPicker, keyMap, 1, QStringLiteral("guitar-pro"));
    CHECK(presetPicker->property("displayText").toString() == QStringLiteral("Guitar Pro"));
    CHECK(measureMenuItem->property("keys").toString() == keyMap->label(QStringLiteral("Ctrl+T")));
    {
        QQuickItem* row = requireRow(dialog, findField, listView, QStringLiteral("Measure"),
                                     QStringLiteral("edit.measure"));
        CHECK(rowKeyLabels(row) == labelsFor(keyMap, {QStringLiteral("Ctrl+T")}));
        CHECK_FALSE(row->property("chosen").toBool());
    }
    {
        QQuickItem* row = requireRow(dialog, findField, listView, QStringLiteral("Piano roll"),
                                     QStringLiteral("view.pianoRoll"));
        CHECK(rowKeyLabels(row) == labelsFor(keyMap, {QStringLiteral("F7")}));
    }
    {
        QQuickItem* row = requireRow(dialog, findField, listView, QStringLiteral("loop"),
                                     QStringLiteral("sound.loop"));
        CHECK(rowKeyLabels(row) == labelsFor(keyMap, {QStringLiteral("F9")}));
    }

    activatePreset(presetPicker, keyMap, 2, QStringLiteral("musescore"));
    CHECK(presetPicker->property("displayText").toString() == QStringLiteral("MuseScore"));
    {
        QQuickItem* row = requireRow(dialog, findField, listView, QStringLiteral("Redo"),
                                     QStringLiteral("edit.redo"));
        CHECK(rowKeyLabels(row) == labelsFor(keyMap, {QStringLiteral("Ctrl+Shift+Z")}));
    }
    {
        QQuickItem* row = requireRow(dialog, findField, listView, QStringLiteral("loop"),
                                     QStringLiteral("sound.loop"));
        CHECK(rowKeyLabels(row) == labelsFor(keyMap, {QStringLiteral("Ctrl+Shift+L")}));
    }
    {
        QQuickItem* row = requireRow(dialog, findField, listView, QStringLiteral("Note effects"),
                                     QStringLiteral("view.noteEffects"));
        CHECK(rowKeyLabels(row) == labelsFor(keyMap, {QStringLiteral("F9")}));
    }

    activatePreset(presetPicker, keyMap, 3, QStringLiteral("dorico"));
    CHECK(presetPicker->property("displayText").toString() == QStringLiteral("Dorico"));
    CHECK(chordMenuItem->property("keys").toString() ==
          keyMap->label(QStringLiteral("Alt+Shift+Q")));
    {
        QQuickItem* row = requireRow(dialog, findField, listView, QStringLiteral("Chord symbol"),
                                     QStringLiteral("edit.chord"));
        CHECK(rowKeyLabels(row) == labelsFor(keyMap, {QStringLiteral("Alt+Shift+Q")}));
    }
    {
        QQuickItem* row = requireRow(dialog, findField, listView, QStringLiteral("Piano roll"),
                                     QStringLiteral("view.pianoRoll"));
        CHECK(rowKeyLabels(row) == labelsFor(keyMap, {QStringLiteral("Ctrl+8")}));
    }

    activatePreset(presetPicker, keyMap, 0, QStringLiteral("ghostnote"));
    CHECK(presetPicker->property("displayText").toString() == QStringLiteral("Ghostnote"));
    {
        QQuickItem* row = requireRow(dialog, findField, listView, QStringLiteral("Chord symbol"),
                                     QStringLiteral("edit.chord"));
        CHECK(rowKeyLabels(row) == labelsFor(keyMap, {QStringLiteral("Ctrl+K")}));
    }
    CHECK_FALSE(restoreAllBtn->property("enabled").toBool());

    // 2. Give edit.chord F9 via the UI, then verify it wins across preset switches.
    {
        QQuickItem* row = requireRow(dialog, findField, listView, QStringLiteral("Chord symbol"),
                                     QStringLiteral("edit.chord"));
        QQuickItem* addBtn = rowButton(row, QStringLiteral("Add keys"));
        REQUIRE(addBtn != nullptr);
        REQUIRE(QMetaObject::invokeMethod(addBtn, "clicked"));
        REQUIRE(settle([&] {
            return dialog->property("catching").toString() == QStringLiteral("edit.chord") &&
                   catcher->hasActiveFocus();
        }));
        sendKey(window, Qt::Key_F9);
        REQUIRE(settle([&] {
            return dialog->property("catching").toString().isEmpty() &&
                   rowKeyLabels(row) ==
                       labelsFor(keyMap, {QStringLiteral("Ctrl+K"), QStringLiteral("F9")});
        }));
        CHECK(row->property("chosen").toBool());
        QQuickItem* restoreBtn = rowButton(row, QStringLiteral("Restore"));
        REQUIRE(restoreBtn != nullptr);
        CHECK(restoreBtn->isVisible());
        CHECK(restoreAllBtn->property("enabled").toBool());

        // Switching presets while listening stops capture and preserves the override.
        REQUIRE(QMetaObject::invokeMethod(addBtn, "clicked"));
        REQUIRE(settle([&] {
            return dialog->property("catching").toString() == QStringLiteral("edit.chord");
        }));
    }

    activatePreset(presetPicker, keyMap, 1, QStringLiteral("guitar-pro"));
    CHECK(dialog->property("catching").toString().isEmpty());
    {
        QQuickItem* chordRow =
            requireRow(dialog, findField, listView, QStringLiteral("Chord symbol"),
                       QStringLiteral("edit.chord"));
        CHECK(rowKeyLabels(chordRow) ==
              labelsFor(keyMap, {QStringLiteral("Ctrl+K"), QStringLiteral("F9")}));
        CHECK(chordRow->property("chosen").toBool());

        // sound.loop's Guitar Pro default (F9) yields cleanly without becoming customized.
        QQuickItem* loopRow = requireRow(dialog, findField, listView, QStringLiteral("loop"),
                                         QStringLiteral("sound.loop"));
        CHECK(rowKeyLabels(loopRow).isEmpty());
        CHECK_FALSE(loopRow->property("chosen").toBool());
    }

    // Switch to Dorico: player-chosen edit.chord still beats Dorico's Alt+Shift+Q.
    activatePreset(presetPicker, keyMap, 3, QStringLiteral("dorico"));
    {
        QQuickItem* chordRow =
            requireRow(dialog, findField, listView, QStringLiteral("Chord symbol"),
                       QStringLiteral("edit.chord"));
        CHECK(rowKeyLabels(chordRow) ==
              labelsFor(keyMap, {QStringLiteral("Ctrl+K"), QStringLiteral("F9")}));

        // Per-command Restore returns edit.chord to Dorico's default.
        QQuickItem* restoreBtn = rowButton(chordRow, QStringLiteral("Restore"));
        REQUIRE(restoreBtn != nullptr);
        REQUIRE(QMetaObject::invokeMethod(restoreBtn, "clicked"));
        REQUIRE(settle([&] {
            return !chordRow->property("chosen").toBool() &&
                   rowKeyLabels(chordRow) == labelsFor(keyMap, {QStringLiteral("Alt+Shift+Q")});
        }));
        CHECK_FALSE(restoreBtn->isVisible());
        CHECK_FALSE(restoreAllBtn->property("enabled").toBool());
    }

    // 3. Customize on Guitar Pro and verify keysRestoreAll resets back to Guitar Pro defaults.
    activatePreset(presetPicker, keyMap, 1, QStringLiteral("guitar-pro"));
    {
        QQuickItem* chordRow =
            requireRow(dialog, findField, listView, QStringLiteral("Chord symbol"),
                       QStringLiteral("edit.chord"));
        QQuickItem* addBtn = rowButton(chordRow, QStringLiteral("Add keys"));
        REQUIRE(addBtn != nullptr);
        REQUIRE(QMetaObject::invokeMethod(addBtn, "clicked"));
        REQUIRE(settle([&] {
            return dialog->property("catching").toString() == QStringLiteral("edit.chord") &&
                   catcher->hasActiveFocus();
        }));
        sendKey(window, Qt::Key_F9);
        // On Guitar Pro, F9 belongs to sound.loop, so the clash prompt asks before moving it.
        REQUIRE(settle(
            [&] { return dialog->property("clash").toString() == QStringLiteral("sound.loop"); }));
        auto* giveBtn = visualChild(window->contentItem(), QStringLiteral("keysGive"));
        REQUIRE(giveBtn != nullptr);
        CHECK(giveBtn->isVisible());
        REQUIRE(QMetaObject::invokeMethod(giveBtn, "clicked"));
        REQUIRE(settle([&] {
            return dialog->property("catching").toString().isEmpty() &&
                   restoreAllBtn->property("enabled").toBool();
        }));
    }
    {
        QQuickItem* loopRow = requireRow(dialog, findField, listView, QStringLiteral("loop"),
                                         QStringLiteral("sound.loop"));
        CHECK(rowKeyLabels(loopRow).isEmpty());
    }

    REQUIRE(QMetaObject::invokeMethod(restoreAllBtn, "clicked"));
    REQUIRE(settle([&] { return !restoreAllBtn->property("enabled").toBool(); }));
    CHECK(presetPicker->property("currentIndex").toInt() == 1);
    CHECK(presetPicker->property("displayText").toString() == QStringLiteral("Guitar Pro"));
    CHECK_FALSE(keyMap->anyChosen());
    {
        QQuickItem* chordRow =
            requireRow(dialog, findField, listView, QStringLiteral("Chord symbol"),
                       QStringLiteral("edit.chord"));
        CHECK(rowKeyLabels(chordRow) == labelsFor(keyMap, {QStringLiteral("Ctrl+K")}));
        CHECK_FALSE(chordRow->property("chosen").toBool());
    }
    {
        QQuickItem* loopRow = requireRow(dialog, findField, listView, QStringLiteral("loop"),
                                         QStringLiteral("sound.loop"));
        CHECK(rowKeyLabels(loopRow) == labelsFor(keyMap, {QStringLiteral("F9")}));
    }

    setFilter(findField, QString());
    {
        AccessibleControls controls;
        controls.walk(window->contentItem());
        INFO(controls.problems().join(QStringLiteral("\n")).toStdString());
        CHECK(controls.problems().isEmpty());
    }

    REQUIRE(QMetaObject::invokeMethod(dialog, "close"));
    REQUIRE(settle([&] { return !dialog->property("visible").toBool(); }));
    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(heardWarnings().isEmpty());
}

TEST_CASE("Keys dialog: a row shows a key as it is given, and a menu's own keys are refused",
          "[app][keys]") {
    const WarningScope warnings;
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QQuickWindow* window = nullptr;
    const auto engine = loadMainWindow(dir, window);
    auto* keyMap = engine->singletonInstance<KeyMap*>(QStringLiteral("Ghostnote.App"),
                                                      QStringLiteral("KeyMap"));
    REQUIRE(keyMap != nullptr);
    CHECK(keyMap->menuTitles().size() == 9);

    QObject* dialog = openKeysDialog(window);
    auto* listView = visualChild(window->contentItem(), QStringLiteral("keysList"));
    REQUIRE(listView != nullptr);
    // Every command is listed: a filter would make the rows again.
    const QString command = QStringLiteral("file.new");
    QQuickItem* row = nullptr;
    REQUIRE(settle([&] {
        row = findRow(listView, command);
        return row != nullptr;
    }));
    const QStringList before = rowKeyLabels(row);
    keyMap->addKey(command, QStringLiteral("F8"));
    CHECK(settle([&] {
        row = findRow(listView, command);
        return rowKeyLabels(row) == before + QStringList{keyMap->label(QStringLiteral("F8"))};
    }));
    REQUIRE(row != nullptr);
    CHECK(row->property("chosen").toBool());

    // An accent typed or left out says nothing.
    auto* findField = visualChild(window->contentItem(), QStringLiteral("keysFind"));
    REQUIRE(findField != nullptr);
    setFilter(findField, QStringLiteral(" n\u00c9w "));
    const QVariantList found = dialog->property("rows").toList();
    CHECK(std::ranges::any_of(found, [&command](const QVariant& each) {
        return each.toMap().value(QStringLiteral("command")).toString() == command;
    }));
    setFilter(findField, QString());

    if (!QKeySequence::mnemonic(QStringLiteral("&File")).isEmpty()) {
        REQUIRE(QMetaObject::invokeMethod(dialog, "catchKeys", Q_ARG(QString, command)));
        sendKey(window, Qt::Key_F, Qt::AltModifier);
        CHECK_FALSE(dialog->property("refusal").toString().isEmpty());
        CHECK_FALSE(keyMap->keys(command).contains(QStringLiteral("Alt+F")));
    }
    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(heardWarnings().isEmpty());
}

TEST_CASE("Keys dialog: remembered preset and overrides reload into picker and rows",
          "[app][keys]") {
    const WarningScope warnings;
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    const QString keysIni = dir.filePath(QStringLiteral("keys.ini"));

    {
        QQuickWindow* window = nullptr;
        const auto engine = loadMainWindow(dir, window);
        auto* keyMap = engine->singletonInstance<KeyMap*>(QStringLiteral("Ghostnote.App"),
                                                          QStringLiteral("KeyMap"));
        REQUIRE(keyMap != nullptr);
        keyMap->setSettingsFile(keysIni);
        keyMap->setRemember(true);

        QObject* dialog = openKeysDialog(window);
        auto* presetPicker = visualChild(window->contentItem(), QStringLiteral("keysPresetPicker"));
        auto* findField = visualChild(window->contentItem(), QStringLiteral("keysFind"));
        auto* listView = visualChild(window->contentItem(), QStringLiteral("keysList"));
        auto* catcher = visualChild(window->contentItem(), QStringLiteral("keysCatcher"));
        REQUIRE(presetPicker != nullptr);
        REQUIRE(findField != nullptr);
        REQUIRE(listView != nullptr);
        REQUIRE(catcher != nullptr);

        activatePreset(presetPicker, keyMap, 2, QStringLiteral("musescore"));
        QQuickItem* chordRow =
            requireRow(dialog, findField, listView, QStringLiteral("Chord symbol"),
                       QStringLiteral("edit.chord"));
        QQuickItem* addBtn = rowButton(chordRow, QStringLiteral("Add keys"));
        REQUIRE(addBtn != nullptr);
        REQUIRE(QMetaObject::invokeMethod(addBtn, "clicked"));
        REQUIRE(settle([&] {
            return dialog->property("catching").toString() == QStringLiteral("edit.chord") &&
                   catcher->hasActiveFocus();
        }));
        sendKey(window, Qt::Key_F6);
        REQUIRE(settle([&] {
            return dialog->property("catching").toString().isEmpty() &&
                   rowKeyLabels(chordRow) ==
                       labelsFor(keyMap, {QStringLiteral("Ctrl+K"), QStringLiteral("F6")});
        }));

        REQUIRE(QMetaObject::invokeMethod(dialog, "close"));
        REQUIRE(settle([&] { return !dialog->property("visible").toBool(); }));
    }

    {
        QQuickWindow* window = nullptr;
        const auto engine = loadMainWindow(dir, window);
        auto* keyMap = engine->singletonInstance<KeyMap*>(QStringLiteral("Ghostnote.App"),
                                                          QStringLiteral("KeyMap"));
        REQUIRE(keyMap != nullptr);
        keyMap->setSettingsFile(keysIni);
        keyMap->setRemember(true);

        QObject* dialog = openKeysDialog(window);
        auto* presetPicker = visualChild(window->contentItem(), QStringLiteral("keysPresetPicker"));
        auto* restoreAllBtn = visualChild(window->contentItem(), QStringLiteral("keysRestoreAll"));
        auto* findField = visualChild(window->contentItem(), QStringLiteral("keysFind"));
        auto* listView = visualChild(window->contentItem(), QStringLiteral("keysList"));
        REQUIRE(presetPicker != nullptr);
        REQUIRE(restoreAllBtn != nullptr);
        REQUIRE(findField != nullptr);
        REQUIRE(listView != nullptr);

        CHECK(presetPicker->property("currentIndex").toInt() == 2);
        CHECK(presetPicker->property("displayText").toString() == QStringLiteral("MuseScore"));
        CHECK(restoreAllBtn->property("enabled").toBool());

        {
            QQuickItem* lyricsRow =
                requireRow(dialog, findField, listView, QStringLiteral("Lyrics"),
                           QStringLiteral("edit.lyrics"));
            CHECK(rowKeyLabels(lyricsRow) == labelsFor(keyMap, {QStringLiteral("Ctrl+L")}));
            CHECK_FALSE(lyricsRow->property("chosen").toBool());
        }
        {
            QQuickItem* chordRow =
                requireRow(dialog, findField, listView, QStringLiteral("Chord symbol"),
                           QStringLiteral("edit.chord"));
            CHECK(rowKeyLabels(chordRow) ==
                  labelsFor(keyMap, {QStringLiteral("Ctrl+K"), QStringLiteral("F6")}));
            CHECK(chordRow->property("chosen").toBool());
        }

        REQUIRE(QMetaObject::invokeMethod(restoreAllBtn, "clicked"));
        REQUIRE(settle([&] { return !restoreAllBtn->property("enabled").toBool(); }));
        CHECK(presetPicker->property("currentIndex").toInt() == 2);

        REQUIRE(QMetaObject::invokeMethod(dialog, "close"));
        REQUIRE(settle([&] { return !dialog->property("visible").toBool(); }));
    }

    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(heardWarnings().isEmpty());
}

TEST_CASE("Keys dialog: with a clash shown, the keyboard reaches and presses Reassign",
          "[app][keys]") {
    const WarningScope warnings;
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QQuickWindow* window = nullptr;
    const auto engine = loadMainWindow(dir, window);
    auto* keyMap = engine->singletonInstance<KeyMap*>(QStringLiteral("Ghostnote.App"),
                                                      QStringLiteral("KeyMap"));
    REQUIRE(keyMap != nullptr);
    QObject* dialog = openKeysDialog(window);
    const QString command = QStringLiteral("file.new");
    const QString taken = QStringLiteral("Ctrl+S");
    const auto ask = [&] {
        REQUIRE(QMetaObject::invokeMethod(dialog, "catchKeys", Q_ARG(QString, command)));
        sendKey(window, Qt::Key_S, Qt::ControlModifier);
        REQUIRE_FALSE(dialog->property("clash").toString().isEmpty());
    };

    ask();
    sendKey(window, Qt::Key_Return);
    CHECK(keyMap->keys(command).contains(taken));

    keyMap->restore(command);
    keyMap->restore(QStringLiteral("file.save"));
    ask();
    sendKey(window, Qt::Key_Tab);
    auto* give = visualChild(window->contentItem(), QStringLiteral("keysGive"));
    REQUIRE(give != nullptr);
    CHECK(settle([&] { return give->hasActiveFocus(); }));
    CHECK(dialog->property("caught").toString() == taken);
    sendKey(window, Qt::Key_Space);
    CHECK(settle([&] { return keyMap->keys(command).contains(taken); }));
    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(heardWarnings().isEmpty());
}

TEST_CASE("Keys dialog: the list of commands scrolls to the row the keyboard is on",
          "[app][keys]") {
    const WarningScope warnings;
    const QTemporaryDir dir;
    REQUIRE(dir.isValid());
    QQuickWindow* window = nullptr;
    const auto engine = loadMainWindow(dir, window);
    openKeysDialog(window);
    auto* list = visualChild(window->contentItem(), QStringLiteral("keysList"));
    REQUIRE(list != nullptr);
    auto* content = list->property("contentItem").value<QQuickItem*>();
    REQUIRE(content != nullptr);

    int inList = 0;
    for (int i = 0; i < 80; ++i) {
        sendKey(window, Qt::Key_Tab);
        QQuickItem* focused = window->activeFocusItem();
        if (focused == nullptr || !content->isAncestorOf(focused)) {
            continue;
        }
        ++inList;
        INFO("tab " << i);
        const bool shown = settle([&] {
            const double top = focused->mapToItem(list, QPointF()).y();
            return top >= -1.0 && top + focused->height() <= list->height() + 1.0;
        });
        INFO(focused->metaObject()->className()
             << " at " << focused->mapToItem(list, QPointF()).y() << ", " << focused->height()
             << " high, in a list of " << list->height() << " at "
             << list->property("contentY").toDouble());
        CHECK(shown);
    }
    CHECK(inList > 20);
    CHECK(list->property("contentY").toDouble() > 0.0);
    INFO(heardWarnings().join(QStringLiteral("\n")).toStdString());
    CHECK(heardWarnings().isEmpty());
}
