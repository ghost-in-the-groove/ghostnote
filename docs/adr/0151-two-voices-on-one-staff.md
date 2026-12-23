# 0151. Two voices on one staff

- Status: Accepted
- Date: 2026-11-27

## Context

A staff holds up to four voices (ADR-0004). With several, the first and third
point their stems up and the others down, and their rests move up or down
(ADR-0012). Their notes, though, were all placed on their column's x: where
two voices had notes starting together a second apart, or in unison with
different noteheads, the noteheads were drawn into each other. ADR-0012 listed
it as not covered. The layout issues of ADR-0150 find it on a song written for
it: it is a fault of the automatic layout, and no writer should have to fix it
by hand.

Engraving practice is the same in the references: Elaine Gould, *Behind Bars*
(Faber Music, 2011), on two parts sharing a staff, and the behaviour LilyPond
documents for collisions of voices (Notation Reference, "Collision
resolution"):

- notes a second apart are written side by side, the upper part's note on the
  left, so that the two stems stand in one line;
- a unison of the same notehead and the same dots is one notehead, both stems
  on it;
- a unison of different noteheads (a quarter against a half) or different dots
  is written side by side, the lower part's note on the right, clear of the
  upper one's dots.

## Decision

- After the chords of a measure are shaped, each column whose chords come from
  several voices is looked at. A chord of a voice with stems down moves right
  of its column (`Chord::shift`) as far as the chords of voices with stems up
  that start with it need:
  - nothing when every note of one is a third or more from every note of the
    other, or their unisons share their notehead (the same glyph and dots, not
    moved aside inside their chord, neither a ghost note; the same letter with
    another alteration, F and F sharp, is no unison: both are written, each
    with its accidental, in the order of the noteheads);
  - a second apart, with stems on both and no dots on the upper chord: until
    its stem stands on the upper chord's stem;
  - otherwise (a unison of different noteheads or dots, a unison and a second
    together, notes without stems, dots or noteheads moved aside inside their
    chord): right of the upper chord's noteheads, and of its dots with a dot's
    gap after them.
- The chord that moves takes its noteheads, dots, ledger lines, stem, flag,
  ties, slurs and marks with it, since they are all drawn from its x. Its
  accidentals (and the fingerings left of them) go back left of the upper
  chord's ink.
- The column's ink is the union of its chords' ink as they stand, so spacing
  makes room for the chord that moved. The column's x, where its caret, lyrics
  and dynamics are, does not change.
- Chords of several voices that stay at their column's x (a third or more
  apart) and carry accidentals have them stacked together, as one chord's
  are: in columns left of the leftmost notehead, two in one column three staff
  spaces apart, the same accidental of a unison once. What stood left of each
  chord's accidentals (its fingerings, its grace notes) goes left of them all.
- Tablature is not affected: frets of different voices are on their own
  strings.
- Only columns with chords of several voices are looked at, in one pass over
  their few chords, with nothing allocated.

## Consequences

- No notehead of two voices overlaps another: the layout issues of ADR-0150
  find none on the cases above, and the corpus stays clean.
- A dotted note of the upper voice a second above the lower voice's note puts
  the lower one right of the dot, wider than engravers who let the dot touch
  it; an upper voice with a note a step under the lower voice's (voices
  crossed) is treated as a second.
- Fingerings and grace notes of the chord that moves go left of the upper
  chord with its accidentals (amended 2026-12-23).
- Three or four voices (amended 2026-12-23): the first chord with its stem up
  and the first with its stem down are placed as above. Each of the others then
  moves right of whichever chord already placed its noteheads, parentheses or
  dots would be drawn over, a little further than a second within a chord, so
  that two stems the same way are not read as one chord. The accidentals of
  such a column are all in one stack, left of every chord.
