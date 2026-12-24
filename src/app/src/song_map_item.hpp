// SPDX-License-Identifier: AGPL-3.0-or-later
// The whole song in little (ADR-0487): the notes of the caret's staff from the
// first measure to the last. What of it the panel shows, and where playback
// stands, are drawn over it, so that neither paints it again.
#pragma once

#include "lower_panel.hpp"
#include <QColor>
#include <QFont>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QVariantList>
#include <QtQmlIntegration>

#include <cstddef>
#include <utility>

class QPainter;

namespace ghostnote::app {

class ScoreDocument;

class SongMapView : public QQuickPaintedItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(SongMapView)
    Q_MOC_INCLUDE("score_document.hpp")
    Q_PROPERTY(ghostnote::app::TimeAxis* axis READ axis WRITE setAxis NOTIFY axisChanged)
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)
    /// Without the measures' numbers and the sections' names.
    Q_PROPERTY(bool slim MEMBER slim_ NOTIFY looksChanged)
    Q_PROPERTY(bool showSections MEMBER showSections_ NOTIFY looksChanged)
    /// The colours of the strings, or none for one colour.
    Q_PROPERTY(QVariantList stringHues MEMBER stringHues_ NOTIFY looksChanged)
    Q_PROPERTY(QColor line MEMBER line_ NOTIFY looksChanged)
    Q_PROPERTY(QColor ink MEMBER ink_ NOTIFY looksChanged)
    Q_PROPERTY(QColor inkSoft MEMBER inkSoft_ NOTIFY looksChanged)
    Q_PROPERTY(QFont font MEMBER font_ NOTIFY looksChanged)

public:
    explicit SongMapView(QQuickItem* parent = nullptr);

    [[nodiscard]] TimeAxis* axis() const { return axis_; }
    void setAxis(TimeAxis* axis);
    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);

    void paint(QPainter* painter) override;

signals:
    void axisChanged();
    void documentChanged();
    void looksChanged();

protected:
    void itemChange(ItemChange change, const ItemChangeData& value) override;

private:
    void redraw();

    QPointer<TimeAxis> axis_;
    QPointer<ScoreDocument> document_;
    bool slim_ = false;
    bool showSections_ = true;
    QVariantList stringHues_;
    QColor line_{Qt::gray};
    QColor ink_{Qt::black};
    QColor inkSoft_{Qt::darkGray};
    QFont font_;
    std::pair<int, std::size_t> staff_{-1, 0}; ///< drawn last
};

} // namespace ghostnote::app
