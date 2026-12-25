// SPDX-License-Identifier: AGPL-3.0-or-later
#include "effect_shape_item.hpp"

#include "geometry_node.hpp"
#include "strip_geometry.hpp"
#include <QQuickWindow>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGNode>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <utility>

namespace ghostnote::app {

namespace {

QSGGeometryNode* child(QSGNode* root, int at) {
    return static_cast<QSGGeometryNode*>(root->childAtIndex(at));
}

/// Hairlines on device pixels of `ratio`; a slanted one is left where it is.
void appendHairlines(std::vector<ArcVertex>& out, const std::vector<ShapePoint>& points,
                     double width, double height, double ratio) {
    const auto snap = [ratio](double v) {
        return (std::floor(v * ratio) + 0.5) / ratio;
    };
    for (std::size_t i = 0; i + 1 < points.size(); i += 2) {
        double x0 = static_cast<double>(points[i][0]) * width;
        double y0 = static_cast<double>(points[i][1]) * height;
        double x1 = static_cast<double>(points[i + 1][0]) * width;
        double y1 = static_cast<double>(points[i + 1][1]) * height;
        if (points[i][0] == points[i + 1][0]) {
            x0 = x1 = snap(x0);
        } else if (points[i][1] == points[i + 1][1]) {
            y0 = y1 = snap(y0);
        }
        out.push_back({.x = static_cast<float>(x0), .y = static_cast<float>(y0), .alpha = 1.0f});
        out.push_back({.x = static_cast<float>(x1), .y = static_cast<float>(y1), .alpha = 1.0f});
    }
}

void appendLine(std::vector<ArcVertex>& out, const std::vector<ShapePoint>& points, double width,
                double height, double thickness) {
    appendStrip(
        out, points.size(),
        [&](std::size_t i) {
            return StripPoint{.x = static_cast<double>(points[i][0]) * width,
                              .y = static_cast<double>(points[i][1]) * height};
        },
        thickness);
}

/// The area between the line and the height `floor`, as a triangle strip.
void appendArea(std::vector<ArcVertex>& out, const std::vector<ShapePoint>& points, float floor,
                float width, float height) {
    for (const ShapePoint& point : points) {
        out.push_back({.x = point[0] * width, .y = point[1] * height, .alpha = 1.0f});
        out.push_back({.x = point[0] * width, .y = floor * height, .alpha = 1.0f});
    }
}

void appendBar(std::vector<ArcVertex>& out, const ShapeBar& bar, float width, float height) {
    const ArcVertex a{.x = bar.left * width, .y = bar.top * height, .alpha = 1.0f};
    const ArcVertex b{.x = bar.right * width, .y = bar.top * height, .alpha = 1.0f};
    const ArcVertex c{.x = bar.left * width, .y = bar.bottom * height, .alpha = 1.0f};
    const ArcVertex d{.x = bar.right * width, .y = bar.bottom * height, .alpha = 1.0f};
    out.insert(out.end(), {a, b, c, b, d, c});
}

} // namespace

EffectShapeItem::EffectShapeItem(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
    settle_.setSingleShot(true);
    settle_.setInterval(kSettleMs);
    connect(&settle_, &QTimer::timeout, this, [this] {
        if (gesture_ && gesture_->settling) {
            commit();
        }
    });
}

void EffectShapeItem::setEditor(EffectEditor* editor) {
    if (editor == editor_) {
        return;
    }
    for (const QMetaObject::Connection& connection : connections_) {
        disconnect(connection);
    }
    connections_.clear();
    stopGesture(true);
    editor_ = editor;
    if (editor_) {
        connections_.push_back(connect(editor_, &EffectEditor::openChanged, this, [this] {
            // Another effect: no gesture of the last.
            stopGesture(true);
            sync();
        }));
        connections_.push_back(
            connect(editor_, &EffectEditor::openValuesChanged, this, &EffectShapeItem::sync));
        connections_.push_back(connect(editor_, &EffectEditor::historyStepping, this,
                                       &EffectShapeItem::onHistoryStepping));
    }
    emit editorChanged();
    sync();
}

void EffectShapeItem::setSample(const QVariantMap& sample) {
    if (sample == sample_) {
        return;
    }
    sample_ = sample;
    const std::optional<core::EffectKind> kind = core::parseName<core::EffectKind>(
        sample.value(QStringLiteral("kind")).toString().toStdString());
    values_.clear();
    for (const QVariant& value : sample.value(QStringLiteral("values")).toList()) {
        values_.push_back(value.toDouble());
    }
    kind_ = kind.value_or(core::EffectKind::Utility);
    draws_ = kind.has_value();
    emit sampleChanged();
    rebuild();
}

void EffectShapeItem::setColour(QColor& member, const QColor& colour) {
    if (member != colour) {
        member = colour;
        redraw();
        emit paletteChanged();
    }
}

void EffectShapeItem::setThickness(double thickness) {
    const double kept = std::max(thickness, 0.5);
    if (kept != thickness_) {
        thickness_ = kept;
        redraw();
        emit paletteChanged();
    }
}

void EffectShapeItem::redraw() {
    dirty_ = true;
    update();
}

double EffectShapeItem::handleX() const noexcept {
    return shape_.handle ? static_cast<double>(shape_.handle->x) : 0.0;
}

double EffectShapeItem::handleY() const noexcept {
    return shape_.handle ? static_cast<double>(shape_.handle->y) : 0.0;
}

int EffectShapeItem::xPlace() const noexcept {
    return shape_.handle ? shape_.handle->xPlace : -1;
}

int EffectShapeItem::yPlace() const noexcept {
    return shape_.handle ? shape_.handle->yPlace : -1;
}

int EffectShapeItem::place() const noexcept {
    return shape_.handle ? shape_.handle->place : -1;
}

double EffectShapeItem::valueAt(int place) const noexcept {
    const auto at = static_cast<std::size_t>(place);
    return place >= 0 && at < values_.size() ? values_[at] : 0.0;
}

void EffectShapeItem::sync() {
    const core::Effect* effect = editor_ ? editor_->openEffectNow() : nullptr;
    if (effect == nullptr || !effectHasShape(effect->kind)) {
        stopGesture(false);
        draws_ = false;
        values_.clear();
    } else {
        kind_ = effect->kind;
        draws_ = true;
        values_ = effect->values;
        if (gesture_ && gesture_->now.size() == values_.size()) {
            // What is held or settling stays over what the song holds.
            for (std::size_t p = 0; p < values_.size(); ++p) {
                if (gesture_->heard[p]) {
                    values_[p] = gesture_->now[p];
                }
            }
        }
    }
    rebuild();
}

void EffectShapeItem::rebuild() {
    shape_ = !draws_   ? EffectShape{}
             : editor_ ? effectShape(kind_, values_, width(), height(), editor_->secondsPerWhole())
                       : effectSketch(kind_, values_, width(), height());
    redraw();
    emit shapeChanged();
}

void EffectShapeItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        rebuild();
    }
}

// ---- Gestures -----------------------------------------------------------------

void EffectShapeItem::grab() {
    if (!editor_ || !shape_.handle) {
        return;
    }
    if (gesture_) {
        commit(); // what the wheel or the keys moved is a step of its own
    }
    gesture_ = Gesture{.from = values_,
                       .now = values_,
                       .heard = std::vector<bool>(values_.size(), false),
                       .settling = false};
    emit heldChanged();
}

void EffectShapeItem::apply(const std::vector<double>& base,
                            std::span<const core::ParameterValue> changes) {
    std::vector<double> next = base;
    for (const core::ParameterValue& change : changes) {
        if (change.parameter < next.size()) {
            next[change.parameter] = change.value;
        }
    }
    bool moved = false;
    for (std::size_t p = 0; p < next.size() && p < gesture_->now.size(); ++p) {
        if (next[p] != gesture_->now[p]) {
            gesture_->now[p] = next[p];
            gesture_->heard[p] = true;
            // Heard at once: a store on the player, the song untouched.
            static_cast<void>(editor_->preview(static_cast<int>(p), next[p]));
            moved = true;
        }
    }
    if (moved) {
        values_ = gesture_->now;
        rebuild();
    }
}

void EffectShapeItem::drag(double dx, double dy, bool fine) {
    if (!gesture_ || gesture_->settling || !editor_) {
        return;
    }
    apply(gesture_->from, dragShape(kind_, gesture_->from, dx, dy, width(), height(),
                                    editor_->secondsPerWhole(), fine));
}

void EffectShapeItem::nudge(double stepsX, double stepsY, bool fine) {
    if (!editor_ || !shape_.handle) {
        return;
    }
    if (!gesture_) {
        gesture_ = Gesture{.from = values_,
                           .now = values_,
                           .heard = std::vector<bool>(values_.size(), false),
                           .settling = true};
        emit heldChanged();
    } else if (!gesture_->settling) {
        return; // the pointer holds it
    }
    apply(gesture_->now,
          nudgeShape(kind_, gesture_->now, stepsX, stepsY, fine, editor_->secondsPerWhole()));
    settle_.start();
}

void EffectShapeItem::release() {
    if (gesture_ && !gesture_->settling) {
        commit();
    }
}

void EffectShapeItem::cancel() {
    if (gesture_) {
        stopGesture(true);
        sync();
    }
}

void EffectShapeItem::commit() {
    if (!gesture_) {
        return;
    }
    // Let go of first: an edit reads the effect again before it returns.
    const Gesture done = std::move(*gesture_);
    gesture_.reset();
    settle_.stop();
    emit heldChanged();
    if (!editor_) {
        return;
    }
    std::vector<core::ParameterValue> moved;
    for (std::size_t p = 0; p < done.now.size(); ++p) {
        if (done.now[p] != done.from[p]) {
            moved.push_back({.parameter = p, .value = done.now[p]});
        }
    }
    // Two values are one step, as they were one movement.
    const bool together = moved.size() > 1 && editor_->changeOpen(moved);
    for (std::size_t p = 0; p < done.heard.size() && editor_; ++p) {
        if (!done.heard[p]) {
            continue;
        }
        const int parameter = static_cast<int>(p);
        if (together) {
            editor_->gestureDone(parameter);
        } else if (done.now[p] != done.from[p]) {
            editor_->commit(parameter, done.now[p]);
        } else {
            editor_->endPreview(parameter);
        }
    }
    sync();
}

void EffectShapeItem::stopGesture(bool endPreview) {
    if (!gesture_) {
        return;
    }
    const Gesture done = std::move(*gesture_);
    gesture_.reset();
    settle_.stop();
    emit heldChanged();
    if (endPreview && editor_) {
        for (std::size_t p = 0; p < done.heard.size(); ++p) {
            if (done.heard[p]) {
                editor_->endPreview(static_cast<int>(p));
            }
        }
    }
}

// What has not rested is kept first, so that it is what an undo takes back.
void EffectShapeItem::onHistoryStepping() {
    if (gesture_ && gesture_->settling) {
        commit();
    } else {
        cancel();
    }
}

// ---- Painting -----------------------------------------------------------------

QSGNode* EffectShapeItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    QSGNode* root = old;
    if (root == nullptr) {
        root = new QSGNode;
        // Back to front: the range, the grid, the fill, the bars, the faint
        // line, the wave, the transfer curve.
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangles));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawLines));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangleStrip));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangles));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangleStrip));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangleStrip));
        root->appendChildNode(newGeometryNode(QSGGeometry::DrawTriangleStrip));
        dirty_ = true;
    }
    if (!dirty_) {
        return root;
    }
    dirty_ = false;
    const double w = width();
    const double h = height();
    const auto wf = static_cast<float>(w);
    const auto hf = static_cast<float>(h);
    const qreal ratio = window() != nullptr ? window()->effectiveDevicePixelRatio() : 1.0;
    // One buffer per render thread, written over each paint.
    thread_local std::vector<ArcVertex> vertices;
    const auto paint = [&](int at, const QColor& colour, auto&& build) {
        vertices.clear();
        build();
        fillGeometryNode(child(root, at), vertices, colour);
    };
    paint(0, grid_, [&] {
        if (shape_.range) {
            appendBar(vertices, *shape_.range, wf, hf);
        }
    });
    paint(1, grid_, [&] { appendHairlines(vertices, shape_.grid, w, h, ratio); });
    paint(2, fill_, [&] {
        if (shape_.floor >= 0.0f) {
            appendArea(vertices, shape_.wave, shape_.floor, wf, hf);
        }
    });
    paint(3, wave_, [&] {
        for (const ShapeBar& bar : shape_.bars) {
            appendBar(vertices, bar, wf, hf);
        }
    });
    paint(4, faint_, [&] { appendLine(vertices, shape_.faint, w, h, 1.4); });
    paint(5, wave_, [&] { appendLine(vertices, shape_.wave, w, h, thickness_); });
    paint(6, wave_, [&] { appendLine(vertices, shape_.curve, w, h, thickness_); });
    return root;
}

} // namespace ghostnote::app
