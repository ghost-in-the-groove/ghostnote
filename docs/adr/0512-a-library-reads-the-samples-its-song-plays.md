# 0512. A sampled library reads the samples its song plays

- Status: Accepted
- Date: 2026-12-29, for the kit; 2026-12-30, for the guitars and basses too

## Context

A sampled drum kit has several forces and takes of every stroke, and each of its
cymbals rings for seconds. A song strikes a small part of them, and all were read
when the kit was opened and stayed in memory: near 1 GiB for a kit in stereo.

Players of larger libraries keep the start of each sample in memory and read the
rest as it sounds. They do not know what comes next. Here the score says it.
ADR-0473 left out reading only what a song uses, since a note added would wait for the
disk. This replaces that point: the note waits, and the music does not.

A sampled guitar is as large: some 4300 samples for one pickup, near 1 GiB as floats.
What a note of it plays depends on its string, its stroke and how it is joined to the one
before. The score says all three (ADR-0495), so a rehearsal finds them.

## Decision

- **The SFZ instruments of the app open with one sample for each key**
  (`LoadLimits::asPlayed`), and one for each opening of a hi-hat: the plainest, of the
  first take, at a middling force. The rest are known by their files (`SampleShelf`). One
  for each way to play a key would be most of a guitar.
- **Each song handed to the player is rehearsed first** (`detail::rehearse()`), on the
  worker that prepares it (ADR-0112): a sound the bank makes for this is told the events
  of its track, through the same code that plays them, and every sample they answer to is
  read, all the takes of a stroke, as which one plays depends on where playback starts.
  The sound only marks them (`TrackSound::rehearse()`); `goLive()` then reads those
  missing on every core.
- **A joined note is rehearsed twice**: as the note before it was struck, and as it plays
  when playback starts between the two and that is not known. So is one the finger was
  dragged to, and one slid into: struck again halfway, it is plucked.
- **Every layer of a track is told every note**, those of rigs switched off at the time too.
  Only then is the song published. So a note written while the song plays comes with its
  sound, and until then the song before plays on.
- **What is not on the audio thread waits for its samples**: a render, an export, the
  notes heard as they are written and the phrase a kit's level is measured by (ADR-0506)
  read them as they strike. `TrackSound::goLive()` tells a sound that from there on it is
  the audio thread's and reads nothing.
- **If one were still missing, the sample its key opened with plays for it**, as loud as
  the stroke asks, and is counted (`SfzBank::missedStrokes()`): the tests ask for none.
- What was read stays while the songs that were played are open, so undoing reads
  nothing, and nor does going back to a tab.
- **Closing a song lets go what only it played**, half a second later and once playback
  stops. The app opens each instrument anew on a worker while the one before is still
  held: the two share their samples (ADR-0509), so the song shown reads none of its own
  again, and the rest goes with the one before. The other songs open read theirs again
  when they are shown.
- **What takes more than 0.3 s to read is told in the status bar**, with how much of it is
  read. Nothing waits for it but a Play pressed as soon as a song is shown (ADR-0520): the
  song is written, laid out and played through the sounds it had.
- A file that cannot be read is told when a song first asks for it.

## Alternatives

- Only the sample of each stroke, and the others read after the first hit: the first hit
  of each force would sound like another.
- The start of each sample in memory and the rest from disk while it sounds: about as much
  memory saved, and every stroke would depend on the disk.
- Letting samples go inside the open instrument: the audio thread may be playing any of
  them, and would have to be asked for each.
- In the command line's renders: they tell the samples a kit lacks before they start.

## Consequences

- An instrument that is missing files or has damaged ones opens, and says so later than before.
- A kit too large to fit whole in stereo, which was averaged to one side, opens in stereo.
  Songs that ask for more than fits leave strokes to their own sample, and it is told.
- Two things a rehearsal does not foresee, left to the sample of the key: a note below the
  range of a library that chooses its techniques with those keys, once playback starts
  elsewhere, and a rig that comes on in the middle of a joined note of another force.
- Whether an instrument is in stereo is told by the samples it opens with.
- With songs of every kind open at once on the same instrument, it ends up whole in
  memory, as before.
