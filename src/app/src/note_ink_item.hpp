// SPDX-License-Identifier: AGPL-3.0-or-later
// One note of the score lit over its page (ADR-0491).
#pragma once

#include "score_document.hpp"
#include "score_style_settings.hpp"
#include <QColor>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QRectF>
#include <QtQmlIntegration>

class QPainter;

namespace ghostnote::app {

/// Paints again, in a colour of its own, what the page draws of the note in
/// the middle of `area`: its notehead filled with `colour`, or its number on a
/// tablature in `text` over a chip of `colour`. The item shows `area` of the
/// page, so it is as large as that is on the view.
class NoteInkItem : public QQuickPaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(NoteInk)
    Q_PROPERTY(
        ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY inkChanged)
    Q_PROPERTY(int page MEMBER page_ NOTIFY inkChanged)
    /// In staff spaces on the page.
    Q_PROPERTY(QRectF area MEMBER area_ NOTIFY inkChanged)
    Q_PROPERTY(QColor colour MEMBER colour_ NOTIFY inkChanged)
    Q_PROPERTY(QColor text MEMBER text_ NOTIFY inkChanged)

public:
    explicit NoteInkItem(QQuickItem* parent = nullptr);

    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);

    void paint(QPainter* painter) override;

signals:
    void inkChanged();

protected:
    void itemChange(ItemChange change, const ItemChangeData& value) override;

private:
    QPointer<ScoreDocument> document_;
    QPointer<ScoreStyleSettings> style_;
    int page_ = -1;
    QRectF area_;
    QColor colour_;
    QColor text_;
};

} // namespace ghostnote::app
