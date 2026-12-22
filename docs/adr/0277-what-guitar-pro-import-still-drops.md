# 0277. What Guitar Pro import still drops, and why

- Status: Accepted
- Date: 2026-12-02

## Context

Milestone 7 asks that Guitar Pro files open with nothing lost. Every symbol
and datum a `.gp3` to `.gp` file holds was compared with what Ghostnote holds
after `ghostnote-cli import --json`:

- over the self-made corpus (`tests/corpus/gp`);
- over a sweep of 246 public files: 18 `.gp3`, 23 `.gp4`, 55 `.gp5`, 37
  `.gpx` and 113 `.gp`, the test files of another Guitar Pro reader. They are
  read locally and never added to the repository.

For Guitar Pro 6 to 8, every element, attribute and property of the GPIF
score was listed with the files that hold it, and each name the reader never
looks at was followed into the files. For Guitar Pro 3 to 5, each field the
reader skips was followed the same way.

The sweep found losses worth fixing, and they are fixed:

- the fingers of both hands of Guitar Pro 6 to 8 notes (ADR-0093);
- the whammy bar and the vibrato with the bar of Guitar Pro 6 to 8, and a
  bend's middle point without an offset (ADR-0275);
- the pitch of Guitar Pro 6 notes without strings: 1487 notes of one song;
- harmonic kinds written in lower case;
- the slurs of Guitar Pro 7 and 8;
- the fermatas of Guitar Pro 7 and 8 (ADR-0276).

What is left is either a warning the import gives, or a datum it drops
without one. Each needs a decision or a task.

## Decision

### The warnings still given

Each warning stays. It says what was dropped or changed.

| Warning | Files | Decision |
|---|---|---|
| short voices filled with rests | 33 | Kept (ADR-0010). Guitar Pro leaves the end of a short voice empty, and the rests sound the same silence. A pickup bar is the one case where the rests belong before the notes: task below. |
| voices longer than their measure kept as written | 28 | Kept. The notes are kept as written; nothing is dropped. |
| volume swells dropped | 13 | Read since ADR-0478 as fades. |
| trills to an unusual note dropped | 8 | Kept. In every file, the trill is to the note itself, which has nothing to alternate with. |
| bends from grace notes dropped | 5 | Task: grace notes bent into their note. |
| wah dropped | 7 | Kept since ADR-0429: the beat's marks and a mix table's wah are read as open and closed. |
| effect <id> dropped | 3 | Kept (ADR-0433): a pedal or amp of a sound's chain with no counterpart, or an equaliser pedal whose layout is not known (`E31_EqBEq`), among the 59 tracks that gained a rig in the public files. |
| notes without a pitch dropped | 1 | Kept. The note is a dead note written without a fret, so it has no pitch to keep. |
| ties after a rest played as new notes | 2 | Kept (ADR-0010). |
| lyrics after the last note dropped | 2 | Kept (ADR-0084). |
| gradual tempo changes written as sudden ones | 1 | Task: Guitar Pro 3 to 5 tempo transitions read as gradual tempo changes, as volume and pan already are (ADR-0194). |
| chords missing from the diagram collection dropped | 1 | Kept. The file names a chord it does not hold. |
| grace notes after the last beat of a voice dropped | 1 | Kept (ADR-0079). |
| two jumps in one measure: the last one kept | 1 | Kept (ADR-0049): a measure holds one jump. |
| fermatas on no beat dropped | 1 | Kept (ADR-0276). |
| instrument changes dropped | corpus | Kept (ADR-0208): the sound named is none of the track's. |
| gradual volume and pan changes written as sudden ones | corpus | Kept (ADR-0194). |
| feedback harmonics dropped | none | Kept. The model has no feedback harmonic: it is the amplifier's sound, not a note's. |
| rasgueado dropped | 1 | Read since ADR-0478 as a style of strum. |
| the "unknown ..." warnings | none | Kept. They name values no Guitar Pro writes. |

### Data dropped without a warning

These are not part of the music the model holds, or are made again by
Ghostnote, so they stay dropped without a warning:

- **Layout**: page size and margins, systems per line, bar widths, zoom,
  stem directions, beam groups and beaming, the brush's drawn length, hidden
  tunings and diagrams, track names shown or hidden, the multi-voice flag.
  Ghostnote lays out the score itself (ADR-0013, ADR-0153).
- **Sound settings**: the RSE sound banks, effect chains and their presets,
  the master reverb, the MIDI port and channels, the bank (Guitar Pro 6 to 8
  never change it during a track). Ghostnote's sound is its own (ADR-0043).
- **Display**: a track's colour and short name, a tuning's name, the key's
  "transpose as" spelling, the beat timer of Guitar Pro 8. Ghostnote names,
  colours and times them itself.
- **Audio**: a backing track and its sync points. The model holds no audio.
- **Guitar Pro 5 artificial harmonics** are read 12 frets above, as the file
  gives the harmonic's pitch as a note name and octave, not where it is
  touched.
- **The effects of a track and its mix tables** (chorus, reverb, phaser,
  tremolo): the reverb is read as the track's send, and the chorus, phaser,
  tremolo and mix-table changes are warned about (ADR-0347); the phaser and
  tremolo wait for the modulation pedals (Milestone 9).
- **A note's own velocity** (Guitar Pro 7 and 8 `Velocity`): reading it waits
  for the task "a velocity of its own per note", which now names Guitar Pro.
- **A partial capo** across some strings: dropped. Every public file has it
  at fret 0 on no string, and the model holds one capo for every string.

### New tasks

They are on the roadmap after 1.0: none of them drops a note, and each is in
few of the files checked.

- Pickup measures: a first measure shorter than its time signature, read
  from Guitar Pro's `Anacrusis` and MusicXML's implicit first measure,
  instead of rests before or after its notes.
- Volume swells: a note that fades in, read from Guitar Pro (done, ADR-0478).
- Grace notes bent into their note, read from Guitar Pro 3 to 5.
- Rasgueado: a strum of each finger in turn, read from Guitar Pro (done,
  ADR-0478).
- Guitar Pro 3 to 5 tempo transitions read as gradual tempo changes.

## Consequences

- Every warning a Guitar Pro import gives now has a decision or a task.
- Rasgueado in Guitar Pro 6 to 8 is no longer dropped without a word, and
  the wah is read (ADR-0429).
- A future sweep compares against this list: a new warning, or a new name
  the reader does not look at, is a new loss.
