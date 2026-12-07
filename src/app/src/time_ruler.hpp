// SPDX-License-Identifier: AGPL-3.0-or-later
// The lower panel's time axis on the score's sequence, and its ruler and the
// grid under its lanes (ADR-0265), drawn from the axis's marks.
#pragma once

#include "lower_panel.hpp"
#include <QColor>
#include <QFont>
#include <QFontMetricsF>
#include <QPointer>
#include <QQuickItem>
#include <QQuickPaintedItem>
#include <QtQmlIntegration>

class QPainter;

namespace ghostnote::app {

class ScoreDocument;

/// The lower panel's time axis (TimeAxis) on the sequence playback holds of
/// `document` (ADR-0110), and the song it was built from: as `TimeAxis` in
/// QML.
class ScoreTimeAxis : public TimeAxis {
    Q_OBJECT
    QML_NAMED_ELEMENT(TimeAxis)
    Q_PROPERTY(ghostnote::app::ScoreDocument* document READ document WRITE setDocument NOTIFY
                   documentChanged)

public:
    explicit ScoreTimeAxis(QObject* parent = nullptr);

    [[nodiscard]] ScoreDocument* document() const { return document_; }
    void setDocument(ScoreDocument* document);

signals:
    void documentChanged();

private:
    // Marks the document's sequence and its song, or none.
    void takeSequence();

    QPointer<ScoreDocument> document_;
};

/// The ruler over the lower panel's lanes: a tick at each measure as it
/// plays, its written number where there is room, ticks at the beats while
/// they stand apart and the name of each section where it starts, as the
/// axis marks them. Painted whole, as one item.
class TimeRuler : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::TimeAxis* axis READ axis WRITE setAxis NOTIFY axisChanged)
    /// The numbers, the ticks and the sections' names.
    Q_PROPERTY(QColor ink READ ink WRITE setInk NOTIFY coloursChanged)
    Q_PROPERTY(QColor tick READ tick WRITE setTick NOTIFY coloursChanged)
    Q_PROPERTY(QColor section READ section WRITE setSection NOTIFY coloursChanged)
    Q_PROPERTY(QFont font READ font WRITE setFont NOTIFY coloursChanged)
    /// Ruler paints since the program started (for `ghostnote --smoke-test`).
    Q_PROPERTY(int paints READ paints NOTIFY painted)

public:
    explicit TimeRuler(QQuickItem* parent = nullptr);

    [[nodiscard]] TimeAxis* axis() const { return axis_; }
    void setAxis(TimeAxis* axis);
    [[nodiscard]] QColor ink() const { return ink_; }
    void setInk(const QColor& colour);
    [[nodiscard]] QColor tick() const { return tick_; }
    void setTick(const QColor& colour);
    [[nodiscard]] QColor section() const { return section_; }
    void setSection(const QColor& colour);
    [[nodiscard]] QFont font() const { return font_; }
    void setFont(const QFont& font);
    [[nodiscard]] static int paints();

    void paint(QPainter* painter) override;

signals:
    void axisChanged();
    void coloursChanged();
    void painted();

private:
    // Tells the axis the room a measure's number needs in this font; returns
    // whether that room changed (which emits marksChanged()).
    bool measureNumbers();

    QPointer<TimeAxis> axis_;
    QColor ink_{Qt::black};
    QColor tick_{Qt::gray};
    QColor section_{Qt::darkMagenta};
    QFont font_;
    QFontMetricsF metrics_{font_};
};

/// The grid under the lower panel's lanes: a line at each measure as it plays
/// and fainter ones at its beats, as the axis marks them, across every lane,
/// as one item of lines.
class TimeGrid : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(ghostnote::app::TimeAxis* axis READ axis WRITE setAxis NOTIFY axisChanged)
    Q_PROPERTY(QColor measureLine READ measureLine WRITE setMeasureLine NOTIFY coloursChanged)
    Q_PROPERTY(QColor beatLine READ beatLine WRITE setBeatLine NOTIFY coloursChanged)
    /// The lines' count as last drawn (for `ghostnote --smoke-test`).
    Q_PROPERTY(int lineCount READ lineCount NOTIFY drawn)

public:
    explicit TimeGrid(QQuickItem* parent = nullptr);

    [[nodiscard]] TimeAxis* axis() const { return axis_; }
    void setAxis(TimeAxis* axis);
    [[nodiscard]] QColor measureLine() const { return measureLine_; }
    void setMeasureLine(const QColor& colour);
    [[nodiscard]] QColor beatLine() const { return beatLine_; }
    void setBeatLine(const QColor& colour);
    [[nodiscard]] int lineCount() const;

protected:
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;

signals:
    void axisChanged();
    void coloursChanged();
    void drawn();

protected:
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;

private:
    QPointer<TimeAxis> axis_;
    QColor measureLine_{Qt::gray};
    QColor beatLine_{Qt::lightGray};
};

} // namespace ghostnote::app
