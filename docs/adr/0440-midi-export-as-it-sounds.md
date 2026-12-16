# 0440. MIDI export as it sounds

- Status: Accepted
- Date: 2026-12-15

## Context

The MIDI export (ADR-0009) writes the score: ties joined, velocity from the
dynamic, each note's own velocity and played start and length (ADR-0303,
ADR-0306, ADR-0374), repeats played out (ADR-0083). It is the file that reads
back as the same song, so it does not apply what playback adds: let ring,
staccato and tenuto in the lengths, the notes of tremolo picking, trills,
mordents, turns and strums, and accents, ghost notes and hairpins in the
velocities. Those are reported as dropped. A producer who takes a song to a DAW
wants the other file: what Ghostnote plays.

The rules that make those notes live in `audio::Sequence` (ADR-0017, ADR-0022,
ADR-0025, ADR-0090, ADR-0091, ADR-0094): about 600 lines of articulations, ornament
steps, strum order, tremolo counts and notes held across measures, worked out in
seconds through `core::TempoMap`. `ghostnote_io` may use only `std` and `core`
and cannot call the sequencer.

## Decision

**One rule, in the sequencer; the file takes its notes.**

- The rules do not move and are not written twice. A rule moved into `core`
  would need the sequencer's whole note pass (articulation, timing, strums,
  ornaments, let ring, the sustain pedal and legato joins) re-expressed in
  whole notes, and the sound would have to be proved unchanged for no gain:
  the export needs the result, not the rule.
- `core::PerformedNote` (24 bytes, in `performance.hpp`) is the notes' meeting
  point: start and end in seconds of the performance, track, key, velocity,
  string and whether it is struck. `audio::Sequence::performance()` makes the
  list from `notes()`, in their order. `io::exportMidiAsPlayed()` takes it with
  the song. Callers that see both modules (the CLI and the app) join them in one
  line: `exportMidiAsPlayedFile(song, Sequence(song).performance(), path)`.
- The song still decides everything that is not a note: the conductor track
  (meters, keys, tempos, section markers), names, programs, volume, pan, the
  reverb send, the pedal, mix and sound changes and lyrics are written by the
  code the export as written uses. A file as it sounds differs from the one as
  written only in its notes.
- **Seconds to ticks by the song's own tempo.** `core::TempoMap::wholesInto()`
  inverts `secondsInto()`: a time in seconds falls in the played measure it is
  in (`io` finds it by binary search over the played measures' starts, which it
  gets from the same map) and in its place in that measure in whole notes,
  through ramps, steps and fermata holds. Ticks come from that place and the
  measure's start, so a note's musical place is exact, a note placed on the
  grid lands on the grid, and the file's tempo events, written as in the export
  as written, carry the DAW to the same time.
- **Repeats and jumps are written unrolled, as they play.** A DAW has no
  repeat, and the export as written already unrolls them (ADR-0083): both files
  say `repeats and jumps written as played`. The notes' times come from the
  sequence, whose played measures are `Song::playOrder()`, so there is nothing to
  decide twice.
- **The option.** `exportMidiAsPlayed()` beside `exportMidi()`, which does not
  change by one byte (held by `io.The MIDI file written as the score is written
  does not change`, the hashes of sixteen files made before this change). In the
  CLI, `ghostnote-cli export … --as-it-sounds` (MIDI only). In the app, "Export as
  MIDI, as it sounds…" beside "Export as MIDI…" (`file.exportMidiAsItSounds`),
  written on the export queue like the others.
- **What the warnings say.** A feature the notes now carry is no longer
  reported dropped (staccato, staccatissimo, tenuto, let ring, ghost notes,
  accents, trills, mordents and turns, strums, tremolo picking). What is still
  not carried is: bends, slides, vibrato and whammy bar, fret positions,
  harmonics, palm mutes, dead notes, pick strokes, bass techniques and wah.
  Hammer-ons and pull-offs, which playback sounds without a new attack, are
  struck again and say `hammer-ons and pull-offs struck again`.
  `stringChannels` was ignored with a warning in this first part; ADR-0443
  writes it.

**What the two files deliberately do differ in**, held by the tests:

- A note with no new attack (`struck == false`) is a note of the file; playback
  moves the string's voice with a legato event instead.
- Times are rounded to the file's ticks (half a tick, 0.26 ms at quarter = 120
  and 960 per quarter); the test allows 3 ms.
- A gradual tempo change is written in steps of a sixteenth (ADR-0082): inside
  the ramp a DAW may drift from playback by a few milliseconds, never in the
  notes' musical places.
- Two strikes of one key within one tick are one strike, as playback merges two
  at the same instant; the file as written retriggers.
- The metronome, the count-in and the speed trainer are not part of the song.

## Where the next two parts go

- **Pitch bend a string** (done, ADR-0443). `PerformedNote` carries `string` and `struck`
  already. What a bend, a slide or vibrato does is in the sequencer's `Pitch`
  and `Legato` events (cents, glide seconds) on the key struck, not in notes: a
  second list on the same footing (`core::PerformedPitch`: track, string,
  seconds, cents, glide) made by `Sequence`, converted to the bend of the
  note's string channel by `addStringNotes()`, which already does that for the
  written export. Then `stringChannels` may stop being ignored, and unstruck notes
  need no new attack.
- **Keyswitches** (done, ADR-0445). The note's touch (palm mute, dead, harmonic) is in
  `PlayedNote::touch`; a `touch` byte in `PerformedNote` (24 bytes leave room)
  and the SFZ library's switches or General MIDI's programs of ADR-0068 and
  ADR-0070 written before the note.

## Consequences

- The sequencer, its bench and the sound are untouched: `performance()` reads
  what `notes()` holds, once, and nobody calls it during playback.
- The export costs the sequence's own construction, one 24-byte copy of each
  note and the same sort and encode as the written one (`docs/performance.md`).
- The test `io.Export as it sounds: the notes are the notes playback plays` reads
  the file back and the sequence's events for thirteen files that use every
  effect, so a change to a rule of playback shows there at once.
