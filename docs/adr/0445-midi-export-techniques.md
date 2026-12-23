# 0445. Techniques in the MIDI export as it sounds: keyswitches and programs

- Status: Accepted
- Date: 2026-12-16

## Context

The export as it sounds (ADR-0440, ADR-0443) writes the notes playback plays,
but a palm-muted, dead or harmonic note, and a note of a tapped, slapped or
popped beat, is written like any other: playback gives the first three a sound
of their own (ADR-0068: the library's keyswitch or controller for it, else the
sampler's imitation), and a DAW with the same library would play them plain.
Tapping, slap and pop are in the model (`BassTechnique`) but no sound of ours
plays them.

`ghostnote_io` may use only `std` and `core`: it cannot read an SFZ file or
ask the sampler what a library answers to. The track's library is a choice of
the caller (the CLI's `--sfz`, the app's instruments), not of the song.

## Decision

**A note carries its technique in `PerformedNote`; the caller hands the writer a
small plain table of what each track's library answers to; a track without
one is written with General MIDI's programs.**

- **The notes.** `core::Technique` (Plain, PalmMute, Dead, Harmonic, Tap, Slap,
  Pop) is a 7-bit field of `PerformedNote`, sharing its byte with `struck`: the
  note stays at 24 bytes. `Sequence::performance()` fills it from what playback
  applies (`Touch`: a dead note before a harmonic before a palm mute, as the
  sound has them), then from the bass technique of the note's beat
  (`PlayedNote::bass`, in padding: it stays 64 bytes). So the file and playback
  cannot disagree about which notes are touched.
- **The table.** `core::TrackTechniques` (core, 28 bytes): per technique, a
  keyswitch key or a controller number (`TechniqueControl`), and for `Plain` the
  keyswitch that brings plain notes back. `MidiOptions::techniques` holds one
  per track, by track; none, or one with nothing carried, means no library.
  `audio::trackTechniques()` makes it. The app asks the bank that plays the
  song (`SoundBank::choose()`); the CLI, which plays nothing, takes the last of
  the layers that plays the track, by the rule of `stackSoundBanks()`, from
  `audio::readSfzLibraries()`, which reads each `.sfz` without its samples
  (`SfzTechniques`, found by the names of ADR-0068, which now also finds the
  keyswitches of plain notes, taps, slaps and pops).
- **What plain notes are.** The keyswitch a library starts on (`sw_default`),
  else the first one named "sustain", "normal", "open" or "plain". A keyswitch
  stays selected until another is struck, so without a way back the notes after
  a palm mute would stay muted: a technique with a keyswitch and no plain
  keyswitch is **not carried**. A controller (a muting `label_ccN`) needs none:
  it is set to 127 for the technique's notes and to 0 for the others.
- **Switches are written only where the track really plays through a library
  that has them.** There is no option of its own: a player that opens the file
  with another sampler sees no stray low notes, because a file made without a
  table has none. A track whose library has no technique the export can write
  is written as a track without a library.
- **The keyswitch.** A short note (a 64th) on the key, velocity 100, on the
  channel of the note it precedes, at the note's tick, written in the file right
  before that note-on. It is written when the note's technique differs from the
  last one written on that channel, or on any channel of the track (a sampler
  that reads every channel as one keeps a single keyswitch; one that reads them
  apart keeps one each: both are right). It is never a note of the song's
  events, so notes struck at one tick keep their order, and a chord that has a
  muted note between two plain ones is written plain, switch, muted, switch,
  plain. The key is below (or above) the instrument's range, where the library
  has put it, so the library does not play it as a note.
- **General MIDI's programs**, for a track with no table: palm mute is 28
  (Electric Guitar, muted) and harmonic 31 (Guitar Harmonics) on a track whose
  program is a guitar's (24 to 31); slap is 36 (Slap Bass 1) and pop 37 (Slap
  Bass 2) on a bass's (32 to 39). A program change is written right before the
  attack of a note that needs one, and the program in force (the instrument's,
  or the one the song's own sound changes put in force, ADR-0208) before the
  next note that does not. Dead notes and tapping have no program, nor have a
  bass's palm mute and harmonics.
- **Which notes ring through a program change.** A General MIDI player chooses
  a sound when a note starts, so a note struck before the change keeps its
  sound. Nothing is done for a player that changes the sound of notes that are
  sounding: no channel is taken for it (MIDI's fifteen are scarce, ADR-0258).
  On one channel for the track, a chord with a muted note takes the program in
  force at each note-on, as the notes come in order of key: the plain note
  before the muted one, then the program, then the muted note. A channel a
  string (ADR-0258) changes the program of the string's channel: the notes that
  ring on that string are the only ones a player that re-patches live would
  change.
- **What neither carries is told**, as the other exports tell it, per measure:
  `palm mutes dropped`, `dead notes dropped`, `harmonics dropped`, `bass
  techniques (tap, slap, pop) dropped`, for the notes whose technique the track
  cannot write (a note that is dead and palm-muted is a dead note, so the
  palm mute is not written), and `library keyswitches not written: none brings
  plain notes back` for a library that has keyswitches and no way back. The
  export as written drops them all, as before.
- **The tools.** `ghostnote-cli export … --as-it-sounds --sfz [TRACKS=]FILE`
  (repeatable, as `render-audio`'s). In the app, File ▸ Export as MIDI, as it
  sounds uses the guitar and bass instruments the window plays the song through
  (`ScoreDocument::exportMidi()` reads them from the audio controller beside
  it, and reads their keyswitches on the export worker). A document with no
  controller, as in a test, has none.

## Consequences

- The written export and the export as it sounds of a song with none of these
  techniques do not change by one byte (the hash tests). A song with them
  changes only by program changes (no library) or keyswitches (a library).
- The cost is one table lookup per note and, for a track that has a technique
  it can write, the articulator: a pass that reads each note's technique
  (`docs/performance.md`).
- A library that names its keyswitches in another way than ADR-0068's words is
  not seen: its tracks use the programs. A mapping by hand can come with the
  one ADR-0068 foresaw.
- The sampler plays the same techniques the export writes, from the one table
  (`SfzTechniques`, by `core::Technique`): what a DAW with the library slaps,
  Ghostnote slaps (amended 2026-12-23; the sampler played them plain before).
- Tests: `io.Export as it sounds with keyswitches…`, `io.Export as it sounds
  with no library…` (the techniques each note carries, read back from the file,
  against what `Sequence` says), `audio.SFZ techniques…`, `audio.Sequence: the
  performance says how each note is touched…`, a CLI case, and the app's menu
  path through the document.
