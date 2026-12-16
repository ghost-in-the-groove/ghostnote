// SPDX-License-Identifier: AGPL-3.0-or-later
#include "reverb_items.hpp"

#include "geometry_node.hpp"
#include "reverb_geometry.hpp"
#include <QQuickWindow>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGNode>

#include <algorithm>
#include <array>
#include <cstddef>
#include <vector>

namespace ghostnote::app {

namespace {

QSGGeometryNode* child(QSGNode* root, int at) {
    return static_cast<QSGGeometryNode*>(root->childAtIndex(at));
}

template <typename Item, typename Value>
bool change(Item* item, Value& member, const Value& value, void (Item::*signal)()) {
    if (member == value) {
        return false;
    }
    member = value;
    item->update();
    emit(item->*signal)();
    return true;
}

} // namespace

// ---- The decay by frequency ---------------------------------------------------

ReverbDecayItem::ReverbDecayItem(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
}

void ReverbDecayItem::setEditor(ReverbEditor* editor) {
    if (editor == editor_) {
        return;
    }
    disconnect(connection_);
    editor_ = editor;
    if (editor_) {
        connection_ = connect(editor_, &ReverbEditor::curveChanged, this, [this] {
            curveDirty_ = true;
            update();
        });
    }
    curveDirty_ = true;
    update();
    emit editorChanged();
}

void ReverbDecayItem::setGrid(const QColor& colour) {
    if (change(this, grid_, colour, &ReverbDecayItem::paletteChanged)) {
        staticDirty_ = true;
    }
}
void ReverbDecayItem::setCurve(const QColor& colour) {
    if (change(this, curve_, colour, &ReverbDecayItem::paletteChanged)) {
        curveDirty_ = true;
    }
}
void ReverbDecayItem::setCrossover(const QColor& colour) {
    if (change(this, crossover_, colour, &ReverbDecayItem::paletteChanged)) {
        curveDirty_ = true;
    }
}
void ReverbDecayItem::setThickness(double thickness) {
    if (change(this, thickness_, std::max(thickness, 0.5), &ReverbDecayItem::paletteChanged)) {
        curveDirty_ = true;
    }
}

void ReverbDecayItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        staticDirty_ = true;
        curveDirty_ = true;
        update();
    }
}

QSGNode* ReverbDecayItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    QSGNode* root = old;
    if (root == nullptr) {
        root = new QSGNode;
        // Back to front: the grid, the crossovers, the curve.
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawLines));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawLines));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangleStrip));
        staticDirty_ = true;
        curveDirty_ = true;
    }
    const DecayAxes axes{.width = width(), .height = height()};
    const bool shows = editor_ && editor_->active() && width() > 0.0 && height() > 0.0;
    const qreal ratio = window() != nullptr ? window()->effectiveDevicePixelRatio() : 1.0;
    // One buffer per render thread, written over each paint.
    thread_local std::vector<ArcVertex> vertices;
    if (staticDirty_) {
        staticDirty_ = false;
        vertices.clear();
        if (width() > 0.0 && height() > 0.0) {
            appendDecayGrid(vertices, axes, ratio);
        }
        fillGeometryNode(child(root, 0), vertices, grid_);
    }
    if (curveDirty_) {
        curveDirty_ = false;
        vertices.clear();
        if (shows) {
            appendCrossovers(vertices, axes, editor_->crossovers(), ratio);
        }
        fillGeometryNode(child(root, 1), vertices, crossover_);
        vertices.clear();
        if (shows) {
            appendDecayCurve(vertices, editor_->curve(), axes, thickness_);
        }
        fillGeometryNode(child(root, 2), vertices, curve_);
    }
    return root;
}

// ---- The tail ------------------------------------------------------------------

ReverbTailItem::ReverbTailItem(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
}

void ReverbTailItem::setEditor(ReverbEditor* editor) {
    if (editor == editor_) {
        return;
    }
    disconnect(connection_);
    editor_ = editor;
    if (editor_) {
        connection_ = connect(editor_, &ReverbEditor::curveChanged, this, [this] {
            linesDirty_ = true;
            update();
        });
    }
    linesDirty_ = true;
    update();
    emit editorChanged();
}

void ReverbTailItem::setGrid(const QColor& colour) {
    if (change(this, grid_, colour, &ReverbTailItem::paletteChanged)) {
        staticDirty_ = true;
    }
}
void ReverbTailItem::setLine(const QColor& colour) {
    if (change(this, line_, colour, &ReverbTailItem::paletteChanged)) {
        linesDirty_ = true;
    }
}
void ReverbTailItem::setGap(const QColor& colour) {
    if (change(this, gap_, colour, &ReverbTailItem::paletteChanged)) {
        linesDirty_ = true;
    }
}

void ReverbTailItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        staticDirty_ = true;
        linesDirty_ = true;
        update();
    }
}

QSGNode* ReverbTailItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    QSGNode* root = old;
    if (root == nullptr) {
        root = new QSGNode;
        // The grid, the pre-delay's gap, the lows, the middle, the highs.
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawLines));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangles));
        for (int band = 0; band < 3; ++band) {
            root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangleStrip));
        }
        staticDirty_ = true;
        linesDirty_ = true;
    }
    const bool shows = editor_ && editor_->active() && width() > 0.0 && height() > 0.0;
    const TailAxes axes{
        .width = width(), .height = height(), .span = editor_ ? editor_->tailSpan() : 1.0};
    const qreal ratio = window() != nullptr ? window()->effectiveDevicePixelRatio() : 1.0;
    thread_local std::vector<ArcVertex> vertices;
    if (staticDirty_) {
        staticDirty_ = false;
        vertices.clear();
        if (width() > 0.0 && height() > 0.0) {
            appendTailGrid(vertices, axes, ratio);
        }
        fillGeometryNode(child(root, 0), vertices, grid_);
    }
    if (linesDirty_) {
        linesDirty_ = false;
        vertices.clear();
        if (shows) {
            appendTailGap(vertices, axes, editor_->preDelay());
        }
        fillGeometryNode(child(root, 1), vertices, gap_);
        // The middle in the colour, the lows and the highs paler and finer.
        constexpr std::array<double, 3> kThickness{1.25, 2.25, 1.25};
        constexpr std::array<double, 3> kOpacity{0.6, 1.0, 0.6};
        for (std::size_t band = 0; band < 3; ++band) {
            vertices.clear();
            if (shows) {
                appendTailLine(vertices, axes, editor_->preDelay(), editor_->bands()[band],
                               kThickness[band]);
            }
            QColor colour = line_;
            colour.setAlphaF(colour.alphaF() * static_cast<float>(kOpacity[band]));
            fillGeometryNode(child(root, 2 + static_cast<int>(band)), vertices, colour);
        }
    }
    return root;
}

} // namespace ghostnote::app
