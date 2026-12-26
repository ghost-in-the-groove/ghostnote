# 0497. Each instrument is drawn as it is

- Status: Accepted
- Date: 2026-12-25
- Changes ADR-0377 and ADR-0378 (the fretboard and keyboard view) and ADR-0488
  (its paragraph on the neck)

## Context

The instrument tab of the lower panel knew two drawings, a neck and a piano. A
violin, a marimba, a flute and a voice were all a piano; a click on any of them
wrote a note in the score, so nobody could try one; and what the view shows was
in a menu that said nothing of how the instrument looks.

## Decision

**The track's sound says which instrument it is.** `instrumentBody()` takes the
General MIDI program and the strings: guitar, bass, ukulele and banjo, a neck
without frets (the bowed strings and the fretless bass), piano, marimba,
xylophone, vibraphone, flute, saxophone, clarinet, trumpet and voice; what has no
drawing of its own is a keyboard. A staff without tablature has its notes placed
on the strings near the ones before, for the view alone: the score keeps none.

**One view paints them all.** `InstrumentView` holds the notes and takes the
pointer, `InstrumentArt` draws, and `fretboardGeometry()` and
`keyboardGeometry()` say where each fret, key, bar or cell is, for both. What
does not change from note to note, the wood, the strings, the keys, is painted
once into a picture as large as the view; a new note paints the lit places over
it.

**A press plays.** It sounds as the track does, with its instrument and its capo
(`notePhrase()`), and a piano's pedals hold or soften it. It writes in the score
only while Edit is on, which another track turns off.

**Violet is what sounds, green what comes.** The colours of the strings, which
ADR-0488 gave to the notes, are for the neck's Studio style; the hand's place is
a choice, off at first. The line under the instrument tells the chord, the notes
and what the instrument is; a track with no chords of its own is told the song's.

**Its look belongs to each instrument, what it marks to all.** The options are
one line of `key=value`; those of an instrument carry its name
(`guitar.material=1`), so a guitar in maple leaves the bass as it is. A style
brings its own wood, keys and labels until the user picks others. Names of notes
start as the language has them: Do, Re, Mi in Spanish.

**The wood and the winds are pictures.** Four boards of 1280 x 280 px and four
drawings whose keys have an id (`src/app/art/instruments/`), drawn by code for
Ghostnote: no photograph nor anyone else's drawing. The fingerings of the winds
are a guide (`instrumentFingering()`): one per note as it is written, in its
octave, without alternates nor the small keys.

## Consequences

- An instrument gets a drawing with a value of `InstrumentBody`, its programs, a
  layout and a painter; the pointer, the options and the menu come with it.
- The picture that does not change costs the view's pixels once more in memory
  (1.6 MB at 1400 x 300), and is made again when the size, the options, the theme or
  the tuning change.
- The percussion keeps its own pages (ADR-0458), with the same two colours and
  the same line under them.
