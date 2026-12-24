// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QFont>
#include <QFuture>

class QQuickWindow;

namespace ghostnote::app {

/// Loads, on a worker, the fonts the system looks through for a character
/// `font` lacks, such as the "▾" of a button that opens a menu: on Windows that
/// takes the first text with one a tenth of a second or more, on the interface
/// thread (ADR-0494). Later texts, on any thread, find them loaded.
QFuture<void> loadFallbackFonts(const QFont& font);

/// loadFallbackFonts() for the interface's font once `window` has shown its
/// first frame.
void loadFallbackFontsAfterFirstFrame(QQuickWindow* window);

} // namespace ghostnote::app
