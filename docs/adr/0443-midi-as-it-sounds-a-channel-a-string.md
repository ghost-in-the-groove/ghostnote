# 0443. MIDI export as it sounds, a channel a string

- Status: Accepted
- Date: 2026-12-16

## Context

The export as it sounds (ADR-0440) writes the notes playback plays on one
channel a track. A guitar's bends, slides, vibrato and whammy bar are not in
its notes: playback sounds them as `Pitch` and `Legato` events of the voice a
note struck (ADR-0023), and a hammer-on, a pull-off or the end of a legato slide
has no attack of its own. The export a channel a string (ADR-0258) writes the
same through `core::pitchLine`, from the score, with the notes as written.
Together they make the file a DAW user wants for a guitar: each string on its
own channel, bending as it sounds, with no attack where playback has none.

## Decision

**The pitch comes from the sequencer, as the notes did.** The sequencer already
makes the events; the export takes them, as ADR-0440 says, and no rule moves.

- `core::PerformedPitch` (24 bytes): when a voice's pitch starts to move, over
  how many seconds, to how many cents above the key it was struck on, the note
  of `performance()` that struck it, and, for a Legato event, the note it joins.
  `audio::Sequence::performedPitch()` makes the list, by track and time, from
  the places where the sequencer makes its own `Pitch` and `Legato` events, so
  the two cannot differ.
- It costs a list of events, so it is kept only on request:
  `SequenceOptions::keepPitch`, which the CLI and the app set only when the
  strings are asked for. A sequence made without it is made as before.
- `io::exportMidiAsPlayed(song, performance, pitch, options)` writes each
  track whose strings go on channels (the rules of ADR-0258: one fretted staff,
  channels left over) with its notes on the channel of their string and the
  pitch events as that channel's bend. A track whose strings do not fit keeps
  one channel and the warning of ADR-0258. The overload without `pitch` writes
  the channels without bends and says hammer-ons are struck again.
- **A voice is a note and what joins it.** A note that strikes is a note-on. A
  note joined to it (`struck == false`: a hammer-on, a pull-off, the end of a
  legato slide) is no note at all: playback moves the voice it joins to its
  pitch, which the file does by a jump of the string's bend by the distance
  between the keys. The first note is released when the last joined note ends.
  A note without a string takes the one tablature shows it on, as in ADR-0258.
- **Straight lines, in steps.** Playback moves a voice along straight lines
  between the points of its line (bends, vibrato, slides, the bar). The file
  writes a line as bends at most 10 cents apart, and no two closer than 5 ms,
  from where the voice is when the move starts to where it ends, which is
  written exactly. A vibrato of a wide depth is written in about 100 bends a
  second, a whole-tone bend in a quarter in about 20: below what the ear tells
  from a straight line, and, at MIDI's 14 bits, finer than the range asks.
  A bend equal to the one before is not written.
- **Rest before an attack.** The string's bend is where the new voice starts
  before its note-on (the value of its first event at that time, or 0), so a
  note after a bent one never starts bent. After the last note it stays where it
  is: nothing sounds. A voice overlapped by the next on its string loses its
  bend from there: the channel has one, as the written export.
- **The range.** `RPN 0` is set at the start of each string that bends, to the
  semitones its largest bend needs, from 2 (what a player that ignores RPN
  bends by) to 24 (a whammy-bar dive, and the most General MIDI players take).
  A string that never bends sets none. Beyond 24 semitones a bend is cut, and
  the track says `pitch bends beyond 24 semitones cut there`. A narrow range is
  finer: 0.02 cents a step at 2 semitones, 0.3 at 24.
- **The option.** `ghostnote-cli export --as-it-sounds --string-channels`, and
  File ▸ Export as MIDI, as it sounds, a channel a string… in the app
  (`file.exportMidiAsItSoundsStrings`). The export as written, and the export as
  it sounds without strings, do not change by one byte: held by hashes of the
  files made before this change (`io.The MIDI file written as the score is
  written does not change`, `io.The MIDI file written as it sounds does not
  change without a channel a string`).
- **Warnings.** `a channel a string is not written as it sounds` is gone. The
  warnings of bends, slides, vibrato and whammy bar are not given for a track
  written a channel a string, nor `hammer-ons and pull-offs struck again`.

**What the two files deliberately differ in** (held by the parity test
`io.Export as it sounds, a channel a string: each string's pitch is the pitch
playback gives it…`, which reads the file back and compares every voice's pitch
with the sequence's events):

- The pitch the file holds is the line's within 10 cents or what the line
  travels in 6 ms: a step is at most that, and ticks are rounded. Jumps are
  exact to the tick.
- A joined note's own velocity is not written: it has no note-on. (Playback
  uses it for the voice's loudness.)
- A voice that is released while the next strikes the same string keeps its
  pitch in playback and takes the string's new bend in the file, a few
  milliseconds of its release.

## Where the last part goes

- **Keyswitches** (done, ADR-0445) need a `touch` byte in `PerformedNote` and the switch note
  written before the note-on in `addPlayedNotes()` and in the string path
  (ADR-0440).

## Consequences

- A guitar goes to a DAW with each string bending, sliding and vibrating on its
  own channel, and a hammer-on sounding as one: a sampled guitar with legato
  gets the note it needs.
- The sequence keeps a 24-byte event for each pitch event while the export
  runs; the file is larger by the bends (measured in `docs/performance.md`).
- A player that ignores RPN 0 bends 2 semitones either way: a string that bends
  more sounds wrong there, as in ADR-0258.
