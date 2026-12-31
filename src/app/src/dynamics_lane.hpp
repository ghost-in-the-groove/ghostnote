// SPDX-License-Identifier: AGPL-3.0-or-later
// Pure C++ velocity-to-dynamic math, geometry, and hit-testing for the lower
// panel's dynamics lane, apart from Qt Quick so they are tested without a
// window.
#pragma once

#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/song.hpp>

#include "lower_panel.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace ghostnote::audio {
class Sequence;
} // namespace ghostnote::audio

namespace ghostnote::app {

/// Height in pixels of the top notation strip for dynamic marks and hairpin
/// wedges above the velocity stalks.
inline constexpr double kDynamicsMarkBand = 18.0;

/// One played note rendered as a velocity stalk in the dynamics lane.
struct VelocityStalk {
    float x = 0.0f;
    int velocity = 80;
    std::uint32_t track = 0;
    std::uint32_t staff = 0;
    std::uint32_t voice = 0;
    std::uint32_t measure = 0;
    std::uint32_t beat = 0;
    std::uint32_t noteIndex = 0;
    std::uint32_t grace = 0;
    std::int8_t string = 0;
    core::Dynamic dynamic = core::Dynamic::MF;
    core::Accent accent = core::Accent::None;
    core::NoteVelocity velocityOverride{};
    bool ghostNote = false;
    bool atCaret = false;
    bool selected = false;
    std::int8_t hatPedal = -1; ///< under a hi-hat (core::hatPedalOf()); -1 for any other note
    bool hatSaid = false;      ///< and the note says it
    std::int8_t hatTo = -1;    ///< where it goes while the hat rings (ADR-0511); -1 when it stays
    float end = 0.0f;          ///< x of the end of the note

    [[nodiscard]] bool hasCustomVelocity() const noexcept { return velocityOverride.isCustom(); }

    [[nodiscard]] core::RollNoteRef ref() const noexcept {
        return {.track = track,
                .staff = staff,
                .measure = measure,
                .voice = voice,
                .beat = beat,
                .note = noteIndex};
    }

    friend bool operator==(const VelocityStalk&, const VelocityStalk&) = default;
};

/// A written dynamic transition mark shown in the dynamics lane's top strip.
struct DynamicMark {
    float x = 0.0f;
    core::Dynamic dynamic = core::Dynamic::MF;
    std::uint32_t staff = 0;
    std::uint32_t voice = 0;
    std::uint32_t measure = 0;
    std::uint32_t beat = 0;
    friend bool operator==(const DynamicMark&, const DynamicMark&) = default;
};

/// A contiguous crescendo or diminuendo hairpin wedge in the top strip.
struct HairpinWedge {
    float x0 = 0.0f;
    float x1 = 0.0f;
    core::Hairpin kind = core::Hairpin::None;
    std::uint32_t staff = 0;
    std::uint32_t voice = 0;
    std::uint32_t firstMeasure = 0;
    std::uint32_t firstBeat = 0;
    std::uint32_t lastMeasure = 0;
    std::uint32_t lastBeat = 0;
    friend bool operator==(const HairpinWedge&, const HairpinWedge&) = default;
};

/// Visible velocity stalks, dynamic marks, and hairpin wedges for one lane.
struct DynamicsLaneGeometry {
    std::vector<VelocityStalk> stalks{};
    std::vector<DynamicMark> marks{};
    std::vector<HairpinWedge> hairpins{};
    friend bool operator==(const DynamicsLaneGeometry&, const DynamicsLaneGeometry&) = default;
};

/// Live velocity-line drag endpoints across `(x0, v0) -> (x1, v1)`.
struct VelocityLineDraft {
    double x0 = 0.0;
    int v0 = 80;
    double x1 = 0.0;
    int v1 = 80;
    friend bool operator==(const VelocityLineDraft&, const VelocityLineDraft&) = default;
};

/// Scales `current` velocity by `factor`, rounded and clamped to MIDI `1..127`.
[[nodiscard]] int scaledVelocity(int current, double factor) noexcept;

/// Offsets `current` velocity by `delta`, clamped to MIDI `1..127`.
[[nodiscard]] int offsetVelocity(int current, int delta) noexcept;

/// Linearly interpolates MIDI velocity at `x` along `(x0, v0) -> (x1, v1)`,
/// clamped to `1..127` (returns clamped `v1` when `std::abs(x1 - x0) < 1e-6`).
[[nodiscard]] int lineVelocityAt(double x, double x0, int v0, double x1, int v1) noexcept;

/// Whether `stalk` is affected by `draft` (regular note inside the horizontal
/// span `[min(x0, x1), max(x0, x1)]` matching `selectedOnly` when active).
[[nodiscard]] bool lineAffectsStalk(const VelocityStalk& stalk, const VelocityLineDraft& draft,
                                    bool selectedOnly) noexcept;

/// Snaps `velocity` (clamped 1..127) to the nearest `core::Dynamic` using the
/// exact midpoints of {16, 32, 48, 64, 80, 96, 112, 127}.
[[nodiscard]] core::Dynamic nearestDynamic(int velocity) noexcept;

/// The room of the velocity stalks in a lane `height` pixels tall, under the
/// strip of the marks: where velocity 127 and velocity 1 are drawn.
[[nodiscard]] double dynamicsStalkTop(double height) noexcept;
[[nodiscard]] double dynamicsStalkBottom(double height) noexcept;

/// Where the lane's scale names fff, mf and ppp stand in a lane `height`
/// pixels tall: at the velocity each of those dynamics plays at.
[[nodiscard]] std::array<double, 3> dynamicsScaleYs(double height) noexcept;

/// Y coordinate in pixels inside `[top, bottom]` for MIDI velocity `1..127`
/// (`127` at `top`, `1` at `bottom`).
[[nodiscard]] double dynamicsVelocityY(int velocity, double top, double bottom) noexcept;

/// MIDI velocity clamped to `1..127` at Y coordinate `y` inside `[top, bottom]`,
/// the inverse of dynamicsVelocityY().
[[nodiscard]] int dynamicsVelocityAtY(double y, double top, double bottom) noexcept;

/// Computes the visible velocity stalks, written dynamic marks, and hairpin
/// wedges for `caretTrack` as `played` shows them (its sequence's notes read in
/// the song it was built from) in O(log N + visible), resolving measure
/// repeats via core::repeatSource().
[[nodiscard]] DynamicsLaneGeometry
dynamicsLaneGeometry(const PlayedTime& played, std::size_t caretTrack, const core::Caret& caret,
                     std::optional<std::pair<std::size_t, std::size_t>> selection,
                     std::span<const core::RollNoteRef> selectedNotes = {});

/// How far open a hi-hat struck with its pedal at `pedal` stands in its lane, as
/// tall as a velocity: 1 with the pedal pressed shut (127), 127 with it up (0).
[[nodiscard]] constexpr int hatOpeningFrom(int pedal) noexcept {
    return pedal >= 126 ? 1 : 127 - pedal;
}
/// The pedal of that height: the inverse of hatOpeningFrom(), 127 at the foot.
[[nodiscard]] constexpr int hatPedalFrom(int opening) noexcept {
    return opening <= 1 ? 127 : 127 - opening;
}

/// Leaves in `geometry` the hi-hats alone, each as tall as it is open, for the
/// lane of the opening (ADR-0508).
void showHatOpenings(DynamicsLaneGeometry& geometry);

/// Index in `stalks` of the closest velocity stalk hit near `(x, y)` (head dot
/// within `radius`, or vertical stem between head and `bottom` within `radius`),
/// or std::nullopt when none is close enough.
[[nodiscard]] std::optional<std::size_t> hitVelocityStalk(std::span<const VelocityStalk> stalks,
                                                          double x, double y, double top,
                                                          double bottom,
                                                          double radius = 8.0) noexcept;

/// Index in `wedges` of the hairpin wedge under `(x, y)` inside `[0, markBand]`,
/// or std::nullopt when none matches.
[[nodiscard]] std::optional<std::size_t>
hitHairpinWedge(std::span<const HairpinWedge> wedges, double x, double y, double markBand) noexcept;

} // namespace ghostnote::app
