// SPDX-License-Identifier: AGPL-3.0-or-later
// The board's cells put on the screen (ADR-0441, section 6; ADR-0413,
// section 5): where each card and each pin stands, the route of every cable,
// what lies under a point, and the vertices of all the cables in one buffer,
// each a core with a feather of coloured vertices as the effects' curves are.
// Apart from Qt Quick, so that it is tested without a window. Sizes and
// colours come in as parameters: they live in Theme.qml.
#pragma once

#include "rig_board_layout.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::app {

struct BoardPoint {
    float x = 0.0f;
    float y = 0.0f;

    friend bool operator==(const BoardPoint&, const BoardPoint&) = default;
};

struct BoardRect {
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;

    [[nodiscard]] bool contains(BoardPoint point) const noexcept {
        return point.x >= x && point.x <= x + width && point.y >= y && point.y <= y + height;
    }
};

/// The sizes of the board, in pixels. A cell is `columnPitch` wide and
/// `rowPitch` high; a card sits at its corner, `cardWidth` by `cardHeight`
/// (no more than the pitches, the gap being where the cables turn). The
/// lowest cell is `margin` from the corner. `pinRadius` is how near a point
/// must be to a pin to be on it.
struct BoardMetrics {
    float cardWidth = 0.0f;
    float cardHeight = 0.0f;
    float columnPitch = 0.0f;
    float rowPitch = 0.0f;
    float margin = 0.0f;
    float pinRadius = 0.0f;
};

/// How big the board is, margins included.
[[nodiscard]] BoardPoint boardSize(const RigBoard& board, const BoardMetrics& metrics) noexcept;
/// The rectangle of the card at `node`.
[[nodiscard]] BoardRect cardRect(const RigBoard& board, const BoardMetrics& metrics,
                                 std::size_t node) noexcept;
/// Where the cables leave output `port` of `node`, and enter its input `port`:
/// on the card's right and left edges, the ports spread evenly down it.
[[nodiscard]] BoardPoint outputPin(const RigBoard& board, const BoardMetrics& metrics,
                                   std::size_t node, std::size_t port) noexcept;
[[nodiscard]] BoardPoint inputPin(const RigBoard& board, const BoardMetrics& metrics,
                                  std::size_t node, std::size_t port) noexcept;
/// The cell that holds `point`, for the place a card dragged there would take.
[[nodiscard]] core::BoardCell cellAt(const RigBoard& board, const BoardMetrics& metrics,
                                     BoardPoint point) noexcept;

/// How many segments a bend of a cable is cut into.
inline constexpr std::size_t kCableBendSegments = 8;
/// The most points a route is cut into: the start, two bends and a run.
inline constexpr std::size_t kMaxRoutePoints = 2 * kCableBendSegments + 2;

/// The way of one cable from the pin it leaves to the pin it enters: it
/// leaves level, bends in the gap after its card to `runY` (when that is not
/// its own), runs along that row to `curveStart`, bends in the gap before the
/// card it enters, and arrives level. A cable that goes backward makes one
/// bend, swinging out by at least `handle`.
struct CableRoute {
    BoardPoint from;
    BoardPoint to;
    float runY = 0.0f;
    float curveEnd = 0.0f;   ///< where the first bend ends
    float curveStart = 0.0f; ///< where the last bend begins
    float handle = 0.0f;
    bool stereo = false;
    /// Two lines become one before `to`: the mark of a narrowed sound.
    bool summed = false;
};

/// The routes of all the cables of `board`, in their order, written into
/// `out` (cleared first, its room kept).
void routeCables(const RigBoard& board, const BoardMetrics& metrics, std::vector<CableRoute>& out);
/// The route of a cable the player is dragging, from a pin to wherever the
/// pointer is: one bend in the last `gap` pixels before `to`, swinging out by
/// `gap` / 2 when it goes backward.
[[nodiscard]] CableRoute routeBetween(BoardPoint from, BoardPoint to, float gap) noexcept;

/// The points of a route, a polyline, written into `out`; returns how many.
/// At most kMaxRoutePoints.
std::size_t routePoints(const CableRoute& route,
                        std::span<BoardPoint, kMaxRoutePoints> out) noexcept;

/// The mark of a cable that sums two sides into one: where its two lines
/// begin to become one, `taper` pixels before `route.to`. Nothing for a cable
/// that is not summed.
[[nodiscard]] std::optional<BoardPoint> cableMark(const CableRoute& route, float taper) noexcept;

/// What is at a point of the board.
enum class BoardHitKind : std::uint8_t { Nothing, Block, OutputPin, InputPin, Cable };

struct BoardHit {
    BoardHitKind kind = BoardHitKind::Nothing;
    /// The card (a block, or an end) for Block, OutputPin and InputPin.
    std::size_t node = 0;
    /// The pin's number for OutputPin and InputPin.
    std::uint8_t port = 0;
    /// The cable's place in RigBoard::cables for Cable.
    std::size_t cable = 0;
    /// How far the point is from the pin or the cable.
    float distance = 0.0f;
    /// The pin, or the nearest point of the cable.
    BoardPoint at;
};

/// What lies under `point`: a pin within `metrics.pinRadius`, else a card,
/// else the cable nearest to it within `reach`, else nothing. `routes` are
/// those routeCables() gave for `board`.
[[nodiscard]] BoardHit boardHit(const RigBoard& board, const BoardMetrics& metrics,
                                std::span<const CableRoute> routes, BoardPoint point, float reach);

/// The cable nearest to `point` within `reach`, or none: its place in
/// `routes`, the nearest point of it and how far.
struct NearestCable {
    std::size_t cable = 0;
    BoardPoint at;
    float distance = 0.0f;
};
[[nodiscard]] std::optional<NearestCable> nearestCable(std::span<const CableRoute> routes,
                                                       BoardPoint point, float reach) noexcept;

/// Where a block dragged in would go (ADR-0441, section 6): always into a
/// cable. Over a cable, into it; over a card, after the card, into the cable
/// that leaves its first output (the cable into the output, over the output).
struct DropPlace {
    /// The cable it goes into, its place in RigBoard::cables: the new block
    /// stands in front of the block `cables[cable].to`.
    std::size_t cable = 0;
    /// The place in the rig's list the new block takes: that of the block the
    /// cable goes into; the end of the list for the cable into the output,
    /// which the rig does not hold (BoardCable::cable).
    std::size_t position = 0;
    /// The point of the cable to light, and the cell it is in.
    BoardPoint at;
    core::BoardCell cell;
    /// Whether it was dropped on a card and not on a cable.
    bool onCard = false;
};
[[nodiscard]] std::optional<DropPlace> dropPlace(const RigBoard& board, const BoardMetrics& metrics,
                                                 std::span<const CableRoute> routes,
                                                 BoardPoint point, float reach);

/// A colour, not premultiplied.
struct BoardColour {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 255;
};

/// A vertex of the cables' buffer: laid out as QSGGeometry::ColoredPoint2D, with
/// its colour premultiplied as the vertex colour material takes it.
struct BoardVertex {
    float x = 0.0f;
    float y = 0.0f;
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 0;
};
static_assert(sizeof(BoardVertex) == 12);

/// How the cables are drawn, in pixels and colours of the theme.
struct CableLook {
    BoardColour mono;
    BoardColour stereo;
    /// The cable a block would be dropped into.
    BoardColour lit;
    float thickness = 0.0f; ///< of one line's core
    float feather = 0.0f;   ///< the fade beyond the core, each side
    float stereoGap = 0.0f; ///< between a stereo cable's two lines
    float taper = 0.0f;     ///< the length over which two lines become one
};

/// Writes the vertices of all the cables as one triangle strip into `out`,
/// which is cleared first and keeps its room: a cable is one line of three
/// strips (a feather, the core, a feather) joined by degenerate triangles, two
/// lines for a stereo one, all the cables joined the same way. Allocates only
/// when `out` has to grow, so a buffer written once for a board redrawn as a
/// cable is dragged allocates nothing. Cable `lit`, if given, takes the lit
/// colour. Returns how many vertices.
std::size_t writeCableVertices(std::vector<BoardVertex>& out, std::span<const CableRoute> routes,
                               const CableLook& look, std::optional<std::size_t> lit = {});

/// Appends to `out`, joined to what is there by degenerate triangles, the mark
/// of every cable that sums two sides into one: a short bar across where its
/// two lines begin to become one (cableMark()), `look.stereo`'s colour, or
/// `look.lit`'s for cable `lit`. Allocates only when `out` has to grow, as
/// writeCableVertices() does; returns how many vertices `out` holds then.
std::size_t appendCableMarks(std::vector<BoardVertex>& out, std::span<const CableRoute> routes,
                             const CableLook& look, std::optional<std::size_t> lit = {});

/// The most vertices writeCableVertices() and appendCableMarks() write for
/// `routes`: to reserve.
[[nodiscard]] std::size_t cableVertexBound(std::span<const CableRoute> routes) noexcept;

} // namespace ghostnote::app
