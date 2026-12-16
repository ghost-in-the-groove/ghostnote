// SPDX-License-Identifier: AGPL-3.0-or-later
#include "delay_items.hpp"

#include "delay_geometry.hpp"
#include "geometry_node.hpp"
#include <QQuickWindow>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGNode>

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

DelayRepeatsItem::DelayRepeatsItem(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
}

void DelayRepeatsItem::setEditor(DelayEditor* editor) {
    if (editor == editor_) {
        return;
    }
    disconnect(connection_);
    editor_ = editor;
    if (editor_) {
        connection_ = connect(editor_, &DelayEditor::curveChanged, this, [this] {
            dirty_ = true;
            update();
        });
    }
    dirty_ = true;
    update();
    emit editorChanged();
}

void DelayRepeatsItem::setGrid(const QColor& colour) {
    if (change(this, grid_, colour, &DelayRepeatsItem::paletteChanged)) {
        dirty_ = true;
    }
}
void DelayRepeatsItem::setBar(const QColor& colour) {
    if (change(this, bar_, colour, &DelayRepeatsItem::paletteChanged)) {
        dirty_ = true;
    }
}
void DelayRepeatsItem::setRightBar(const QColor& colour) {
    if (change(this, rightBar_, colour, &DelayRepeatsItem::paletteChanged)) {
        dirty_ = true;
    }
}
void DelayRepeatsItem::setTick(const QColor& colour) {
    if (change(this, tick_, colour, &DelayRepeatsItem::paletteChanged)) {
        dirty_ = true;
    }
}

void DelayRepeatsItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        dirty_ = true;
        update();
    }
}

QSGNode* DelayRepeatsItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    QSGNode* root = old;
    if (root == nullptr) {
        root = new QSGNode;
        // Back to front: the grid, the left bars, the right bars, the ticks
        // at the highs, the ticks at the lows.
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawLines));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangles));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangles));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawLines, 2.0f));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawLines, 2.0f));
        dirty_ = true;
    }
    if (!dirty_) {
        return root;
    }
    dirty_ = false;
    const bool shows = editor_ && editor_->active() && width() > 0.0 && height() > 0.0;
    const qreal ratio = window() != nullptr ? window()->effectiveDevicePixelRatio() : 1.0;
    // One buffer per render thread, written over each paint.
    thread_local std::vector<ArcVertex> vertices;
    vertices.clear();
    RepeatAxes axes;
    if (shows) {
        axes = editor_->axes(width(), height());
        appendRepeatGrid(vertices, axes, ratio);
    }
    fillGeometryNode(child(root, 0), vertices, grid_);
    vertices.clear();
    if (shows) {
        appendRepeatBars(vertices, editor_->repeats(), axes, false);
    }
    fillGeometryNode(child(root, 1), vertices, bar_);
    vertices.clear();
    if (shows) {
        appendRepeatBars(vertices, editor_->repeats(), axes, true);
    }
    fillGeometryNode(child(root, 2), vertices, rightBar_);
    // The cuts' ticks: the highs' brighter than the lows'.
    vertices.clear();
    if (shows && editor_->highCut()) {
        appendRepeatTicks(vertices, editor_->repeats(), axes, true);
    }
    fillGeometryNode(child(root, 3), vertices, tick_);
    vertices.clear();
    if (shows && editor_->lowCut()) {
        appendRepeatTicks(vertices, editor_->repeats(), axes, false);
    }
    QColor lows = tick_;
    lows.setAlphaF(lows.alphaF() * 0.55f);
    fillGeometryNode(child(root, 4), vertices, lows);
    return root;
}

} // namespace ghostnote::app
