// SPDX-License-Identifier: AGPL-3.0-or-later
// The arcs of a knob as scene-graph geometry (ADR-0413).
#include "knob_geometry.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>

namespace ghostnote::app {

void KnobSweep::appendArc(ArcMesh& mesh, double size, double thickness, double from, double to,
                          double offset) {
    const double first = std::clamp(std::min(from, to), 0.0, 1.0);
    const double last = std::clamp(std::max(from, to), 0.0, 1.0);
    if (!(last > first) || !(size >= 1.0) || !(thickness >= 1.0)) {
        return;
    }
    const auto steps = static_cast<std::size_t>(
        std::max(1.0, std::ceil((last - first) * kDegrees / kStepDegrees)));
    const double centre = size / 2.0;
    const auto at = static_cast<float>(centre + offset);
    // The outer feather inside the knob's square.
    const double middle = centre - (thickness / 2.0) - static_cast<double>(kFeather);
    const auto half = static_cast<float>(thickness / 2.0);
    // Four rings from the outside in: the outer feather, the core's two
    // edges, the inner feather.
    const std::array<float, 4> radii{static_cast<float>(middle) + half + kFeather,
                                     static_cast<float>(middle) + half,
                                     static_cast<float>(middle) - half,
                                     std::max(0.0f, static_cast<float>(middle) - half - kFeather)};
    constexpr std::array<float, 4> kAlpha{0.0f, 1.0f, 1.0f, 0.0f};
    const auto base = static_cast<std::uint16_t>(mesh.vertices.size());
    mesh.vertices.reserve(mesh.vertices.size() + ((steps + 1) * radii.size()));
    for (std::size_t i = 0; i <= steps; ++i) {
        const double share =
            first + ((last - first) * static_cast<double>(i) / static_cast<double>(steps));
        const double angle = (kStartDegrees + (share * kDegrees)) * std::numbers::pi / 180.0;
        const auto cosine = static_cast<float>(std::cos(angle));
        const auto sine = static_cast<float>(std::sin(angle));
        for (std::size_t r = 0; r < radii.size(); ++r) {
            mesh.vertices.push_back({.x = at + (radii.at(r) * cosine),
                                     .y = at + (radii.at(r) * sine),
                                     .alpha = kAlpha.at(r)});
        }
    }
    mesh.indices.reserve(mesh.indices.size() + (steps * 18));
    for (std::size_t i = 0; i < steps; ++i) {
        for (std::size_t band = 0; band + 1 < radii.size(); ++band) {
            const auto a = static_cast<std::uint16_t>(base + (i * 4) + band);
            const auto b = static_cast<std::uint16_t>(a + 1);
            const auto c = static_cast<std::uint16_t>(a + 4);
            const auto d = static_cast<std::uint16_t>(c + 1);
            mesh.indices.insert(mesh.indices.end(), {a, b, c, b, d, c});
        }
    }
}

void KnobSweep::appendRing(ArcMesh& mesh, float x, float y, float outer, float inner) {
    constexpr float kHalf = 0.5f;
    if (!(outer >= kHalf) || !(outer > inner)) {
        return;
    }
    // A segment every three pixels of the edge, at least twelve.
    const auto segments = static_cast<std::size_t>(std::clamp(
        std::ceil(2.0 * std::numbers::pi * static_cast<double>(outer) / 3.0), 12.0, 120.0));
    const bool disc = inner <= 0.0f;
    // A ring under a pixel wide keeps its middle and loses its opacity.
    const float width = outer - std::max(inner, 0.0f);
    const float core = disc ? 1.0f : std::min(1.0f, width);
    const float middle = disc ? 0.0f : (outer + inner) / 2.0f;
    const float outerCore = disc ? outer - kHalf : std::max(middle, outer - kHalf);
    const float innerCore = std::min(middle, inner + kHalf);
    // From the outside in: the outer feather, the core's edges, the inner
    // feather; a disc's middle is one point.
    const std::array<float, 4> radii{outer + kHalf, outerCore, innerCore,
                                     std::max(0.0f, inner - kHalf)};
    const std::array<float, 4> alpha{0.0f, core, core, 0.0f};
    const std::size_t rings = disc ? 2 : 4;
    const auto base = static_cast<std::uint16_t>(mesh.vertices.size());
    mesh.vertices.reserve(mesh.vertices.size() + (segments * rings) + (disc ? 1 : 0));
    for (std::size_t i = 0; i < segments; ++i) {
        const double angle =
            2.0 * std::numbers::pi * static_cast<double>(i) / static_cast<double>(segments);
        const auto cosine = static_cast<float>(std::cos(angle));
        const auto sine = static_cast<float>(std::sin(angle));
        for (std::size_t r = 0; r < rings; ++r) {
            mesh.vertices.push_back({.x = x + (radii.at(r) * cosine),
                                     .y = y + (radii.at(r) * sine),
                                     .alpha = alpha.at(r)});
        }
    }
    const auto at = [base, rings](std::size_t segment, std::size_t ring) {
        return static_cast<std::uint16_t>(base + (segment * rings) + ring);
    };
    mesh.indices.reserve(mesh.indices.size() + (segments * ((rings - 1) * 6 + (disc ? 3 : 0))));
    for (std::size_t i = 0; i < segments; ++i) {
        const std::size_t next = (i + 1) % segments;
        for (std::size_t band = 0; band + 1 < rings; ++band) {
            const std::uint16_t a = at(i, band);
            const std::uint16_t b = at(i, band + 1);
            const std::uint16_t c = at(next, band);
            const std::uint16_t d = at(next, band + 1);
            mesh.indices.insert(mesh.indices.end(), {a, b, c, b, d, c});
        }
    }
    if (disc) {
        const auto centre = static_cast<std::uint16_t>(mesh.vertices.size());
        mesh.vertices.push_back({.x = x, .y = y, .alpha = 1.0f});
        for (std::size_t i = 0; i < segments; ++i) {
            mesh.indices.insert(mesh.indices.end(), {at(i, 1), at((i + 1) % segments, 1), centre});
        }
    }
}

} // namespace ghostnote::app
