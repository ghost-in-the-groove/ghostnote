// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QtQmlIntegration/qqmlintegration.h>

class QEvent;
class QQuickItem;

namespace ghostnote::app {

/// Has the empty texts of a window stop watching the viewport as something in it
/// starts to move: at the first step of a drag and as the window changes size.
///
/// Qt 6.12 makes every `Text` with that flag (`ItemObservesViewport`), which is
/// for long texts, and takes it away the first time it is given one. Those of
/// empty fields and hidden notes keep it, and each has Qt visit its brothers and
/// those of all that hold it at every move of anything above: with a few hundred
/// of them in the panels, half of a step of dragging an edge (ADR-0496). A long
/// text given later sets the flag again by itself.
class QuietTexts : public QObject {
    Q_OBJECT
    QML_ELEMENT

public:
    explicit QuietTexts(QObject* parent = nullptr);

    /// Those under `item`; how many there were.
    static int quiet(QQuickItem* item);

    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    bool held_ = false;     ///< pressed, and not moved yet
    QElapsedTimer resized_; ///< since a window last changed size
};

} // namespace ghostnote::app
