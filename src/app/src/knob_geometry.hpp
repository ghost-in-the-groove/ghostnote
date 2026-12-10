// SPDX-License-Identifier: AGPL-3.0-or-later
// The arcs of a knob (ADR-0413) as scene-graph geometry: an antialiased
// strip, a core and a pixel of feather on each side (ADR-0413, section 5).
// Apart from Qt Quick so that it is tested without a window.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace ghostnote::app {

/// A vertex of a knob's arc: where it is, and how much of its colour it
/// takes (0 on the feather's outer edge, 1 in the core).
struct ArcVertex {
    float x = 0.0f;
    float y = 0.0f;
    float alpha = 0.0f;
};

/// Triangles of arcs: their vertices and, three by three, the triangles.
struct ArcMesh {
    std::vector<ArcVertex> vertices;
    std::vector<std::uint16_t> indices;
};

/// The way a knob turns: a sweep of 270 degrees, from the lower left (its
/// least value) clockwise over the top to the lower right (its most).
struct KnobSweep {
    static constexpr double kStartDegrees = 135.0; ///< clockwise from 3 o'clock
    static constexpr double kDegrees = 270.0;
    /// One step of the strip every this many degrees, at most.
    static constexpr double kStepDegrees = 6.0;
    /// The feather each side of the core, in pixels.
    static constexpr float kFeather = 1.0f;

    /// Appends to `mesh` the arc from `from` to `to` (shares of the sweep, 0
    /// to 1, in either order) of a knob `size` pixels across (the arc's
    /// middle `thickness` / 2 in from its edge), its core `thickness` pixels
    /// wide. Nothing for an arc of no length or a size or thickness under
    /// one pixel.
    static void appendArc(ArcMesh& mesh, double size, double thickness, double from, double to);
};

} // namespace ghostnote::app
