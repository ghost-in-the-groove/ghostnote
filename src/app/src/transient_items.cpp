// SPDX-License-Identifier: AGPL-3.0-or-later
#include "transient_items.hpp"

#include "compressor_geometry.hpp"
#include "geometry_node.hpp"
#include "meter_bars.hpp"
#include <QQuickWindow>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGNode>

#include <algorithm>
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

// A level on the history, in dB, kept finite.
float finiteDb(double decibels) {
    return std::isfinite(decibels) ? static_cast<float>(std::max(decibels, -120.0)) : -120.0f;
}

} // namespace

// ---- What both share ------------------------------------------------------------

FollowersItem::FollowersItem(QQuickItem* parent) : MeterItem(parent) {
    // The values are handed over as soon as it asks, not at the next tick.
    connect(this, &MeterItem::askingChanged, this, &FollowersItem::listen);
    connect(this, &MeterItem::pointChanged, this, &FollowersItem::listen);
    connect(this, &MeterItem::hubChanged, this, &FollowersItem::listen);
}

void FollowersItem::setEditor(TransientEditor* editor) {
    if (editor == editor_) {
        return;
    }
    disconnect(connection_);
    editor_ = editor;
    if (editor_) {
        connection_ = connect(editor_, &TransientEditor::curveChanged, this, [this] {
            listen();
            valuesChanged();
            update();
        });
    }
    listen();
    valuesChanged();
    emit editorChanged();
}

void FollowersItem::listen() {
    if (hub() == nullptr || !asking()) {
        return;
    }
    if (const std::optional<audio::MeterPoint> at = meterPointOf(point())) {
        hub()->listen(*at, editor_ ? editor_->listening() : std::nullopt);
    }
}

// ---- The history ---------------------------------------------------------------

TransientHistoryItem::TransientHistoryItem(QQuickItem* parent) : FollowersItem(parent) {}

void TransientHistoryItem::setGrid(const QColor& colour) {
    if (change(this, grid_, colour, &TransientHistoryItem::paletteChanged)) {
        staticDirty_ = true;
    }
}
void TransientHistoryItem::setPeak(const QColor& colour) {
    change(this, peak_, colour, &TransientHistoryItem::paletteChanged);
}
void TransientHistoryItem::setFast(const QColor& colour) {
    change(this, fast_, colour, &TransientHistoryItem::paletteChanged);
}
void TransientHistoryItem::setSlow(const QColor& colour) {
    change(this, slow_, colour, &TransientHistoryItem::paletteChanged);
}
void TransientHistoryItem::setAttackZone(const QColor& colour) {
    change(this, attackZone_, colour, &TransientHistoryItem::paletteChanged);
}
void TransientHistoryItem::setSustainZone(const QColor& colour) {
    change(this, sustainZone_, colour, &TransientHistoryItem::paletteChanged);
}
void TransientHistoryItem::setGain(const QColor& colour) {
    change(this, gain_, colour, &TransientHistoryItem::paletteChanged);
}

void TransientHistoryItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    MeterItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        staticDirty_ = true;
        update();
    }
}

void TransientHistoryItem::take(const MeterLevels* levels, bool numbers) {
    if (levels == nullptr || !levels->live) {
        setLive(false);
        return; // paused: what it has stays
    }
    setLive(true);
    const audio::MeterReading& reading = levels->reading;
    const audio::FollowerReading& followers = reading.followers;
    const double peak = std::isnan(reading.peak) ? -120.0 : reading.peak;
    history_.push({.peak = finiteDb(peak),
                   .fast = followers.listening ? finiteDb(followers.fast) : -120.0f,
                   .slow = followers.listening ? finiteDb(followers.slow) : -120.0f,
                   .gain = followers.listening && std::isfinite(followers.gain)
                               ? static_cast<float>(followers.gain)
                               : 0.0f});
    if (numbers) {
        gainNow_ = static_cast<double>(history_.at(history_.size() - 1).gain);
        emit numbersChanged();
    }
}

MeterShapes TransientHistoryItem::shapes(double /*ratio*/) const {
    return {};
}

QSGNode* TransientHistoryItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    QSGNode* root = old;
    if (root == nullptr) {
        root = new QSGNode;
        // Back to front: the grid, the level in, the two zones, the gain, the
        // slow follower's line, the fast follower's.
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawLines));
        for (int i = 0; i < 6; ++i) {
            root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangleStrip));
        }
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
            appendFollowerGrid(vertices, w, h, ratio);
        }
        fillGeometryNode(child(root, 0), vertices, grid_);
    }
    const bool shows = w > 0.0 && h > 0.0;
    const auto paint = [&](int at, const QColor& colour, auto&& build) {
        vertices.clear();
        if (shows) {
            build();
        }
        fillGeometryNode(child(root, at), vertices, colour);
    };
    paint(1, peak_, [&] { appendPeakArea(vertices, history_, w, h); });
    paint(2, attackZone_, [&] { appendActingArea(vertices, history_, true, w, h); });
    paint(3, sustainZone_, [&] { appendActingArea(vertices, history_, false, w, h); });
    paint(4, gain_, [&] { appendGainArea(vertices, history_, w, h); });
    paint(5, slow_,
          [&] { appendFollowerLine(vertices, history_, FollowerSeries::Slow, w, h, 1.5); });
    paint(6, fast_,
          [&] { appendFollowerLine(vertices, history_, FollowerSeries::Fast, w, h, 1.5); });
    return root;
}

// ---- The response --------------------------------------------------------------

TransientResponseItem::TransientResponseItem(QQuickItem* parent) : FollowersItem(parent) {}

void TransientResponseItem::setGrid(const QColor& colour) {
    if (change(this, grid_, colour, &TransientResponseItem::paletteChanged)) {
        staticDirty_ = true;
    }
}
void TransientResponseItem::setCurve(const QColor& colour) {
    change(this, curve_, colour, &TransientResponseItem::paletteChanged);
}
void TransientResponseItem::setDot(const QColor& colour) {
    change(this, dot_, colour, &TransientResponseItem::paletteChanged);
}
void TransientResponseItem::setThickness(double thickness) {
    if (change(this, thickness_, thickness, &TransientResponseItem::paletteChanged)) {
        curveDirty_ = true;
    }
}

void TransientResponseItem::valuesChanged() {
    curveDirty_ = true;
}

void TransientResponseItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    MeterItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        staticDirty_ = true;
        curveDirty_ = true;
        update();
    }
}

void TransientResponseItem::take(const MeterLevels* levels, bool numbers) {
    const audio::FollowerReading* followers =
        levels != nullptr && levels->live ? &levels->reading.followers : nullptr;
    const bool lit = followers != nullptr && followers->listening &&
                     std::isfinite(followers->fast) && followers->fast > -100.0;
    setLive(followers != nullptr);
    if (lit) {
        difference_ = followers->difference;
        dotGain_ = followers->gain;
    }
    if (lit != lit_ || (numbers && lit)) {
        lit_ = lit;
        emit numbersChanged();
    }
}

MeterShapes TransientResponseItem::shapes(double /*ratio*/) const {
    return {};
}

QSGNode* TransientResponseItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    QSGNode* root = old;
    if (root == nullptr) {
        root = new QSGNode;
        // The grid, the curve, the dot's guides and the dot.
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawLines));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangleStrip));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawLines));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangles));
        staticDirty_ = true;
        curveDirty_ = true;
    }
    const qreal ratio = window() != nullptr ? window()->effectiveDevicePixelRatio() : 1.0;
    const ResponseAxes axes{.width = width(), .height = height()};
    const bool shows = axes.width > 0.0 && axes.height > 0.0;
    const TransientEditor* shaper = editor();
    thread_local std::vector<ArcVertex> vertices;
    if (staticDirty_) {
        staticDirty_ = false;
        vertices.clear();
        if (shows) {
            appendResponseGrid(vertices, axes, ratio);
        }
        fillGeometryNode(child(root, 0), vertices, grid_);
    }
    if (curveDirty_) {
        curveDirty_ = false;
        vertices.clear();
        if (shows && shaper != nullptr && shaper->active()) {
            appendResponseCurve(vertices, shaper->attack(), shaper->sustain(), axes, thickness_);
        }
        fillGeometryNode(child(root, 1), vertices, curve_);
    }
    const bool dot = shows && lit_ && shaper != nullptr && shaper->active();
    double dotX = 0.0;
    double dotY = 0.0;
    vertices.clear();
    if (dot) {
        dotX = axes.x(std::clamp(difference_, -ResponseAxes::kRange, ResponseAxes::kRange));
        dotY = axes.y(std::clamp(dotGain_, -ResponseAxes::kGainRange, ResponseAxes::kGainRange));
        // Guides to the 0 dB line and the difference's 0.
        vertices.push_back(
            {.x = static_cast<float>(dotX), .y = static_cast<float>(dotY), .alpha = 0.6f});
        vertices.push_back(
            {.x = static_cast<float>(dotX), .y = static_cast<float>(axes.y(0.0)), .alpha = 0.6f});
    }
    fillGeometryNode(child(root, 2), vertices, dot_);
    vertices.clear();
    if (dot) {
        appendDisc(vertices, dotX, dotY, 3.5);
    }
    fillGeometryNode(child(root, 3), vertices, dot_);
    return root;
}

} // namespace ghostnote::app
