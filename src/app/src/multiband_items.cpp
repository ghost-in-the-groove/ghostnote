// SPDX-License-Identifier: AGPL-3.0-or-later
#include "multiband_items.hpp"

#include "geometry_node.hpp"
#include "multiband_geometry.hpp"
#include <QQuickWindow>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGNode>

#include <algorithm>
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

MultibandDisplayItem::MultibandDisplayItem(QQuickItem* parent) : ReductionMeterItem(parent) {
    setFlag(ItemHasContents, true);
}

void MultibandDisplayItem::setEditor(MultibandEditor* editor) {
    if (editor == editor_) {
        return;
    }
    disconnect(connection_);
    editor_ = editor;
    if (editor_) {
        connection_ = connect(editor_, &MultibandEditor::curveChanged, this, &QQuickItem::update);
        connect(editor_, &MultibandEditor::selectedChanged, this, &QQuickItem::update,
                Qt::UniqueConnection);
    }
    update();
    emit editorChanged();
}

void MultibandDisplayItem::setGrid(const QColor& colour) {
    change(this, grid_, colour, &MultibandDisplayItem::coloursChanged);
}
void MultibandDisplayItem::setRegion(const QColor& colour) {
    change(this, region_, colour, &MultibandDisplayItem::coloursChanged);
}
void MultibandDisplayItem::setPicked(const QColor& colour) {
    change(this, picked_, colour, &MultibandDisplayItem::coloursChanged);
}
void MultibandDisplayItem::setGainLine(const QColor& colour) {
    change(this, gainLine_, colour, &MultibandDisplayItem::coloursChanged);
}
void MultibandDisplayItem::setTaken(const QColor& colour) {
    change(this, taken_, colour, &MultibandDisplayItem::coloursChanged);
}
void MultibandDisplayItem::setCrossover(const QColor& colour) {
    change(this, crossover_, colour, &MultibandDisplayItem::coloursChanged);
}

void MultibandDisplayItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    ReductionMeterItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        update();
    }
}

double MultibandDisplayItem::reductionOf(int band) const noexcept {
    const std::span<const float> bands = shown();
    return band >= 0 && static_cast<std::size_t>(band) < bands.size()
               ? static_cast<double>(bands[static_cast<std::size_t>(band)])
               : 0.0;
}

MeterShapes MultibandDisplayItem::shapes(double /*ratio*/) const {
    return {};
}

QSGNode* MultibandDisplayItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    QSGNode* root = old;
    if (root == nullptr) {
        root = new QSGNode;
        // Back to front: the grid, the columns, the one picked, what the
        // bands take off, their gains, the crossovers.
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawLines));
        for (int i = 0; i < 5; ++i) {
            root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangles));
        }
    }
    ++paints_;
    const EqAxes axes = bandAxes(width(), height());
    const qreal ratio = window() != nullptr ? window()->effectiveDevicePixelRatio() : 1.0;
    thread_local std::vector<ArcVertex> vertices;
    const auto paint = [&](int at, const QColor& colour, auto&& build) {
        vertices.clear();
        build();
        fillGeometryNode(child(root, at), vertices, colour);
    };
    const bool shows = editor_ && editor_->active() && width() > 0.0 && height() > 0.0;
    const BandSpans spans = shows ? editor_->spans() : BandSpans{};
    const auto picked = shows ? 1U << static_cast<unsigned>(std::max(editor_->selected(), 0)) : 0U;
    const unsigned all = (1U << spans.count) - 1U;
    paint(0, grid_, [&] {
        if (width() > 0.0 && height() > 0.0) {
            appendEqGrid(vertices, axes, ratio);
        }
    });
    paint(1, region_, [&] { appendBandColumns(vertices, spans, axes, all & ~picked); });
    paint(2, picked_, [&] { appendBandColumns(vertices, spans, axes, picked & all); });
    paint(3, taken_, [&] {
        if (shows) {
            appendBandReductions(vertices, spans, editor_->gains(), shown(), axes);
        }
    });
    paint(4, gainLine_, [&] {
        if (shows) {
            appendBandGains(vertices, spans, editor_->gains(), axes, 2.0, all);
        }
    });
    paint(5, crossover_, [&] { appendCrossoverLines(vertices, spans, axes, 1.5); });
    return root;
}

} // namespace ghostnote::app
