# 0302. Interactive piano roll note editing

- Status: Accepted
- Date: 2026-12-08

## Context

[ADR-0300](0300-the-piano-roll-notes-lane.md) brought written and played note bars,
legato joins, ghost tracks, and technique pitch lines to the lower panel's
notes lane (`NotesLaneView`), with click-to-caret synchronisation. Meanwhile,
`core/piano_roll.hpp` introduced undoable written-grid editing (`addRollNote()`,
`removeRollNote()`, `moveRollNote()`, `resizeRollNote()`, and `shiftNoteString()`)
with rest splitting, cross-barline ties, tuplet preservation, and fretted hand
and string rules ([ADR-0196](0196-frets-chosen-for-the-hand.md)).

To edit music directly inside the piano roll without switching modes or tools,
the UI needed zoom-aware grid hit-testing, smooth zero-copy drag previews,
multi-note selection bridged to existing score and effect commands, context
actions, and customizable `Edit ▸ Keys…` menu commands alongside lane-local
shortcuts.

## Decision

1. **Pure C++ hit zones, zoom-snapped grid cells, live drag preview, and navigation (`src/app/src/notes_lane.{hpp,cpp}`)**:
   - Extend `NoteBar` with `sourceMeasure` (via `core::repeatSource()`),
     `noteIndex` inside `beat.notes`, and `ref()` returning `core::RollNoteRef`.
   - `notesLaneCellAt()` maps view coordinates `(x, y)` to a written source
     measure, zoom-aware rhythmic grid offset (halving `pulseLength()` down to
     `1/16` while grid spacing stays `>= 24` px, clamped `< measureLength`),
     grid step (`notesLaneSnapStep()`), and pitch row key.
   - `hitNoteBarZone()` distinguishes the right resize handle (`RightEdge`
     within `min(edgeWidth, max(width, kMinNoteBarWidth) * 0.35)`) on primary
     non-grace bars from `Body` hits.
   - `notesLaneGeometry()` accepts `selectedNotes` and a `const NotesLaneDrag*`
     preview (`Move` / `Resize`), shifting and resizing selected bars visually
     during mouse drags with zero `core::Song` copy.
   - `notesLaneOrderedNotes()` and `notesLaneNavigate()` traverse attack notes
     chronologically (skipping `tiedFromPrevious` continuations and repeat
     duplicates) and move vertically within chords before nearest pitch neighbours.
2. **Piano roll selection, last duration tracking, and batch command bridge (`src/app/src/score_document.{hpp,cpp}`, `src/app/src/caret_editor.{hpp,cpp}`)**:
   - The notes selected (`hasRollSelection`, `rollSelectionCount`) are the edit
     session's: `core::EditSession` holds one selection, which is nothing,
     measures or notes, so that selecting one ends the other. Whatever takes
     the caret elsewhere or types at it ends it, an edit that moves tracks or
     measures moves it, a note the song no longer has leaves it, and undo and
     redo end one of notes. (Amended 2026-12-23: the window kept the notes
     beside the session's measures, with a flag held around each edit that was
     to leave them selected and a call to clear them in each that was not. The
     score's keys are resolved in one place too, `ScoreKeys`: one that edits a
     note edits every note selected.)
   - Track `rollLastDuration_`, initialised from `session_.input()` and kept
     aligned with `setInputDuration`, `addRollNoteAt()`, `resizeRollNote()`,
     and clicking a note bar (`selectRollNote()`).
   - Provide `Q_INVOKABLE` piano roll edits (`addRollNoteAt`, `moveRollNote`,
     `resizeRollNote`, `removeRollSelection`, `shiftRollString`,
     `moveRollSelectionTime`, `resizeRollSelectionBy`, and
     `navigateRollNote`), each one call of core's edits of a group of notes
     (`moveNotes()`, `copyNotes()`, `resizeNotes()`, `removeNotes()`,
     `shiftNotesToString()`), taken by `takeNotes()`: one undo step, the notes
     selected where they are after it, and a refusal in words through
     `editFailed()`. (Amended 2026-12-23: the window planned a group itself,
     note by note on a copy of the song, and the score's drag had other rules
     than the roll. The rule is core's now, the same for the score, the roll
     and the command line: a note joins a chord as long as it, is refused
     `occupied` where another is in the way, and `no-room` where it does not
     fit whole.)
   - Bridge existing score commands (`copy()`, `paste()`, `transposeSelection()`,
     `chooseFrets()`) and `CaretEditor` note-level effect actions
     (`toggleEffect()`, `setBend()`, and setters routed through
     `changeNoteEffects()`) to act on the notes selected when there are some,
     deduplicating unfretted chord beats so chord toggles never flip twice.
     (Amended 2026-12-23: only the effects of a note followed the notes
     selected, each note flipping its own way, and only from some of the
     surfaces. Where an edit goes is core's answer now (`edit_places.hpp`), the
     same from a key, the symbols panel, the command palette and a menu. An
     effect of a note goes on each note, and one of a beat on each beat with a
     selected note, once. A line over beats, such as a crescendo, an octave line
     or the pedal, also covers the rests between two of them, and a slur ends on
     the last. The group is turned on or off as a whole: off when every place
     has the effect, on wherever it is missing otherwise, as one undo step. A
     place that refuses is left out, and is told only when nothing changes. What
     is written at one place, a chord symbol, a text, a lyric, a clef or a tempo,
     stays at the caret. `+` and `-` in the score resize each selected note from
     its own length, as in the roll. A note value, a dot, a tuplet and deleting
     the beat go to each beat with a selected note, each keeping the rest of its
     own duration.)
3. **Toolless gestures, context menu, and shortcuts (`src/app/src/notes_lane_item.{hpp,cpp}`, `src/app/qml/LowerPanel.qml`, `src/app/qml/Main.qml`, `src/app/src/keyboard_guide.cpp`)**:
   - `NotesLaneView` accepts left and right mouse buttons and updates cursor
     shapes across empty cells, primary bodies (`OpenHandCursor` /
     `ClosedHandCursor`), primary right edges (`SizeHorCursor`), and ghost
     tracks (`PointingHandCursor`).
   - Empty click adds a note with `rollLastDuration_`; note click focuses and
     selects (`Shift` extends range, `Ctrl` toggles); body drag moves and right-edge
     drag resizes live with `Escape` cancellation and release commit.
   - Right-click opens `notesContextMenu` in `LowerPanel.qml` for note actions
     (`Delete note`, `Move to string above`/`below`, `Copy`, `Transpose up`/`down`,
     `Choose strings and frets`) and empty-cell actions (`Add note here`, `Paste`).
   - Expose the 15 `roll.*` commands under `Edit ▸ Piano roll` in `Main.qml`
     for `Edit ▸ Keys…` ([ADR-0202](0202-keys-the-player-chooses.md)) and command
     palette discovery without binding global default shortcuts that would
     conflict with score entry, while documenting lane shortcuts in
     `keyboardGuide()`.

## Consequences

- Every mouse gesture and multi-note piano roll shortcut writes back through the
  written score as one undo step and updates both notation and audio sequence.
- Leaving `roll.*` unbound in `KeyMap::kDefaults` avoids stealing score entry keys
  while still allowing players to bind custom keys in `Edit ▸ Keys…`.
- Keeping the 15 `roll.*` window commands distinct from CLI `roll-*` steps in
  `tests/cli/app_commands.py` keeps window command verification green without
  modifying `src/cli/`.
