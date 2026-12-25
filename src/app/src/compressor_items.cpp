// SPDX-License-Identifier: AGPL-3.0-or-later
#include "compressor_items.hpp"

#include "decibel_scale.hpp"
#include "geometry_node.hpp"
#include "limiter_editor.hpp"
#include "meter_bars.hpp"
#include <QQuickWindow>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGNode>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <limits>
#include <span>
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
// peak in dB, -inf (or none) for silence and a point not read.
double peakOf(const MeterLevels* levels) {
    if (levels == nullptr || !levels->live) {
        return -std::numeric_limits<double>::infinity();
    }
    const double peak = levels->reading.peak;
    return std::isnan(peak) ? -std::numeric_limits<double>::infinity() : peak;
}

// What the effect of `editor` does to the example's notes; empty while none is open.
LevelHistory exampleOf(const HandleEditorBase& editor) {
    const std::span<const double> values = editor.shown();
    if (values.empty()) {
        return {};
    }
    if (qobject_cast<const LimiterEditor*>(&editor) != nullptr) {
        using P = core::LimiterParameter;
        // A tenth of a millisecond: a limiter has seen the note coming.
        return exampleHistory({.threshold = values[P::kCeiling] - values[P::kGain],
                               .slope = 0.0,
                               .knee = 0.0,
                               .range = 120.0},
                              0.1, values[P::kRelease], values[P::kGain], 1.0);
    }
    using P = core::CompressorParameter;
    return exampleHistory(core::compressorGainCurve(values), values[P::kAttack],
                          values[P::kRelease], core::compressorMakeup(values),
                          values[P::kMix] / 100.0);
}

// A level on the history, in dB, kept finite.
float finiteDb(double decibels) {
    return std::isfinite(decibels) ? static_cast<float>(std::max(decibels, -120.0)) : -120.0f;
}

} // namespace

// ---- Asking only ------------------------------------------------------------

MeterAskItem::MeterAskItem(QQuickItem* parent) : MeterItem(parent) {
    setFlag(ItemHasContents, false);
}

void MeterAskItem::take(const MeterLevels* /*levels*/, bool /*numbers*/) {}

MeterShapes MeterAskItem::shapes(double /*ratio*/) const {
    return {};
}

QSGNode* MeterAskItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    delete old;
    return nullptr;
}

// ---- The transfer curve -------------------------------------------------------

CompressorTransferItem::CompressorTransferItem(QQuickItem* parent) : MeterItem(parent) {}

void CompressorTransferItem::setEditor(CompressorEditor* editor) {
    if (editor == editor_) {
        return;
    }
    disconnect(connection_);
    editor_ = editor;
    if (editor_) {
        connection_ = connect(editor_, &CompressorEditor::curveChanged, this, [this] {
            curveDirty_ = true;
            update();
        });
    }
    curveDirty_ = true;
    update();
    emit editorChanged();
}

void CompressorTransferItem::setGrid(const QColor& colour) {
    if (change(this, grid_, colour, &CompressorTransferItem::paletteChanged)) {
        staticDirty_ = true;
    }
}
void CompressorTransferItem::setCurve(const QColor& colour) {
    if (change(this, curve_, colour, &CompressorTransferItem::paletteChanged)) {
        curveDirty_ = true;
    }
}
void CompressorTransferItem::setDot(const QColor& colour) {
    change(this, dot_, colour, &CompressorTransferItem::paletteChanged);
}
void CompressorTransferItem::setThickness(double thickness) {
    if (change(this, thickness_, std::max(thickness, 0.5),
               &CompressorTransferItem::paletteChanged)) {
        curveDirty_ = true;
    }
}

void CompressorTransferItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    MeterItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        staticDirty_ = true;
        curveDirty_ = true;
        update();
    }
}

void CompressorTransferItem::take(const MeterLevels* levels, bool numbers) {
    const double now = peakOf(levels);
    const double was = shown_;
    shown_ = MeterBars::fall(shown_, now, kTickSeconds);
    setLive(levels != nullptr && levels->live);
    if (numbers || std::isinf(was) != std::isinf(shown_)) {
        emit numbersChanged();
    }
}

MeterShapes CompressorTransferItem::shapes(double /*ratio*/) const {
    return {};
}

QSGNode* CompressorTransferItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    QSGNode* root = old;
    if (root == nullptr) {
        root = new QSGNode;
        // Back to front: the grid, the curve, the guides, the dot.
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawLines));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangleStrip));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawLines));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangles));
        staticDirty_ = true;
        curveDirty_ = true;
    }
    const bool shows = editor_ && editor_->active() && width() > 0.0 && height() > 0.0;
    const CompressorAxes axes{
        .width = width(), .height = height(), .top = editor_ ? editor_->top() : 0.0};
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
            appendCompressorGrid(vertices, axes, ratio);
        }
        fillGeometryNode(child(root, 0), vertices, grid_);
    }
    if (curveDirty_) {
        curveDirty_ = false;
        vertices.clear();
        if (shows) {
            appendTransferCurve(vertices, editor_->output(), axes, thickness_);
        }
        fillGeometryNode(child(root, 1), vertices, curve_);
    }
    // The live level: a dot on the curve and guides to the axes.
    const bool lit = shows && std::isfinite(shown_) && shown_ > CompressorAxes::kBottom;
    vertices.clear();
    double dotX = 0.0;
    double dotY = 0.0;
    if (lit) {
        const double level = std::clamp(shown_, CompressorAxes::kBottom, 0.0);
        dotX = axes.x(level);
        dotY = std::clamp(axes.y(editor_->outputAt(level)), 0.0, axes.height);
        appendLevelGuides(vertices, axes, dotX, dotY);
    }
    fillGeometryNode(child(root, 2), vertices, dot_);
    vertices.clear();
    if (lit) {
        appendDisc(vertices, dotX, dotY, 3.5);
    }
    fillGeometryNode(child(root, 3), vertices, dot_);
    return root;
}

// ---- The history ----------------------------------------------------------------

CompressorHistoryItem::CompressorHistoryItem(QQuickItem* parent) : MeterItem(parent) {}

void CompressorHistoryItem::forget() {
    const bool had = history_.size() > 0;
    history_.clear();
    update();
    if (had) {
        emit exampleShownChanged();
    }
}

void CompressorHistoryItem::exampleAgain() {
    exampleDirty_ = true;
    if (exampleShown()) {
        update();
    }
}

void CompressorHistoryItem::setExample(HandleEditorBase* editor) {
    if (editor == example_) {
        return;
    }
    disconnect(exampleConnection_);
    example_ = editor;
    if (auto* const compressor = qobject_cast<CompressorEditor*>(editor)) {
        exampleConnection_ = connect(compressor, &CompressorEditor::curveChanged, this,
                                     &CompressorHistoryItem::exampleAgain);
    } else if (auto* const limiter = qobject_cast<LimiterEditor*>(editor)) {
        exampleConnection_ = connect(limiter, &LimiterEditor::curveChanged, this,
                                     &CompressorHistoryItem::exampleAgain);
    }
    exampleAgain();
    emit exampleChanged();
    emit exampleShownChanged();
}

void CompressorHistoryItem::setEffectId(int id) {
    if (id != effectId_) {
        effectId_ = id;
        forget();
        emit effectIdChanged();
    }
}

void CompressorHistoryItem::setBefore(const QString& point) {
    if (point != beforeText_) {
        beforeText_ = point;
        before_ = meterPointOf(point);
        forget();
        emit pointsChanged();
    }
}

void CompressorHistoryItem::setAfter(const QString& point) {
    if (point != afterText_) {
        afterText_ = point;
        after_ = meterPointOf(point);
        forget();
        emit pointsChanged();
    }
}

void CompressorHistoryItem::setThreshold(double threshold) {
    const bool same = (std::isnan(threshold) && std::isnan(threshold_)) || threshold == threshold_;
    if (!same) {
        threshold_ = threshold;
        staticDirty_ = true;
        update();
        emit thresholdChanged();
    }
}

void CompressorHistoryItem::setGrid(const QColor& colour) {
    if (change(this, grid_, colour, &CompressorHistoryItem::paletteChanged)) {
        staticDirty_ = true;
    }
}
void CompressorHistoryItem::setInput(const QColor& colour) {
    change(this, input_, colour, &CompressorHistoryItem::paletteChanged);
}
void CompressorHistoryItem::setOutput(const QColor& colour) {
    change(this, output_, colour, &CompressorHistoryItem::paletteChanged);
}
void CompressorHistoryItem::setOutputLine(const QColor& colour) {
    change(this, outputLine_, colour, &CompressorHistoryItem::paletteChanged);
}
void CompressorHistoryItem::setReduction(const QColor& colour) {
    change(this, reduction_, colour, &CompressorHistoryItem::paletteChanged);
}
void CompressorHistoryItem::setMark(const QColor& colour) {
    if (change(this, mark_, colour, &CompressorHistoryItem::paletteChanged)) {
        staticDirty_ = true;
    }
}

void CompressorHistoryItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    MeterItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        staticDirty_ = true;
        update();
    }
}

void CompressorHistoryItem::take(const MeterLevels* levels, bool numbers) {
    if (levels == nullptr || !levels->live || hub() == nullptr) {
        setLive(false);
        return; // paused: what it has stays
    }
    setLive(true);
    const MeterLevels* in = before_ ? hub()->levels(*before_) : nullptr;
    const MeterLevels* out = after_ ? hub()->levels(*after_) : nullptr;
    std::array<float, audio::kMeteredBands> taken{};
    const std::size_t count =
        effectId_ > 0 ? levels->reductionOf(static_cast<core::EffectId>(effectId_), taken) : 0;
    const float reduction =
        count > 0 ? *std::ranges::max_element(std::span(taken).first(count)) : 0.0f;
    history_.push({.input = finiteDb(peakOf(in)),
                   .output = finiteDb(peakOf(out)),
                   .reduction = std::isfinite(reduction) ? std::max(reduction, 0.0f) : 0.0f});
    if (history_.size() == 1) {
        emit exampleShownChanged();
    }
    if (numbers) {
        reductionNow_ = static_cast<double>(history_.at(history_.size() - 1).reduction);
        emit numbersChanged();
    }
}

MeterShapes CompressorHistoryItem::shapes(double /*ratio*/) const {
    return {};
}

QSGNode* CompressorHistoryItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    QSGNode* root = old;
    if (root == nullptr) {
        root = new QSGNode;
        // Back to front: the grid, the level in, the level out, the gain
        // reduction, the level out's line, the threshold.
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawLines));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangleStrip));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangleStrip));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangleStrip));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangleStrip));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawLines));
        staticDirty_ = true;
    }
    const qreal ratio = window() != nullptr ? window()->effectiveDevicePixelRatio() : 1.0;
    const double w = width();
    const double h = height();
    thread_local std::vector<ArcVertex> vertices;
    if (staticDirty_) {
        staticDirty_ = false;
        vertices.clear();
        if (w > 0.0 && h > 0.0) {
            for (const double level : compressorGridLevels(0.0)) {
                appendLevelLine(vertices, level, w, h, ratio);
            }
        }
        fillGeometryNode(child(root, 0), vertices, grid_);
        vertices.clear();
        if (w > 0.0 && h > 0.0) {
            appendLevelLine(vertices, threshold_, w, h, ratio);
        }
        fillGeometryNode(child(root, 5), vertices, mark_);
    }
    const bool shows = w > 0.0 && h > 0.0;
    const bool example = exampleShown();
    if (example && exampleDirty_) {
        exampleDirty_ = false;
        exampleHistory_ = exampleOf(*example_);
    }
    const LevelHistory& history = example ? exampleHistory_ : history_;
    const auto paint = [&](int at, const QColor& colour, auto&& build) {
        vertices.clear();
        if (shows) {
            build();
        }
        fillGeometryNode(child(root, at), vertices, colour);
    };
    paint(1, input_, [&] { appendHistoryArea(vertices, history, LevelSeries::Input, w, h); });
    paint(2, output_, [&] { appendHistoryArea(vertices, history, LevelSeries::Output, w, h); });
    paint(3, reduction_,
          [&] { appendHistoryArea(vertices, history, LevelSeries::Reduction, w, h); });
    paint(4, outputLine_,
          [&] { appendHistoryLine(vertices, history, LevelSeries::Output, w, h, 1.5); });
    return root;
}

} // namespace ghostnote::app
