# 0392. The recording's sync map built from the song, asked one way

- Status: Accepted
- Date: 2026-12-09

## Context

ADR-0381 projected the recording's anchors "onto any played `Sequence`". The
map took a whole sequence but read only its played measures, and its interface
allowed two readings of time:

- the player, the offline renderer and the command line asked in seconds of
  the song at its written tempo, with the practice speed beside, so at any
  speed but 100 % each built a second `Sequence` at full speed to feed the map
  (the app on the interface thread, on every edit that changes the sound while
  a recording is attached: 22 to 30 ms and 20.5 MB on the large song, held
  beside the document's own sequence);
- the recording lane built the map on the scaled sequence and asked it in
  played seconds with speed 1, or 1 / speed for the stretch rate.

The player cannot pass the sequence it plays: the speed trainer changes speed
on the audio thread. And `RecordingPlayback` itself mixed the readings: it was
handed written-tempo seconds, but moved through a block, and into the
recording after the silence before it, in output seconds, as if the speed were
1. A block longer than one stretch chunk, or the recording starting inside a
block, read the wrong place at any speed but 100 %.

## Decision

- `core::TempoMap::forEachPlayedMeasure()` plays the measures of
  `Song::playOrder()` one after another at the map's speed: the loop
  `Sequence` used for its played measures, now shared.
- `RecordingSyncMap(song, syncPoints, referenceA4Hz)` is built from the song
  alone, through that walk at the written tempo. No caller builds a sequence
  for it.
- It is asked one way: `at(seconds, speed)` in seconds of the song as played
  at its written tempo; the speed only scales the stretch rate. A player at
  speed `s` asks at its own seconds times `s`; the time axis of the lanes is
  already in written-tempo seconds and asks at them directly.
  `secondsFor()` is the inverse in the same seconds.
- `measure(pass)` reads a played measure whole (where it starts and ends in
  the recording, its stretch rate at the written tempo), so a view placing
  marks at measure starts never looks a time up at a boundary where a repeat
  or a jump changes the recording's time.
- `RecordingPlayback` moves through the song `speed` seconds per output
  second, inside a block and after the silence before the recording.
- The map is still built off the audio thread and handed over as before.

## Consequences

- The app's second sequence and its cache are gone; the map costs a walk of
  the measures' tempo, not of the notes.
- The lane and the player read the same seconds and cannot disagree.
- The map's tests no longer build sequences, except to check that a player's
  seconds times its speed land on the song's.
