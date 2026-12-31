# 0511. The pedal of a hi-hat moves while the hat rings

- Status: Accepted
- Date: 2026-12-29

## Context

ADR-0508 gave each hi-hat the place of its pedal as the stick lands, and said so: a
hat that rings closed only with another stroke. A drummer opens and closes it on the
sound itself, and electronic kits send controller 4 all along.

## Decision

- **`HatPedal::to`**, where the pedal has gone by the end of the note, from its value
  and evenly. Unset, it stays. The sign is still that of the stroke. It is written
  `hatPedalTo` in the song's file, `hat=20:127` in the compact text and
  `hat-pedal 20 127` as a step.
- **The sequence tells it a value at a time**, as events of a kind of their own
  (`EventKind::Pedal`), no closer than 5 ms, the last as the note ends and before its
  release. A roll shares the way out among its strokes.
- **The sampler changes the sample that rings** (`TrackSound::pedal()`): when the pedal
  leaves the range of a region (`loccN`, `hiccN`), the one recorded at the new opening,
  of the same key, velocity and take, takes over in 30 ms at equal power. A pedal strikes
  nothing, so what comes is never louder than what rang. Closing, the new sample is
  entered where it has died down to that level, past the 30 ms that are the stick's: the
  rest is how a hat so closed dies. Opening, it is entered at the time since the stroke
  and turned down to that level.
- **A kit without that opening rings on**, and so does the synthesizer's hat, which has
  one sound for each sign.
- **MIDI** has it both ways: the values of controller 4 between the stroke and the end of
  its note. Read, a move of less than 8 is the foot trembling. MusicXML has no place for it.
- **In the lane of the openings** a dashed line goes from each hat to where its pedal goes,
  and its menu has the hat close, open or stay.

## Alternatives

- One recording of a hat that closes for each speed: a kit would need them all, and none
  has them.
- A filter and a faster decay on the open sample: a closed hat is another sound, and the
  kit has it recorded.

## Consequences

The two samples are of two strokes: the change between them is heard as one more shimmer
of the metal, not as the plates touching. The sound of the plates closing, the foot's, is
still the stroke of the pedal's own key.
