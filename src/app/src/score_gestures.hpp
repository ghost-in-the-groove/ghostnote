// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include "score_document.hpp"
#include <QObject>
#include <QPointer>
#include <QtQml/qqmlregistration.h>

namespace ghostnote::app {

class ScoreGestures : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(
        ScoreDocument* document READ document WRITE setDocument NOTIFY documentChanged REQUIRED)

public:
    using QObject::QObject;
    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* score) {
        if (document_ != score) {
            document_ = score;
            emit documentChanged();
        }
    }
    /// The row of numbers over each system of page `page` (ADR-0476), a place
    /// for each measure over all its width: "measure" and "area", in staff
    /// spaces. It stands clear of the system's ink, in the room between
    /// systems.
    Q_INVOKABLE QVariantList measureNumbers(int page) const;
    /// The place of one measure in it; empty when the page does not show it.
    Q_INVOKABLE QRectF numberPlace(int page, int measure) const;
    /// The measure whose place in it (x, y) is in, or -1.
    Q_INVOKABLE int numberAt(int page, double x, double y) const;
    Q_INVOKABLE int measureUnder(int page, double x, double y) const;
    Q_INVOKABLE void selectMeasure(int measure, bool extend);
    Q_INVOKABLE void groupMeasures(int count);
    Q_INVOKABLE void changeBreak(int measure, int kind);
    Q_INVOKABLE QRectF systemInk(int page, int measure) const;
    Q_INVOKABLE int creditUnder(int page, double x, double y) const;

signals:
    void documentChanged();

private:
    QPointer<ScoreDocument> document_;
};

} // namespace ghostnote::app
