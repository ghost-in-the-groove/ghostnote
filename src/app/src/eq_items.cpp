// SPDX-License-Identifier: AGPL-3.0-or-later
#include "eq_items.hpp"

#include "eq_geometry.hpp"
#include "geometry_node.hpp"
#include <QQuickWindow>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGNode>
#include <QSGVertexColorMaterial>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <span>
#include <vector>

namespace ghostnote::app {

namespace {

QSGGeometryNode* child(QSGNode* root, int at) {
    return static_cast<QSGGeometryNode*>(root->childAtIndex(at));
}

template <typename Item, typename Value>
void change(Item* item, Value& member, const Value& value, void (Item::*signal)()) {
    if (member != value) {
        member = value;
        item->update();
        emit(item->*signal)();
    }
}

} // namespace

// ---- The curve --------------------------------------------------------------

EqDisplayItem::EqDisplayItem(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
}

void EqDisplayItem::setEditor(EqEditor* editor) {
    if (editor == editor_) {
        return;
    }
    disconnect(connection_);
    editor_ = editor;
    if (editor_) {
        connection_ = connect(editor_, &EqEditor::curveChanged, this, &QQuickItem::update);
    }
    update();
    emit editorChanged();
}

void EqDisplayItem::setGrid(const QColor& colour) {
    change(this, grid_, colour, &EqDisplayItem::coloursChanged);
}
void EqDisplayItem::setCurve(const QColor& colour) {
    change(this, curve_, colour, &EqDisplayItem::coloursChanged);
}
void EqDisplayItem::setArea(const QColor& colour) {
    change(this, area_, colour, &EqDisplayItem::coloursChanged);
}
void EqDisplayItem::setBand(const QColor& colour) {
    change(this, band_, colour, &EqDisplayItem::coloursChanged);
}
void EqDisplayItem::setGhost(const QColor& colour) {
    change(this, ghost_, colour, &EqDisplayItem::coloursChanged);
}
void EqDisplayItem::setThickness(double thickness) {
    change(this, thickness_, std::max(thickness, 0.5), &EqDisplayItem::coloursChanged);
}

void EqDisplayItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        update();
    }
}

QSGNode* EqDisplayItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    QSGNode* root = old;
    if (root == nullptr) {
        root = new QSGNode;
        // Back to front: the grid, the whole area, the chosen band's, the
        // ghost, the curve.
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawLines));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangleStrip));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangleStrip));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangleStrip));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangleStrip));
    }
    ++paints_;
    const EqAxes axes{
        .width = width(), .height = height(), .range = editor_ ? editor_->range() : 12.0};
    const qreal ratio = window() != nullptr ? window()->effectiveDevicePixelRatio() : 1.0;
    // One buffer per render thread, written over each paint.
    thread_local std::vector<ArcVertex> vertices;
    const auto paint = [&](int at, const QColor& colour, auto&& build) {
        vertices.clear();
        build();
        fillGeometryNode(child(root, at), vertices, colour);
    };
    const bool shows = editor_ && editor_->active() && width() > 0.0 && height() > 0.0;
    const std::span<const double> frequencies =
        editor_ ? editor_->frequencies() : std::span<const double>{};
    paint(0, grid_, [&] {
        if (width() > 0.0 && height() > 0.0) {
            appendEqGrid(vertices, axes, ratio);
        }
    });
    paint(1, area_, [&] {
        if (shows) {
            appendEqArea(vertices, editor_->curve(), frequencies, axes);
        }
    });
    paint(2, band_, [&] {
        if (shows && editor_->selected() >= 0) {
            appendEqArea(vertices, editor_->bandCurve(editor_->selected()), frequencies, axes);
        }
    });
    paint(3, ghost_, [&] {
        if (shows && editor_->ghosting()) {
            appendEqCurve(vertices, editor_->ghostCurve(), frequencies, axes, thickness_ / 2.0);
        }
    });
    paint(4, curve_, [&] {
        if (shows) {
            appendEqCurve(vertices, editor_->curve(), frequencies, axes, thickness_);
        }
    });
    return root;
}

// ---- A spectrum -------------------------------------------------------------

EqSpectrumItem::EqSpectrumItem(QQuickItem* parent) : MeterItem(parent) {
    shown_.fill(kFloor);
    setSpectrum(true);
}

void EqSpectrumItem::take(const MeterLevels* levels, bool /*numbers*/) {
    const bool spectral = levels != nullptr && levels->spectral && levels->live;
    for (std::size_t b = 0; b < audio::kSpectrumBands; ++b) {
        const float now = spectral && std::isfinite(levels->spectrum[b])
                              ? std::max(levels->spectrum[b], kFloor)
                              : kFloor;
        shown_[b] = std::max(now, shown_[b] - kFall);
    }
    setLive(levels != nullptr && levels->live);
}

MeterShapes EqSpectrumItem::shapes(double /*ratio*/) const {
    return {};
}

QSGNode* EqSpectrumItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    auto* node = static_cast<QSGGeometryNode*>(old);
    if (node == nullptr) {
        node = newGeometryNode(QSGGeometry::DrawTriangleStrip);
    }
    thread_local std::vector<ArcVertex> vertices;
    vertices.clear();
    if (width() > 0.0 && height() > 0.0) {
        appendSpectrum(vertices, shown_, EqAxes{.width = width(), .height = height()});
    }
    fillGeometryNode(node, vertices, colour());
    return node;
}

// ---- A piano ------------------------------------------------------------------

EqPianoItem::EqPianoItem(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
}

void EqPianoItem::setKeys(const QColor& colour) {
    change(this, keys_, colour, &EqPianoItem::keysChanged);
}

void EqPianoItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        update();
    }
}

QSGNode* EqPianoItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    auto* node = static_cast<QSGGeometryNode*>(old);
    if (node == nullptr) {
        node = newGeometryNode(QSGGeometry::DrawTriangles);
    }
    thread_local std::vector<ArcVertex> vertices;
    vertices.clear();
    if (width() > 0.0 && height() > 0.0) {
        // The black keys two thirds of the way down, as on a keyboard.
        appendPianoKeys(vertices, EqAxes{.width = width(), .height = height()}, 0.0,
                        height() * 2.0 / 3.0);
    }
    fillGeometryNode(node, vertices, keys_);
    return node;
}

} // namespace ghostnote::app
