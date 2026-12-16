// SPDX-License-Identifier: AGPL-3.0-or-later
#include "utility_items.hpp"

#include "compressor_geometry.hpp"
#include "geometry_node.hpp"
#include "utility_editor.hpp"
#include <QQuickWindow>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGNode>

#include <algorithm>
#include <cmath>
#include <vector>

namespace ghostnote::app {

namespace {

QSGGeometryNode* child(QSGNode* root, int at) {
    return static_cast<QSGGeometryNode*>(root->childAtIndex(at));
}

void put(std::vector<ArcVertex>& out, double x, double y, float alpha) {
    out.push_back({.x = static_cast<float>(x), .y = static_cast<float>(y), .alpha = alpha});
}

double snapTo(double at, double ratio) {
    const double r = ratio > 0.0 ? ratio : 1.0;
    return (std::floor(at * r) + 0.5) / r;
}

} // namespace

UtilityCorrelationItem::UtilityCorrelationItem(QQuickItem* parent) : MeterItem(parent) {}

void UtilityCorrelationItem::setBefore(const QString& point) {
    if (point != beforeText_) {
        beforeText_ = point;
        before_ = meterPointOf(point);
        emit pointsChanged();
    }
}

void UtilityCorrelationItem::setGrid(const QColor& colour) {
    if (colour != grid_) {
        grid_ = colour;
        staticDirty_ = true;
        update();
        emit paletteChanged();
    }
}

void UtilityCorrelationItem::setAfterDot(const QColor& colour) {
    if (colour != afterDot_) {
        afterDot_ = colour;
        update();
        emit paletteChanged();
    }
}

void UtilityCorrelationItem::setBeforeDot(const QColor& colour) {
    if (colour != beforeDot_) {
        beforeDot_ = colour;
        update();
        emit paletteChanged();
    }
}

void UtilityCorrelationItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    MeterItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        staticDirty_ = true;
        update();
    }
}

void UtilityCorrelationItem::take(const MeterLevels* levels, bool numbers) {
    const MeterLevels* in = before_ && hub() != nullptr ? hub()->levels(*before_) : nullptr;
    const bool lit = levels != nullptr && levels->live && in != nullptr && in->live;
    setLive(levels != nullptr && levels->live);
    if (lit) {
        afterNow_ = levels->reading.correlation;
        beforeNow_ = in->reading.correlation;
    }
    if (lit != lit_ || (numbers && lit)) {
        lit_ = lit;
        emit numbersChanged();
    }
}

MeterShapes UtilityCorrelationItem::shapes(double /*ratio*/) const {
    return {};
}

QSGNode* UtilityCorrelationItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    QSGNode* root = old;
    if (root == nullptr) {
        root = new QSGNode;
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawLines));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangles));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangles));
        staticDirty_ = true;
    }
    const qreal ratio = window() != nullptr ? window()->effectiveDevicePixelRatio() : 1.0;
    const double w = width();
    const double h = height();
    const bool shows = w > 0.0 && h > 0.0;
    thread_local std::vector<ArcVertex> vertices;
    if (staticDirty_) {
        staticDirty_ = false;
        vertices.clear();
        if (shows) {
            // The strip's line, and a tick at -1, 0 and +1.
            const double middle = snapTo(h / 2.0, ratio);
            put(vertices, 0.0, middle, 0.5f);
            put(vertices, w, middle, 0.5f);
            for (const double value : {-1.0, 0.0, 1.0}) {
                const double x = snapTo(
                    std::clamp(UtilityEditor::correlationShare(value) * w, 0.0, w - (1.0 / ratio)),
                    ratio);
                put(vertices, x, 0.0, value == 0.0 ? 1.0f : 0.5f);
                put(vertices, x, h, value == 0.0 ? 1.0f : 0.5f);
            }
        }
        fillGeometryNode(child(root, 0), vertices, grid_);
    }
    const bool dots = shows && lit_;
    vertices.clear();
    if (dots) {
        appendDisc(vertices, UtilityEditor::correlationShare(beforeNow_) * w, h / 2.0, 3.0);
    }
    fillGeometryNode(child(root, 1), vertices, beforeDot_);
    vertices.clear();
    if (dots) {
        appendDisc(vertices, UtilityEditor::correlationShare(afterNow_) * w, h / 2.0, 4.5);
    }
    fillGeometryNode(child(root, 2), vertices, afterDot_);
    return root;
}

} // namespace ghostnote::app
