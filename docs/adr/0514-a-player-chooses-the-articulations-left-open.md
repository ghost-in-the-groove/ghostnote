# 0514. A player chooses the articulations the score leaves open

- Status: Accepted
- Date: 2026-12-29

## Context

A drummer who plays eighths on the hi-hat strikes its edge with the shoulder of the
stick on the beat and its top with the tip between. The score writes one sign for
both, and a sampled kit has a recording of each (ADR-0507) that only a note written
on that key plays. A guitarist shakes the note that lasts, written or not. The owner
asked for playback to choose these by itself, apart from the human touch (ADR-0513),
because it changes which sound is heard and not only how.

## Decision

**A second switch**, `Track::smartArticulations()`, off at first: in the track's
panel, as the step `smart-articulations <i> <on|off>` and saved as
`"smartArticulations"`. It shows only where there is something to choose
(`core::choosesArticulations()`): drums, guitars, fretless basses and sitars.

**On drums** `core::Performer` says where each stroke lands (`core::DrumPlace`):

- the closed hi-hat on its edge on the beat and on its top between. All of it on top
  when the measure is soft, under velocity 65, or too quick for one hand, under 0.13 s
  between most strokes; otherwise all of it on the edge from velocity 105. An accent is on
  the edge and a ghost on top in any measure;
- a snare on a beat, from velocity 112 on and where a hi-hat or a ride keeps time, takes
  the rim, and a ghost or a stroke under 50 leaves the middle.

The measure decides for the hi-hat, not the stroke, so that two at velocities 64 and
66 do not jump from one sound to another.

**On those strings** the last of the longest notes of a measure has a slight vibrato,
when it sounds for 0.7 s or more, is fretted and has nothing written on it, and its
measure has no other note while it lasts and none that is let ring.
The piano roll draws its pitch as it is played.

**What is written stays**: a hi-hat that says how far open it is, a note on a key of
the kit's own, a mark on the note.

**The place goes with the strike**, as an `Attack` beside those of the strings
(`HatEdge`, `Rimshot`, `OffCentre`). A sampled kit plays the key it names for it, by the
labels ADR-0507 reads, with the hi-hat closed on both. Whatever has no such key, another
kit, a SoundFont or the synthesizer, plays the drum as it did. MIDI has no number for the
edge of a closed hi-hat, so a file as it sounds has the drum's own.

## Alternatives

- Taking turns between the two samples whatever the beat, as takes do: it is the beat
  that a drummer marks.
- Writing the articulations into the score: they would be marks nobody wrote, to be
  taken out one by one. A command could do it for whoever wants them printed.
- Choosing more: cross-sticks, ghost notes, half-open hats, muted strings. Those
  change the music, and stay with who writes it.

## Consequences

An instrument with other places to choose from needs a name for each and one rule. A
bank of strings recorded with a vibrato on its plain notes would have two at once, and is
better played with the switch off.
