# 0429. Wah marks and the wah lane

- Status: Accepted
- Date: 2026-12-11

## Context

Milestone 9's wahs (ADR-0410, section 15, task 14) are two steps: the marks a
score carries for the wah pedal, then the effect they move. Guitar Pro writes
the marks as "o" (pedal open, toe down) and "+" (closed, heel down) over a
beat, and a file's mix tables may set the pedal too. Every import said "wah
dropped" (ADR-0277), because the model had no place for them.

## Decision

### 1. A beat's mark

`Wah` is `None`, `Open` or `Closed`, kept as `BeatEffects::wah`, written
`"wah":"open"` or `"wah":"closed"` in the native format and left out when
`None`. It is a mark of the beat, like the pedal or the breath, so a rest may
hold one: the pedal is where it was put whether or not anything sounds. A
beat split into tied parts keeps it on the first part. Nothing is migrated:
the format has no users yet (ADR-0410).

The mark holds until the next one. This is the whole of what the score says:
there are no intermediate positions, because neither Guitar Pro's marks nor
the sign over the staff have any.

### 2. Edited by a step

`wah <open|closed|none>` sets the caret's beat mark, one undo step, with the
same refusals as the other beat effects (a free slot has none). It is in the
compact notation as `wah=open` and `wah=closed`, and `find --technique wah`
matches it. The caret editor has `setWah` and `caretWah`, the effects palette
two tiles ("o" and "+") on fretted staves, and the command palette names them
("Wah open", "Wah closed").

### 3. Drawn

A technique lane over the beat, in notation and in tablature (one lane
between the strum and the tremolo, shared as the others are), holds the text
"o" or "+" at the beat's column. It costs nothing in a song without marks.

### 4. Files

- **Guitar Pro 3 to 7.** The beat's `<Wah>Open|Closed</Wah>` of Guitar Pro 6
  and 7 is read; a word it does not know leaves the beat unmarked. A Guitar
  Pro 4 and 5 mix table's wah value (0 closed to 100 open) is read as the
  nearer of the two marks; the table's "off" and "no change" leave the beat as
  it was. The "wah dropped" warning goes (ADR-0277 is updated). No writer
  exists for Guitar Pro.
- **MusicXML.** `<open/>` and `<stopped/>` in a note's `<technical>`, the
  brass mutes' marks, are the same signs, read into the beat and written on
  the beat's first note. A rest's mark has no place there and is dropped with
  the warning every effect on a rest gets. The reader's warning for technical
  marks it drops no longer lists these two.
- **MIDI.** The export warns that wah marks are dropped, as it does for the
  other marks it does not play.

### 5. The wah lane

`LaneSource::Wah` joins the notes lane (ADR-0427): `Sequence::scoreLane(track,
LaneSource::Wah)` is 1 from a mark that opens the pedal and 0 from one that
closes it, in the order the measures are played (measure repeats and every
voice and staff of the track included), held until the next mark. It stands at
the first mark's value from the start of the song, so the pedal is not
"closed" before it is first opened. A point is made only where the value
changes, none is gradual, and the lane is none for a track without marks. A
rig's parameter that follows it (`block-follow <track> <rig> <block>
<parameter> wah`) reads it as it reads the notes lane: the same samples however
the blocks are cut, in playback and in the render. A sequence builds the lane
only for a track whose rigs follow it; the rig reads each lane it is given by
source.

## Consequences

- Nothing a Guitar Pro file says about the pedal is lost, except the positions
  between open and closed, which become the nearer mark.
- The wah effect (the next task) takes its position from this lane, by hand,
  or from an auto-wah; no change to the model is needed for it.
- A song without marks pays nothing: no lane is built, no lane is drawn.
