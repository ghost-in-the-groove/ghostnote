// SPDX-License-Identifier: AGPL-3.0-or-later
#include "knob_dial_item.hpp"

#include "knob_geometry.hpp"
#include <QCursor>
#include <QHoverEvent>
#include <QMouseEvent>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGVertexColorMaterial>
#include <QWheelEvent>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <numbers>

namespace ghostnote::app {

namespace {

// The pointer: a dot this wide, a quarter of the dial from its middle.
constexpr float kPointerRadius = 2.5f;

// A part of the mesh drawn in one colour: up to which vertex.
struct Stretch {
    std::size_t end = 0;
    QColor colour;
};

} // namespace

KnobDialItem::KnobDialItem(QQuickItem* parent) : QQuickItem(parent) {
    setFlag(ItemHasContents, true);
    setAcceptedMouseButtons(Qt::LeftButton);
    setAcceptHoverEvents(true);
#if QT_CONFIG(cursor)
    setCursor(Qt::SizeVerCursor);
#endif
}

template <typename T>
void KnobDialItem::set(T& member, const T& value) {
    if (member != value) {
        member = value;
        update();
        emit changed();
    }
}

void KnobDialItem::setFrom(double from) {
    set(from_, from);
}

void KnobDialItem::setTo(double to) {
    set(to_, to);
}

void KnobDialItem::setThickness(double thickness) {
    set(thickness_, thickness);
}

void KnobDialItem::setTrack(const QColor& colour) {
    set(track_, colour);
}

void KnobDialItem::setColour(const QColor& colour) {
    set(colour_, colour);
}

void KnobDialItem::setRangeFrom(double from) {
    set(rangeFrom_, from);
}

void KnobDialItem::setRangeTo(double to) {
    set(rangeTo_, to);
}

void KnobDialItem::setRangeColour(const QColor& colour) {
    set(rangeColour_, colour);
}

void KnobDialItem::setPointer(const QColor& colour) {
    set(pointer_, colour);
}

void KnobDialItem::setHalo(const QColor& colour) {
    set(halo_, colour);
}

void KnobDialItem::setEdge(const QColor& colour) {
    set(edge_, colour);
}

void KnobDialItem::setEdgeWidth(double width) {
    set(edgeWidth_, width);
}

void KnobDialItem::geometryChange(const QRectF& newGeometry, const QRectF& oldGeometry) {
    QQuickItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        update();
    }
}

QSGNode* KnobDialItem::updatePaintNode(QSGNode* old, UpdatePaintNodeData* /*data*/) {
    auto* node = static_cast<QSGGeometryNode*>(old);
    if (node == nullptr) {
        node = new QSGGeometryNode;
        auto* geometry = new QSGGeometry(QSGGeometry::defaultAttributes_ColoredPoint2D(), 0, 0,
                                         QSGGeometry::UnsignedShortType);
        geometry->setDrawingMode(QSGGeometry::DrawTriangles);
        node->setGeometry(geometry);
        node->setMaterial(new QSGVertexColorMaterial);
        node->setFlags(QSGNode::OwnsGeometry | QSGNode::OwnsMaterial);
    }
    // Made again from nothing each time, in one buffer per render thread
    // rather than one a knob: a view of many knobs keeps only its nodes.
    thread_local ArcMesh mesh;
    mesh.vertices.clear();
    mesh.indices.clear();
    std::array<Stretch, 6> stretches{};
    std::size_t parts = 0;
    const auto close = [&](const QColor& colour) {
        stretches.at(parts++) = Stretch{.end = mesh.vertices.size(), .colour = colour};
    };

    const double size = std::min(width(), height());
    const auto middle = static_cast<float>(size / 2.0);
    const auto reach = static_cast<float>((size / 2.0) + kHaloReach);
    // Behind: the disc, then its edge inside it, as a rounded rectangle
    // draws its border.
    if (halo_.alpha() > 0) {
        KnobSweep::appendRing(mesh, middle, middle, reach, 0.0f);
    }
    close(halo_);
    if (edge_.alpha() > 0 && edgeWidth_ > 0.0) {
        KnobSweep::appendRing(mesh, middle, middle, reach, reach - static_cast<float>(edgeWidth_));
    }
    close(edge_);
    KnobSweep::appendArc(mesh, size, thickness_, 0.0, 1.0);
    close(track_);
    KnobSweep::appendArc(mesh, size, thickness_, from_, to_);
    close(colour_);
    // The range of a macro, a thin arc inside the ring.
    if (rangeColour_.alpha() > 0) {
        const double inset = (thickness_ * 2.0) + 3.0;
        KnobSweep::appendArc(mesh, size - inset, 1.5, rangeFrom_, rangeTo_, inset / 2.0);
    }
    close(rangeColour_);
    if (pointer_.alpha() > 0 && size >= 1.0) {
        const double angle =
            (KnobSweep::kStartDegrees + (std::clamp(to_, 0.0, 1.0) * KnobSweep::kDegrees)) *
            std::numbers::pi / 180.0;
        const double distance = size / 4.0;
        KnobSweep::appendRing(mesh, middle + static_cast<float>(std::cos(angle) * distance),
                              middle + static_cast<float>(std::sin(angle) * distance),
                              kPointerRadius, 0.0f);
    }
    close(pointer_);

    QSGGeometry* geometry = node->geometry();
    geometry->allocate(static_cast<int>(mesh.vertices.size()),
                       static_cast<int>(mesh.indices.size()));
    QSGGeometry::ColoredPoint2D* vertex = geometry->vertexDataAsColoredPoint2D();
    // Premultiplied, as the material takes them.
    const auto channel = [](float value, float alpha) {
        return static_cast<unsigned char>(std::clamp(value * alpha * 255.0f + 0.5f, 0.0f, 255.0f));
    };
    std::size_t v = 0;
    for (std::size_t part = 0; part < parts; ++part) {
        const Stretch& stretch = stretches.at(part);
        const auto red = static_cast<float>(stretch.colour.redF());
        const auto green = static_cast<float>(stretch.colour.greenF());
        const auto blue = static_cast<float>(stretch.colour.blueF());
        const auto opacity = static_cast<float>(stretch.colour.alphaF());
        for (; v < stretch.end; ++v) {
            const ArcVertex& at = mesh.vertices[v];
            const float alpha = at.alpha * opacity;
            (vertex++)->set(at.x, at.y, channel(red, alpha), channel(green, alpha),
                            channel(blue, alpha), channel(1.0f, alpha));
        }
    }
    if (!mesh.indices.empty()) {
        std::memcpy(geometry->indexDataAsUShort(), mesh.indices.data(),
                    mesh.indices.size() * sizeof(std::uint16_t));
    }
    node->markDirty(QSGNode::DirtyGeometry);
    return node;
}

void KnobDialItem::setHovered(bool hovered) {
    if (hovered_ != hovered) {
        hovered_ = hovered;
        emit hoveredChanged();
    }
}

void KnobDialItem::hoverEnterEvent(QHoverEvent* event) {
    setHovered(true);
    event->accept();
}

void KnobDialItem::hoverLeaveEvent(QHoverEvent* event) {
    setHovered(false);
    event->accept();
}

void KnobDialItem::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        event->ignore();
        return;
    }
    pressed_ = true;
    pressedAt_ = event->position();
    event->accept();
}

void KnobDialItem::mouseMoveEvent(QMouseEvent* event) {
    if (!pressed_) {
        event->ignore();
        return;
    }
    const QPointF at = event->position();
    if (!dragging_) {
        const QPointF moved = at - pressedAt_;
        if (std::abs(moved.x()) <= kDragThreshold && std::abs(moved.y()) <= kDragThreshold) {
            return;
        }
        // From here the drag counts: the pixels to the threshold do not.
        dragging_ = true;
        lastY_ = at.y();
        setKeepMouseGrab(true);
        emit draggingChanged();
        return;
    }
    const double rise = lastY_ - at.y();
    lastY_ = at.y();
    if (rise != 0.0) {
        emit dragged(rise, (event->modifiers() & Qt::ShiftModifier) != 0);
    }
}

void KnobDialItem::stopDragging() {
    pressed_ = false;
    if (dragging_) {
        dragging_ = false;
        setKeepMouseGrab(false);
        emit draggingChanged();
    }
}

void KnobDialItem::mouseReleaseEvent(QMouseEvent* event) {
    stopDragging();
    event->accept();
}

void KnobDialItem::mouseDoubleClickEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) {
        event->ignore();
        return;
    }
    // A second press, held: it may still become a drag.
    pressed_ = true;
    pressedAt_ = event->position();
    event->accept();
    emit doubleClicked();
}

void KnobDialItem::mouseUngrabEvent() {
    stopDragging();
}

void KnobDialItem::wheelEvent(QWheelEvent* event) {
    const QPoint angle = event->angleDelta();
    const int units = angle.y() != 0 ? angle.y() : angle.x();
    if (units == 0) {
        event->ignore();
        return;
    }
    event->accept();
    emit wheeled(static_cast<double>(units) / 120.0, (event->modifiers() & Qt::ShiftModifier) != 0);
}

} // namespace ghostnote::app
