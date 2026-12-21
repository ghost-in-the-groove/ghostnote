// SPDX-License-Identifier: AGPL-3.0-or-later
// Canonical ink bounds, coordinate shifts, and renderer primitive shapes for
// display-list items (ADR-0012, ADR-0074).
#pragma once

#include <ghostnote/notation/display_list.hpp>
#include <ghostnote/notation/smufl.hpp>

#include <algorithm>
#include <array>
#include <optional>
#include <string_view>

namespace ghostnote::notation {

/// Text extents assumed by layout in ems: ascenders (and parentheses) reach
/// 0.75 em above the baseline, descenders 0.21 em below.
inline constexpr double kTextAscent = 0.75;
inline constexpr double kTextDescent = 0.21;

/// Padding around a knocked-out text box, as a fraction of the text's size.
inline constexpr double kKnockoutPad = 0.08;

/// A rectangle in a display list's coordinates: staff spaces, y down.
struct Rect {
    double x = 0.0;
    double y = 0.0;
    double width = 0.0;
    double height = 0.0;
    friend bool operator==(const Rect&, const Rect&) = default;
};

/// Vertical span in a display list's coordinates: staff spaces, y down.
struct YRange {
    double top = 0.0;
    double bottom = 0.0;
    friend bool operator==(const YRange&, const YRange&) = default;
};

/// Four corners of a beam parallelogram in winding order: top-left, top-right,
/// bottom-right, bottom-left.
struct BeamQuad {
    std::array<Point, 4> corners{};
    friend bool operator==(const BeamQuad&, const BeamQuad&) = default;
};

/// Control points of a lens-shaped cubic Bézier curve (ties and slurs): from
/// `curve.from` through `upper1` and `upper2` to `curve.to`, then back through
/// `lower1` and `lower2` to `curve.from`.
struct CurveLens {
    Point upper1;
    Point upper2;
    Point lower1;
    Point lower2;
    friend bool operator==(const CurveLens&, const CurveLens&) = default;
};

/// The left edge of text drawn at `originX` with measured `width` and `align`.
[[nodiscard]] constexpr double textLeft(double originX, double width, TextAlign align) noexcept {
    switch (align) {
    case TextAlign::Left:
        return originX;
    case TextAlign::Right:
        return originX - width;
    case TextAlign::Centre:
        break;
    }
    return originX - (width / 2.0);
}

/// The left edge of `text` using layout's assumed textWidth().
[[nodiscard]] inline double textLeft(const TextItem& text) noexcept {
    return textLeft(text.origin.x, textWidth(text), text.align);
}

/// Whether `text` stands on its baseline and reaches no higher than its cap
/// height: the digits and letters of a fret number and the angle brackets of a
/// natural harmonic. Other texts have ascenders and descenders.
[[nodiscard]] inline bool capsOnly(std::string_view text) noexcept {
    return std::ranges::all_of(
        text, [](char c) { return (c >= '0' && c <= '9') || c == 'X' || c == '<' || c == '>'; });
}

/// The box cleared behind a knocked-out text at `left` on `baselineY`, `width`
/// wide and `size` high, in the caller's units (staff spaces or pixels).
[[nodiscard]] constexpr Rect textKnockoutBox(double left, double baselineY, double width,
                                             double size) noexcept {
    const double pad = kKnockoutPad * size;
    const double cap = capHeight(size);
    return {.x = left - pad,
            .y = baselineY - cap - pad,
            .width = width + (2.0 * pad),
            .height = cap + (2.0 * pad)};
}

/// The box cleared behind `text` in staff spaces, using layout's textWidth().
[[nodiscard]] inline Rect textKnockoutBox(const TextItem& text) noexcept {
    return textKnockoutBox(textLeft(text), text.origin.y, textWidth(text), text.size);
}

/// The four corners of `beam` drawn with `thickness` in staff spaces.
[[nodiscard]] constexpr BeamQuad beamQuad(const BeamItem& beam, double thickness) noexcept {
    const double half = thickness / 2.0;
    return {{{Point{beam.left.x, beam.left.y - half}, Point{beam.right.x, beam.right.y - half},
              Point{beam.right.x, beam.right.y + half}, Point{beam.left.x, beam.left.y + half}}}};
}

/// The four corners of `beam` drawn with its own thickness.
[[nodiscard]] constexpr BeamQuad beamQuad(const BeamItem& beam) noexcept {
    return beamQuad(beam, beam.thickness);
}

/// The lens control points of `curve` drawn with midpoint `thickness`, or empty
/// when `thickness <= curve.endThickness` and renderers draw a plain stroke.
[[nodiscard]] constexpr std::optional<CurveLens> curveLens(const CurveItem& curve,
                                                           double thickness) noexcept {
    if (thickness <= curve.endThickness) {
        return std::nullopt;
    }
    // Control points split vertically by (thickness - endThickness) / 1.5 total
    // so the midpoint of the cubic reaches `thickness` when stroked with
    // `endThickness` to round the tips.
    const double halfOffset = (thickness - curve.endThickness) / 3.0;
    return CurveLens{
        .upper1 = {curve.control1.x, curve.control1.y - halfOffset},
        .upper2 = {curve.control2.x, curve.control2.y - halfOffset},
        .lower1 = {curve.control2.x, curve.control2.y + halfOffset},
        .lower2 = {curve.control1.x, curve.control1.y + halfOffset},
    };
}

/// The lens control points of `curve` drawn with its own midpoint thickness.
[[nodiscard]] constexpr std::optional<CurveLens> curveLens(const CurveItem& curve) noexcept {
    return curveLens(curve, curve.thickness);
}

/// The rectangle round a glyph's ink: the font's box, whose y goes up from the
/// glyph's origin, on the page, whose y goes down.
[[nodiscard]] inline Rect glyphInk(const GlyphItem& glyph, const EngravingFont& font) noexcept {
    const BoundingBox& box = font.metrics(glyph.glyph).box;
    return {.x = glyph.origin.x + (box.southWest.x * glyph.scale),
            .y = glyph.origin.y - (box.northEast.y * glyph.scale),
            .width = box.width() * glyph.scale,
            .height = box.height() * glyph.scale};
}

/// The rectangle round a text's ink, textWidth() wide: from its baseline up to
/// its cap height when it is capsOnly(), else from kTextAscent above the
/// baseline to kTextDescent below.
[[nodiscard]] inline Rect textInk(const TextItem& text) noexcept {
    const double left = textLeft(text);
    const double width = textWidth(text);
    if (capsOnly(text.text)) {
        const double height = capHeight(text.size);
        return {.x = left, .y = text.origin.y - height, .width = width, .height = height};
    }
    return {.x = left,
            .y = text.origin.y - (kTextAscent * text.size),
            .width = width,
            .height = (kTextAscent + kTextDescent) * text.size};
}

/// Canonical ink box of each display-list item type.
[[nodiscard]] inline Rect itemInk(const GlyphItem& glyph, const EngravingFont& font) noexcept {
    return glyphInk(glyph, font);
}

[[nodiscard]] constexpr Rect itemInk(const LineItem& line) noexcept {
    const double half = line.thickness / 2.0;
    const double left = std::min(line.from.x, line.to.x) - half;
    const double top = std::min(line.from.y, line.to.y) - half;
    return {.x = left,
            .y = top,
            .width = (std::max(line.from.x, line.to.x) + half) - left,
            .height = (std::max(line.from.y, line.to.y) + half) - top};
}

[[nodiscard]] constexpr Rect itemInk(const BeamItem& beam) noexcept {
    const double half = beam.thickness / 2.0;
    const double left = std::min(beam.left.x, beam.right.x);
    const double top = std::min(beam.left.y, beam.right.y) - half;
    return {.x = left,
            .y = top,
            .width = std::max(beam.left.x, beam.right.x) - left,
            .height = (std::max(beam.left.y, beam.right.y) + half) - top};
}

[[nodiscard]] inline Rect itemInk(const TextItem& text) noexcept {
    return textInk(text);
}

[[nodiscard]] constexpr Rect itemInk(const CurveItem& curve) noexcept {
    const auto [minX, maxX] =
        std::minmax({curve.from.x, curve.control1.x, curve.control2.x, curve.to.x});
    auto [minY, maxY] = std::minmax({curve.from.y, curve.control1.y, curve.control2.y, curve.to.y});
    double pad = curve.thickness / 2.0;
    if (const auto lens = curveLens(curve)) {
        minY = std::min({minY, lens->upper1.y, lens->upper2.y, lens->lower1.y, lens->lower2.y});
        maxY = std::max({maxY, lens->upper1.y, lens->upper2.y, lens->lower1.y, lens->lower2.y});
        pad = curve.endThickness / 2.0;
    }
    return {.x = minX - pad,
            .y = minY - pad,
            .width = (maxX - minX) + (2.0 * pad),
            .height = (maxY - minY) + (2.0 * pad)};
}

[[nodiscard]] inline std::optional<Rect> itemInk(const PolygonItem& polygon) noexcept {
    if (polygon.points.empty()) {
        return std::nullopt;
    }
    const auto [minX, maxX] = std::ranges::minmax(polygon.points, {}, &Point::x);
    const auto [minY, maxY] = std::ranges::minmax(polygon.points, {}, &Point::y);
    return Rect{.x = minX.x, .y = minY.y, .width = maxX.x - minX.x, .height = maxY.y - minY.y};
}

/// Canonical vertical extent of each display-list item type. TextItem uses full
/// kTextAscent/kTextDescent so layout extents and page bands always reserve room
/// for ascenders and descenders (unlike textInk(), which trims capsOnly() text).
[[nodiscard]] inline YRange itemYRange(const GlyphItem& glyph, const EngravingFont& font) noexcept {
    const BoundingBox& box = font.metrics(glyph.glyph).box;
    return {.top = glyph.origin.y - (box.northEast.y * glyph.scale),
            .bottom = glyph.origin.y - (box.southWest.y * glyph.scale)};
}

[[nodiscard]] constexpr YRange itemYRange(const LineItem& line) noexcept {
    const double half = line.thickness / 2.0;
    return {.top = std::min(line.from.y, line.to.y) - half,
            .bottom = std::max(line.from.y, line.to.y) + half};
}

[[nodiscard]] constexpr YRange itemYRange(const BeamItem& beam) noexcept {
    const double half = beam.thickness / 2.0;
    return {.top = std::min(beam.left.y, beam.right.y) - half,
            .bottom = std::max(beam.left.y, beam.right.y) + half};
}

[[nodiscard]] constexpr YRange itemYRange(const TextItem& text) noexcept {
    return {.top = text.origin.y - (kTextAscent * text.size),
            .bottom = text.origin.y + (kTextDescent * text.size)};
}

[[nodiscard]] constexpr YRange itemYRange(const CurveItem& curve) noexcept {
    auto [minY, maxY] = std::minmax({curve.from.y, curve.control1.y, curve.control2.y, curve.to.y});
    double pad = curve.thickness / 2.0;
    if (const auto lens = curveLens(curve)) {
        minY = std::min({minY, lens->upper1.y, lens->upper2.y, lens->lower1.y, lens->lower2.y});
        maxY = std::max({maxY, lens->upper1.y, lens->upper2.y, lens->lower1.y, lens->lower2.y});
        pad = curve.endThickness / 2.0;
    }
    return {.top = minY - pad, .bottom = maxY + pad};
}

[[nodiscard]] inline std::optional<YRange> itemYRange(const PolygonItem& polygon) noexcept {
    if (polygon.points.empty()) {
        return std::nullopt;
    }
    const auto [minY, maxY] = std::ranges::minmax(polygon.points, {}, &Point::y);
    return YRange{.top = minY.y, .bottom = maxY.y};
}

/// Applies `move(Point&)` to every positioned point of an item.
template <class Move>
constexpr void transformItemPoints(GlyphItem& item, Move&& move) {
    move(item.origin);
}

template <class Move>
constexpr void transformItemPoints(LineItem& item, Move&& move) {
    move(item.from);
    move(item.to);
}

template <class Move>
constexpr void transformItemPoints(BeamItem& item, Move&& move) {
    move(item.left);
    move(item.right);
}

template <class Move>
constexpr void transformItemPoints(TextItem& item, Move&& move) {
    move(item.origin);
}

template <class Move>
constexpr void transformItemPoints(CurveItem& item, Move&& move) {
    move(item.from);
    move(item.control1);
    move(item.control2);
    move(item.to);
}

template <class Move>
inline void transformItemPoints(PolygonItem& item, Move&& move) {
    for (Point& point : item.points) {
        move(point);
    }
}

/// Moves every positioned point of `item` right by `dx` and down by `dy`.
template <class Item>
constexpr void shiftItem(Item& item, double dx, double dy) noexcept {
    transformItemPoints(item, [dx, dy](Point& point) noexcept {
        point.x += dx;
        point.y += dy;
    });
}

/// Moves every item, box, and vertical extent (`top`, `bottom`) of `list`
/// right by `dx` and down by `dy`.
void shiftDisplayList(DisplayList& list, double dx, double dy);

/// Appends copies of the items and boxes of `from` to `to`, moved right by
/// `dx` and down by `dy`, leaving `from` unchanged. Does not adjust `to.top`
/// or `to.bottom`.
void appendShiftedDisplayList(DisplayList& to, const DisplayList& from, double dx, double dy);

} // namespace ghostnote::notation
