// SPDX-License-Identifier: AGPL-3.0-or-later
// What the lanes of the lower panel share.
#pragma once

#include "painted_item.hpp"
#include <QFocusEvent>
#include <QLinearGradient>
#include <QPainter>
#include <QtQml/qqmlregistration.h>

namespace ghostnote::app {

/// A painted lane that says how it got the keyboard, as a control does: one
/// reached with Tab shows it, and one clicked stays where it is under the hand.
class LaneItem : public PaintedItem {
    Q_OBJECT
    QML_ANONYMOUS
    Q_PROPERTY(Qt::FocusReason focusReason READ focusReason NOTIFY focusReasonChanged)
    Q_PROPERTY(bool visualFocus READ visualFocus NOTIFY focusReasonChanged)

public:
    using PaintedItem::PaintedItem;

    [[nodiscard]] Qt::FocusReason focusReason() const noexcept { return reason_; }
    [[nodiscard]] bool visualFocus() const noexcept {
        return focused_ && (reason_ == Qt::TabFocusReason || reason_ == Qt::BacktabFocusReason ||
                            reason_ == Qt::ShortcutFocusReason);
    }

signals:
    void focusReasonChanged();

protected:
    /// A line of dashes right across at `y`. A dashed pen strokes each of them:
    /// three such lines took most of the time of the dynamics lane.
    void drawDashes(QPainter* painter, qreal y, const QColor& colour) const {
        QLinearGradient dashes(0.0, 0.0, 6.0, 0.0); // 5 long, 1 apart
        dashes.setSpread(QGradient::RepeatSpread);
        dashes.setStops({{0.0, colour},
                         {0.83, colour},
                         {0.84, QColor(Qt::transparent)},
                         {1.0, QColor(Qt::transparent)}});
        painter->fillRect(QRectF(0.0, y - 0.5, width(), 1.0), dashes);
    }

    /// A press of the pointer gives it the keyboard.
    void takeByHand() {
        forceActiveFocus(Qt::MouseFocusReason);
        take(Qt::MouseFocusReason, focused_);
    }

    void focusInEvent(QFocusEvent* event) override {
        PaintedItem::focusInEvent(event);
        take(event->reason(), true);
    }
    void focusOutEvent(QFocusEvent* event) override {
        PaintedItem::focusOutEvent(event);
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
