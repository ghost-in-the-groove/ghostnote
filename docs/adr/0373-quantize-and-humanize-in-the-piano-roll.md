# 0373. Quantize and humanize in the piano roll

- Status: Accepted
- Date: 2026-12-08

## Context

[ADR-0372](0372-quantize-and-humanize-played-performance.md) added checked,
undoable `core::quantizePlayedStarts()` and `core::humanizeRollNotes()` APIs to
`ghostnote_core`, modifying only `NoteEffects::timing.startOffset` and
per-note `NoteVelocity` without disturbing written notation or `playedLength`.

The piano roll tool row ([ADR-0265](0265-the-lower-panel.md),
[ADR-0371](0371-piano-roll-played-timing.md)) needed immediate one-click
access to both operations, compact option popups for grid, strength, swing, and
humanize amount that persist across runs without cluttering the toolbar, and
narrow-window safety down to 760 px alongside menus, keyboard shortcuts, and
Spanish translations.

## Decision

1. **Persisted quantize and humanize settings (`lower_panel.{hpp,cpp}`)**:
   - Add `quantizeStrength` (default `1.0`, clamped `[0.0, 1.0]`),
     `quantizeSwing` (default `0.0`, clamped `[0.0, 1.0]`), `quantizeGridDen`
     (default `16`, allowed `{4, 8, 12, 16, 24, 32}`), and `humanizeAmount`
     (default `0.35`, clamped `[0.0, 1.0]`) as `Q_PROPERTY`s on `LowerLanes`,
     emitting both property-specific notify signals and `changed()`.
   - Persist non-default values in `LowerLanes::state()` (`;qstrength=<pct>`,
     `;qswing=<pct>`, `;qgrid=<den>`, `;hamount=<pct>`) and leave the default
     `state()` string unchanged. Parse and validate all four keys in
     `setState()`, ignoring malformed values gracefully.

2. **Document actions with roll selection preservation (`score_document.{hpp,cpp}`)**:
   - Expose `ScoreDocument::quantizePlayedStarts(gridNum, gridDen, strength, swing)`
     and `ScoreDocument::humanizeSelectedNotes(amount, seed = 0)`, resolving
     targets from the piano roll note selection, measure selection, or caret via
     a shared `resolveRollTargets()` helper.
   - Refuse cleanly with `Refusal::NothingAtCaret` when no target notes exist,
     preserve zero-copy no-ops when `command == nullptr`, execute returned
     entries, the notes staying selected, as single undo steps (`"Quantize played
     starts"`, `"Humanize notes"`), and advance an internal monotonic
     `humanizeSeed_` when `seed == 0` while honouring explicit non-zero seeds.
   - Existing `resetSelectedTiming()` and `resetSelectedVelocities()` restore
     humanized notes back to notation (`NoteTiming{}` and `VelocityMode::Dynamic`).

3. **Compact split controls, popups, and narrow layout (`LowerPanel.qml`)**:
   - Place `lowerQuantizeGroup` (`lowerQuantizeButton` +
     `lowerQuantizeOptionsButton`) and `lowerHumanizeGroup`
     (`lowerHumanizeButton` + `lowerHumanizeOptionsButton`) right beside
     `notesModeToggle` on the piano roll tool row (`Theme.toolSmall` height).
   - Host Grid (`1/4`, `1/8`, `1/8T`, `1/16`, `1/16T`, `1/32`), Strength
     (`0..100 %`), and Swing (`0..100 %`) inside `lowerQuantizePopup`, and
     Amount (`0..100 %`) inside `lowerHumanizePopup`, opening above the tool row
     and closing automatically when the panel hides or changes tabs.
   - Hide the `trackName` label when `root.width < 920` while keeping the track
     icon so the tool row never overflows or overlaps in a 760 px window.

4. **Commands, shortcuts, keyboard guide, and translations**:
   - Register `roll.quantize` (`"Quantize played starts"`, default
     `Ctrl+Shift+G`) and `roll.humanize` (`"Humanize notes"`, default
     `Ctrl+Shift+H`) in `Edit ▸ Piano roll` (`Main.qml`), the piano roll notes
     context menu (`LowerPanel.qml`), `KeyMap` (`key_map.cpp`),
     `keyboardGuide()` (`keyboard_guide.cpp`), `PIANO_ROLL_WINDOW_COMMANDS`
     (`tests/cli/app_commands.py`), and Spanish translations
     (`ghostnote_es.ts`).

## Consequences

- Players can quantize or humanize notes in one click from the toolbar, a
  context menu, `Edit ▸ Piano roll`, the command palette, or customizable
  keyboard shortcuts, while keeping options out of the way until opened.
- Customizing options in the popups persists across launches via `WindowState`
  and `LowerLanes::state()` without altering the default layout signature.
