# 0299. Reversible measure slice inside Song

- Status: Accepted
- Date: 2026-12-07

## Context

`Song` already exposed `insertTrack()` and `takeTrack()` so `InsertTrack` and
`RemoveTrack` stay 5-line commands without `friend` access. By contrast,
`Song::removeMeasures()` returned `void` and relied on a private 3-argument
overload plus `friend class RemoveMeasures` in both `Track` and `Song`.
`RemoveMeasures` (`src/core/src/commands.cpp`) spanned 127 lines and 6
snapshot vectors, repeating ADR-0201 `TuningChange` carryover scans
(`removesTuningChange()`) and manually overwriting `Song::layouts_`,
`Track::layouts_`, `Track::mixChanges_`, and `Song::loops_` on undo while
preserving strong `std::bad_alloc` atomicity (`tests/core/check_measure_faults.cpp`).

## Decision

- Add an opaque `RemovedMeasures` type and `Song::takeMeasures()` /
  `Song::restoreMeasures()` to `src/core/include/ghostnote/core/song.hpp`,
  symmetric with `takeTrack()` / `insertTrack()`.
- `Song::removeMeasures()` and `Song::takeMeasures()` share one internal
  implementation (`removeMeasuresImpl()`), allocating nothing extra when the
  slice is discarded and capturing headers, shared measures, layout
  adjustments, mix changes, named loops, and only the ADR-0201 tuning
  carryover entries that changed when a snapshot is requested.
- `Song::restoreMeasures()` validates track/staff structure and allocates all
  measure slots and header capacity before moving anything out of
  `RemovedMeasures`, leaving both the song and `RemovedMeasures` unchanged on
  `std::bad_alloc` so undo can be retried.
- Remove `friend class RemoveMeasures` from both `Track` and `Song` and
  remove the private 3-argument `removeMeasures()` overload; `RemoveMeasures`
  holds one `RemovedMeasures` snapshot and delegates `apply()`, `revert()`,
  and `heldBytes()`.

## Consequences

- Structural invariants and strong exception safety for measure removal and
  restoration live in one place (`src/core/src/song.cpp`).
- `RemoveMeasures` shrinks from 127 lines and 6 snapshot members to a thin
  command matching `InsertTrack` / `RemoveTrack`.
