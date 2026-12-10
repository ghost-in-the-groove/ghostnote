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

void KnobSweep::appendArc(ArcMesh& mesh, double size, double thickness, double from, double to) {
    const double first = std::clamp(std::min(from, to), 0.0, 1.0);
    const double last = std::clamp(std::max(from, to), 0.0, 1.0);
    if (!(last > first) || !(size >= 1.0) || !(thickness >= 1.0)) {
        return;
    }
    const auto steps = static_cast<std::size_t>(
        std::max(1.0, std::ceil((last - first) * kDegrees / kStepDegrees)));
    const double centre = size / 2.0;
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
            mesh.vertices.push_back({.x = static_cast<float>(centre) + (radii.at(r) * cosine),
                                     .y = static_cast<float>(centre) + (radii.at(r) * sine),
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

} // namespace ghostnote::app
