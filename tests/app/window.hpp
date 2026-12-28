// SPDX-License-Identifier: AGPL-3.0-or-later
// What the tests that load a window do with it: find an item by its name,
// press a key, and hear what QML complains of.
#pragma once

#include <QCoreApplication>
#include <QEventLoop>
#include <QKeyEvent>
#include <QQuickItem>
#include <QQuickWindow>
#include <QString>
#include <QStringList>
#include <catch2/catch_test_macros.hpp>

namespace ghostnote::app::testing {

/// `root` or the first item under it named `objectName`, popups included when
/// `root` is a window's content; null when there is none.
inline QQuickItem* findItem(QQuickItem* root, const QString& objectName) {
    if (root == nullptr || root->objectName() == objectName) {
        return root;
    }
    for (QQuickItem* child : root->childItems()) {
        if (QQuickItem* found = findItem(child, objectName)) {
            return found;
        }
    }
    return nullptr;
}

/// Presses and releases `key`. It handles events for 20 ms at most: a window
/// that animates always has one more.
inline void sendKey(QQuickWindow* window, int key, Qt::KeyboardModifiers modifiers = {}) {
    QKeyEvent press(QEvent::KeyPress, key, modifiers);
    QKeyEvent release(QEvent::KeyRelease, key, modifiers);
    QCoreApplication::sendEvent(window, &press);
    QCoreApplication::sendEvent(window, &release);
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
}

/// What the current `WarningScope` heard.
inline QStringList& heardWarnings() {
    static QStringList warnings;
    return warnings;
}

/// While it lives, keeps the warnings and errors Qt and QML write, but what a
/// runner without a screen says of its own fonts, theme and animations.
class WarningScope {
public:
    WarningScope() {
        heardWarnings().clear();
        previous() = qInstallMessageHandler(collect);
    }
    ~WarningScope() { qInstallMessageHandler(previous()); }
    WarningScope(const WarningScope&) = delete;
    WarningScope& operator=(const WarningScope&) = delete;

private:
    static QtMessageHandler& previous() {
        static QtMessageHandler handler = nullptr;
        return handler;
    }
    static void collect(QtMsgType type, const QMessageLogContext& context, const QString& message) {
        const bool ofTheRunner =
            message.startsWith(QStringLiteral("QFontDatabase: Cannot find font directory")) ||
            message.startsWith(QStringLiteral("Populating font family aliases took")) ||
            message.startsWith(QStringLiteral("OpenThemeData() failed")) ||
            message.startsWith(QStringLiteral("QUnifiedTimer::stopAnimationDriver")) ||
            ((message.contains(QStringLiteral("Scroll.qml")) ||
              message.contains(QStringLiteral("Picker.qml"))) &&
             message.contains(QStringLiteral("does not support customization")));
        if (!ofTheRunner && (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg)) {
            heardWarnings().append(message);
        }
        if (previous() != nullptr) {
            previous()(type, context, message);
        }
    }
};

/// Fails, saying which, when the current scope heard a warning.
inline void checkNoWarnings() {
    INFO(heardWarnings().join(QLatin1Char('\n')).toStdString());
    CHECK(heardWarnings().isEmpty());
}

} // namespace ghostnote::app::testing
