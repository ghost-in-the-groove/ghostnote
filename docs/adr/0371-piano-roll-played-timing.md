# 0371. Piano roll played timing display and editing

- Status: Accepted
- Date: 2026-12-08

## Context

[ADR-0306](0306-played-start-and-length.md) added `core::NoteTiming` (`startOffset` in `[-7680, 7680]` and `playedLength` in `[0, 61440]` at 480 ppqn), `core::setRollNoteTiming()`, `core::setNoteTiming()`, and `audio::PlayedNote::timingOverride` so every note can play earlier or later than written and hold its own sounding duration without disturbing written notation.

The piano roll notes lane ([ADR-0300](0300-the-piano-roll-notes-lane.md)) still treated `NoteBar::x` as the written onset, only computed `writtenWidth` when played length differed from written length by more than 0.01 s, and only supported written-grid dragging and resizing. Players needed a clear visual distinction between written notation and played performance, an explicit always-visible mode toggle, custom-timing markers, continuous played-timing gestures, and a reset-to-notation command (`docs/roadmap.md`, "A played start and length apart from the written ones").

## Decision

1. **Written thin line, played bar, and custom-timing markers (`notes_lane.{hpp,cpp}`, `notes_lane_item.{hpp,cpp}`)**:
   - Extend `NoteBar` with `float writtenX = 0.0f` and `core::NoteTiming timingOverride{}` (copied from `audio::PlayedNote::timingOverride`, with `hasCustomTiming()`).
   - Compute exact `writtenX` (from the played measure's written onset at `startVoice.startOf(played.beat)` through `core::playedOffset()` and `TimeWindow`) and `writtenWidth` (from written onset to tied written end) for every non-grace primary bar, keeping `writtenWidth > 0` accurate even when `writtenWidth == width`.
   - Keep the rounded bar `[x, x + w]` as the played note bar. Draw the written note as a crisp thin horizontal line from `writtenX` to `writtenX + writtenWidth` with subtle start/end vertical ticks whenever Played mode is active, `bar.hasCustomTiming()` is true, or written geometry differs from played geometry (`|writtenX - x| > 0.75 px` or `|writtenWidth - width| > 1.5 px`).
   - Mark `bar.hasCustomTiming()` bars with crisp diamond markers on the left edge when `timingOverride.hasStartOffset()` and on the right edge when `timingOverride.hasPlayedLength()` in both Written and Played modes.
2. **Always-visible Written / Played edit mode (`lower_panel.{hpp,cpp}`, `notes_lane_item.{hpp,cpp}`, `LowerPanel.qml`)**:
   - Expose `bool playedMode` on `LowerLanes` (persisted via `;mode=played` in `LowerLanes::state()` only when `true`, keeping default `state()` unchanged) and on `NotesLaneView`.
   - Show a segmented `"Written"` / `"Played"` toggle in `LowerPanel.qml`'s tool row whenever `activeTab === "piano-roll"`, bound to `lanes.playedMode` and synced to `NotesLaneView::playedMode`.
3. **Played-mode gestures and keyboard nudging (`notes_lane.{hpp,cpp}`, `notes_lane_item.{hpp,cpp}`)**:
   - Extend `NotesLaneDragKind` with `PlayedStart` and `PlayedLength`. In `applyDragPreview()`, only `bar.x` or `bar.width` moves horizontally while `bar.writtenX`, `bar.writtenWidth`, and `bar.row` stay anchored at the written notation.
   - When `playedMode == false`, preserve existing Written-mode clicks, drags, resizes, and key nudges unchanged.
   - When `playedMode == true`:
     - Dragging a bar body or left edge (`PlayedStart`) locks pitch row and shifts `startOffset` in 480-ppqn ticks using the measure's `measureLength * 1920 / measureSeconds`, soft-snapping to `0` within 4 px of `writtenX` and clamping to `[-7680, 7680]`.
     - Dragging the right edge (`PlayedLength`) sets `playedLength` from resulting pixel width in 480-ppqn ticks, clamped to `[1, 61440]`.
     - Multi-note selections shift/resize together in one compound undo step via `ScoreDocument::applyRollTimings()`.
     - `moveSelectionByGrid(dir)` nudges `startOffset` by `dir * 30` ticks (1/64th note), and `resizeSelectionByGrid(dir)` nudges `playedLength` by `dir * 30` ticks (clamped to `[1, 61440]`).
     - `Escape` and `mouseUngrabEvent()` cancel active drags with zero song mutation.
4. **Document API, reset command, menus, and shortcuts (`score_document.{hpp,cpp}`, `Main.qml`, `LowerPanel.qml`, `key_map.cpp`, `keyboard_guide.cpp`)**:
   - Expose `hasCustomSelectedTiming` (`NOTIFY customTimingChanged`), `setRollNoteTiming()`, `applyRollTimings()`, `resetSelectedTiming()`, and `resetNoteTimingAt()` on `ScoreDocument`, mirroring the per-note velocity pattern (`RollSelectionScope`, attack-note resolution across tied chains, and zero-copy no-ops).
   - Register `roll.togglePlayedMode` (`"Edit played timing"`, default `Ctrl+Shift+E`) and `roll.resetTiming` (`"Reset played timing to notation"`, default `Ctrl+Shift+B`) in `Edit ▸ Piano roll`, the notes context menu, `KeyMap`, `keyboardGuide()`, and `PIANO_ROLL_WINDOW_COMMANDS`.

## Consequences

- Written notation and played performance sit side by side in the piano roll without duplicating score or sequence state.
- Players can inspect deviations at a glance in Written mode, switch to Played mode for micro-timing and duration edits, and reset any selection back to notation in one undo step.
