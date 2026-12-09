# 0387. The end of the mix in one module

- Status: Accepted
- Date: 2026-12-09

## Context

ADR-0287 put the tracks that playback and the offline render play behind one
track engine, and left how each mixes a block to each: until then a block's
mix was the tracks at their levels and the soft limiter. The mixing effects
(ADR-0340, ADR-0348) then added, after the tracks, the sends into the reverb
and delay buses, what comes back from them, the master's chain, the clicks
delayed as that chain delays the mix and a guard at full scale after a
limiter. Each of `Player` and `OfflineRenderer` wrote those steps out: the
same seven calls on `detail::Buses` (`used`, `feed`, `finish`,
`delaysClicks`, `clicks`, `addClicks`, `limited`) in the same order, then the
choice between `clip()` and `master()`, and each its own way of feeding the
buses (the player at the first track that sends, the render before its
threads). Only `audio.export matches playback` held the two together, and
the recording (ADR-0384) and the meters (ADR-0340, PR 11) were about to add
to both.

## Decision

- `detail::Buses` is the end of the mix, made once for both. A block opens
  with `open(n, sending)`, which silences the frames of each bus a track sends
  to in it and returns them; the tracks add themselves to the mix and to those
  frames, side by side if they like, since nothing else changes during the
  block; and `end(left, right, pieces, withMaster, mixPast)` does the rest in
  order: what each bus gives back, the master's chain, what goes past that
  chain (added by `mixPast` to the frames it is given, delayed as the chain
  delays the mix: the clicks, and a sound the master must not colour, such as
  the recording), and the soft limiter or, after a limiter, the guard at full
  scale, over all of it.
  The steps between are private.
- A track mixes along its mix changes through `mixTrackAlong()`, over the
  pieces of the block that say where it is in the song (`SongPiece`): the
  player's pieces (count-in, loop, pause) and the render's (held where it
  stops, `piecesOf()`) are the same thing.
- What only real time needs stays in `Player`: the faders read from atomics,
  a fader's move ramped over the block, the quiet tracks that stop running
  (ADR-0222), the count-in, the loop's handover. What only the render needs
  stays in `OfflineRenderer`: its threads, its pieces of 2048 frames, the
  frames dropped while the master's chain fills.
- A new source of sound in the mix and a new view of it (the meters) join
  through this module, not through each loop. The recording (ADR-0384), which
  the master's chain must not colour but its guard must bound, is added in
  `mixPast` beside the clicks, so it stays as late as the delayed mix.

## Consequences

- Tests reach the end of the mix through its interface (`tests/audio/
  test_track_engine.cpp`): buses opened and given back, clicks delayed after
  a limiter, the guard with and without the master.
- Not one sample of playback or of a render changes: `audio.export matches
  playback` and the renders' checks pass as they were.
- The player reads each track's fader before mixing rather than as it mixes
  it, to know which buses to open: the same reads, once a block.
