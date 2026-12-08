# 0374. Played timing in MIDI import and export

- Status: Accepted
- Date: 2026-12-08

## Context

[ADR-0306](0306-played-start-and-length.md) introduced `core::NoteTiming`
(`startOffset` in `[-7680, +7680]` and `playedLength` in `[0, 61440]` at
480 ppqn) so each note can play earlier or later than written and hold its own
sounding duration without altering written notation.

Standard MIDI import (`midi_import.cpp`) already infers a written rhythm grid
(`Grids::snap()`, `assignVoices()`, `spellRhythm()`), while Standard MIDI export
(`midi_export.cpp`) wrote `NoteOn` and `NoteOff` exclusively from the swung
written `SoundingNote::start` and `SoundingNote::length`. Consequently,
unquantized MIDI recordings lost their micro-timing and sounding lengths on
import, and edited `NoteTiming` offsets/lengths were not preserved on MIDI
export.

## Decision

1. **MIDI import (`midi_import.cpp`)**:
   - Carry each `RawNote`'s `start` and `end` ticks through `PlacedNote` and
     `Struck` into `writeVoice()`.
   - Preserve `NoteEffects::timing.startOffset` by comparing the raw MIDI onset
     `Fraction(rawStartTick, 4 * division)` against the snapped written onset
     `writtenStartWhole` while keeping written notation (`Measure`, `Beat`,
     `Duration`) on the snapped grid:
     - On exact grid matches (`exactTickMatch()`), leave `startOffset = 0` with
       no floating-point conversion or heap allocation.
     - Otherwise round `(rawStartWhole - writtenStartWhole)` to 480-ppqn ticks
       and clamp to `[-7680, +7680]`.
   - Preserve `NoteEffects::timing.playedLength` on non-percussion tracks by
     comparing raw sounding duration `(rawEndTick - rawStartTick)` scaled to
     480-ppqn ticks against the final assembled tied note's written length
     (`chord.end - chord.start`), setting `playedLength` clamped to `[1, 61440]`
     only when `rawLenTicks > 0 && rawLenTicks != writtenLenTicks` (with a fast
     exact-match check before rounding).
   - Keep `playedLength = 0` on percussion tracks so drum hits retain their
     `startOffset` without artificial note-off duration differences.
   - Maintain the [ADR-0306](0306-played-start-and-length.md) tied-chain
     invariant: attach `NoteEffects::timing` only to the first (attack) note
     where `!tied`, leaving default `NoteTiming{}` on all `tiedFromPrevious`
     continuations.
   - If an attack just before the song ends snaps to the final barline, put
     its written beat on the last grid point and keep the raw onset through
     the timing offset.

2. **MIDI export (`midi_export.cpp`)**:
   - Use the same timing projection for single-channel and string-channel
     export. Notes without a played timing override keep the existing swung
     written positions.
   - For an override, shift the written attack and choose its duration before
     applying swing on each endpoint. Resolve crossings in playback order,
     including when an early attack lands before a repeat jump. Clamp at the
     start of the song and extend End-of-Track to include moved note-offs.
   - On a string channel, process pitch bends and slide targets in played
     onset order when timing edits move the notes. When notes overlap, the
     newest attack takes over the channel's pitch bend.

## Consequences

- Unquantized MIDI imports retain both readable quantized notation and the
  original played micro-timing and sounding lengths, and songs edited with
  per-note `NoteTiming` round-trip through MIDI export and re-import.
- On-grid MIDI files and songs without custom `NoteTiming` keep identical
  import models and byte-for-byte identical MIDI exports with negligible overhead.
- Unquantized MIDI corpus snapshots (such as `played-piano.json`) now capture
  their raw played start offsets and sounding lengths.
