// SPDX-License-Identifier: AGPL-3.0-or-later
#include "rig_board_geometry.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace ghostnote::app {

namespace {

constexpr float kLevel = 1e-3f;

float lengthOf(BoardPoint a, BoardPoint b) noexcept {
    return std::hypot(b.x - a.x, b.y - a.y);
}

// A pin: output or input number `port` of `count`, spread evenly down the
// card, one in the middle.
float pinY(const BoardRect& card, std::size_t port, std::size_t count) noexcept {
    return card.y + (card.height * static_cast<float>(port + 1) / static_cast<float>(count + 1));
}

// The points of a bend from `from` to `to` that leaves and arrives level,
// appended to `out` after `n`: kCableBendSegments of them, the last `to`.
std::size_t bend(std::span<BoardPoint, kMaxRoutePoints> out, std::size_t n, BoardPoint from,
                 BoardPoint to, float handle) noexcept {
    const float reach = std::max(0.5f * (to.x - from.x), handle);
    const BoardPoint c1{.x = from.x + reach, .y = from.y};
    const BoardPoint c2{.x = to.x - reach, .y = to.y};
    for (std::size_t i = 1; i < kCableBendSegments; ++i) {
        const float t = static_cast<float>(i) / static_cast<float>(kCableBendSegments);
        const float u = 1.0f - t;
        const float a = u * u * u;
        const float b = 3.0f * u * u * t;
        const float c = 3.0f * u * t * t;
        const float d = t * t * t;
        out[n++] = {.x = (a * from.x) + (b * c1.x) + (c * c2.x) + (d * to.x),
                    .y = (a * from.y) + (b * c1.y) + (c * c2.y) + (d * to.y)};
    }
    out[n++] = to;
    return n;
}

// Moves to `to` from `at`: straight when level and forward, else by a bend.
std::size_t moveTo(std::span<BoardPoint, kMaxRoutePoints> out, std::size_t n, BoardPoint to,
                   float handle) noexcept {
    const BoardPoint at = out[n - 1];
    if (std::abs(to.y - at.y) < kLevel && to.x >= at.x) {
        out[n++] = to;
        return n;
    }
    return bend(out, n, at, to, handle);
}

} // namespace

BoardPoint boardSize(const RigBoard& board, const BoardMetrics& metrics) noexcept {
    return {.x = (2.0f * metrics.margin) +
                 (static_cast<float>(board.high.x - board.low.x) * metrics.columnPitch) +
                 metrics.cardWidth,
            .y = (2.0f * metrics.margin) +
                 (static_cast<float>(board.high.y - board.low.y) * metrics.rowPitch) +
                 metrics.cardHeight};
}

BoardRect cardRect(const RigBoard& board, const BoardMetrics& metrics, std::size_t node) noexcept {
    const core::BoardCell cell = board.nodes[node].cell;
    return {.x = metrics.margin + (static_cast<float>(cell.x - board.low.x) * metrics.columnPitch),
            .y = metrics.margin + (static_cast<float>(cell.y - board.low.y) * metrics.rowPitch),
            .width = metrics.cardWidth,
            .height = metrics.cardHeight};
}

BoardPoint outputPin(const RigBoard& board, const BoardMetrics& metrics, std::size_t node,
                     std::size_t port) noexcept {
    const BoardRect card = cardRect(board, metrics, node);
    return {.x = card.x + card.width, .y = pinY(card, port, board.nodes[node].outputs)};
}

BoardPoint inputPin(const RigBoard& board, const BoardMetrics& metrics, std::size_t node,
                    std::size_t port) noexcept {
    const BoardRect card = cardRect(board, metrics, node);
    return {.x = card.x, .y = pinY(card, port, board.nodes[node].inputs)};
}

core::BoardCell cellAt(const RigBoard& board, const BoardMetrics& metrics,
                       BoardPoint point) noexcept {
    const auto cellOf = [](float at, float margin, float pitch, std::int32_t low) {
        if (pitch <= 0.0f) {
            return low;
        }
        const float cell = std::floor((at - margin) / pitch);
        const float most = static_cast<float>(core::kMaxBoardCell) * 2.0f;
        return low + static_cast<std::int32_t>(std::clamp(cell, -most, most));
    };
    return {.x = cellOf(point.x, metrics.margin, metrics.columnPitch, board.low.x),
            .y = cellOf(point.y, metrics.margin, metrics.rowPitch, board.low.y)};
}

CableRoute routeBetween(BoardPoint from, BoardPoint to, float gap) noexcept {
    CableRoute route;
    route.from = from;
    route.to = to;
    route.runY = from.y;
    route.curveEnd = from.x;
    route.curveStart = std::max(from.x, to.x - gap);
    route.handle = 0.5f * gap;
    return route;
}

void routeCables(const RigBoard& board, const BoardMetrics& metrics, std::vector<CableRoute>& out) {
    out.clear();
    out.reserve(board.cables.size());
    const float gap = std::max(metrics.columnPitch - metrics.cardWidth, 0.0f);
    for (const BoardCable& cable : board.cables) {
        const BoardPoint from = outputPin(board, metrics, cable.from, cable.fromPort);
        const BoardPoint to = inputPin(board, metrics, cable.to, cable.toPort);
        CableRoute route = routeBetween(from, to, gap);
        route.stereo = cable.stereo;
        route.summed = cable.summed;
        const core::BoardCell source = board.nodes[cable.from].cell;
        const core::BoardCell target = board.nodes[cable.to].cell;
        if (target.x - source.x >= 2) {
            // Along its row between the columns, after a bend in the first gap
            // when the row is not its source's.
            if (cable.runRow != source.y) {
                route.runY = cardRect(board, metrics, cable.to).y +
                             (static_cast<float>(cable.runRow - target.y) * metrics.rowPitch) +
                             (0.5f * metrics.cardHeight);
                route.curveEnd = from.x + gap;
            }
        }
        out.push_back(route);
    }
}

std::size_t routePoints(const CableRoute& route,
                        std::span<BoardPoint, kMaxRoutePoints> out) noexcept {
    std::size_t n = 0;
    out[n++] = route.from;
    if (route.curveEnd > route.from.x) {
        n = moveTo(out, n, {.x = route.curveEnd, .y = route.runY}, route.handle);
    }
    const BoardPoint at = out[n - 1];
    const bool level = std::abs(route.to.y - route.runY) < kLevel;
    if (route.curveStart > at.x && !(level && route.to.x >= route.curveStart)) {
        n = moveTo(out, n, {.x = route.curveStart, .y = route.runY}, route.handle);
    }
    return moveTo(out, n, route.to, route.handle);
}

std::optional<BoardPoint> cableMark(const CableRoute& route, float taper) noexcept {
    if (!route.summed || !route.stereo) {
        return std::nullopt;
    }
    std::array<BoardPoint, kMaxRoutePoints> points;
    const std::size_t n = routePoints(route, points);
    const BoardPoint last = points[n - 1];
    const BoardPoint before = points[n - 2];
    const float length = lengthOf(before, last);
    if (length < kLevel) {
        return last;
    }
    const float back = std::min(taper, 0.5f * length) / length;
    return BoardPoint{.x = last.x - ((last.x - before.x) * back),
                      .y = last.y - ((last.y - before.y) * back)};
}

std::optional<NearestCable> nearestCable(std::span<const CableRoute> routes, BoardPoint point,
                                         float reach) noexcept {
    std::optional<NearestCable> best;
    float bestDistance = reach;
    std::array<BoardPoint, kMaxRoutePoints> points;
    for (std::size_t c = 0; c < routes.size(); ++c) {
        const std::size_t n = routePoints(routes[c], points);
        for (std::size_t i = 0; i + 1 < n; ++i) {
            const BoardPoint a = points[i];
            const BoardPoint b = points[i + 1];
            const float dx = b.x - a.x;
            const float dy = b.y - a.y;
            const float squared = (dx * dx) + (dy * dy);
            const float t =
                squared > 0.0f
                    ? std::clamp((((point.x - a.x) * dx) + ((point.y - a.y) * dy)) / squared, 0.0f,
                                 1.0f)
                    : 0.0f;
            const BoardPoint at{.x = a.x + (t * dx), .y = a.y + (t * dy)};
            const float away = lengthOf(at, point);
            if (away <= reach && (!best || away < bestDistance)) {
                best = NearestCable{.cable = c, .at = at, .distance = away};
                bestDistance = away;
            }
        }
    }
    return best;
}

BoardHit boardHit(const RigBoard& board, const BoardMetrics& metrics,
                  std::span<const CableRoute> routes, BoardPoint point, float reach) {
    BoardHit hit;
    float nearest = metrics.pinRadius;
    for (std::size_t node = 0; node < board.nodes.size(); ++node) {
        for (std::size_t port = 0; port < board.nodes[node].outputs; ++port) {
            const BoardPoint pin = outputPin(board, metrics, node, port);
            const float away = lengthOf(pin, point);
            if (away <= nearest) {
                nearest = away;
                hit = {.kind = BoardHitKind::OutputPin,
                       .node = node,
                       .port = static_cast<std::uint8_t>(port),
                       .cable = 0,
                       .distance = away,
                       .at = pin};
            }
        }
        for (std::size_t port = 0; port < board.nodes[node].inputs; ++port) {
            const BoardPoint pin = inputPin(board, metrics, node, port);
            const float away = lengthOf(pin, point);
            if (away <= nearest) {
                nearest = away;
                hit = {.kind = BoardHitKind::InputPin,
                       .node = node,
                       .port = static_cast<std::uint8_t>(port),
                       .cable = 0,
                       .distance = away,
                       .at = pin};
            }
        }
    }
    if (hit.kind != BoardHitKind::Nothing) {
        return hit;
    }
    for (std::size_t node = 0; node < board.nodes.size(); ++node) {
        if (cardRect(board, metrics, node).contains(point)) {
            hit.kind = BoardHitKind::Block;
            hit.node = node;
            hit.at = point;
            return hit;
        }
    }
    if (const std::optional<NearestCable> cable = nearestCable(routes, point, reach)) {
        hit.kind = BoardHitKind::Cable;
        hit.cable = cable->cable;
        hit.distance = cable->distance;
        hit.at = cable->at;
    }
    return hit;
}

std::optional<DropPlace> dropPlace(const RigBoard& board, const BoardMetrics& metrics,
                                   std::span<const CableRoute> routes, BoardPoint point,
                                   float reach) {
    const BoardHit hit = boardHit(board, metrics, routes, point, reach);
    DropPlace place;
    switch (hit.kind) {
    case BoardHitKind::Nothing:
        return std::nullopt;
    case BoardHitKind::Cable:
        place.cable = hit.cable;
        place.at = hit.at;
        place.cell = cellAt(board, metrics, hit.at);
        break;
    case BoardHitKind::Block:
    case BoardHitKind::OutputPin:
    case BoardHitKind::InputPin: {
        const std::optional<std::size_t> cable = hit.node == board.output()
                                                     ? std::optional(board.cables.size() - 1)
                                                     : board.firstCableFrom(hit.node);
        if (!cable) {
            return std::nullopt;
        }
        place.cable = *cable;
        place.onCard = true;
        place.at = hit.node == board.output()
                       ? inputPin(board, metrics, hit.node, 0)
                       : outputPin(board, metrics, hit.node, board.cables[*cable].fromPort);
        place.cell = board.nodes[hit.node].cell;
        if (hit.node != board.output()) {
            ++place.cell.x;
        }
        break;
    }
    }
    const std::size_t into = board.cables[place.cable].to;
    place.position = into == board.output() ? board.blocks() : into - 1;
    return place;
}

namespace {

// Writes vertices into a buffer, the strips joined by degenerate triangles.
struct Writer {
    std::vector<BoardVertex>& out;

    void strip(std::size_t n, const std::array<BoardPoint, kMaxRoutePoints + 1>& centre,
               const std::array<BoardPoint, kMaxRoutePoints + 1>& normal, float o0, float a0,
               float o1, float a1, const BoardColour& colour) {
        const auto vertex = [&](std::size_t i, float offset, float alpha) {
            const float k = alpha * static_cast<float>(colour.a) / 255.0f;
            const auto channel = [k](std::uint8_t value) {
                return static_cast<std::uint8_t>(
                    std::clamp((static_cast<float>(value) * k) + 0.5f, 0.0f, 255.0f));
            };
            return BoardVertex{
                .x = centre[i].x + (normal[i].x * offset),
                .y = centre[i].y + (normal[i].y * offset),
                .r = channel(colour.r),
                .g = channel(colour.g),
                .b = channel(colour.b),
                .a = static_cast<std::uint8_t>(std::clamp((k * 255.0f) + 0.5f, 0.0f, 255.0f))};
        };
        for (std::size_t i = 0; i < n; ++i) {
            const BoardVertex first = vertex(i, o0, a0);
            if (i == 0 && !out.empty()) {
                const BoardVertex last = out.back();
                out.push_back(last);
                out.push_back(first);
            }
            out.push_back(first);
            out.push_back(vertex(i, o1, a1));
        }
    }
};

} // namespace

std::size_t cableVertexBound(std::span<const CableRoute> routes) noexcept {
    std::size_t bound = 0;
    for (const CableRoute& route : routes) {
        const std::size_t lines = route.stereo ? 2 : 1;
        bound += lines * ((6 * (kMaxRoutePoints + 1)) + 4 + 2) + 6; // and the mark
    }
    return bound;
}

std::size_t writeCableVertices(std::vector<BoardVertex>& out, std::span<const CableRoute> routes,
                               const CableLook& look, std::optional<std::size_t> lit) {
    out.clear();
    Writer writer{out};
    std::array<BoardPoint, kMaxRoutePoints> base;
    std::array<BoardPoint, kMaxRoutePoints + 1> points;
    std::array<BoardPoint, kMaxRoutePoints + 1> normal;
    std::array<BoardPoint, kMaxRoutePoints + 1> centre;
    const float half = 0.5f * look.thickness;
    const float edge = half + look.feather;
    for (std::size_t c = 0; c < routes.size(); ++c) {
        const CableRoute& route = routes[c];
        std::size_t n = routePoints(route, base);
        std::ranges::copy(std::span<const BoardPoint>(base).first(n), points.begin());
        const bool narrowing = route.stereo && route.summed && n >= 2;
        if (narrowing) {
            // The lines meet over the last `taper` pixels: one more point.
            const std::optional<BoardPoint> knee = cableMark(route, look.taper);
            points[n] = points[n - 1];
            points[n - 1] = *knee;
            ++n;
        }
        for (std::size_t i = 0; i < n; ++i) {
            const BoardPoint before = points[i == 0 ? 0 : i - 1];
            const BoardPoint after = points[std::min(i + 1, n - 1)];
            const float dx = after.x - before.x;
            const float dy = after.y - before.y;
            const float length = std::hypot(dx, dy);
            normal[i] = length < kLevel ? BoardPoint{.x = 0.0f, .y = 1.0f}
                                        : BoardPoint{.x = -dy / length, .y = dx / length};
        }
        const BoardColour& colour = lit == c ? look.lit : (route.stereo ? look.stereo : look.mono);
        const std::size_t lines = route.stereo ? 2 : 1;
        for (std::size_t line = 0; line < lines; ++line) {
            const float side = route.stereo ? (line == 0 ? -0.5f : 0.5f) * look.stereoGap : 0.0f;
            for (std::size_t i = 0; i < n; ++i) {
                const float apart = narrowing && i + 1 == n ? 0.0f : side;
                centre[i] = {.x = points[i].x + (normal[i].x * apart),
                             .y = points[i].y + (normal[i].y * apart)};
            }
            writer.strip(n, centre, normal, -edge, 0.0f, -half, 1.0f, colour);
            writer.strip(n, centre, normal, -half, 1.0f, half, 1.0f, colour);
            writer.strip(n, centre, normal, half, 1.0f, edge, 0.0f, colour);
        }
    }
    return out.size();
}

std::size_t appendCableMarks(std::vector<BoardVertex>& out, std::span<const CableRoute> routes,
                             const CableLook& look, std::optional<std::size_t> lit) {
    // The bar is as thick as a line's core and reaches a little past the two
    // lines.
    const float across = look.stereoGap + look.thickness + (2.0f * look.feather);
    const float half = 0.5f * look.thickness;
    for (std::size_t c = 0; c < routes.size(); ++c) {
        const CableRoute& route = routes[c];
        const std::optional<BoardPoint> mark = cableMark(route, look.taper);
        if (!mark) {
            continue;
        }
        const BoardColour& colour = lit == c ? look.lit : look.stereo;
        const auto channel = [&](std::uint8_t value) {
            return static_cast<std::uint8_t>(std::clamp(
                (static_cast<float>(value) * static_cast<float>(colour.a) / 255.0f) + 0.5f, 0.0f,
                255.0f));
        };
        const auto corner = [&](float dx, float dy) {
            return BoardVertex{.x = mark->x + dx,
                               .y = mark->y + dy,
                               .r = channel(colour.r),
                               .g = channel(colour.g),
                               .b = channel(colour.b),
                               .a = colour.a};
        };
        const BoardVertex first = corner(-half, -0.5f * across);
        if (!out.empty()) {
            const BoardVertex last = out.back();
            out.push_back(last);
            out.push_back(first);
        }
        out.push_back(first);
        out.push_back(corner(half, -0.5f * across));
        out.push_back(corner(-half, 0.5f * across));
        out.push_back(corner(half, 0.5f * across));
    }
    return out.size();
}

} // namespace ghostnote::app
