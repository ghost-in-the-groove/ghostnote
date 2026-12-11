// SPDX-License-Identifier: AGPL-3.0-or-later
#include "decibel_scale_item.hpp"

#include "decibel_scale.hpp"
#include <QQuickWindow>
#include <QSGFlatColorMaterial>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QVariantMap>

#include <algorithm>
#include <cstddef>
#include <vector>

namespace ghostnote::app {

DecibelScaleItem::DecibelScaleItem(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
}

void DecibelScaleItem::setVertical(bool vertical) {
    if (vertical != vertical_) {
        vertical_ = vertical;
        update();
        emit shapeChanged();
    }
}

void DecibelScaleItem::setColour(const QColor& colour) {
    if (colour != colour_) {
        colour_ = colour;
        update();
        emit colourChanged();
    }
}

double DecibelScaleItem::at(double decibels) const {
    const double share = DecibelScale::share(decibels);
    const double usable = std::max(0.0, length() - 1.0);
    return (vertical_ ? 1.0 - share : share) * usable;
}

QVariantList DecibelScaleItem::ticks() const {
    QVariantList ticks;
    for (const DecibelTick& tick : DecibelScale::ticks()) {
        ticks.push_back(QVariantMap{
            {QStringLiteral("decibels"), tick.decibels},
            {QStringLiteral("at"), at(tick.decibels)},
            {QStringLiteral("labelled"), tick.labelled},
            {QStringLiteral("label"), DecibelScale::label(tick.decibels)},
        });
    }
    return ticks;
}

void DecibelScaleItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        update();
        emit shapeChanged();
    }
}

QSGNode* DecibelScaleItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    auto* node = static_cast<QSGGeometryNode*>(old);
    if (node == nullptr) {
        node = new QSGGeometryNode;
        auto* geometry = new QSGGeometry(QSGGeometry::defaultAttributes_Point2D(), 0);
        geometry->setDrawingMode(QSGGeometry::DrawLines);
        geometry->setLineWidth(1.0f);
        node->setGeometry(geometry);
        node->setMaterial(new QSGFlatColorMaterial);
        node->setFlags(QSGNode::OwnsGeometry | QSGNode::OwnsMaterial);
    }
    const qreal ratio = window() != nullptr ? window()->effectiveDevicePixelRatio() : 1.0;
    const std::vector<float> lines =
        DecibelScale::tickLines(length(), vertical_ ? width() : height(), vertical_, ratio);
    QSGGeometry* geometry = node->geometry();
    geometry->allocate(static_cast<int>(lines.size() / 2));
    QSGGeometry::Point2D* point = geometry->vertexDataAsPoint2D();
    for (std::size_t i = 0; i + 1 < lines.size(); i += 2) {
        (point++)->set(lines[i], lines[i + 1]);
    }
    node->markDirty(QSGNode::DirtyGeometry);
    auto* material = static_cast<QSGFlatColorMaterial*>(node->material());
    if (material->color() != colour_) {
        material->setColor(colour_);
        node->markDirty(QSGNode::DirtyMaterial);
    }
    return node;
}

} // namespace ghostnote::app
