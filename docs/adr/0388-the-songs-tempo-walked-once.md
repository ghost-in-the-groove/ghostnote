# 0388. The song's tempo walked once

- Status: Accepted
- Date: 2026-12-09

## Context

Where a written measure starts in seconds, and where an offset into it falls,
depends on the song's start tempo, its tempo changes (gradual ones ramping to
the next, ADR-0082) and the fermatas that hold some of its beats (ADR-0085).
Three walks of that worked it out:

- `Song::secondsAt()` in core, from the start of the song for every call;
- the `TempoMap` of `src/audio/src/sequence.cpp`, one pass into segments per
  measure, which `Sequence` reads for every note and change;
- `computeWrittenMeasureBoundaries()` in `src/audio/src/recording_sync.cpp`,
  145 lines that copied the sequence's walk to get the measures' starts in one
  pass, because `secondsAt()` is a walk per call (ADR-0381 said it did not
  duplicate the sequencer; it did).

A tempo feature (a new kind of change, a fermata rule) had to be written in
the three, and one test held the copy to the first.

## Decision

- `core::TempoMap` (`core/tempo_map.hpp`) is the walk: made from a song and a
  speed in one pass, it gives the seconds an offset into a measure takes
  (`secondsInto()`), each measure's segments, and where each written measure
  starts (`measureStarts()`). It is the sequence's walk moved as it was, so the
  seconds do not change.
- `Sequence` and `RecordingSyncMap` read it; the copy in the sync map is gone.
- `Song::secondsAt()` stays a walk of its own for now: it answers one place
  without building segments, and its file is being changed elsewhere. When it
  is next changed, it can read a `TempoMap` as well.

## Consequences

- The tempo map is tested in core against `Song::secondsAt()` through ramps,
  a meter change, a step change inside a measure and a fermata, and at another
  speed; the sync map's tests keep only what it does with its anchors.
- Not one second of a sequence changes; the sync map's boundaries are computed
  by the same arithmetic as before.
