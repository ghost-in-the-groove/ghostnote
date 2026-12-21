# 0476. The symbols of a score: once per view, drawn and coloured as chosen

- Status: Accepted
- Date: 2026-12-22

## Context

A staff of a guitar can show tablature alone, standard notation alone or both.
Rendering every symbol in the three views showed that they did not say the same:

- Tablature alone left out staccato, staccatissimo, tenuto, accents, marcato and
  breath marks, though they sound.
- Standard notation alone left out bends: it showed the note fretted, not the one
  heard.
- With both, every trill, mordent and turn was written twice.
- Tablature wrote a tied note and a ghost note alike, "(7)": one is not struck
  again, the other is struck softly.
- A trill named the fret of its other note. A mordent and a turn did not.

Players also asked to choose how a symbol is drawn and its colour.

## Decision

**Each symbol belongs to a view**, track by track, as each staff can show its own:

| Symbols | Tablature alone | Notation alone | Both |
|---|---|---|---|
| Those that join or move notes: ties, slurs, slides, bends | On the string | Between the notes; a bend writes the note it reaches | In both, each in its own way |
| Those of any music: articulations, breath marks, fermatas, trills, mordents, turns | Over the number | By the note | On the notation; the tablature adds only the other fret of an ornament, "(10)" |
| Those of a guitar: palm mute, vibrato, let ring, whammy bar, harmonics, strokes | On the string or over it | Over the staff | On the tablature |

**On tablature:**

- A tied note is written small, without parentheses, with a tie under it.
  Parentheses are a ghost note's alone. A tie cut by the end of a line shows on
  both lines.
- Articulations go over the staff, centred on their number, the dot nearest and
  the accent outside. They rise over an arc on the top string and keep left of a
  prebend's line. They wait for the end of the line, when those arcs are known.
- A breath mark follows its note and takes room, as on standard notation.
- An ornament's other fret comes from the key, as its sound does (ADR-0091). A
  turn names two, in the order they are played. A fret under the open string is
  not written, nor one that would run into the next ornament.

**How they are drawn.** The first drawing of each is what a reader who chose
nothing sees:

| Symbol | Drawings |
|---|---|
| Vibrato | A wave of the string itself; a wave over the staff |
| Bend | An arrow the higher the farther the string is bent; arrows that end level |
| Hammer-on, pull-off | "h" or "p" between the numbers and an arc; the arc |
| Slide into or out of a note | Straight; curved |
| Tie | The tied number, small, and the tie; the tie |
| Mordent, turn | The sign with its frets over it; the sign |
| Palm mute | "P.M." once and a bar; a dashed line; a sleeve round the numbers |
| Let ring | Its words and a line that opens at the end; an open arc from each note |
| Pick stroke | The signs of a bow; arrows |

A symbol with one good drawing (the whammy bar, a trill, a harmonic, an
articulation) offers no choice. A wave of the string needs room beside the number
and nothing else leaving it: with a bend, a slide or a hammer-on, or on a short
note, it goes over the staff.

**The marks over a tablature share heights.** Each kind keeps one baseline along
a line, on the lowest height where its marks clear those of the kinds under it.
Fixed lanes gave a "P.M." and a pick stroke at the other end of the line two
heights of their own, and pushed the staves apart. This replaces the lanes and
the dashed runs of ADR-0190 on tablature.

**One choice serves the three views.** The drawing of a symbol and its colour are
preferences of the application, not of the song: the same file reads alike to the
person who opens it, whoever wrote it. A drawing that needs a string (a wave along
it) has an equivalent over a staff. Symbols are drawn in the colour of the notes
unless a palette or a colour of their own is chosen. Colours only repaint;
drawings lay the score out again.

**The menu of a symbol** opens with a right click on it, or with the menu key on
its note. What it changes in this note comes first and is an edit of the song,
which can be undone. What it changes in every symbol of its kind comes apart and
is a preference. A right click elsewhere keeps opening the menu of the measure.

## Consequences

Tablature alone says what the notation says, and with both views nothing is
written twice but what joins or moves notes. Fingerings stay on the standard
notation. The marks over a tablature are placed once per line: the cost is a few
bytes for each marked column and no other pass over the song.
