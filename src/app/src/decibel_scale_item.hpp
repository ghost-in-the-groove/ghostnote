// SPDX-License-Identifier: AGPL-3.0-or-later
// The decibel scale every display and meter of the effects shares
// (ADR-0413), drawn as scene-graph lines (ADR-0413, section 5).
#pragma once

#include <QColor>
#include <QQuickItem>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

namespace ghostnote::app {

/// The ticks of DecibelScale along the item, from the top down (or from the
/// left), as one node of lines made again only when its size or colour
/// changes; the labels are QML text over it, at `ticks`.
class DecibelScaleItem : public QQuickItem {
    Q_OBJECT
    QML_NAMED_ELEMENT(DecibelScale)
    /// Along its height (the default) or along its width.
    Q_PROPERTY(bool vertical READ vertical WRITE setVertical NOTIFY shapeChanged)
    Q_PROPERTY(QColor colour READ colour WRITE setColour NOTIFY colourChanged)
    /// Each tick as the labels need it: a map of `decibels`, `at` (pixels
    /// along the item), `labelled` and `label` ("+6", "-12").
    Q_PROPERTY(QVariantList ticks READ ticks NOTIFY shapeChanged)

public:
    explicit DecibelScaleItem(QQuickItem* parent = nullptr);

    [[nodiscard]] bool vertical() const noexcept { return vertical_; }
    void setVertical(bool vertical);
    [[nodiscard]] QColor colour() const { return colour_; }
    void setColour(const QColor& colour);
    [[nodiscard]] QVariantList ticks() const;

    /// Where `decibels` stands along the item, in pixels.
    Q_INVOKABLE [[nodiscard]] double at(double decibels) const;

signals:
    void shapeChanged();
    void colourChanged();

protected:
    void geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) override;
    QSGNode* updatePaintNode(QSGNode* old, UpdatePaintNodeData* data) override;

private:
    [[nodiscard]] double length() const { return vertical_ ? height() : width(); }

    bool vertical_ = true;
    QColor colour_{Qt::gray};
};

} // namespace ghostnote::app
