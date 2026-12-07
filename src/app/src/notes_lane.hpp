// SPDX-License-Identifier: AGPL-3.0-or-later
// Pure C++ row model, initial scroll, note bar geometry, and hit-testing for
// the lower panel's piano roll notes lane, apart from Qt Quick so they are
// tested without a window.
#pragma once

#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>

#include "lower_panel.hpp"
#include <QPointF>
#include <QString>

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

/// Minimum clickable and painted width in pixels for non-zero note bars.
inline constexpr float kMinNoteBarWidth = 3.0f;

/// One row of the piano roll notes lane: either a key-spelled MIDI pitch or a
/// kit piece on a percussion track, ordered top-to-bottom.
struct PitchRow {
    int key = 60;
    QString label{};
    bool inKey = true;
    bool blackKey = false;
    bool drum = false;
    friend bool operator==(const PitchRow&, const PitchRow&) = default;
};

/// Builds the ordered top-to-bottom rows for `track` in `sequence` / `song`
/// under `key`.
/// - Pitched tracks: when unfolded, MIDI 21..108 expanded to cover every pitched
///   note played in `sequence.notes()`, spelled with `key.spell()`, never hiding
///   out-of-key rows; when folded, only the distinct MIDI keys played by `track`
///   (falling back to C4..C5 60..72 when `track` has no notes).
/// - Percussion tracks: `core::drumPieces()` filtered to the pieces played by
///   `track`, plus any extra played percussion keys appended high-to-low, or the
///   full kit when `track` has no played notes yet.
[[nodiscard]] std::vector<PitchRow> notesLaneRows(const audio::Sequence& sequence,
                                                  const core::Song& song, std::size_t track,
                                                  const core::KeySignature& key, bool folded);

/// Initial vertical scroll offset centering `rows` on `focusKey` (if present),
/// else `track`'s median played row, else middle C (60), clamped to
/// `[0.0, maxScroll]`.
[[nodiscard]] double notesLaneInitialScrollY(std::span<const PitchRow> rows, double rowHeight,
                                             double viewHeight, std::optional<int> focusKey,
                                             const audio::Sequence& sequence, std::size_t track);

/// Curved connector joining a hammer-on, pull-off, or legato-slide note to the
/// preceding note on its string without a new attack.
struct LegatoJoin {
    float fromX = 0.0f;
    float fromY = 0.0f; // un-scrolled content Y at rowHeight
    float toX = 0.0f;
    float toY = 0.0f; // un-scrolled content Y at rowHeight
    std::uint32_t track = 0;
    std::uint32_t voice = 0;
    bool atCaret = false;
    bool selected = false;
    friend bool operator==(const LegatoJoin&, const LegatoJoin&) = default;
};

/// One note bar ready for painting and hit-testing in the piano roll notes lane.
struct NoteBar {
    float x = 0.0f;
    float width = 0.0f;
    float writtenWidth =
        0.0f; // > 0 only when written length differs from played length by > 0.01 s
    int row = 0;
    std::uint32_t track = 0;
    std::uint32_t staff = 0;
    std::uint32_t voice = 0;
    std::uint32_t measure = 0;
    std::uint32_t beat = 0;
    std::uint32_t pitchStart = 0;
    std::uint32_t pitchCount = 0;
    std::int8_t string = 0;
    int fret = -1;
    int key = 60;
    bool ghost = false;
    bool atCaret = false;
    bool selected = false;
    bool legato = false;
    bool tremolo = false;
    bool trill = false;
    bool firstStroke = true;
    bool palmMute = false;
    bool deadNote = false;
    bool harmonic = false;
    friend bool operator==(const NoteBar&, const NoteBar&) = default;
};

/// Visible note bars, flattened pitch-line points (indexed by `NoteBar::pitchStart`
/// and `NoteBar::pitchCount`), and legato join curves for the piano roll notes lane.
struct NotesLaneGeometry {
    std::vector<NoteBar> bars{};
    std::vector<QPointF> pitchPoints{}; // un-scrolled content Y (`- scrollY` when painting)
    std::vector<LegatoJoin> joins{};
    friend bool operator==(const NotesLaneGeometry&, const NotesLaneGeometry&) = default;
};

/// Maximum played duration `(n.end - n.start)` in sequence seconds across
/// `sequence.notes()`, cached once per sequence by `NotesLaneView`.
[[nodiscard]] double maxNoteDuration(const audio::Sequence& sequence) noexcept;

/// Computes the visible note bars, pitch-line points, and legato joins in `window`
/// and `[scrollY, scrollY + viewHeight]` by binary-searching `sequence.notes()` in
/// O(log N + visible notes). Ghost bars from other tracks of matching kind
/// (pitched vs percussion) are placed before `caretTrack` bars so the caret track
/// always paints on top, and skip technique computation.
[[nodiscard]] NotesLaneGeometry
notesLaneGeometry(const audio::Sequence& sequence, const core::Song& song, std::size_t caretTrack,
                  const core::Caret& caret,
                  std::optional<std::pair<std::size_t, std::size_t>> selection,
                  std::span<const PitchRow> rows, const TimeWindow& window, double rowHeight,
                  double scrollY, double viewHeight, double maxNoteDur);

/// Index of the note bar under `(x, y)` in view coordinates, searching primary
/// (non-ghost) bars back-to-front before ghost bars back-to-front.
[[nodiscard]] std::optional<std::size_t> hitNoteBar(std::span<const NoteBar> bars, double x,
                                                    double y, double rowHeight,
                                                    double scrollY) noexcept;

} // namespace ghostnote::app
