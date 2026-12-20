// SPDX-License-Identifier: AGPL-3.0-or-later
#include "saturation_items.hpp"

#include "compressor_geometry.hpp"
#include "eq_geometry.hpp"
#include "geometry_node.hpp"
#include "meter_bars.hpp"
#include "multiband_geometry.hpp"
#include "saturation_geometry.hpp"
#include <QQuickWindow>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGNode>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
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

// The level of a reading a display draws, from the point's levels: its sample
// peak in dB, -inf for silence and a point not read.
double peakOf(const MeterLevels* levels) {
    if (levels == nullptr || !levels->live) {
        return -std::numeric_limits<double>::infinity();
    }
    const double peak = levels->reading.peak;
    return std::isnan(peak) ? -std::numeric_limits<double>::infinity() : peak;
}

} // namespace

// ---- The transfer curve -------------------------------------------------------

SaturationTransferItem::SaturationTransferItem(QQuickItem* parent) : MeterItem(parent) {}

void SaturationTransferItem::setEditor(SaturationEditor* editor) {
    if (editor == editor_) {
        return;
    }
    disconnect(connection_);
    editor_ = editor;
    if (editor_) {
        connection_ = connect(editor_, &SaturationEditor::curveChanged, this, [this] {
            curveDirty_ = true;
            update();
        });
    }
    curveDirty_ = true;
    update();
    emit editorChanged();
}

void SaturationTransferItem::setGrid(const QColor& colour) {
    if (change(this, grid_, colour, &SaturationTransferItem::paletteChanged)) {
        staticDirty_ = true;
    }
}
void SaturationTransferItem::setCurve(const QColor& colour) {
    if (change(this, curve_, colour, &SaturationTransferItem::paletteChanged)) {
        curveDirty_ = true;
    }
}
void SaturationTransferItem::setDot(const QColor& colour) {
    change(this, dot_, colour, &SaturationTransferItem::paletteChanged);
}
void SaturationTransferItem::setThickness(double thickness) {
    if (change(this, thickness_, std::max(thickness, 0.5),
               &SaturationTransferItem::paletteChanged)) {
        curveDirty_ = true;
    }
}

void SaturationTransferItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    MeterItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        staticDirty_ = true;
        curveDirty_ = true;
        update();
    }
}

void SaturationTransferItem::take(const MeterLevels* levels, bool numbers) {
    const double now = peakOf(levels);
    const double was = shown_;
    shown_ = MeterBars::fall(shown_, now, kTickSeconds);
    setLive(levels != nullptr && levels->live);
    if (numbers || std::isinf(was) != std::isinf(shown_)) {
        if (editor_) {
            editor_->setLevel(shown_);
        }
        emit numbersChanged();
    }
}

MeterShapes SaturationTransferItem::shapes(double /*ratio*/) const {
    return {};
}

QSGNode* SaturationTransferItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    QSGNode* root = old;
    if (root == nullptr) {
        root = new QSGNode;
        // Back to front: the grid, the curve, the guides, the dots.
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawLines));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangleStrip));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawLines));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangles));
        staticDirty_ = true;
        curveDirty_ = true;
    }
    const bool shows = editor_ && editor_->active() && width() > 0.0 && height() > 0.0;
    const SaturationAxes axes{
        .width = width(), .height = height(), .top = editor_ ? editor_->top() : 1.0};
    if (axes.top != builtTop_) {
        builtTop_ = axes.top;
        staticDirty_ = true;
        curveDirty_ = true;
    }
    const qreal ratio = window() != nullptr ? window()->effectiveDevicePixelRatio() : 1.0;
    // One buffer per render thread, written over each paint.
    thread_local std::vector<ArcVertex> vertices;
    if (staticDirty_) {
        staticDirty_ = false;
        vertices.clear();
        if (width() > 0.0 && height() > 0.0) {
            appendSaturationGrid(vertices, axes, ratio);
        }
        fillGeometryNode(child(root, 0), vertices, grid_);
    }
    if (curveDirty_) {
        curveDirty_ = false;
        vertices.clear();
        if (shows) {
            appendSaturationCurve(vertices, editor_->output(), axes, thickness_);
        }
        fillGeometryNode(child(root, 1), vertices, curve_);
    }
    // The live level: a dot on the curve at the level and at its opposite, and
    // guides to the axes.
    const bool lit = shows && std::isfinite(shown_) && shown_ > SaturationEditor::kQuietDb;
    vertices.clear();
    std::array<std::array<double, 2>, 2> dots{};
    if (lit) {
        const double size = std::min(std::pow(10.0, shown_ / 20.0), SaturationAxes::kInputTop);
        for (std::size_t i = 0; i < dots.size(); ++i) {
            const double input = i == 0 ? size : -size;
            dots[i] = {axes.x(input),
                       std::clamp(axes.y(editor_->outputAt(input)), 0.0, axes.height)};
            appendSaturationGuides(vertices, axes, dots[i][0], dots[i][1]);
        }
    }
    fillGeometryNode(child(root, 2), vertices, dot_);
    vertices.clear();
    if (lit) {
        for (const auto& dot : dots) {
            appendDisc(vertices, dot[0], dot[1], 3.5);
        }
    }
    fillGeometryNode(child(root, 3), vertices, dot_);
    return root;
}

// ---- The harmonics ---------------------------------------------------------------

SaturationHarmonicsItem::SaturationHarmonicsItem(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
}

void SaturationHarmonicsItem::setEditor(SaturationEditor* editor) {
    if (editor == editor_) {
        return;
    }
    disconnect(connection_);
    editor_ = editor;
    if (editor_) {
        connection_ = connect(editor_, &SaturationEditor::harmonicsChanged, this, [this] {
            barsDirty_ = true;
            update();
        });
    }
    barsDirty_ = true;
    update();
    emit editorChanged();
}

void SaturationHarmonicsItem::setGrid(const QColor& colour) {
    if (change(this, grid_, colour, &SaturationHarmonicsItem::paletteChanged)) {
        staticDirty_ = true;
    }
}
void SaturationHarmonicsItem::setBar(const QColor& colour) {
    if (change(this, bar_, colour, &SaturationHarmonicsItem::paletteChanged)) {
        barsDirty_ = true;
    }
}
void SaturationHarmonicsItem::setFundamental(const QColor& colour) {
    if (change(this, fundamental_, colour, &SaturationHarmonicsItem::paletteChanged)) {
        barsDirty_ = true;
    }
}

void SaturationHarmonicsItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        staticDirty_ = true;
        barsDirty_ = true;
        update();
    }
}

QSGNode* SaturationHarmonicsItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    QSGNode* root = old;
    if (root == nullptr) {
        root = new QSGNode;
        // The grid, the fundamental, the harmonics.
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawLines));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangles));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangles));
        staticDirty_ = true;
        barsDirty_ = true;
    }
    const qreal ratio = window() != nullptr ? window()->effectiveDevicePixelRatio() : 1.0;
    const double w = width();
    const double h = height();
    thread_local std::vector<ArcVertex> vertices;
    if (staticDirty_) {
        staticDirty_ = false;
        vertices.clear();
        if (w > 0.0 && h > 0.0) {
            appendHarmonicGrid(vertices, w, h, ratio);
        }
        fillGeometryNode(child(root, 0), vertices, grid_);
    }
    if (barsDirty_) {
        barsDirty_ = false;
        const bool shows = editor_ && editor_->active() && w > 0.0 && h > 0.0;
        vertices.clear();
        if (shows) {
            appendHarmonicBars(vertices, editor_->harmonics(), 0, 1, w, h);
        }
        fillGeometryNode(child(root, 1), vertices, fundamental_);
        vertices.clear();
        if (shows) {
            appendHarmonicBars(vertices, editor_->harmonics(), 1, editor_->harmonics().size(), w,
                               h);
        }
        fillGeometryNode(child(root, 2), vertices, bar_);
    }
    return root;
}

// ---- The splits ----------------------------------------------------------------

SaturationSplitsItem::SaturationSplitsItem(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
}

void SaturationSplitsItem::setEditor(SaturationSplitEditor* editor) {
    if (editor == editor_) {
        return;
    }
    for (const QMetaObject::Connection& connection : connections_) {
        disconnect(connection);
    }
    connections_.clear();
    editor_ = editor;
    if (editor_) {
        connections_.push_back(
            connect(editor_, &SaturationSplitEditor::curveChanged, this, &QQuickItem::update));
        connections_.push_back(
            connect(editor_, &SaturationSplitEditor::selectedChanged, this, &QQuickItem::update));
    }
    update();
    emit editorChanged();
}

void SaturationSplitsItem::setGrid(const QColor& colour) {
    change(this, grid_, colour, &SaturationSplitsItem::paletteChanged);
}
void SaturationSplitsItem::setRegion(const QColor& colour) {
    change(this, region_, colour, &SaturationSplitsItem::paletteChanged);
}
void SaturationSplitsItem::setPicked(const QColor& colour) {
    change(this, picked_, colour, &SaturationSplitsItem::paletteChanged);
}
void SaturationSplitsItem::setSplit(const QColor& colour) {
    change(this, split_, colour, &SaturationSplitsItem::paletteChanged);
}

void SaturationSplitsItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        update();
    }
}

QSGNode* SaturationSplitsItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    QSGNode* root = old;
    if (root == nullptr) {
        root = new QSGNode;
        // Back to front: the grid, the columns, the one picked, the splits.
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawLines));
        for (int i = 0; i < 3; ++i) {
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
    const unsigned all = (1U << spans.count) - 1U;
    const unsigned picked =
        shows ? (1U << static_cast<unsigned>(std::max(editor_->selected(), 0))) & all : 0U;
    paint(0, grid_, [&] {
        if (shows) {
            appendEqFrequencyGrid(vertices, axes, ratio);
        }
    });
    paint(1, region_, [&] { appendBandColumns(vertices, spans, axes, all & ~picked); });
    paint(2, picked_, [&] { appendBandColumns(vertices, spans, axes, picked); });
    paint(3, split_, [&] { appendCrossoverLines(vertices, spans, axes, 1.5); });
    return root;
}

} // namespace ghostnote::app
