# 0297. A track's mix changes asked and settled in core

- Status: Accepted
- Date: 2026-12-07

## Context

A track's volume, pan and sound change during the song as one list in order,
`Track::mixChanges()` (ADR-0191, ADR-0208). The list was all that callers had,
so each answered its own questions about it:

- Filtering by parameter, searching a measure with `equal_range`, and
  unrolling the list in play order. The unrolling was written in the
  sequencer and twice in MIDI export.
- Comparing two versions' sound changes. This was done twice: by the undo
  command, and by the layout that redraws their measures.
- Reading the value or program in force at a place. The interpolated mix value
  lived only in the app, in a file that includes Qt headers; CLI compact
  notation and MusicXML export walked or searched the raw list themselves.

The four importers also each settled what their format gives with their own
copy of the same rules. Those copies had drifted apart in three ways that no
ADR or test asked for (`docs/architecture-review.md`, candidates 3, 4 and 28):

1. **MIDI applied "the last at a place counts" after dropping a change that
   repeats the value in force.** Two volumes at one place, the second equal to
   the volume before them, left a change that changes nothing. ADR-0191 says
   the opposite order.
2. **The drum-track warning had other conditions in MusicXML.** MusicXML warned
   only for a program that would have played something other than the kit,
   after the start. Guitar Pro and MIDI warned for every program, and MIDI with
   another text ("program changes dropped").
3. **Guitar Pro 3 to 5 did not apply ADR-0208's "a program at the very start is
   the instrument's".** A mix table on the first beat became a sound change at
   the start. The same went for its volume and balance.

The piano roll's volume and pan lanes (`docs/roadmap.md`) are the next code to
read and edit these changes. They should not add another copy of these queries.

## Decision

**Questions in core.** `ghostnote/core/mix_changes.hpp` answers the questions
callers asked of the raw list:

| Question | Function |
|---|---|
| A parameter's changes | `changesOf()` |
| A measure's changes | `changesIn()` |
| Whether a track changes a parameter, or its volume or pan | `hasChanges()`, `hasLevelChanges()` |
| The value before the first change | `startValue()` |
| The value at a place, as written | `mixValueAt()` |
| The program in force just before a place | `programBefore()` |
| Where each change is, in whole notes | `writtenPlaces()` |
| Each change, every time its measure is played | `forEachPlayed()` |
| Whether two versions differ in sound changes, and where | `sameSoundChanges()`, `soundChangeMeasures()` |

- The list stays as it is: one vector in order, set by `Song::setMixChanges()`.
  Callers ask these questions of it.
- Questions that return a view (`changesOf()`) or a piece of the list
  (`changesIn()`) copy nothing.
- `forEachPlayed()` walks a track's changes in play order without building a
  list.
- The sequencer, MIDI and MusicXML export, the layout, the undo command, CLI
  compact notation, and the app's song panel, caret and `ScoreDocument` all
  use these questions now. The sequencer's own `mixValueAt()` in seconds stays:
  playback reads its precomputed points, not the song.

**One rule to settle what a file gives.** Each importer translates its format
into raw changes, each with a place and a value, in the order the file gives
them. `settleMixChanges()` then turns that list into what the song holds:

- A change outside the song's measures changes nothing. That is a change past
  the last measure, or before the start or past the end of its own.
- Of several changes of one parameter at one place, the last one read counts.
  This comes first.
- A change at the very start of the song is the track's own. A volume or pan
  sets its mix, and a program sets its instrument's program. A gradual one
  also sets it, and stays to move on from there.
- A sudden change that leaves the value in force as it was is none. The
  exceptions:
  - The change before it of its parameter is gradual: it is where that ramp
    arrives.
  - The format asks to keep it (`MixSettling::keepRepeatedLevels`). Only
    Guitar Pro asks this, for volume and pan, as ADR-0194 reads its mix
    tables.
- A drum track plays its kit, so its program changes go. Those after the start
  that name another program than the kit's are listed. Each importer says them
  as "instrument changes dropped", the one text for every format.

The importers apply the result through one internal step, `detail::settleMix()`
in `src/io`. It sets the track's mix and program, gives the song the changes,
and adds the warnings. What belongs to a format stays in its reader:

- MIDI's ticks, and "after the channel's first note".
- MusicXML's sound at or past a measure's end, which counts at the start of
  the next.
- Guitar Pro 6 to 8's automations and sounds.
- Guitar Pro 3 to 5's transitions (ADR-0194).

The native format is not settled. It reads strictly, as before (ADR-0191).

**The three differences.** They are decided as above, which is the same for
every format:

1. MIDI keeps the last change at a place, then drops it if it repeats the value
   in force.
2. A drum track warns only for a program that would have played something
   other than the kit, after the start, with the text "instrument changes
   dropped".
3. In Guitar Pro 3 to 5, a mix table on the first beat sets the track's
   instrument, volume and balance, as in the other formats.

## Consequences

- The lanes of the lower panel, and any later reader or editor of these
  changes, ask core. They do not search the list.
- A new mix parameter is added in one place for reading and one for settling.
  It is no longer spread across six modules.
- Imports change only where the differences were, covered by the new
  characterization files and snapshots:
  - `midi/mix-changes.mid` and `musicxml/mix-changes.musicxml`: MIDI's pan at
    the very start is now the track's own; a volume that repeated the one in
    force is gone; only the non-kit drum change warns.
  - `gp/quartet.gp4`: its drum instrument warning now comes after the
    transition warning.
  - `gp/start-mix.gp5`: covers the Guitar Pro 3 to 5 start and drum warning.
  - Every other snapshot is unchanged.
- How the song plays is unchanged: a change at the very start and the track's
  own value sound the same.
- An import holds each track's raw changes until they are settled in a single
  linear pass per track, adding negligible time and memory beside the notes.
- ADR-0191 and ADR-0208 state these rules format by format. Where they differ
  from this ADR, this ADR applies: the MIDI warning's text, and the Guitar Pro
  3 to 5 start.
