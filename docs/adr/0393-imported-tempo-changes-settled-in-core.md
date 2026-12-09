# 0393. Imported tempo changes settled by one rule in core

- Status: Accepted
- Date: 2026-12-09

## Context

A song's tempo changes live in each measure's header,
`MeasureHeader::tempoChanges`, with the song's start tempo beside them
(ADR-0042, ADR-0082). Four importers filled that list: Guitar Pro 6 to 8,
Guitar Pro 3 to 5, MusicXML and MIDI. Each pushed into it with its own copy of
the same rules: in order of place, one change per place, the value checked
against the range a tempo holds, and a change at the very start taken as the
start tempo. The copies had drifted apart:

1. **A tempo out of range.** Guitar Pro and MusicXML dropped it with a warning
   (MusicXML spelt it "BPM", the others "bpm"); MIDI clamped it silently.
2. **Several at one place.** Guitar Pro 6 to 8 took the last one whole, but a
   sudden one after a gradual one at the very start left the gradual change in
   place with the first tempo while the start tempo took the second. MusicXML
   took the last tempo and made the change gradual when any mark there was.
3. **A gradual change with no tempo of its own** (MusicXML's "rit." words)
   took the tempo in force, worked out by the reader itself.

ADR-0297 settled a track's mix changes with one rule in core. Tempo changes
had the same shape and no rule.

## Decision

Each importer translates its format into raw changes, each with a measure, an
offset, the beats a minute as written (in range or not, or none), its beat
unit and whether it is gradual, in the order the file gives them.
`core::settleTempoChanges()` (`ghostnote/core/tempo_changes.hpp`) turns that
list into the song's start tempo and each measure's changes. The importers
apply the result through one internal step, `detail::settleTempos()` in
`src/io`, which also says what was clamped or dropped. The rule, for every
format:

- A change at the very start of the first measure sets the song's start
  tempo. A gradual one sets it and stays, moving on from there.
- A change elsewhere outside the song's measures (past its last measure, or
  before the start or past the end of its own) changes nothing.
- A tempo that is no speed (zero, negative or not a number) is dropped, said
  as "tempos without a speed dropped". **A tempo outside 10 to 999 bpm is
  clamped** to the nearest the song holds, said as "tempos outside 10-999 bpm
  clamped". Clamping keeps the change where the file put it, and the nearest
  tempo is closer to what the file asks than the one in force before it.
- Of several at one place, the last tempo read counts, and the change is
  gradual when any read there is: a format may write a ramp's words and its
  tempo apart.
- A change with no tempo of its own takes the tempo in force there.
- A change that repeats the tempo in force stays. The score draws nothing for
  it (ADR-0042), and dropping it would change what the file wrote for no gain.

What belongs to a format stays in its reader:

- Guitar Pro 6 to 8's automation position, a share of its bar.
- Guitar Pro 3 to 5's header tempo, read as a change at the very start that a
  mix table there replaces, and its tempo transitions, still written as sudden
  changes with their own warning.
- MusicXML's metronome marks, sounds and ramp words, and only the first part's
  count, as for the other song-wide marks.
- MIDI's ticks, and "after the last note" for tempos past the end.

The native format is not settled: it reads strictly, as before.

## Consequences

- A tempo out of range in a Guitar Pro or MusicXML file now gives a change at
  10 or 999 bpm, where it gave none. A MIDI file's is said where it was silent.
  Every corpus file is in range, so the snapshots do not change.
- MusicXML no longer warns once per part for a tempo only the first part's
  reading uses.
- The tempo warnings of MusicXML come after the part warnings, as the mix
  warnings do.
- A new importer, or the text tablature reader if it gains tempo changes, hands
  core raw changes and gets the same rule.
- An import holds its raw tempo changes until they are settled in one sort and
  one pass, beside the notes negligible in time and memory.
- Tests: `core.Tempo changes settled: ...` for the rule; one import test per
  format pins the clamp and the warning.
