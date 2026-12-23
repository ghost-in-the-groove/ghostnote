# 0300. The piano roll notes lane

- Status: Accepted
- Date: 2026-12-07

## Context

[ADR-0265](0265-the-lower-panel.md) established the lower panel's shared time ruler,
measure grid, and lane stack (`notes`, `dynamics`, `volume`, `pan`), and
[ADR-0298](0298-volume-and-pan-lanes-in-the-lower-panel.md) filled in the
volume and pan lanes. The `"notes"` lane still needed its read-only piano roll
before dynamics and direct note editing could follow (`docs/roadmap.md`, "The
notes, to read").

Drawing notes as played rather than as a separate score copy relies on
[ADR-0211](0211-each-played-note-knows-where-it-is-written.md): every
`audio::PlayedNote` in `audio::Sequence` already carries its sounding key,
played start/end, `Touch`, `struck` flag, and written location (`measure`,
`beat`, `grace`, `note`, `string`). Meanwhile `core::pitchLine()` and
`core::slideOutCents()` ([ADR-0023](0023-pitch-articulations.md)) already turn
a note's bend, whammy bar, vibrato, and slides into piecewise-linear cent curves
over seconds.

## Decision

1. **Pure C++ row model, scroll, geometry, and hit-testing (`src/app/src/notes_lane.hpp`)**:
   Keep row construction (`notesLaneRows()`), initial caret-centred scroll
   (`notesLaneInitialScrollY()`), visible geometry (`notesLaneGeometry()`), and
   hit-testing (`hitNoteBar()`) independent of Qt Quick so they run without a
   window.
   - **Pitch and drum rows**: Unfolded pitched tracks span MIDI 21..108
     (expanding if the sequence plays outside that range), spelled with
     `core::KeySignature::spell()`, shading in-key rows without hiding
     out-of-key pitches; folded mode keeps only distinct played keys of the
     caret track (or C4..C5 when empty). Percussion tracks list `core::drumPieces()`
     whole (plus any non-kit played keys), so that a piece not yet played can be
     written; folded mode keeps only the played ones, or the full kit when empty.
   - **Played bars and written-length markers**: `notesLaneGeometry()` binary-searches
     `sequence.notes()` in $O(\log N + \text{visible})$ time. Ties are joined as
     single played bars; when `staccato`/`staccatissimo` shortens or `letRing`
     extends playback beyond the written tied span by more than 0.01 s,
     `writtenWidth` marks the written end (dashed extension when longer, split
     head/tail with a tick when shorter). Fretted tracks carry `string` and `fret`
     for bar labels.
   - **Ghost tracks**: Notes on other tracks of the same kind (pitched vs
     percussion) are placed before caret-track bars so the caret track paints on
     top and wins hit-testing, skipping per-note technique calculation.
2. **Technique geometry in `NotesLaneGeometry`**:
   Return `NotesLaneGeometry` containing `bars`, a single flat `pitchPoints`
   buffer (`std::vector<QPointF>`, indexed per bar via `pitchStart`/`pitchCount`
   when at least two points exist), and `joins` (`std::vector<LegatoJoin>`),
   reusing scratch `times` and `PitchPoint` buffers across all visible bars
   with zero per-bar heap allocations.
   - **Pitch lines**: For non-percussion primary bars with a bend, whammy bar,
     vibrato, slide-in, or slide-out, resolve the written span (before `letRing`
     extension, or across the full stroke run for tremolo-picked / trilled notes
     so one continuous curve runs through the strokes) and call
     `core::pitchLine()` with `core::slideOutCents()` (scanning forward after
     the stroke run on `(track, staff, string)` for shift/legato slides). Store
     points in un-scrolled content Y:
     $(\text{row} + 0.5) \cdot \text{rowHeight} - (\text{cents} / 100) \cdot \text{rowHeight}$.
   - **Tremolo picking and trills**: Mark `tremolo` (`beat.effects.tremoloPicking`,
     excluding grace beats as in `Sequence`) and `trill` (`effects.trill.isTrill()`),
     setting `firstStroke` true only on the first stroke of each
     `(track, staff, voice, pass, measure, beat, grace, note)` run so fret
     labels do not repeat on subsequent strokes.
   - **Hammer-ons, pull-offs, and legato slides**: When `!played.struck`, mark
     `bar.legato` and scan backward on `(track, staff, string)` to emit a
     `LegatoJoin` from the preceding note's end to the legato note's start in
     un-scrolled content Y.
   - **Palm mutes, dead notes, and harmonics**: Populate `palmMute`, `deadNote`,
     and `harmonic` from `PlayedNote::touch` and `NoteEffects`.
3. **Painted lane and aligned pitch header (`NotesLaneView`, `PitchHeaderView`, `src/app/src/notes_lane_item.hpp`)**:
   - `NotesLaneView` computes `NotesLaneGeometry` across the full row range in
     un-scrolled content Y and subtracts `scrollY_` at paint time, so vertical
     scrolling never recomputes `pitchLine()`. Neither view repaints on playback
     cursor ticks.
   - Paint tremolo/trill strokes inset slightly on the right for crisp stroke
     separation with a subtle diagonal tick on unlabeled strokes; give `legato`
     bars a square, dashed left edge and draw `joins` as quadratic Bezier curves;
     render palm mutes (damped saturation, lower diagonal hatching, compact `"PM"`
     when room allows), dead notes (damped fill and geometric `"×"`), and
     harmonics (top highlight and hollow geometric diamond); and draw pitch lines
     last with a surface-tinted halo underneath a high-contrast `ink_` stroke so
     curves remain legible over bars and rows.
4. **Two-way score synchronization (`ScoreDocument`, `LowerPanel.qml`)**:
   Clicking a primary or ghost bar calls `ScoreDocument::caretToNote()`,
   switching tracks when a ghost bar is clicked and moving the score caret to
   the played note's written position. Caret and measure selection highlights stay
   synchronized in both directions, `ScoreDocument::caretKeyName` feeds the
   notes strip, and opening the lower panel centres vertically on the caret's
   note or track median.

## Consequences

- The read-only piano roll notes lane shows played duration, written-length
  divergences, fretting, ghost context, and every string/pitch technique over
  the same `Sequence` and `core::pitchLine()` rules that playback uses.
- Future dynamics and direct note-editing lanes can build on `NotesLaneGeometry`,
  `NotesLaneView`, and `ScoreDocument::caretToNote()` without duplicating score
  or sequence models.
