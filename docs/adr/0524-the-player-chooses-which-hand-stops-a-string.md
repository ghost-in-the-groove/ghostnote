# 0524. The player chooses which hand stops a string

- Status: Accepted
- Date: 2026-12-31

## Context

Every note of a sampled guitar ended as if the fretting finger left it: cut in the library's
release, with the noise of the finger over it. An open string has no finger to leave it, and an
open chord before a rest is stopped by the palm of the picking hand, at once and with a low thud.

## Decision

- **The sequence says which hand** (`PlayedNote::palmed`), from the notes alone. A string struck
  again, tied or left to ring is stopped by none. A fretted note is left by its finger. An open
  string or a natural harmonic before a rest is stopped by the palm, and all of its chord with it,
  at the same moment. With other strings that go on it is a finger, as the palm would stop those
  too. As the music moves to other strings, the palm rests on the thicker ones and a finger
  touches the thinner. A palm mute has the palm on it already.
- **Under the palm** a region with `palm_loss` and `palm_damp` (ADR-0523) loses 600 dB a second
  over the first, and its highs the second more. The finger is not heard.
- **The palm is heard as it lands** where the library has a `trigger=release` keyswitch labelled
  `HandDown`: once for a whole chord, and not after a palm mute.

## Alternatives

- A mark in the score for each: guitarists do not write it, and the notes nearly always say it.
- The palm for every rest: a fretted note is left by its finger, which is there already.
- The sound of the landing for each string: one hand lands, and six of them were too loud.
- A label with "palm" in it: `techniques()` takes such a key for the library's palm mutes.

## Consequences

- Where the next note comes at once its stroke hides the ending, whichever hand it was.
- The notes of a strummed open chord before a rest end together, on any library, up to 0.1 s
  sooner than one after another.
- 600 dB a second is a choice, a little faster than a finger: no recording of it was found.
- A library without those numbers sounds as before but for the ends of those chords.
