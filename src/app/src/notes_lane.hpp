// SPDX-License-Identifier: AGPL-3.0-or-later
// Pure C++ row model, initial scroll, note bar geometry, and hit-testing for
// the lower panel's piano roll notes lane, apart from Qt Quick so they are
// tested without a window.
#pragma once

#include <ghostnote/core/effects.hpp>
#include <ghostnote/core/entry.hpp>
#include <ghostnote/core/fraction.hpp>
#include <ghostnote/core/piano_roll.hpp>
#include <ghostnote/core/signature.hpp>
#include <ghostnote/core/song.hpp>

#include "lower_panel.hpp"
#include <QPointF>
#include <QString>
#include <QVariantList>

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
    bool cymbal = false; ///< a drum written with a cross
    int string = 0; ///< in the view by strings, the string the row is; its key is the open string
    int stroke = 0; ///< on the key of a sampled kit, the stroke it is a take of; 0 for none
    bool pedal = false; ///< there, a place of the hi-hat, whose pedal opens it (ADR-0508)
    friend bool operator==(const PitchRow&, const PitchRow&) = default;
};

/// The name of `midiKey` as the rows write it, spelled in `key`.
[[nodiscard]] QString pitchLabel(int midiKey, const core::KeySignature& key);

/// Builds the ordered top-to-bottom rows for `track` in `sequence` / `song`
/// under `key`.
/// - Pitched tracks: when unfolded, MIDI 21..108 expanded to cover every pitched
///   note played in `sequence.notes()`, spelled with `key.spell()`, never hiding
///   out-of-key rows; when folded, only the distinct MIDI keys played by `track`
///   (falling back to C4..C5 60..72 when `track` has no notes).
/// - Percussion tracks: `core::drumPieces()` filtered to the pieces played by
///   `track`, plus any extra played percussion keys appended high-to-low, or the
///   full kit when `track` has no played notes yet. With `kit`, its rows
///   (kitRows()) take the place of those pieces.
[[nodiscard]] std::vector<PitchRow> notesLaneRows(const audio::Sequence& sequence,
                                                  const core::Song& song, std::size_t track,
                                                  const core::KeySignature& key, bool folded,
                                                  std::span<const PitchRow> kit = {});

/// The rows of a sampled kit (ADR-0507), drum by drum from the cymbals down,
/// each of its keys under the name the kit gives it. `keys` as
/// AudioController::drumKeys() gives them.
[[nodiscard]] std::vector<PitchRow> kitRows(const QVariantList& keys);

/// The rows of the view by strings (ADR-0487): the strings of a fretted staff
/// as its tablature draws them, the first on top, each named by its open pitch
/// in measure `measure`. Empty for a staff without strings.
[[nodiscard]] std::vector<PitchRow> notesLaneStringRows(const core::Song& song, std::size_t track,
                                                        std::size_t staff, std::size_t measure,
                                                        const core::KeySignature& key);

/// Initial vertical scroll offset centering `rows` on `focusKey` (if present),
/// else `track`'s median played row, else middle C (60), clamped to
/// `[0.0, maxScroll]`.
[[nodiscard]] double notesLaneInitialScrollY(std::span<const PitchRow> rows, double rowHeight,
                                             double viewHeight, std::optional<int> focusKey,
                                             const audio::Sequence& sequence, std::size_t track);

/// Initial vertical zoom (`rowHeight`) and scroll offset (`scrollY`) for
/// `NotesLaneView`: zooms `rowHeight` so `track`'s played pitch range fits
/// comfortably in `viewHeight` (clamped to `[8.0, 22.0]`, defaulting to `14.0`
/// when empty), and centres on that range or `focusKey`.
struct NotesLaneInitialView {
    double rowHeight = 14.0;
    double scrollY = 0.0;
    friend bool operator==(const NotesLaneInitialView&, const NotesLaneInitialView&) = default;
};

[[nodiscard]] NotesLaneInitialView
notesLaneInitialView(std::span<const PitchRow> rows, double viewHeight, std::optional<int> focusKey,
                     const audio::Sequence& sequence, std::size_t track,
                     std::optional<double> fixedRowHeight = std::nullopt);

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

/// How a note goes on to the next one on its string.
enum class StringJoin : std::uint8_t { None, HammerOn, PullOff, Slide };

/// The way from a note to the next one struck on the same string (ADR-0487),
/// between two bars of the geometry, so that it follows them as they are drawn.
struct StringPath {
    std::uint32_t from = 0; ///< index in NotesLaneGeometry::bars
    std::uint32_t to = 0;
    int string = 0;
    StringJoin join = StringJoin::None;
    double rest = 0.0; ///< seconds of the sequence the string is silent in between
    friend bool operator==(const StringPath&, const StringPath&) = default;
};

/// One note bar ready for painting and hit-testing in the piano roll notes lane.
struct NoteBar {
    float x = 0.0f;
    float width = 0.0f;
    float writtenX = 0.0f;
    float writtenWidth = 0.0f;
    float dueX = 0.0f; ///< where it starts before its player strays (Sequence::writtenAt())
    core::NoteTiming timingOverride{};
    int row = 0;
    std::uint32_t track = 0;
    std::uint32_t staff = 0;
    std::uint32_t voice = 0;
    std::uint32_t measure = 0;
    std::uint32_t sourceMeasure = 0;
    std::uint32_t beat = 0;
    std::uint32_t noteIndex = 0;
    std::uint32_t pitchStart = 0;
    std::uint32_t pitchCount = 0;
    std::uint32_t pass = 0; ///< the played measure it is struck in
    int bend = 0;           ///< the furthest its string is bent, in cents
    std::int8_t string = 0;
    int fret = -1;
    int key = 60;
    bool ghost = false;
    bool grace = false;
    bool atCaret = false;
    bool selected = false;
    bool legato = false;
    bool tremolo = false;
    bool trill = false;
    bool firstStroke = true;
    bool palmMute = false;
    bool deadNote = false;
    bool harmonic = false;
    bool vibrato = false;
    bool slides = false; ///< it slides into the next note on its string
    bool cut = false;    ///< its string is struck again before it is over
    /// A bend, the bar or a slide from or to nowhere: a line over it says more
    /// than its mark.
    bool glides = false;
    bool inVoices = false; ///< its measure has more voices than its own

    [[nodiscard]] bool hasCustomTiming() const noexcept { return timingOverride.isCustom(); }

    [[nodiscard]] core::RollNoteRef ref() const noexcept {
        return {.track = track,
                .staff = staff,
                .measure = sourceMeasure,
                .voice = voice,
                .beat = beat,
                .note = noteIndex};
    }

    friend bool operator==(const NoteBar&, const NoteBar&) = default;
};

/// Live mouse gesture preview applied onto visible primary bars without
/// copying the underlying `core::Song`.
enum class NotesLaneDragKind : std::uint8_t { Move, Resize, PlayedStart, PlayedLength };

struct NotesLaneDrag {
    NotesLaneDragKind kind = NotesLaneDragKind::Move;
    core::RollNoteRef anchor{};
    double x = 0.0;
    double width = 0.0;
    int row = -1;
    double deltaX = 0.0;
    double deltaWidth = 0.0;
    int deltaRow = 0;
    std::vector<core::RollNoteRef> targets{}; ///< in the order of the song
    friend bool operator==(const NotesLaneDrag&, const NotesLaneDrag&) = default;
};

/// Target musical cell under a piano roll lane cursor position.
struct NotesLanePlace {
    std::size_t measure = 0;
    core::Fraction offset{};
    core::Fraction step{};
    int key = 60;
    double x = 0.0; // Left edge in this played occurrence, including repeats.
    double width = 0.0;
    friend bool operator==(const NotesLanePlace&, const NotesLanePlace&) = default;
};

/// Result of snapping a musical offset within a single measure, adapting to
/// zoom and any tuplets in that measure.
struct MeasureSnap {
    core::Fraction offset{};
    core::Fraction step{};
    friend bool operator==(const MeasureSnap&, const MeasureSnap&) = default;
};

/// Sub-region of a hit note bar (`RightEdge` only for primary non-grace bars).
enum class NoteBarHitZone : std::uint8_t { Body, RightEdge };

/// Visible note bars, flattened pitch-line points (indexed by `NoteBar::pitchStart`
/// and `NoteBar::pitchCount`), and legato join curves for the piano roll notes lane.
struct NotesLaneGeometry {
    std::vector<NoteBar> bars{};
    std::vector<QPointF> pitchPoints{}; // un-scrolled content Y (`- scrollY` when painting)
    std::vector<LegatoJoin> joins{};
    std::vector<StringPath> strings{}; ///< of the caret's staff, when it has strings
    friend bool operator==(const NotesLaneGeometry&, const NotesLaneGeometry&) = default;
};

/// Maximum played duration `(n.end - n.start)` in sequence seconds across
/// `sequence.notes()`, cached once per sequence by `NotesLaneView`.
[[nodiscard]] double maxNoteDuration(const audio::Sequence& sequence) noexcept;

/// Computes the visible note bars, pitch-line points, and legato joins in
/// `played`'s window and `[scrollY, scrollY + viewHeight]` by binary-searching
/// its sequence's notes in O(log N + visible notes), each read in the song the
/// sequence was built from. Ghost bars from other tracks of matching kind
/// (pitched vs percussion) are placed before `caretTrack` bars so the caret track
/// always paints on top, and skip technique computation. Optional
/// `selectedNotes`, in the order of the song, highlights roll-selected bars, and
/// optional `drag` applies a live move/resize preview in place without copying
/// `song`.
[[nodiscard]] NotesLaneGeometry notesLaneGeometry(
    const PlayedTime& played, std::size_t caretTrack, const core::Caret& caret,
    std::optional<std::pair<std::size_t, std::size_t>> selection, std::span<const PitchRow> rows,
    double rowHeight, double scrollY, double viewHeight, double maxNoteDur,
    std::span<const core::RollNoteRef> selectedNotes = {}, const NotesLaneDrag* drag = nullptr);

/// Index of the note bar under `(x, y)` in view coordinates, searching primary
/// (non-ghost) bars back-to-front before ghost bars back-to-front.
[[nodiscard]] std::optional<std::size_t> hitNoteBar(std::span<const NoteBar> bars, double x,
                                                    double y, double rowHeight,
                                                    double scrollY) noexcept;

/// Like `hitNoteBar()`, also distinguishing the right resize edge of primary
/// non-grace bars (`std::min(edgeWidth, std::max(width, kMinNoteBarWidth) * 0.35)`).
[[nodiscard]] std::optional<std::pair<std::size_t, NoteBarHitZone>>
hitNoteBarZone(std::span<const NoteBar> bars, double x, double y, double rowHeight, double scrollY,
               double edgeWidth = 6.0) noexcept;

/// Zoom-aware rhythmic snap grid step for `sourceMeasure` as `played` shows it
/// (halving `pulseLength()` down to `1/64` while each step stays >= 24 px, or
/// adapting to tuplets present in `sourceMeasure`). When `track` is omitted,
/// tuplets across all tracks of `sourceMeasure` are considered.
[[nodiscard]] core::Fraction notesLaneSnapStep(const PlayedTime& played, std::size_t sourceMeasure,
                                               std::optional<std::size_t> track = std::nullopt,
                                               std::size_t staff = 0) noexcept;

/// Snaps normalized position `share` in `[0, 1]` inside `measureIndex` to a
/// zoom- and tuplet-aware musical offset strictly below `measureLength` (and
/// `>= 0`). When `roundNearest` is true, snaps to the nearest grid line; when
/// false, floors to the start of the containing grid cell. When `track` is
/// omitted, tuplets across all tracks of `measureIndex` are considered. The
/// mix lane keeps its sixteenth-note limit for straight beats.
[[nodiscard]] MeasureSnap snapOffsetInMeasure(const core::Song& song, std::size_t measureIndex,
                                              double measureSeconds, double pixelsPerSecond,
                                              double share, bool roundNearest,
                                              std::optional<std::size_t> track = std::nullopt,
                                              std::size_t staff = 0,
                                              core::Fraction straightMinimum = {1, 16}) noexcept;

/// Maps `(x, y)` in view coordinates to its written source measure (via
/// `core::repeatSource()`), zoom-snapped measure offset, snap grid step, and row
/// MIDI key. A positive fixed step overrides zoom and tuplets.
/// Returns `std::nullopt` if out of bounds or invalid.
[[nodiscard]] std::optional<NotesLanePlace>
notesLaneCellAt(const PlayedTime& time, std::span<const PitchRow> rows, double rowHeight,
                double scrollY, double x, double y, std::size_t track = 0, std::size_t staff = 0,
                core::Fraction fixedStep = {});

/// Returns all attack notes in `(track, staff, voice)` across written
/// non-repeat measures, ordered chronologically and ascending by MIDI pitch
/// within each chord. Skips `tiedFromPrevious` continuations.
[[nodiscard]] std::vector<core::RollNoteRef> notesLaneOrderedNotes(const core::Song& song,
                                                                   std::size_t track,
                                                                   std::size_t staff,
                                                                   std::size_t voice);

/// Navigates from `current` either chronologically (`deltaTime` != 0) or by
/// pitch (`deltaPitch` != 0, preferring another note in the same chord/beat
/// sorted by MIDI pitch, otherwise nearest note higher/lower in pitch).
[[nodiscard]] std::optional<core::RollNoteRef> notesLaneNavigate(const core::Song& song,
                                                                 const core::RollNoteRef& current,
                                                                 int deltaTime, int deltaPitch);

} // namespace ghostnote::app
