# 0435. Guitar Pro's sound switches as rig changes

- Status: Accepted
- Date: 2026-12-11

## Context

ADR-0433 reads the effect chain of the sound a Guitar Pro 6 to 8 track starts
with as its first rig. A `Sound` automation switches a track to another of its
sounds during the song (ADR-0208 keeps its program change), and rig changes
(ADR-0432) can now play a different rig from a place.

## Decision

1. **Each sound a track plays is a rig**, read as ADR-0433 reads the first:
   the start's first (the sound a `Sound` automation at the very start names,
   else the track's first), then each sound a later automation switches to, in
   the order met. A sound is one rig however often it is switched to. The rig's
   name is the sound's label (else its name).
2. **Each switch is a rig change** at its bar and position, as sound changes
   are placed (ADR-0208). Of two at a place the last written counts, and a
   switch to the sound already playing is no change.
3. **A sound with no pedal or amp is a rig with no block**, which passes the
   sound on as it comes, so a plain sound returns after a driven one. A track
   none of whose sounds holds a pedal or an amp gets no rig, as before.
4. **A track holds at most `kMaxRigs` (8) rigs.** The sounds beyond the eighth
   are not read, their switches are left out and the loss is told: `<track>:
   sounds beyond the 8th rig dropped`.
5. The sounds are found by key once for a track (a score holds thousands of
   switches in the stress tests), not by searching its list for each.

## Consequences

- The 147 public alphaTab files import with no failure: 47 gain rigs on 60
  tracks (68 rigs, 141 blocks), with 11 rig changes on 4 tracks and no sound
  beyond the eighth rig.
- `tests/corpus/gp/rig-chain.gp` gains a track that switches from a clean amp to
  a crunch sound and a plain one, and a track with eleven sounds.
