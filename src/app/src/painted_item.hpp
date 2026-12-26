// SPDX-License-Identifier: AGPL-3.0-or-later
// What the items painted by hand share.
#pragma once

#include <QQuickPaintedItem>
#include <QtQml/qqmlregistration.h>

namespace ghostnote::app {

/// A painted item that waits while it is out of sight. Qt paints a hidden one
/// too each time its size or what it shows changes, so that the lanes of a tab
/// left behind cost as much as those of the one shown.
class PaintedItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_ANONYMOUS

public:
    using QQuickPaintedItem::QQuickPaintedItem;

    /// Paints it again: now, or as it shows. Shown again with nothing changed
    /// meanwhile, it is as it was left and paints nothing.
    void update() {
        if (isVisible()) {
            QQuickPaintedItem::update();
        } else {
            waiting_ = true;
        }
    }

protected:
    /// Something changed while it was out of sight.
    [[nodiscard]] bool waiting() const noexcept { return waiting_; }

    void itemChange(ItemChange change, const ItemChangeData& value) override {
        QQuickPaintedItem::itemChange(change, value);
        if (change == ItemVisibleHasChanged && value.boolValue && waiting_) {
            QQuickPaintedItem::update();
        }
    }

    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override {
        waiting_ = !isVisible();
        return waiting_ ? old : QQuickPaintedItem::updatePaintNode(old, data);
    }

private:
    bool waiting_ = false; ///< it was to be painted while hidden
};

} // namespace ghostnote::app
