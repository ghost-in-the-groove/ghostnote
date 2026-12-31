// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/core/effects.hpp>

#include <cstdint>
#include <span>
#include <vector>

namespace ghostnote::core {

/// How a slide off a string sounds (ADR-0023): five frets' worth.
inline constexpr double kSlideCents = 500.0;

/// A point of a note's pitch line: seconds from its start, cents from its key.
struct PitchPoint {
    double time = 0.0;
    double cents = 0.0;

    friend constexpr bool operator==(const PitchPoint&, const PitchPoint&) noexcept = default;
};

/// How the hand that moves a note strays from an even line (ADR-0513).
struct PitchTouch {
    std::uint64_t seed = 0; ///< of the note; 0 moves it evenly
    double cents = 0.0;     ///< the whole note, off its key
    bool pushed = false;    ///< its string is pushed across the neck, which only raises it
    bool vibrates = false;  ///< a slight vibrato where none is written (ADR-0514)
    bool barShakes = false; ///< ...with the whammy bar
    /// How far the whammy bar takes its string, of the one it takes furthest (barShare()). It
    /// is then moved as a hand does: it sets off a little late, and little by little. 0 moves
    /// it in the straight lines written.
    double bar = 0.0;
};

/// The cents a note's slide out goes over its end (ADR-0023): down or up off
/// the string, or to `nextKey`, the next note on its string, for a shift or
/// legato slide (none when `nextKey` is negative); 0 without a slide.
[[nodiscard]] double slideOutCents(SlideOut slide, int key, int nextKey) noexcept;

/// How far the whammy bar takes string `string`, 1 the highest, in the time it takes the one of
/// `strings` that moves most all the way. It slackens all of them by the same length, and the
/// thicker the steel the more tension that is.
[[nodiscard]] double barShare(int string, std::span<const int> strings) noexcept;

/// How a note's pitch moves over its `length` seconds (ADR-0023), as
/// playback sounds it and MIDI export writes it as pitch bend (ADR-0258): its
/// bend, the whammy bar of its beat, vibrato, its own or the bar's (`bar`,
/// ADR-0478), whichever is wider, at 5.5 Hz (20 cents either side
/// when slight, 50 when wide), a slide in over its first tenth of a second and
/// a slide out (`slideOut` cents, slideOutCents()) over its last fifth, each at
/// most half the note. On a `fretted` staff the vibrato waits for the bend to be
/// up, or a moment without one, and opens little by little (ADR-0498). A `touch` with a
/// seed plays all of it by hand (ADR-0513): no cycle of the vibrato lasts or goes as far
/// as the one before, a bend eases into its target and misses it by a little, and a
/// pushed string shakes above its note, or below its bend but not under its fret. Points
/// of a line in cents from its key, the pitch moving straight between them; empty when it
/// does not move. `times` is scratch space, kept between calls.
void pitchLine(const NoteEffects& effects, const BendCurve& whammy, Vibrato bar, bool fretted,
               double length, double slideOut, std::vector<double>& times,
               std::vector<PitchPoint>& out, const PitchTouch& touch = {});

} // namespace ghostnote::core
