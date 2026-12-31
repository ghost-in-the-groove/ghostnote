# 0498. A fretted note's vibrato comes in late and opens little by little

- Status: Accepted
- Date: 2026-12-26

## Context

Vibrato began with the note, at its full width (ADR-0023). A player reaches the
note first and shakes it once it is there. With a bend the difference is
plainest: the pitch wavered while it was still on its way up, which no hand does
and which hides the note the bend goes to.

## Decision

On a fretted staff `pitchLine()` holds the vibrato back and then opens it:

| | When it starts | How long it takes to open |
|---|---|---|
| With a bend | When the bend first reaches its highest point | 0.5 s, or half of what is left of the note |
| Without one, or bent before the stroke | 0.2 s into the note, or a quarter of a shorter one | The same |

It never starts after three quarters of the note, so that a bend as long as its
note still shakes at the end. Its rate and its width once open are those of
ADR-0023, and a vibrato with the bar (ADR-0478) does the same.

The score says nothing new: playback, the piano roll and the MIDI export ask the
one function, and they hear, draw and write the same line.

## Alternatives

- A setting for the whole app, or one for each track: the times follow from the
  note, and a control would be there to mend a default that sounds wrong. A track
  can have one later without changing this.
- A start in full after the wait: it is heard as a second event in the note.
- The same for every instrument: a voice, a violin and an organ's tremulant each
  have ways of their own. They keep the vibrato of ADR-0023 until someone listens.

## Consequences

Every song with a vibrato on a fretted staff sounds different, and so does its
MIDI file.

The times were chosen by how the instrument is played, not measured from
recordings: `kVibratoWait` and `kVibratoOpens` are the two to change after
listening.
