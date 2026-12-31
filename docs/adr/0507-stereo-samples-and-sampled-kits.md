# 0507. Stereo samples keep their sides, and a sampled kit plays the drums

- Status: Accepted
- Date: 2026-12-28

## Context

The sampler averaged the two channels of every file as it read it, so an
instrument recorded in stereo was heard in the middle, and no SFZ instrument
reached a percussion track (ADR-0473, sections 3.1 and 3.6). A drum kit lost
both: its place in the song and where each drum stands.

## Decision

- **A file of two channels that differ keeps both.** Its voice plays each side
  by the same position, envelope and gain, and the sound says it is stereo. As
  one, a note is the mean of its sides, what it was before. Two channels that
  hold the same, and files of any other number of channels, are averaged as
  before. A bank with no such file makes the voice and the render it made.
- **Memory comes before width.** Both sides count in the 1 GiB of a bank and in
  what the banks share. A bank that does not fit is read again averaged whole,
  so whatever opened before still opens. In the shared budget, banks only kept
  for a song go first (ADR-0481).
- **A fourth place, `percussion`**, beside pitched, guitars and basses: in the
  app the sound of the drums, in the command line `--sfz percussion=FILE`. It is
  the only place that plays a percussion track.
- **A stroke picks its key.** The key the kit names after the stroke comes
  first: `label_keyN` under `<control>` with the stroke's name, as
  `label_key91=Rimshot` (`core::drumSound()`). It is matched as `StringNumber`
  is and is a Ghostnote convention on an ARIA opcode. Without one, the stroke
  plays the first the kit has of its General MIDI key, the key it sounds as and
  the key of its drum.
- **A kit's own keys are those General MIDI has no drum for**, under 27 and over
  87. Each kit puts there what it likes: the bell of a hi-hat or a crash, a snare
  struck off its centre. How far open a hi-hat is, its pedal says (ADR-0508). A
  drum note whose pitch is one of them plays
  that very key, and its stroke (`drumArticulation`) is how the score writes it
  and what a kit without that key plays. No field of the song is new. A stroke
  alone never plays such a key by its number: another kit has another drum there.
- **A label names a take after a colon**, `label_key116=High crash: bell`:
  the stroke, which the app says in its language and the score draws, and which
  one of it, shown as the kit has it. A stroke with no General MIDI key and no
  key of its exact name plays a take of it, the one on its number or the lowest.
- **The piano roll of a drum track has a row for each key of the kit**, by drum,
  the plain take of a stroke first. A note written or dropped on a row takes its
  key and its stroke, one moved along the song keeps both, and a row's name plays
  it. With no sampled kit the rows are the pieces, as before.
- **MIDI carries the key.** A file with a note on one plays it, and exporting
  writes it back. MusicXML writes the General MIDI key of the stroke.
- **A drum rings past its note**, as on the other banks, unless its sample
  loops for ever.
- **A drum's takes come shuffled**: each once a round, every round in another
  order, none twice running. By turns, even eighths with four takes put the same
  take on the same beat of every bar. The order hangs on the count of strokes
  alone, so the same song always sounds the same. Other tracks go by turns, and
  `Track::variedTakes()` off still plays the first take (ADR-0495).
- **Chokes are the kit's.** Its groups say what stops what. A choke the kit has
  no key for lets the voices of its cymbal fall by 80 dB in 50 ms.
- **The track's levels and pans go by the stroke**, whatever key plays it. A pan
  balances the two sides of a stereo sample.

## Consequences

A stereo instrument takes twice the memory and up to twice the time a voice.

A note from a MIDI file on a kit's own key has no stroke: the score draws the one
Ghostnote numbers so, whatever the kit plays there. Players of General MIDI have
nothing on those keys.

`pan`, `width` and `position` are still not played (SL-05). A bank too large in stereo is read twice
as it opens.
