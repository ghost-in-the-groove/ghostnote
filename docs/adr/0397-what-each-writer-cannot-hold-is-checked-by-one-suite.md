# 0397. What each writer cannot hold is checked by one suite

- Status: Accepted
- Date: 2026-12-09

## Context

Each writer (the native file, MIDI, MusicXML) decides alone what it leaves out and
says so in the warnings it returns. Nothing listed the model's parts against the
writers, so a writer that said nothing about a part it dropped was found by reading
its code: MusicXML export was silent on track effects, bus effects, sends, effect
changes and played timing (ADR-0340, ADR-0306), and on named loops, layout settings
and the room before a beat, while MIDI export named most of them.

## Decision

`tests/io/test_writer_conformance.cpp` lists the parts of the model once, as
features: a song that uses one part (built on a small guitar song, in memory) and
how to see that part in a song read back. For each writer it exports the song,
reads it back, and requires that the feature either comes back or is named in the
writer's warnings; the native file has no warnings, so it must keep every feature.

- A part of the model that no feature uses fails the suite. The suite binds every
  member of the model's types (those of `Song`, `Track` and `Staff` through
  `core::Members`, their friend), so a member added does not compile until it is
  named there, and then fails until some feature gives it a value. Every key the
  native file writes for the rich song of the native tests
  (`tests/io/rich_song.hpp`) must also be one that some feature's song writes. A
  new part of the model joins by adding its feature, and each writer decides then.
- What only Ghostnote's own file holds beside the music (the tracks' icons and
  chosen colours, the attached recording) is named too, once for the song: the
  other writers say they leave it out.
- A feature that iterates an enumeration (accents, slides, harmonics, pedals,
  jumps, triplet feels, effect buses...) covers a new value of it by itself.
- Losses nobody has fixed are listed in `kKnownLosses`, a writer and a feature
  each, with the work that will fix them. A listed loss that is no longer one
  fails the suite, so the list only shrinks.
- Effects that leave the sound as it is (bypassed, or at settings that change
  nothing) are not features: `core::changesSound()` decides, as it does for MIDI.

The warnings MusicXML export gained are the same sentences MIDI export uses
("effects dropped", "reverb send dropped", "master effects dropped"), written by
`src/io/src/warnings.hpp` so that MIDI can call the same functions.

## Consequences

- A silent loss in a writer is a failing test, not something found by reading.
- Adding a part to the model costs one feature entry; leaving it out fails the
  suite, which is the point.
- Text tablature and Guitar Pro are read only, and the notation drawings (SVG, PDF)
  are not a file of the song; the suite covers them when they gain a writer.
