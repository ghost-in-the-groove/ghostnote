// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once
#include "score_document.hpp"
#include <QPointF>
#include <QRectF>
#include <QtQml/qqmlregistration.h>

namespace ghostnote::app {
class ScoreNotePicker : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
public:
    using QObject::QObject;
    Q_INVOKABLE bool tap(ScoreDocument* document, int page, QPointF point, int modifiers) const;
    Q_INVOKABLE bool hit(ScoreDocument* document, int page, QPointF point) const;
    Q_INVOKABLE void marquee(ScoreDocument* document, int page, QRectF area, bool extend) const;
    Q_INVOKABLE QVariantList boxes(ScoreDocument* document, int page) const;
    Q_INVOKABLE void copyRange(ScoreDocument* document, int source, int destination) const;
    Q_INVOKABLE void copyMeasure(ScoreDocument* document, int page, QPointF from, QPointF to) const;
    Q_INVOKABLE QVariantMap drag(ScoreDocument* document, int page, QPointF from, QPointF to,
                                 bool vertical, bool apply, bool copy = false,
                                 bool chord = false) const;
    Q_INVOKABLE QString description(ScoreDocument* document, int page, QPointF point) const;
};
} // namespace ghostnote::app
