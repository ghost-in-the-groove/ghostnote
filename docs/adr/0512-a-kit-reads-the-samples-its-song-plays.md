# 0512. A sampled kit reads the samples its song plays

- Status: Accepted
- Date: 2026-12-29

## Context

A sampled drum kit has several forces and takes of every stroke, and each of its
cymbals rings for seconds. A song strikes a small part of them, and all were read
when the kit was opened and stayed in memory: near 1 GiB for a kit in stereo.

Players of larger libraries keep the start of each sample in memory and read the
rest as it sounds. They do not know what comes next. Here the score says it.
ADR-0473 left out reading only what a song uses, since a note added would wait for the
disk. This replaces that point for the kit: the note waits, and the music does not.

## Decision

- **The kit of the percussion tracks opens with one sample for each stroke**
  (`LoadLimits::asPlayed`): of the first take, at a middling force. The rest are known
  by their files (`SampleShelf`).
- **Each song handed to the player is rehearsed first** (`detail::rehearse()`), on the
  worker that prepares it (ADR-0112): a sound the bank makes for this is told the events
  of its track, through the same code that plays them, and every sample they answer to is
  read, all the takes of a stroke, as which one plays depends on where playback starts.
  Only then is the song published. So a note written while the song plays comes with its
  sound, and until then the song before plays on.
- **What is not on the audio thread waits for its samples**: a render, an export, the
  notes heard as they are written and the phrase a kit's level is measured by (ADR-0506)
  read them as they strike. `TrackSound::goLive()` tells a sound that from there on it is
  the audio thread's and reads nothing.
- **If one were still missing, the stroke's own sample plays for it**, as loud as the
  stroke asks, and is counted (`SfzBank::missedStrokes()`): the tests ask for none.
- What was read stays while the kit is open, so undoing reads nothing.
- A file that cannot be read is told when a song first asks for it.

## Alternatives

- Only the sample of each stroke, and the others read after the first hit: the first hit
  of each force would sound like another.
- The start of each sample in memory and the rest from disk while it sounds: about as much
  memory saved, and every stroke would depend on the disk.
- For the pitched instruments too: what they play also depends on the turn of the pick and
  on chance, so they would have to read more than a rehearsal asks for. Not needed yet.
- In the command line's renders: they tell the samples a kit lacks before they start.

## Consequences

- A kit that is missing files or has damaged ones opens, and says so later than before.
- A kit too large to fit whole in stereo, which was averaged to one side, opens in stereo.
  Songs that ask for more than fits leave strokes to their own sample, and it is told.
- With songs of every kind played one after another on the same kit, it ends up whole in
  memory, as before.
