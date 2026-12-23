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
    /// Copies measure `source`, or the measures selected when it is one of
    /// them, before measure `destination`, as one undo step when `apply`. What
    /// it does or would do, to show as it is dragged: "label", and "invalid"
    /// when it cannot; nothing for a measure over itself.
    Q_INVOKABLE QVariantMap copyRange(ScoreDocument* document, int source, int destination,
                                      bool apply) const;
    /// copyRange() of the measures under `from` and `to`.
    Q_INVOKABLE QVariantMap copyMeasure(ScoreDocument* document, int page, QPointF from, QPointF to,
                                        bool apply) const;
    Q_INVOKABLE QVariantMap drag(ScoreDocument* document, int page, QPointF from, QPointF to,
                                 bool vertical, bool apply, bool copy = false,
                                 bool chord = false) const;
    Q_INVOKABLE QString description(ScoreDocument* document, int page, QPointF point) const;
};
} // namespace ghostnote::app
