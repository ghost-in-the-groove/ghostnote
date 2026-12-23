# 0399. Whether a song is well formed, answered in core

- Status: Accepted
- Date: 2026-12-09

## Context

A song can be wrong in two ways. Its music can be inconsistent: a voice that
does not fill its measure, a fret that does not sound its note. `validate()`
in core answers that, and such a song still saves and opens. Or its structure
can be broken: a value outside its range (a room, a trill, a fret, a
velocity), a change at an offset outside its measure or out of order, text
that is not UTF-8, a staff with fewer measures than the song. Such a song
cannot be saved as a `.ghost` file and opened again.

The second answer lived in io, as `detail::validateImportedSong()` in
`src/io/src/song_invariants.cpp` (769 lines), called once by every reader
(ADR-0360). Only a reader could ask it:

- core's edits, the CLI and the app could not ask whether what they made would
  open again, and their tests could not assert it;
- core's ranges were restated by hand where values are read or written:
  `Beat::kMinRoom`/`kMaxRoom` at 9 places, `Trill::kMaxSemitones` at 11 with 4
  different rules, the tempo range at 13;
- the rules drifted: core and `.ghost` hold a trill to a lower note (ADR-0090),
  compact notation wrote one as `tr=-2` but read only 1 to 12, so a measure
  with one did not read back as it was written, which compact notation
  promises.

## Decision

- `core::malformation(song)` (`ghostnote/core/well_formed.hpp`) answers whether
  a song is well formed: the first broken invariant and where it is (e.g.
  "track 1 staff 1 measure 2 room 99 is out of range"), or nullopt. It is the
  same single walk the readers ran, moved: ranges, offsets (inside their
  measure, in order, at most `kMaxOffsetDenominator` = 2^22 parts of a whole
  note), text (valid UTF-8, `core/utf8.hpp`) and structure. It sits beside
  `validate()`: musical issues are not malformations, and a well-formed song
  may have them.
- io keeps what belongs to a format. `detail::finishImport()` asks core and
  turns an answer into the `FormatError` "<format>: invalid song invariant:
  <answer>", as before; the messages are unchanged. `song_invariants.*` are
  gone; io's `utf8.hpp` keeps the repair of bad text that readers do and
  takes the check from core.
- Ranges are stated once in core, next to their limits, and the checks use
  them: `Tempo::inRange(bpm)`, `Trill::inRange(semitones)` (0 is no trill)
  and `Beat::roomInRange(quarters)`. A place that needs a trill asks for
  `semitones != 0 && Trill::inRange(semitones)`. Formats that cannot hold a
  value say so: MusicXML trills go up, so its writer warns when it writes a
  trill to a lower note as one to the next step up (ADR-0090), and its reader
  reads only trills up.
- Compact notation reads what it writes: `tr=` takes 1 to 12 semitones up or
  down, as the `trill` edit step does.

## Consequences

- An edit's test can assert that its result opens again
  (`malformation(song) == nullopt`) without io.
- A new invariant goes into core's walk once, and every reader holds what it
  reads to it.
- The walk costs what it cost in io: one pass over the song, a measure shared
  by several places checked once while it is among the recent ones, nothing
  allocated unless something is wrong.
- The most a song holds (tracks, staves, measures, beats, notes) is stated in
  `well_formed.hpp` and is part of being well formed; the readers' budgets
  take their numbers from it.
- `io::saveNative()` asks before it writes, so a song that would not open
  again is refused and the file on disk is left as it was.
- The limits a person can reach by editing, tracks and measures (also over
  all the staves), are refused at the edit: `insertTrack()`,
  `insertMeasures()` and `makePaste()` throw, so that work is never done on a
  song that cannot be saved. Notes and beats per measure are left to the check
  at save.
