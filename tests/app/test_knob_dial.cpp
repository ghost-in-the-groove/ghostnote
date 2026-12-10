// SPDX-License-Identifier: AGPL-3.0-or-later
// The dial of a knob (ADR-0413): one item takes what the pointer does to it,
// a drag past two pixels, the wheel, a double click and the hover, and tells
// the knob (Knob.qml) what to turn.
#include "knob_dial_item.hpp"
#include <QColor>
#include <QCoreApplication>
#include <QEvent>
#include <QHoverEvent>
#include <QMouseEvent>
#include <QObject>
#include <QPoint>
#include <QPointF>
#include <QSGGeometry>
#include <QSGGeometryNode>
#include <QSGNode>
#include <QSizeF>
#include <QWheelEvent>
#include <catch2/catch_test_macros.hpp>

#include <map>
#include <memory>
#include <utility>
#include <vector>

namespace {

using ghostnote::app::KnobDialItem;

// What the dial said, in order.
struct Heard {
    int draggingChanges = 0;
    std::vector<std::pair<double, bool>> drags;
    std::vector<std::pair<double, bool>> wheels;
    int doubleClicks = 0;

    explicit Heard(KnobDialItem& dial) {
        QObject::connect(&dial, &KnobDialItem::draggingChanged, [this] { ++draggingChanges; });
        QObject::connect(&dial, &KnobDialItem::dragged,
                         [this](double rise, bool fine) { drags.emplace_back(rise, fine); });
        QObject::connect(&dial, &KnobDialItem::wheeled,
                         [this](double notches, bool fine) { wheels.emplace_back(notches, fine); });
        QObject::connect(&dial, &KnobDialItem::doubleClicked, [this] { ++doubleClicks; });
    }
};

bool mouse(KnobDialItem& dial, QEvent::Type type, QPointF at,
           Qt::MouseButton button = Qt::LeftButton,
           Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    const Qt::MouseButtons held =
        type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::MouseButtons(button);
    QMouseEvent event(type, at, at, type == QEvent::MouseMove ? Qt::NoButton : button, held,
                      modifiers);
    QCoreApplication::sendEvent(&dial, &event);
    return event.isAccepted();
}

bool wheel(KnobDialItem& dial, QPoint angle, Qt::KeyboardModifiers modifiers = Qt::NoModifier) {
    QWheelEvent event(QPointF(22, 22), QPointF(22, 22), QPoint(), angle, Qt::NoButton, modifiers,
                      Qt::NoScrollPhase, false);
    QCoreApplication::sendEvent(&dial, &event);
    return event.isAccepted();
}

} // namespace

TEST_CASE("knob dial: a drag counts from two pixels on, up turns it up", "[app][effects]") {
    KnobDialItem dial;
    dial.setSize(QSizeF(44, 44));
    Heard heard(dial);

    REQUIRE(mouse(dial, QEvent::MouseButtonPress, QPointF(22, 22)));
    // Under the threshold: a press, not yet a drag.
    mouse(dial, QEvent::MouseMove, QPointF(23, 20));
    CHECK_FALSE(dial.dragging());
    CHECK(heard.drags.empty());
    // Past it: dragging, from where the pointer is now.
    mouse(dial, QEvent::MouseMove, QPointF(22, 19));
    CHECK(dial.dragging());
    CHECK(dial.keepMouseGrab());
    CHECK(heard.draggingChanges == 1);
    CHECK(heard.drags.empty());
    // Up is more, down is less; Shift asks for the fine step.
    mouse(dial, QEvent::MouseMove, QPointF(22, 9));
    mouse(dial, QEvent::MouseMove, QPointF(30, 13), Qt::LeftButton, Qt::ShiftModifier);
    REQUIRE(heard.drags.size() == 2);
    CHECK(heard.drags[0] == std::pair{10.0, false});
    CHECK(heard.drags[1] == std::pair{-4.0, true});
    // Across only: nothing to turn.
    mouse(dial, QEvent::MouseMove, QPointF(40, 13));
    CHECK(heard.drags.size() == 2);

    mouse(dial, QEvent::MouseButtonRelease, QPointF(40, 13));
    CHECK_FALSE(dial.dragging());
    CHECK_FALSE(dial.keepMouseGrab());
    CHECK(heard.draggingChanges == 2);
    // A move after it, with no button held, drags nothing.
    mouse(dial, QEvent::MouseMove, QPointF(40, 40));
    CHECK(heard.drags.size() == 2);

    // A sideways drag is a drag too (it starts the gesture, it turns nothing).
    mouse(dial, QEvent::MouseButtonPress, QPointF(10, 10));
    mouse(dial, QEvent::MouseMove, QPointF(13, 10));
    CHECK(dial.dragging());
    mouse(dial, QEvent::MouseButtonRelease, QPointF(13, 10));
    CHECK(heard.draggingChanges == 4);
    CHECK(heard.drags.size() == 2);

    // A press and a release without moving is no drag.
    mouse(dial, QEvent::MouseButtonPress, QPointF(10, 10));
    mouse(dial, QEvent::MouseButtonRelease, QPointF(10, 10));
    CHECK(heard.draggingChanges == 4);

    // The right button is not the dial's.
    CHECK_FALSE(mouse(dial, QEvent::MouseButtonPress, QPointF(10, 10), Qt::RightButton));
}

TEST_CASE("knob dial: the wheel in notches, a double click, the hover", "[app][effects]") {
    KnobDialItem dial;
    dial.setSize(QSizeF(44, 44));
    Heard heard(dial);

    CHECK(wheel(dial, QPoint(0, 240)));
    CHECK(wheel(dial, QPoint(0, -120), Qt::ShiftModifier));
    // Sideways when it has no up and down.
    CHECK(wheel(dial, QPoint(60, 0)));
    // Nothing turned: passed on.
    CHECK_FALSE(wheel(dial, QPoint(0, 0)));
    REQUIRE(heard.wheels.size() == 3);
    CHECK(heard.wheels[0] == std::pair{2.0, false});
    CHECK(heard.wheels[1] == std::pair{-1.0, true});
    CHECK(heard.wheels[2] == std::pair{0.5, false});

    mouse(dial, QEvent::MouseButtonPress, QPointF(22, 22));
    mouse(dial, QEvent::MouseButtonRelease, QPointF(22, 22));
    CHECK(mouse(dial, QEvent::MouseButtonDblClick, QPointF(22, 22)));
    mouse(dial, QEvent::MouseButtonRelease, QPointF(22, 22));
    CHECK(heard.doubleClicks == 1);
    CHECK(heard.draggingChanges == 0);

    int hoverChanges = 0;
    QObject::connect(&dial, &KnobDialItem::hoveredChanged, [&hoverChanges] { ++hoverChanges; });
    QHoverEvent enter(QEvent::HoverEnter, QPointF(5, 5), QPointF(5, 5), QPointF(-1, -1));
    QCoreApplication::sendEvent(&dial, &enter);
    CHECK(dial.hovered());
    QHoverEvent leave(QEvent::HoverLeave, QPointF(-1, -1), QPointF(-1, -1), QPointF(5, 5));
    QCoreApplication::sendEvent(&dial, &leave);
    CHECK_FALSE(dial.hovered());
    CHECK(hoverChanges == 2);
}

TEST_CASE("knob dial: what it shows, changed, asks for a frame once", "[app][effects]") {
    KnobDialItem dial;
    int changes = 0;
    QObject::connect(&dial, &KnobDialItem::changed, [&changes] { ++changes; });
    dial.setTo(0.5);
    dial.setTo(0.5);
    dial.setHalo(Qt::red);
    dial.setEdgeWidth(2.0);
    dial.setEdge(Qt::blue);
    dial.setPointer(Qt::black);
    CHECK(changes == 5);
    CHECK(dial.to() == 0.5);
    CHECK(dial.halo() == QColor(Qt::red));
    CHECK(dial.edgeWidth() == 2.0);
}

namespace {

// The dial's node made as the render thread makes it.
struct DrawnDial : KnobDialItem {
    std::unique_ptr<QSGNode> draw() {
        return std::unique_ptr<QSGNode>(updatePaintNode(nullptr, nullptr));
    }
};

// Its vertices: how many, and how many of each colour (premultiplied, opaque
// ones only).
struct Vertices {
    int count = 0;
    int indices = 0;
    std::map<QRgb, int> opaque;
};

Vertices verticesOf(const QSGNode& node) {
    const auto& drawn = static_cast<const QSGGeometryNode&>(node);
    const QSGGeometry* geometry = drawn.geometry();
    Vertices seen{
        .count = geometry->vertexCount(), .indices = geometry->indexCount(), .opaque = {}};
    const QSGGeometry::ColoredPoint2D* vertex = geometry->vertexDataAsColoredPoint2D();
    for (int i = 0; i < geometry->vertexCount(); ++i, ++vertex) {
        if (vertex->a == 255) {
            ++seen.opaque[qRgb(vertex->r, vertex->g, vertex->b)];
        }
    }
    return seen;
}

} // namespace

TEST_CASE("knob dial: one node, its disc and edge only while they show", "[app][effects]") {
    DrawnDial dial;
    dial.setSize(QSizeF(44, 44));
    dial.setThickness(3.5);
    dial.setTrack(QColor(200, 200, 200));
    dial.setColour(QColor(255, 0, 0));
    dial.setFrom(0.0);
    dial.setTo(0.5);
    dial.setPointer(QColor(0, 0, 0));

    const auto plain = dial.draw();
    const Vertices bare = verticesOf(*plain);
    // The track, the arc to the middle and the pointer: nothing behind.
    CHECK(bare.opaque.at(qRgb(200, 200, 200)) == 46 * 2);
    CHECK(bare.opaque.at(qRgb(255, 0, 0)) == 24 * 2);
    CHECK(bare.opaque.at(qRgb(0, 0, 0)) == 12 + 1);
    CHECK(bare.opaque.size() == 3);
    CHECK(bare.indices % 3 == 0);

    // Pointed at and focused: the disc and its edge, under the rest.
    dial.setHalo(QColor(0, 255, 0));
    dial.setEdge(QColor(0, 0, 255));
    dial.setEdgeWidth(2.0);
    const auto lit = dial.draw();
    const Vertices shown = verticesOf(*lit);
    CHECK(shown.count > bare.count);
    CHECK(shown.opaque.at(qRgb(0, 255, 0)) > 0);
    CHECK(shown.opaque.at(qRgb(0, 0, 255)) > 0);
    const auto* geometry = static_cast<const QSGGeometryNode&>(*lit).geometry();
    // The disc comes first, the pointer last.
    CHECK(geometry->vertexDataAsColoredPoint2D()[1].g == 255);
    CHECK(geometry->vertexDataAsColoredPoint2D()[geometry->vertexCount() - 1].r == 0);

    // An edge of no width, or a clear one, draws nothing.
    dial.setEdgeWidth(0.0);
    dial.setHalo(Qt::transparent);
    CHECK(verticesOf(*dial.draw()).count == bare.count);
}
