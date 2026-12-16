// SPDX-License-Identifier: AGPL-3.0-or-later
// The dial of a knob (ADR-0413): what it shows and what the pointer does to
// it, in one item, so that a view of many knobs makes few objects.
#pragma once

#include <QColor>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

class QHoverEvent;
class QMouseEvent;
class QWheelEvent;

namespace ghostnote::app {

/// A knob's dial: its ring (KnobSweep), the whole sweep faint and over it
/// the arc from `from` to `to` (shares of the sweep), the pointer at `to`,
/// inside the ring a thin arc from `rangeFrom` to `rangeTo` in `rangeColour`
/// (the range a macro takes the parameter through; none for a colour with no
/// opacity), and behind them a disc three pixels wider than the dial with its edge
/// (the hover and the keyboard's focus). One node of coloured triangles,
/// made again when a value, a colour or the size changes: a knob dragged
/// costs well under a thousand vertices a frame.
///
/// It takes the pointer itself: a drag up or down past two pixels
/// (`dragging`, then `dragged` by how far the pointer rose), the wheel
/// (`wheeled`, in notches of 120) and a double click. Shift, held, asks for
/// the fine step. The keys and what each gesture does are the knob's
/// (Knob.qml).
class KnobDialItem : public QQuickItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(KnobDial)
    Q_PROPERTY(double from READ from WRITE setFrom NOTIFY changed)
    Q_PROPERTY(double to READ to WRITE setTo NOTIFY changed)
    Q_PROPERTY(double thickness READ thickness WRITE setThickness NOTIFY changed)
    Q_PROPERTY(QColor track READ track WRITE setTrack NOTIFY changed)
    Q_PROPERTY(QColor colour READ colour WRITE setColour NOTIFY changed)
    Q_PROPERTY(double rangeFrom READ rangeFrom WRITE setRangeFrom NOTIFY changed)
    Q_PROPERTY(double rangeTo READ rangeTo WRITE setRangeTo NOTIFY changed)
    Q_PROPERTY(QColor rangeColour READ rangeColour WRITE setRangeColour NOTIFY changed)
    Q_PROPERTY(QColor pointer READ pointer WRITE setPointer NOTIFY changed)
    Q_PROPERTY(QColor halo READ halo WRITE setHalo NOTIFY changed)
    Q_PROPERTY(QColor edge READ edge WRITE setEdge NOTIFY changed)
    Q_PROPERTY(double edgeWidth READ edgeWidth WRITE setEdgeWidth NOTIFY changed)
    Q_PROPERTY(bool hovered READ hovered NOTIFY hoveredChanged)
    Q_PROPERTY(bool dragging READ dragging NOTIFY draggingChanged)

public:
    /// How far the pointer moves, in pixels along either axis, before a
    /// press becomes a drag.
    static constexpr double kDragThreshold = 2.0;
    /// How far the disc behind reaches past the dial, in pixels.
    static constexpr double kHaloReach = 3.0;

    explicit KnobDialItem(QQuickItem* parent = nullptr);

    [[nodiscard]] double from() const noexcept { return from_; }
    void setFrom(double from);
    [[nodiscard]] double to() const noexcept { return to_; }
    void setTo(double to);
    [[nodiscard]] double thickness() const noexcept { return thickness_; }
    void setThickness(double thickness);
    [[nodiscard]] QColor track() const { return track_; }
    void setTrack(const QColor& colour);
    [[nodiscard]] QColor colour() const { return colour_; }
    void setColour(const QColor& colour);
    [[nodiscard]] double rangeFrom() const noexcept { return rangeFrom_; }
    void setRangeFrom(double from);
    [[nodiscard]] double rangeTo() const noexcept { return rangeTo_; }
    void setRangeTo(double to);
    [[nodiscard]] QColor rangeColour() const { return rangeColour_; }
    void setRangeColour(const QColor& colour);
    [[nodiscard]] QColor pointer() const { return pointer_; }
    void setPointer(const QColor& colour);
    [[nodiscard]] QColor halo() const { return halo_; }
    void setHalo(const QColor& colour);
    [[nodiscard]] QColor edge() const { return edge_; }
    void setEdge(const QColor& colour);
    [[nodiscard]] double edgeWidth() const noexcept { return edgeWidth_; }
    void setEdgeWidth(double width);
    [[nodiscard]] bool hovered() const noexcept { return hovered_; }
    [[nodiscard]] bool dragging() const noexcept { return dragging_; }

signals:
    void changed();
    void hoveredChanged();
    void draggingChanged();
    /// While dragging: the pointer rose `rise` pixels (down is less than 0)
    /// since the last; `fine` with Shift held.
    void dragged(double rise, bool fine);
    /// The wheel turned `notches` (120 of its units each; up or right more
    /// than 0); `fine` with Shift held.
    void wheeled(double notches, bool fine);
    void doubleClicked();

protected:
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;
    void hoverEnterEvent(QHoverEvent* event) override;
    void hoverLeaveEvent(QHoverEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void mouseUngrabEvent() override;
    void wheelEvent(QWheelEvent* event) override;

private:
    template <typename T>
    void set(T& member, const T& value);
    void setHovered(bool hovered);
    void stopDragging();

    double from_ = 0.0;
    double to_ = 0.0;
    double thickness_ = 3.0;
    QColor track_{Qt::lightGray};
    QColor colour_{Qt::gray};
    double rangeFrom_ = 0.0;
    double rangeTo_ = 0.0;
    QColor rangeColour_{Qt::transparent};
    QColor pointer_{Qt::transparent};
    QColor halo_{Qt::transparent};
    QColor edge_{Qt::transparent};
    double edgeWidth_ = 0.0;
    bool hovered_ = false;
    bool pressed_ = false;
    bool dragging_ = false;
    QPointF pressedAt_;
    double lastY_ = 0.0;
};

} // namespace ghostnote::app
