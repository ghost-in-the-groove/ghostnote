// SPDX-License-Identifier: AGPL-3.0-or-later
// What the lanes of the lower panel share.
#pragma once

#include <QFocusEvent>
#include <QQuickPaintedItem>
#include <QtQml/qqmlregistration.h>

namespace ghostnote::app {

/// A painted lane that says how it got the keyboard, as a control does: one
/// reached with Tab shows it, and one clicked stays where it is under the hand.
class LaneItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_ANONYMOUS
    Q_PROPERTY(Qt::FocusReason focusReason READ focusReason NOTIFY focusReasonChanged)
    Q_PROPERTY(bool visualFocus READ visualFocus NOTIFY focusReasonChanged)

public:
    using QQuickPaintedItem::QQuickPaintedItem;

    [[nodiscard]] Qt::FocusReason focusReason() const noexcept { return reason_; }
    [[nodiscard]] bool visualFocus() const noexcept {
        return focused_ && (reason_ == Qt::TabFocusReason || reason_ == Qt::BacktabFocusReason ||
                            reason_ == Qt::ShortcutFocusReason);
    }

signals:
    void focusReasonChanged();

protected:
    /// A press of the pointer gives it the keyboard.
    void takeByHand() {
        forceActiveFocus(Qt::MouseFocusReason);
        take(Qt::MouseFocusReason, focused_);
    }

    void focusInEvent(QFocusEvent* event) override {
        QQuickPaintedItem::focusInEvent(event);
        take(event->reason(), true);
    }
    void focusOutEvent(QFocusEvent* event) override {
        QQuickPaintedItem::focusOutEvent(event);
        take(reason_, false);
    }

private:
    void take(Qt::FocusReason reason, bool focused) {
        if (reason != reason_ || focused != focused_) {
            reason_ = reason;
            focused_ = focused;
            emit focusReasonChanged();
        }
    }

    Qt::FocusReason reason_ = Qt::OtherFocusReason;
    bool focused_ = false;
};

} // namespace ghostnote::app
