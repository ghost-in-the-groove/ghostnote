// SPDX-License-Identifier: AGPL-3.0-or-later
#include "knob_arc_item.hpp"

#include "knob_geometry.hpp"
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGVertexColorMaterial>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace ghostnote::app {

KnobArcItem::KnobArcItem(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
}

template <typename T>
void KnobArcItem::set(T& member, const T& value) {
    if (member != value) {
        member = value;
        update();
        emit changed();
    }
}

void KnobArcItem::setFrom(double from) {
    set(from_, from);
}

void KnobArcItem::setTo(double to) {
    set(to_, to);
}

void KnobArcItem::setThickness(double thickness) {
    set(thickness_, thickness);
}

void KnobArcItem::setTrack(const QColor& colour) {
    set(track_, colour);
}

void KnobArcItem::setColour(const QColor& colour) {
    set(colour_, colour);
}

void KnobArcItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        update();
    }
}

QSGNode* KnobArcItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    auto* node = static_cast<QSGGeometryNode*>(old);
    if (node == nullptr) {
        node = new QSGGeometryNode;
        auto* geometry = new QSGGeometry(QSGGeometry::defaultAttributes_ColoredPoint2D(), 0, 0,
                                         QSGGeometry::UnsignedShortType);
        geometry->setDrawingMode(QSGGeometry::DrawTriangles);
        node->setGeometry(geometry);
        node->setMaterial(new QSGVertexColorMaterial);
        node->setFlags(QSGNode::OwnsGeometry | QSGNode::OwnsMaterial);
    }
    const double size = std::min(width(), height());
    ArcMesh mesh;
    KnobSweep::appendArc(mesh, size, thickness_, 0.0, 1.0);
    const std::size_t trackVertices = mesh.vertices.size();
    KnobSweep::appendArc(mesh, size, thickness_, from_, to_);

    QSGGeometry* geometry = node->geometry();
    geometry->allocate(static_cast<int>(mesh.vertices.size()),
                       static_cast<int>(mesh.indices.size()));
    QSGGeometry::ColoredPoint2D* vertex = geometry->vertexDataAsColoredPoint2D();
    // Premultiplied, as the material takes them.
    const auto channel = [](float value, float alpha) {
        return static_cast<unsigned char>(std::clamp(value * alpha * 255.0f + 0.5f, 0.0f, 255.0f));
    };
    for (std::size_t v = 0; v < mesh.vertices.size(); ++v) {
        const QColor& colour = v < trackVertices ? track_ : colour_;
        const ArcVertex& at = mesh.vertices[v];
        const float alpha = at.alpha * static_cast<float>(colour.alphaF());
        (vertex++)->set(at.x, at.y, channel(static_cast<float>(colour.redF()), alpha),
                        channel(static_cast<float>(colour.greenF()), alpha),
                        channel(static_cast<float>(colour.blueF()), alpha), channel(1.0f, alpha));
    }
    if (!mesh.indices.empty()) {
        std::memcpy(geometry->indexDataAsUShort(), mesh.indices.data(),
                    mesh.indices.size() * sizeof(std::uint16_t));
    }
    node->markDirty(QSGNode::DirtyGeometry);
    return node;
}

} // namespace ghostnote::app
