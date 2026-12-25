# 0278. MusicXML transposition changes

- Status: Accepted
- Date: 2026-12-02

## Context

A transposing instrument is written in another key than it sounds. MusicXML
gives a part's transposition in its `<attributes>` (`<transpose>`: diatonic
steps, chromatic semitones, octaves), and the reader turns each written note
and key into the sounding ones with it (ADR-0007). The track keeps the first
transposition as its instrument's written offset, so that its notes are drawn
where the file shows them.

A later `<transpose>` changes it: a clarinettist who takes the B-flat
clarinet after the E-flat one, or a part that goes from horn in F to horn in
E. The reader warned "transposition changes dropped" and went on with the
first one, so every note and key after the change sounded by the wrong
interval: five semitones too high in the test suite's E-flat to B-flat
clarinet.

The model holds one written offset per track: an instrument does not change
in the middle of one.

## Decision

- **The notes after a transposition change sound by it.** The reader takes the
  new transposition at the `<transpose>` and turns the written notes and keys
  after it into sounding ones with it, as it does with the first.
- A `<transpose>` in the same `<attributes>` as a key turns that key too,
  whichever comes first in the file.
- **The track stays written in its first transposition.** The notes after the
  change are drawn by the track's written offset, so they may be drawn on
  other lines than the file showed. The warning says so: "notes after a
  transposition change written in the first transposition".
- 2026-12-25: the track's written transposition is only that of a `<transpose>`
  before the part's first pitched or unpitched note (cue notes apart). A later
  one is a change, even when it is the first in the file, and the track of a
  part that opens without one stays written in concert pitch.

## Consequences

- Transposing parts that change instrument sound right in playback, MIDI and
  every export, and keep their concert keys.
- A later task giving a track written offsets that change with its measures,
  as its tunings do (ADR-0201), would also draw them as written; until then,
  the warning remains.
