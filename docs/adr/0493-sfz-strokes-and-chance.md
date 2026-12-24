# 0493. SFZ folders choose samples by stroke, and draw by chance once a voice

- Status: Proposed
- Date: 2026-12-24

## Context

The sampler already picks down, up, finger and second-finger recordings, and
alternates them where the score writes none (ADR-0472), but only for banks
whose regions carry an attack. An SFZ folder can tell strings apart
(ADR-0468) and has no way to say which of its samples is an upstroke. Two
takes of a note also repeat exactly: `amp_random`, `pitch_random`,
`delay_random` and `offset_random` are not played (ADR-0473, section 3.4).

## Decision

**So far** the four opcodes are read and bounded, and still counted as not
played, since the sampler draws none of them. The rest is proposed.

- **A controller labelled exactly `Stroke`** has the note's stroke as its
  value: 1 down, 2 up, 3 finger, 4 second finger. It is matched as
  `StringNumber` is and is a Ghostnote convention. Regions filter on it with
  `loccN` and `hiccN`; a library without the label plays as before.
- **Where the score writes none**, notes alternate by the rule the attacks
  already use, starting down, or with the finger when `set_ccN` is 3 or 4.
  Notes struck at one time share a stroke. A written one wins and the
  alternation goes on from it.
- **A stroke with no region** falls back to `set_ccN` on the same string, and
  only then does the note give up its string, trying both again. A technique's
  keyswitch is kept through all four tries, so its samples are never damped as
  if they were plain ones.
- **Chance is drawn once a voice**, when it starts, from the generator
  `lorand` uses, and only for an opcode above 0. `amp_random` adds 0 to its
  value in dB, as ARIA and Cakewalk do; `pitch_random` moves up or down by up
  to its value, as rgc:audio's and Cakewalk's players do; `offset_random` and
  `delay_random` add 0 to their value.
- **A voice waiting out its `delay_random` does not advance its sample**, and
  its glide goes on. Let go, choked or joined before it sounds, it ends at
  once; a `one_shot` still plays.
- **`reset()` starts the round robins and the generator again**, so a song
  played from its start and its export choose the same samples.

## Consequences

Each pass of a loop and each seek starts the same takes again, because the
player resets its sounds there. Two sampler tests expect the turns to go on
across `reset()` and change with this.

Every sound starts from one seed, so two tracks on one library with the same
notes draw the same numbers. Telling them apart needs a seed for each track.
