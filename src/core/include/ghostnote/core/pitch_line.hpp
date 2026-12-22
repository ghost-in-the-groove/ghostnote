// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <ghostnote/core/effects.hpp>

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

/// The cents a note's slide out goes over its end (ADR-0023): down or up off
/// the string, or to `nextKey`, the next note on its string, for a shift or
/// legato slide (none when `nextKey` is negative); 0 without a slide.
[[nodiscard]] double slideOutCents(SlideOut slide, int key, int nextKey) noexcept;

/// How a note's pitch moves over its `length` seconds (ADR-0023), as
/// playback sounds it and MIDI export writes it as pitch bend (ADR-0258): its
/// bend, the whammy bar of its beat, vibrato, its own or the bar's (`bar`,
/// ADR-0478), whichever is wider, at 5.5 Hz (20 cents either side
/// when slight, 50 when wide), a slide in over its first tenth of a second and
/// a slide out (`slideOut` cents, slideOutCents()) over its last fifth, each at
/// most half the note. Points of a line in cents from its key, the pitch
/// moving straight between them; empty when it does not move. `times` is
/// scratch space, kept between calls.
void pitchLine(const NoteEffects& effects, const BendCurve& whammy, Vibrato bar, double length,
               double slideOut,
               std::vector<double>& times, std::vector<PitchPoint>& out);

} // namespace ghostnote::core
