// SPDX-License-Identifier: AGPL-3.0-or-later
#include "fallback_fonts.hpp"

#include <QGuiApplication>
#include <QQuickWindow>
#include <QString>
#include <QTextLayout>
#include <Qt>
#include <QtConcurrent/QtConcurrentRun>

namespace ghostnote::app {

// Text may be laid out on any thread: the font database has a lock of its own
// and one list of the fonts it has loaded for the whole process; only the font
// engines are a thread's own.
QFuture<void> loadFallbackFonts(const QFont& font) {
    return QtConcurrent::run([font] {
        QTextLayout text(QStringLiteral("\u266d\u25be"), font); // a flat and a ▾
        text.beginLayout();
        text.createLine();
        text.endLayout();
    });
}

void loadFallbackFontsAfterFirstFrame(QQuickWindow* window) {
    QObject::connect(
        window, &QQuickWindow::frameSwapped, window,
        [] { static_cast<void>(loadFallbackFonts(QGuiApplication::font())); },
        static_cast<Qt::ConnectionType>(Qt::QueuedConnection | Qt::SingleShotConnection));
}

} // namespace ghostnote::app
