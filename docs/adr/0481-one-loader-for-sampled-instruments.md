# 0481. One loader for the sampled instruments

- Status: Accepted
- Date: 2026-12-23

## Context

SFZ instruments (ADR-0066) and Guitar Pro banks are read whole into memory.
Each place that opened them did it on its own. The app read the same file twice
when the guitars and the basses played it. A file no longer wanted, because
another was chosen, was read to its last sample. Each SFZ instrument had a limit
of 1 GiB and the sounds of a Guitar Pro song another of 768 MiB, and nothing
counted them together. Sampled libraries (ADR-0473) are larger and more.

## Decision

- **A program opens its instruments through one `BankLoader`**: the app has one
  for its life, a CLI command one for its run. It knows an instrument by its
  files, their size and time, and how they are read.
- **Read once while anyone plays it.** The loader by itself keeps no instrument
  alive: it remembers those that are. Threads that ask for one being read wait
  for that reading.
- **What an open song may play again is kept, in memory no one else wants**
  (`keep()`): the app keeps the Guitar Pro sounds of every song open in a tab,
  from the first time it plays until its tab closes or the automatic sounds are
  turned off, so that going back to it decodes nothing. They count in the
  budget. When an instrument asked for does not fit beside them, all that is
  kept goes and the instrument is read again.
- **A reading stops when no one waits for it.** Each asker brings a flag it can
  raise; the reader looks before each sample file, on every core.
- **One budget, 2 GiB (`kSampleMemory`)**, for all the instruments of a loader,
  beside the 1 GiB each may take. An instrument that does not fit does not open,
  and says that they are too large together. Its part goes back with the
  instrument. A song's Guitar Pro sounds refused while another song's were still
  being let go are asked for again once those are gone (`held()`).
- An instrument chosen again by hand is read again (`forget()`): its samples or
  the files it includes may have changed while the `.sfz` file did not. Only the
  reading the part plays is forgotten: when another part has had the file read
  again since, both share that one. (Amended 2026-12-29: a sample whose size and
  time are the same is not read again. Instruments share the samples they both
  play: those count once in the budget, and go back to it with the last of them,
  so that one takes the place of another of its library with no more room,
  ADR-0509.)
- Samples missing from an instrument travel with the answer of which sound plays
  a track (`SoundChoice::missingSamples`), for the app and the CLI alike.

## Consequences

- While an instrument takes the place of another, both count. Two instruments
  near 1 GiB leave no room to replace one without letting it go first.
- A SoundFont is not counted: FluidSynth reads its samples as presets are used,
  and it opens its file without looking at a flag.
- New formats read through `BankLoader::open()` with a key of their own and the
  `LoadLimits` they are given.
