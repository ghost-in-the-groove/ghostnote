# 0036. Selecting measures in the app

- Status: Accepted
- Date: 2026-11-23

## Context

The core copies, pastes (ADR-0027) and transposes (ADR-0026) whole measures,
and the CLI exposes those edits as steps. The app had a caret (ADR-0032) but no
way to say which measures an edit is for, so none of those edits reached the
score. Editors of tablature and scores select a range with Shift and the arrow
keys and tint it on the page.

## Decision

**A selection is a range of measures, from an anchor to the caret.** Shift with
Right or Left starts a selection at the caret's measure (its anchor) and moves
the caret a measure on or back; the selection is every measure from the anchor
to the caret's, so the caret stays where typing goes. Ctrl+A selects every
measure, with the caret on the first. Escape, a plain arrow key or a click lets
go of it. Edits keep it inside the song. The selection belongs to the app
(`ScoreDocument`), not to the song or its history: it is not saved and undo does
not bring it back.

**Measures, not beats.** The edits the core makes over a range work on whole
measures, so a selection of beats would have nothing to act on yet. A beat
range can come later on top of the same anchor and caret.

**The edits act on the selection, or else on the caret's measure.**

- Ctrl+C copies the selected measures of the shown track, or of every track
  when all are shown, into the app's clipboard (`core::MeasureClip`).
- Ctrl+V pastes them over the measures from the first selected one, or from the
  caret's; Ctrl+Shift+V inserts them as new measures there. One copied track
  goes to the caret's track; several go to the tracks they came from. The
  pasted measures end up selected.
- Alt+Up/Down transposes the selected measures a semitone (with Ctrl an
  octave) on the shown track, or on every track when all are shown; without a
  selection the same keys move the caret's note (ADR-0034).
- (Amended 2026-12-25.) A track hidden by its eye (ADR-0492) keeps its music:
  deleting, transposing and pasting over write on the tracks in view alone.
  What is inserted, removed or repeated is whole measures, which are every
  track's. A copy still takes the hidden tracks among those shown, as a clip is
  of tracks in a row, unless only one is in view.
- (Amended 2026-12-25.) A duration or an effect of notes goes on every note of
  the caret's track in the measures selected, as a velocity and a played timing
  do and as with the notes themselves chosen (ADR-0302), so that a drag that
  takes one beat more does the same. A digit or a note name is still typed at the
  caret.
- (Amended 2026-12-25.) What is typed at the caret, a fret, a note name, a drum
  or a rest, lets go of the measures selected once it is taken, as it does of
  notes chosen (ADR-0302): the duration or effect that follows is of the note
  just typed, not of everything pasted before it. A duration, an effect, a
  velocity, Delete and a copy leave the measures selected.

**On the page** each selected measure is tinted across its system, with a short
fade, under the caret. The status line starts with the selected range.

## Consequences

- The clipboard lives in the app process; copying between windows or programs
  needs a clipboard format, which this does not define.
- Delete takes every note out of the selected measures, with those tied on to
  them, on the tracks in view, and leaves the
  measures selected (`core::removeNotes()`, since a drag inside a staff selects
  whole measures, ADR-0491). Cutting measures is not there yet.
- The smoke test selects two measures, checks they are tinted and named in the
  status line, copies them, pastes them before the caret's measure, checks the
  pasted measures are selected, transposes them and undoes back to the start.
