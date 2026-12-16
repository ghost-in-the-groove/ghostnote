// SPDX-License-Identifier: AGPL-3.0-or-later
// A curve as an antialiased triangle strip (ADR-0413, section 5), shared by
// the displays that draw one: the equaliser's response, the compressor's
// transfer curve and its level history. Apart from Qt Quick so that it is
// tested without a window.
#pragma once

#include "knob_geometry.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <vector>

namespace ghostnote::app {

/// A point of a curve on a display, in pixels.
struct StripPoint {
    double x = 0.0;
    double y = 0.0;
};

/// The feather each side of a strip's core, in pixels.
inline constexpr double kStripFeather = 1.0;

/// The vertices of a strip of `points` points: three strips joined by
/// degenerate triangles.
[[nodiscard]] constexpr std::size_t stripVertices(std::size_t points) noexcept {
    return points == 0 ? 0 : (6 * points) + 4;
}

/// Appends to `out` the curve of `points` points, point `i` being `at(i)`, as
/// one triangle strip: a core `thickness` pixels wide and a pixel of feather
/// each side (alpha 0 on its outer edge), always stripVertices(points)
/// vertices. Returns how many it added.
template <typename At>
std::size_t appendStrip(std::vector<ArcVertex>& out, std::size_t points, At&& at,
                        double thickness) {
    if (points == 0) {
        return 0;
    }
    const std::size_t start = out.size();
    const double half = std::max(thickness, 0.5) / 2.0;
    const auto put = [&out](double x, double y, float alpha) {
        out.push_back({.x = static_cast<float>(x), .y = static_cast<float>(y), .alpha = alpha});
    };
    // Each point's normal: across the chord between its neighbours (its one
    // segment's at the ends).
    const auto normalAt = [&](std::size_t i) {
        const StripPoint before = at(i == 0 ? 0 : i - 1);
        const StripPoint after = at(i + 1 < points ? i + 1 : i);
        const double dx = after.x - before.x;
        const double dy = after.y - before.y;
        const double length = std::hypot(dx, dy);
        return length > 0.0 ? StripPoint{.x = -dy / length, .y = dx / length}
                            : StripPoint{.x = 0.0, .y = 1.0};
    };
    // The upper feather, the core, the lower feather, each pair of vertices a
    // point; the next strip joined by repeating the last vertex of one and the
    // first of the next.
    const std::array<std::array<double, 2>, 3> offsets{
        {{half + kStripFeather, half}, {half, -half}, {-half, -half - kStripFeather}}};
    const std::array<std::array<float, 2>, 3> alphas{{{0.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 0.0f}}};
    for (std::size_t strip = 0; strip < 3; ++strip) {
        for (std::size_t i = 0; i < points; ++i) {
            const StripPoint p = at(i);
            const StripPoint normal = normalAt(i);
            for (std::size_t side = 0; side < 2; ++side) {
                const double d = offsets[strip][side];
                if (strip > 0 && i == 0 && side == 0) {
                    put(p.x + (normal.x * d), p.y + (normal.y * d), alphas[strip][side]);
                }
                put(p.x + (normal.x * d), p.y + (normal.y * d), alphas[strip][side]);
            }
        }
        if (strip < 2) {
            out.push_back(out.back());
        }
    }
    return out.size() - start;
}

} // namespace ghostnote::app
