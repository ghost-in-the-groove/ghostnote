// SPDX-License-Identifier: AGPL-3.0-or-later
// The keys of a shortcut as the platform writes them, for the menus.
#pragma once

#include <QCoreApplication>
#include <QKeySequence>
#include <QObject>
#include <QString>
#include <QtQml/qqmlregistration.h>

namespace ghostnote::app {

/// `keys` in the platform's own words. Where they are words, the key Qt calls
/// Return goes by the name the rest of the window has for it.
[[nodiscard]] inline QString nativeKeys(const QKeySequence& keys) {
    QString named = keys.toString(QKeySequence::NativeText);
#ifndef Q_OS_MACOS
    named.replace(QKeySequence(Qt::Key_Return).toString(QKeySequence::NativeText),
                  QCoreApplication::translate("KeyNames", "Enter", "a key"));
#endif
    return named;
}

/// `KeyNames.native("Ctrl+S")` in QML: "Ctrl+S" on Windows and Linux, the
/// Command sign and an S on macOS.
class KeyNames : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

public:
    using QObject::QObject;

    /// `portable` as QKeySequence writes it everywhere ("Ctrl+Shift+S"), in
    /// the platform's own words.
    Q_INVOKABLE [[nodiscard]] QString native(const QString& portable) const {
        return nativeKeys(QKeySequence(portable, QKeySequence::PortableText));
    }
};

} // namespace ghostnote::app
