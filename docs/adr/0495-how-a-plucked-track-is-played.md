# 0495. A plucked track has a playing style, and its repeated notes vary

- Status: Accepted
- Date: 2026-12-24

## Context

A score seldom writes every pick stroke or finger, but a sampled instrument
has other samples for each (ADR-0472, ADR-0493). Where none was written the
sampler took down and up by turns, whatever the rhythm, on every fretted
track: a riff of down strokes, a fingered bass or a banjo roll could not be
heard. Nothing said so in the app, and the track's panel was a list of buttons
that opened other places.

A repeated note also sounds like a machine when it is the same sample twice.
Libraries answer with several takes and with chance, and a few songs want
neither.

## Decision

**A style for each track.** `Track::playingStyle()` is one of
`core::PlayingStyle`: pick on the beat, alternate or down; fingers one a string
or index and middle; hybrid; slap; three fingers; clawhammer; thumb. `Auto`, the
default, is its instrument's usual one. `playingStyles()` gives those an
instrument is played in, its usual one first; a style the instrument lost with a
change of sound plays as `Auto` and comes back with it.

**What is written comes first**, then the style. `addBeatTurns()` works out a
voice of a measure alone, so each measure starts its turns again and an edit
changes no other measure. On the beat, a stroke is down on a beat and up between
two, so a rest does not turn it round.

**The sequence carries the stroke** in every note it strikes: what plays the
sound decides nothing, and the command line, the live player and an export
agree. A library without a stroke's samples falls back as ADR-0493 says.

**Repeated notes vary** unless `Track::variedTakes()` is off. On, the sampler
goes round the takes, draws the random opcodes, and draws `lorand`'s number at
least a quarter of the way from the last one, so that of four takes by chance
none comes twice running. Off, it plays the first take with nothing drawn. The
strokes stay: they are how the note is played, not chance.

**Kept in Ghostnote's own file** (`playingStyle`, `steadyTakes`, each only when it
is not the default). The other formats have no place for them, and say so.

**The panel** shows the track in the order it is thought of: its name, what
sounds, how it is played, its strings, its effects. A string is tuned with the
arrows beside it; changes one after another are one undo step, each worked out
from the notes as they were before the first, so trying a tuning and going back
loses nothing. What to keep, the notes or the frets, is asked only when a
change moved some. An eye shows the strokes the style decides, faint, in the
score. It is a look at what sounds, off at first, kept by the window and never
exported: it would add a row over every staff.

## Alternatives

- Writing the strokes into the song: an edit nobody made, wrong after the next
  change of rhythm.
- Deciding in the sampler: it does not know the beat, and each player would do
  it its own way.
- One switch for the whole app: a drum machine beside a guitar wants it off for
  one of the two.

## Consequences

The first note of a measure is always the first turn of its style, so an odd
count of notes plays two downs across the barline.

A joined note keeps the stroke of the note it follows.
