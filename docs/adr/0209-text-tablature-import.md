# 0209. Text tablature import

- Status: Accepted
- Date: 2026-12-01

## Context

Most tabs on the web are plain text: lines of dashes with frets on them,
one line per string, among prose, chord names and lyrics. Players expect to
open such a file, or paste one, and get a song. Text tabs have no standard:
each writer spaces, labels and marks them a little differently, and most say
nothing of the rhythm, the time signature or even the tuning. An importer
therefore has to guess, and the guesses must be visible (ADR-0007 lists what
an import could not hold as warnings; here it lists what it assumed too).

## Decision

**One pass over the lines.** The text is split into lines once, as views
into it (no copy), and read top to bottom. A line is a string of a staff when
it holds, after an optional label ("e|", "Eb|", "B-"), mostly dashes, bar
lines, frets and the marks below, with at most one other letter; it ends at
two spaces, or at a repeat count after its last bar line ("| x4", "|x4"), so
that count is trailing text. A run of four to eight such
lines is a staff; shorter or longer runs are read as text, with a warning
when they hold two lines or more. Everything else is prose. A text with no
staff is an error ("no tablature found").

**What the prose says, before a staff.** A time signature on a line of its
own ("3/4", "Time: 6/8") holds from the next staff on. "Tuning:" followed by
letters from the lowest string ("D A D G B E", "DADGAD"), or naming drop D,
a half step down or standard tuning, gives the tuning of staves without
letters of their own; a line naming a tuning it cannot read warns. "Capo"
with a number or a Roman numeral, "tempo" or "bpm" with a number, and the
labels "Title:", "Artist:", "Album:", "Tabbed by:" are read too, several on
one line ("Standard tuning, capo III, 96 bpm").
2026-12-25: strings spelled out after "tuning" or in brackets are read. "Eb",
"B" (seven strings) and "F#" (eight) standard are read; standard for another
note ("D standard"), a drop other than D ("drop Db"), a step other than a half
down and a drop on top of one are not, and warn. The note of a key ("Key: Eb,
Standard tuning") is not the tuning's. Beside "drop D" a step told of the low E
or the 6th string, and of nothing else in its clause, is the drop itself; any
other warns. "Step by step" is no step.

**Tuning.** The letters at the start of the lines give it, the top line the
highest string: the lowest string goes in the octave where a guitar's lowest
string sits (F#1 to F2) or, with four or five strings, a bass's (F#0 to F1),
and each string above is the nearest of its letter above the one below. A
staff without letters takes the tuning written above it, or standard tuning
for its number of strings, said once per track. Flats in the letters spell
its notes with flats.

**Tracks.** Staves with the same tuning are one track, their measures one
after the other. A staff with another tuning starts another track at
measure 1 (a bass part after the guitar's, as tabs often give it), said;
shorter tracks end in measure rests. Four strings make an electric bass,
five a five-string bass, seven or eight a seven-string guitar, others an
electric guitar.

**Measures.** A column where half the strings or more have `|` is a bar
line; neighbouring bar columns are one bar line (a double bar when there is
no repeat). `*` or `:` beside one makes it a repeat: after it a start, before
it an end played twice. "x2", "x4", "(x3)" or "2x" after a bar line, on a
string line or the line over or under the staff, is how many times the
repeat closing there plays, "x 4" and "4 times" too; with no start written since the repeat before,
it starts at the staff's first measure, or after that repeat, said. Music
before the first bar line or after the last, when there are dashes or frets,
is a measure too. Labels of different widths are lined up by where each
line's music starts.

**Frets and techniques.** Frets are one or two digits (two while the number
is a fret of the neck); a note that starts inside another's digits ("10"
over "8") belongs to the same beat. Techniques are read as text tabs write
them: `h` and `p` make the next note legato; `b` bends to the fret after it
(a full step when none is written, said) and `r` releases it; `/`, `\` and
`s` between two frets are a legato slide, before a fret a slide in from
below or above, after one with nothing after a slide out up or down; `~`
is vibrato; `x` a dead note; `<12>` a natural harmonic and `[12]` an
artificial one an octave above the fret (text tabs disagree on square
brackets; this is the common reading); `(5)` a ghost note; `t` before a fret
(or after one) tapping. "PM" and "let ring" over the staff, with the dashes
after them, palm mute or let ring the notes under them. Anything else on a
string line is ignored, counted once per measure as "marks not understood".

**Rhythm.** Where a line of rhythm letters (`w h q e s t` in either case, a
dot for each dot) is written over or under the staff, each letter is a beat
and the notes under it, or after it until the next letter, are its notes;
when the letters of a measure do not fill it, the measure falls back to its
spacing, said. Otherwise the rhythm is guessed from the spacing, said per
measure: the smallest gap between two notes is the unit and every gap a
whole number of units (a finer unit when the gaps are not); dashes before
the first note are padding up to the smallest gap, a rest when longer; the
space after the last note is its length. The measure becomes the grid of
whole, half, quarter... 64th notes whose slots come nearest that count of
units, the last note taking what is left. A gap no single value holds is a
note and rests. A single note is the whole measure, or after a long lead a
rest and the note on the nearest quarter. The time signature is the one
written above, or 4/4, said once.

**Chord names.** A line over a staff whose words are all chord names gives
the chord symbols of the beats under them (a measure rest is written out as
rests to carry one).

**Robustness.** Numbers are bounded where they are read (frets past the neck
are dropped with a warning, bends at two octaves, repeats at 255 times), the
text is limited to 64 MB, and a fuzz test damages the corpus files at random
and checks that every result is a song the native format accepts.

## Consequences

- `ghostnote-cli import song.txt` reads text tabs, with every guess in its
  warnings; `openFile()` reads `.txt` too, so the app opens them.
- The app's side is left for later: Edit ▸ Paste tablature, and the
  "Reading options" that would let the player change a guess (the time
  signature, the tuning, the rhythm per measure, a staff read as another
  instrument) and see the song again.
- Lyrics between staves are not read yet, nor triplets in the spacing, a
  time signature taken from a rhythm line, pre-bends written as "(7)b9",
  slides and hammer-ons across a bar line, or a guitar and bass written as
  one run of ten lines without a blank line between them.
  ADR-0254 reads them.
- Text tabs vary without end: each new real-world habit gets a corpus file of
  its own (`tests/corpus/text/`), made by us, never copied from a tab site.
