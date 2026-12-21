# 0468. Let an SFZ instrument choose samples by tablature string

- Status: Proposed
- Date: 2026-12-20

## Context

The dry comparison in ADR-0467 alternates two positions for E4. The
sequencer knows the string, but an SFZ sound used to receive the same MIDI
key and velocity at both positions. Guessing a fret from pitch would lose
the player's choice, especially after changing tuning or fitting a capo.

## Decision

Carry the string on the attack through playback, export, program changes,
drive, octave layers and the held notes restored on a seek. Use the existing
one-based tab numbering. Zero means no position. A sound that has no use
for this information can keep its existing attack.

An SFZ instrument can opt in by labelling a controller exactly
`StringNumber`. Use the lowest such controller for the note's string on
fretted instruments. This is a Ghostnote convention. Regions select a
string with the usual controller ranges. Preserve that selection on
release and joined notes. If no attack region responds, try the controller
default. Other voices retain their own choice.

## Consequences

The MIDI velocity fits in 16 bits. The extra string fits in the same event
storage (32 bytes in the sequence and 24 at the engine on 64-bit targets).
The sampler reads controller labels once when loading. No controller or
sample lookup by name runs in the callback.

This does not separate simultaneous unisons that the sequencer already
combines by key. The string selector concerns playback and audio export.
It does not add MIDI output events or establish parity with any vendor bank.
