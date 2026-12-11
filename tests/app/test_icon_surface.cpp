// SPDX-License-Identifier: AGPL-3.0-or-later
// The surface of an IconButton (ADR-0413): the SVG paths of Icons.qml read
// into painter paths, and a button's fill, ring and icon drawn from its state.
#include "icon_surface_item.hpp"
#include <QColor>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QRectF>
#include <QSizeF>
#include <QString>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <algorithm>

namespace {

using ghostnote::app::IconSurfaceColours;
using ghostnote::app::IconSurfaceState;

const IconSurfaceColours kColours{
    .ink = QColor(0x20, 0x20, 0x20),
    .pearl = QColor(0xf0, 0xf0, 0xf0),
    .accentInk = QColor(0x20, 0x40, 0xd0),
    .lilac = QColor(0xb0, 0xa0, 0xff),
    .dangerInk = QColor(0xd0, 0x20, 0x20),
};

// A 32 x 32 button painted on transparent.
QImage drawn(const IconSurfaceState& state, QSizeF size = QSizeF(32, 32)) {
    QImage image(size.toSize(), QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    ghostnote::app::paintIconSurface(painter, size, state, kColours);
    painter.end();
    return image;
}

IconSurfaceState chevron() {
    IconSurfaceState state;
    state.path = QStringLiteral("M6 9 L12 15 L18 9");
    state.leftPadding = state.topPadding = state.rightPadding = state.bottomPadding = 6;
    return state;
}

// The box of the pixels that are not transparent.
QRectF inked(const QImage& image) {
    int left = image.width();
    int top = image.height();
    int right = -1;
    int bottom = -1;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            if (qAlpha(image.pixel(x, y)) > 40) {
                left = std::min(left, x);
                right = std::max(right, x);
                top = std::min(top, y);
                bottom = std::max(bottom, y);
            }
        }
    }
    return right < 0 ? QRectF() : QRectF(left, top, right - left + 1, bottom - top + 1);
}

} // namespace

TEST_CASE("icon surface: an SVG path is read as the path it draws", "[app][icons]") {
    using ghostnote::app::iconPathOf;
    // Lines, absolute and relative, and a close.
    const QPainterPath box = iconPathOf(QStringLiteral("M2 3 L10 3 l0 6 H2 v-6 Z"));
    CHECK(box.boundingRect() == QRectF(2, 3, 8, 6));
    // A quarter turn: from (4.5, 12) to (10, 6.5) round (10, 12), a radius of 5.5.
    const QPainterPath arc = iconPathOf(QStringLiteral("M4.5 12 A5.5 5.5 0 0 1 10 6.5 L17.5 6.5"));
    const QRectF bounds = arc.boundingRect();
    CHECK(bounds.left() == Catch::Approx(4.5).margin(0.01));
    CHECK(bounds.top() == Catch::Approx(6.5).margin(0.01));
    CHECK(bounds.right() == Catch::Approx(17.5).margin(0.01));
    CHECK(bounds.bottom() == Catch::Approx(12).margin(0.01));
    CHECK(arc.currentPosition() == QPointF(17.5, 6.5));
    // A whole circle, drawn as two half turns, stays inside its box.
    const QPainterPath circle =
        iconPathOf(QStringLiteral("M12 21 A7.5 7.5 0 1 0 12 6 A7.5 7.5 0 1 0 12 21 Z"));
    CHECK(circle.boundingRect().left() == Catch::Approx(4.5).margin(0.05));
    CHECK(circle.boundingRect().right() == Catch::Approx(19.5).margin(0.05));
    CHECK(circle.boundingRect().top() == Catch::Approx(6).margin(0.05));
    CHECK(circle.boundingRect().bottom() == Catch::Approx(21).margin(0.05));
    // Curves, and a path of a fault draws what came before it.
    CHECK(iconPathOf(QStringLiteral("M0 0 C4 0 8 4 8 8 Q8 12 12 12")).boundingRect().right() ==
          Catch::Approx(12).margin(0.01));
    CHECK(iconPathOf(QStringLiteral("M1 1 L5 5 L oops")).boundingRect() == QRectF(1, 1, 4, 4));
    CHECK(iconPathOf(QString()).isEmpty());
}

TEST_CASE("icon surface: the icon sits in the padding and scales to what is left", "[app][icons]") {
    const IconSurfaceState state = chevron();
    const QRectF room = inked(drawn(state));
    REQUIRE(!room.isNull());
    // 32 less 6 each side is 20, a 24 grid at 5/6: the chevron's 12 wide
    // (and a line's width more) lies on the middle.
    CHECK(room.center().x() == Catch::Approx(16).margin(0.6));
    CHECK(room.width() == Catch::Approx(12 * 20.0 / 24 + 1.8 * 20.0 / 24).margin(1.5));

    // More padding, a smaller icon; the same on a button too narrow for it.
    IconSurfaceState tight = state;
    tight.leftPadding = tight.topPadding = tight.rightPadding = tight.bottomPadding = 10;
    CHECK(inked(drawn(tight)).width() < room.width());

    // Padding on one side moves the middle of the icon away from it.
    IconSurfaceState left = state;
    left.leftPadding = 8;
    left.rightPadding = 4;
    CHECK(inked(drawn(left)).center().x() == Catch::Approx(18).margin(0.6));
}

TEST_CASE("icon surface: the fill and ring show hover, press, check and focus", "[app][icons]") {
    IconSurfaceState state = chevron();
    state.path.clear();
    const auto corner = [](const QImage& image) {
        return image.pixelColor(16, 3);
    };

    // At rest, nothing.
    CHECK(corner(drawn(state)).alpha() == 0);
    state.hovered = true;
    CHECK(corner(drawn(state)).alpha() > 0);
    const int hover = corner(drawn(state)).alpha();
    state.down = true;
    CHECK(corner(drawn(state)).alpha() > hover);
    state.down = false;
    // Chosen: a wash of the accent and a hairline of it.
    state.checked = true;
    const QColor wash = corner(drawn(state));
    CHECK(wash.alpha() > hover);
    CHECK(wash.blue() > wash.red());
    const QImage ring = drawn(state);
    CHECK(ring.pixelColor(16, 0).alpha() > 0);
    // The keyboard's focus is a ring of two pixels in the full accent.
    state.checked = false;
    state.hovered = false;
    state.visualFocus = true;
    const QImage focus = drawn(state);
    CHECK(focus.pixelColor(16, 0).alpha() == 255);
    CHECK(focus.pixelColor(16, 1).alpha() == 255);
    CHECK(focus.pixelColor(16, 3).alpha() == 0);
    // Disabled: no fill, whatever the pointer does.
    state.visualFocus = false;
    state.hovered = true;
    state.enabled = false;
    CHECK(corner(drawn(state)).alpha() == 0);
}

TEST_CASE("icon surface: the icon's colour follows the button", "[app][icons]") {
    IconSurfaceState state = chevron();
    const auto stroke = [](const IconSurfaceState& s) {
        // Large, so that the line is wide enough to reach its full colour.
        IconSurfaceState big = s;
        big.leftPadding = big.topPadding = big.rightPadding = big.bottomPadding = 0;
        const QImage image = drawn(big, QSizeF(240, 240));
        QColor best = Qt::transparent;
        for (int y = 0; y < image.height(); ++y) {
            for (int x = 0; x < image.width(); ++x) {
                if (image.pixelColor(x, y).alpha() > best.alpha()) {
                    best = image.pixelColor(x, y);
                }
            }
        }
        return best;
    };
    CHECK(stroke(state) == QColor(0x20, 0x20, 0x20));
    state.nightBar = true;
    CHECK(stroke(state) == QColor(0xf0, 0xf0, 0xf0));
    state.nightBar = false;
    state.checked = true;
    CHECK(stroke(state) == QColor(0x20, 0x40, 0xd0));
    state.checked = false;
    state.danger = true;
    CHECK(stroke(state) == QColor(0x20, 0x20, 0x20));
    state.hovered = true;
    CHECK(stroke(state) == QColor(0xd0, 0x20, 0x20));
    // Disabled it fades.
    state.enabled = false;
    const QColor faded = stroke(state);
    CHECK(faded.alpha() < 140);
    CHECK(faded.alpha() > 60);
}
