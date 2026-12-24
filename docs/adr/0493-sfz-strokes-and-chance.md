# 0493. SFZ folders choose samples by stroke, and draw by chance once a voice

- Status: Accepted
- Date: 2026-12-24

## Context

The sampler already picks down, up, finger and second-finger recordings, and
alternates them where the score writes none (ADR-0472), but only for banks
whose regions carry an attack. An SFZ folder can tell strings apart
(ADR-0468) and had no way to say which of its samples is an upstroke. Two
takes of a note also repeated exactly: `amp_random`, `pitch_random` and
`offset_random` were not played (ADR-0473, section 3.4).

## Decision

- **A controller labelled exactly `Stroke`** has the note's stroke as its
  value on fretted instruments: 1 down, 2 up, 3 finger, 4 second finger. It
  is matched as `StringNumber` is and is a Ghostnote convention. Regions
  filter on it with `loccN` and `hiccN`; a library without the label plays as
  before.
- **Where the score writes none**, notes alternate by the rule the attacks
  already use, starting down, or with the finger when `set_ccN` is 3 or more.
  Notes struck at one time share a stroke. A written down or up wins and the
  alternation goes on from it. Slaps, pops and taps are a finger's.
- **A stroke with no region** falls back to `set_ccN` on the same string, and
  only then does the note give up its string, trying both again. A technique's
  keyswitch is kept through all four tries, so its samples are never damped as
  if they were plain ones.
- **A joined note and a release keep the stroke** of the note they follow. A
  joined note has no second try: legato regions that choose by stroke name
  them all.
- **Chance is drawn once a voice**, when it starts, from the generator
  `lorand` uses, and only for an opcode above 0. `amp_random` adds 0 to its
  value in dB, as ARIA and Cakewalk do; `pitch_random` moves up or down by up
  to its value, as rgc:audio's and Cakewalk's players do; `offset_random` adds
  0 to its value in frames.

## Consequences

`delay` and `delay_random` are still counted as not played: a voice that waits
must end cleanly when it is let go, choked or joined before it sounds.

The generator goes on across `reset()`, as it did for `lorand`, so a song
played twice draws other numbers. Every sound also starts from one seed, so
two tracks on one library with the same notes draw the same ones. Both need a
seed for each track (SL-09).
