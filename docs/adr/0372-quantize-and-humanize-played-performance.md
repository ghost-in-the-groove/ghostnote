# 0372. Quantize and humanize played performance

- Status: Accepted
- Date: 2026-12-08

## Context

In Ghostnote's score model, [ADR-0303](0303-per-note-velocity.md) introduced
per-note `NoteVelocity` overrides and offsets, and
[ADR-0306](0306-played-start-and-length.md) introduced per-note `NoteTiming`
(`startOffset`, `playedLength` in 480-ppqn ticks) so played timing and velocity
can depart from written notation without altering the written score.

Batch piano roll editing needs core operations to quantize played attack starts
onto a musical grid (with partial strength and swing) and to humanize timing
and velocity across selected notes while preserving written notation, tied-chain
invariants, structural sharing, and single-step undo.

## Decision

1. **Checked batch APIs in `ghostnote_core` (`piano_roll.hpp`, `piano_roll.cpp`)**:
   - Add `QuantizeOptions` (`grid`, `strength`, `swing`) and
     `quantizePlayedStarts(song, refs, options)`.
   - Add `HumanizeOptions` (`amount`, `maxTimingTicks`, `maxVelocityDelta`,
     `seed`) and `humanizeRollNotes(song, refs, options)`.
   - Both validate options upfront (`std::invalid_argument` for non-positive
     `grid`, non-finite or out-of-range `[0, 1]` ratios, or out-of-range timing
     or velocity maxima). Empty `refs` returns a zero-copy no-op
     (`command == nullptr`); non-empty `refs` with no valid note in `song`
     refuses `Refusal::NothingAtCaret`.

2. **Tied-chain canonicalization and notation preservation**:
   - Valid `RollNoteRef`s resolve backward across `tiedFromPrevious` chains to
     their attack notes and are canonically sorted and deduplicated in
     `(track, staff, measure, voice, beat, note)` order before processing, so
     input selection order and duplicate or continuation references never change
     results or double-apply edits.
   - Written durations, rests, ties, and `NoteTiming::playedLength` are never
     modified. Played start offsets (`timing.startOffset`, clamped to
     `[-7680, +7680]`) are stored solely on each chain's attack note while tied
     continuations remain default `NoteTiming{}` (`ADR-0306`).
   - `quantizePlayedStarts()` snaps `writtenTick + startOffset` toward the
     nearest non-negative `grid` slot, adding `swing * (gridTicks / 3)` to odd
     slots whose grid pair fits completely within the measure (matching the 2:1
     triplet feel of `core::swung()` in [ADR-0104](0104-triplet-feel.md)), then
     interpolates by `strength`.
   - `humanizeRollNotes()` seeds a deterministic SplitMix64 generator from
     `(seed, track, staff, measure, voice, beat, note)` and draws two
     independent centered triangular samples (`u1 + u2 - 1` in `[-1, 1)`) per
     attack note. Timing shifts update only the attack note's `startOffset`;
     velocity deltas update every note in the tied chain consistently across
     `VelocityMode::Dynamic`, `VelocityMode::Offset` (normalizing zero offset
     back to `Dynamic`), and `VelocityMode::Value` (`1..127`) (`ADR-0303`).

3. **Atomic undo and copy-on-write sharing**:
   - Each call returns a single `Entry` (`"Quantize played starts"` or
     `"Humanize notes"`), copying only affected `Measure`s once
     (`SharedValue<Measure>`, [ADR-0051](0051-shared-measures.md)) and
     returning `command == nullptr` when zero notes change.

## Consequences

- Callers in the piano roll UI and CLI can drive deterministic quantize and
  humanize previews and commits directly from `ghostnote_core` with single-step
  undo and clean resets via `setRollNoteTiming()` and `setRollNoteVelocity()`.
- Because PRNG seeding uses only `seed` and each canonical attack `RollNoteRef`,
  reordering or deduplicating a selection produces bit-identical results across
  platforms.
