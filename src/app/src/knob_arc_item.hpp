// SPDX-License-Identifier: AGPL-3.0-or-later
// The ring of a knob (ADR-0413): its whole sweep faint, the part up to its
// value in the knob's colour, drawn as scene-graph geometry.
#pragma once

#include <QColor>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

namespace ghostnote::app {

/// A knob's ring (KnobSweep): the track, the whole sweep, and over it the
/// arc from `from` to `to` (shares of the sweep). One node of coloured
/// triangles, made again when a value, a colour or the size changes: a knob
/// dragged costs one arc of under two hundred vertices a frame.
class KnobArcItem : public QQuickItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(KnobArc)
    Q_PROPERTY(double from READ from WRITE setFrom NOTIFY changed)
    Q_PROPERTY(double to READ to WRITE setTo NOTIFY changed)
    Q_PROPERTY(double thickness READ thickness WRITE setThickness NOTIFY changed)
    Q_PROPERTY(QColor track READ track WRITE setTrack NOTIFY changed)
    Q_PROPERTY(QColor colour READ colour WRITE setColour NOTIFY changed)

public:
    explicit KnobArcItem(QQuickItem* parent = nullptr);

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

signals:
    void changed();

protected:
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;

private:
    template <typename T>
    void set(T& member, const T& value);

    double from_ = 0.0;
    double to_ = 0.0;
    double thickness_ = 3.0;
    QColor track_{Qt::lightGray};
    QColor colour_{Qt::gray};
};

} // namespace ghostnote::app
