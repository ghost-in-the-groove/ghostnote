// SPDX-License-Identifier: AGPL-3.0-or-later
// The scene-graph nodes the displays of the effects are made of (ADR-0413,
// section 5): a node of coloured vertices, and vertices written over in place,
// allocated again only when their count changes.
#pragma once

#include "knob_geometry.hpp"
#include <QColor>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGNode>
#include <QSGVertexColorMaterial>

#include <algorithm>
#include <cstddef>
#include <span>

namespace ghostnote::app {

/// A node drawing in `mode` (QSGGeometry::DrawLines, DrawTriangles, ...) with
/// no vertices yet. Lines are one wide, as not every graphics API draws them
/// wider: a thicker stroke is triangles.
inline QSGGeometryNode* newGeometryNode(unsigned int mode) {
    auto* node = new QSGGeometryNode;
    auto* geometry = new QSGGeometry(QSGGeometry::defaultAttributes_ColoredPoint2D(), 0);
    geometry->setDrawingMode(mode);
    geometry->setLineWidth(1.0f);
    node->setGeometry(geometry);
    node->setMaterial(new QSGVertexColorMaterial);
    node->setFlags(QSGNode::OwnsGeometry | QSGNode::OwnsMaterial);
    return node;
}

/// Writes `vertices` in `colour` into `node`'s geometry, premultiplied as the
/// material takes them; a colour with no alpha draws nothing.
inline void fillGeometryNode(QSGGeometryNode* node, std::span<const ArcVertex> vertices,
                             const QColor& colour) {
    QSGGeometry* geometry = node->geometry();
    const bool hidden = colour.alpha() == 0;
    const int count = hidden ? 0 : static_cast<int>(vertices.size());
    if (geometry->vertexCount() != count) {
        geometry->allocate(count);
    }
    QSGGeometry::ColoredPoint2D* vertex = geometry->vertexDataAsColoredPoint2D();
    const auto channel = [](float value, float alpha) {
        return static_cast<unsigned char>(
            std::clamp((value * alpha * 255.0f) + 0.5f, 0.0f, 255.0f));
    };
    const auto red = static_cast<float>(colour.redF());
    const auto green = static_cast<float>(colour.greenF());
    const auto blue = static_cast<float>(colour.blueF());
    const auto opacity = static_cast<float>(colour.alphaF());
    for (int i = 0; i < count; ++i) {
        const ArcVertex& at = vertices[static_cast<std::size_t>(i)];
        const float alpha = at.alpha * opacity;
        (vertex++)->set(at.x, at.y, channel(red, alpha), channel(green, alpha),
                        channel(blue, alpha), channel(1.0f, alpha));
    }
    node->markDirty(QSGNode::DirtyGeometry);
}

} // namespace ghostnote::app
