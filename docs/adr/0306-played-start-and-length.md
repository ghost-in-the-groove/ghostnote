# 0306. Per-note played start and length

- Status: Accepted
- Date: 2026-12-08

## Context

In Ghostnote's score model (`NoteEffects`), a note's attack time and sounding
duration follow its written beat offset, written tied duration, articulations
(`staccato`, `staccatissimo`, `tenuto`, `breath`, `letRing`, [ADR-0022](0022-articulations-in-playback.md)),
and tempo/swing maps ([ADR-0017](0017-timing-in-audio.md), [ADR-0104](0104-triplet-feel.md)).
Expressive humanization, pocket timing, and unquantized MIDI performances need
per-note played start offsets and sounding lengths that differ from the written
score without changing written notation (`docs/roadmap.md`, "A played start and
length apart from the written ones").

## Decision

1. **Compact 4-byte representation in `NoteEffects` (`effects.hpp`)**:
   - Add `NoteTiming` (`std::int16_t startOffset = 0`, `std::uint16_t playedLength = 0`)
     in 480-ppqn ticks (`kTicksPerQuarter = 480`, `kTicksPerWhole = 1920`).
   - `startOffset` shifts the attack earlier (`< 0`) or later (`> 0`) within
     `[-7680, +7680]` ticks (`±4` whole notes).
   - `playedLength == 0` follows written length and written articulations
     (`staccato`, `staccatissimo`, `tenuto`, `breath`, `letRing`); `playedLength`
     in `1..61440` ticks (`32` whole notes) gives an explicit played duration
     that overrides those written articulations.
   - `validation.cpp` (`continuationOf()`) and `piano_roll.cpp`
     (`continuationNoteEffects()`) keep `timing` default `{}` on tied
     continuations so only the attack note carries played timing.
   - `song_invariants.cpp` checks `fx.timing.isValid()` on both beat notes and
     grace notes with zero branch overhead when default.
2. **Checked core editing (`entry.{hpp,cpp}`, `piano_roll.{hpp,cpp}`)**:
   - Add `setNoteTiming()`, `noteTimingAt()`, and `setRollNoteTiming()`,
     validating `NoteTiming` ranges (`std::invalid_argument` when out of range),
     walking back from tied continuations to the chain's attack note so only
     the attack carries `timing` and continuations remain default `{}`,
     returning `command == nullptr` when unchanged with `SharedValue<Measure>`
     structural sharing, and refusing `NothingAtCaret` when no note is
     addressed.
   - Preserve `NoteEffects::timing` on the attack note across `moveRollNote()`
     and `resizeRollNote()`.
3. **Audio sequencing (`sequence.hpp`, `sequence.cpp`)**:
   - Place `core::NoteTiming timingOverride{}` inside `audio::PlayedNote` right
     after `note` so it fills existing padding and keeps `sizeof(PlayedNote) == 64`
     ([ADR-0211](0211-a-played-note-knows-where-it-is-written.md)).
   - Keep the existing fast path when `!timingOverride.isCustom()`.
   - When `timingOverride.isCustom()` (for both beat notes and grace notes):
     shift the written offset by `startOffsetWholes()`, resolving across
     preceding/following played measure boundaries (`k`) via `tempo.secondsInto()`,
     clamping at song start (`>= 0.0`) and extrapolating past song end while
     extending `Sequence::duration()`; reorder played notes when `hasStartOffset()`;
     use `playedLengthWholes()` when `hasPlayedLength()` (overriding `staccato`,
     `staccatissimo`, `tenuto`, `breath`, and `letRing`, and keeping the note
     out of the `letRing` ringing map), otherwise keep `heldLength()` and `letRing`;
     and size tremolo, trill, ornament, and pitch lines to the effective played
     span.
4. **Native `.ghost` format and CLI (`native_format.cpp`, `audio_commands.cpp`, `edit_steps.cpp`, `compact_notation.cpp`)**:
   - Write `"timing": { ... }` (`"startOffset"` if non-zero, `"playedLength"` if
     positive) inside note `"effects"` only when `timing.isCustom()`, keeping
     existing `.ghost` files byte-for-byte identical and `formatVersion` at 1
     ([ADR-0139](0139-a-song-from-a-newer-ghostnote-says-what-it-may-lose.md)),
     with strict type/range validation on read for notes and grace notes.
   - Expose `"startOffset"` / `"playedLength"` in `ghostnote-cli sequence --notes --json`
     and `(start +N)` / `(len N)` / `(start -N len M)` in text when custom;
     add `timing start <+n|-n|0>`, `timing length <1..61440|written>`, and
     `timing written` to `ghostnote-cli edit`; and round-trip `off=<+n|-n>` and
     `plen=<1..61440>` in compact notation ([ADR-0231](0231-write-and-read-in-one-compact-notation.md)).

## Consequences

- Every note and grace note can play earlier or later than written and hold its
  own duration without disturbing written notation or inflating `PlayedNote`
  beyond 64 bytes.
- Later UI and foreign-format work can build directly on `NoteTiming`,
  `setRollNoteTiming()`, and `PlayedNote::timingOverride`.
