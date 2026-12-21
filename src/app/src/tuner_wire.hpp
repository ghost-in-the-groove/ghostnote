// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "tuner_controller.hpp"
#include <QColor>
#include <QQuickPaintedItem>
#include <QtQml/qqmlregistration.h>

/// One narrow moving string. The large instrument and dial remain static.
class TunerWire : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QColor ink MEMBER ink_ NOTIFY inkChanged)
    Q_PROPERTY(double thickness MEMBER thickness_ NOTIFY thicknessChanged)

public:
    explicit TunerWire(QQuickItem* parent = nullptr);
    Q_INVOKABLE void advance(TunerController* input, double hz, double drive, double seconds);
    Q_INVOKABLE void rest();
    void paint(QPainter* painter) override;

signals:
    void inkChanged();
    void thicknessChanged();

private:
    QColor ink_;
    double thickness_ = 1.0;
    double phase_ = 0.0;
    TunerController::Partials displacement_{};
};
