# 0517. A performance is written on the beat it was played on

- Status: Accepted
- Date: 2026-12-29

## Context

MIDI import places the notes on a grid chosen beat by beat (ADR-0009), and the
beat is the file's: its division and its tempo. A performance recorded without a
click, one transcribed from audio or one written in seconds has a tempo that is
only a default, almost always 120. Its notes are then steady on a beat that is not
the file's, and drift across it: a plain rock beat played at 124 and imported at
120 came out as thirty-second rests, double dots and triplets, a different
mistake in each measure, with the bass drum of beat 3 written before it.

No grid mends that. The mistake is the beat, and the rests, the dots, the ties and
the voices all follow from it.

## Decision

Before anything else is read, `detail::followPlayedBeat()` asks whether the
attacks of all the tracks follow the file's beat, and when they do not but follow
another, steady one, moves every event so that this beat is the file's quarter note
and the measures start on it. The tempo becomes the one found, a whole number
when it is within a tenth of one, and a warning says so. What reads the file
after that does not know.

- **Finding it.** For each tempo from 50 to 210, how near the attacks fall to one
  place of its sixteenths, or of its triplets (the length of their mean around a
  circle), times how much they favour the beat and its half, how much the bass drum
  and the snare take turns on the beats, each hit by its force, and a mild preference
  for tempos about 100, which settles two an octave apart. The first 256 attacks
  give the tempo; a straight line over all of them, its detail and its start.
- **Where measures start.** On the step that puts most attacks on beats, the bass
  drum on the odd ones, the snare on the even ones and the crashes on the first. A
  tune without drums starts on its first note.
- **Files left alone.** Those written on a grid (nine attacks in ten on one), those
  with changes of tempo or meter, which follow a player already, those that count
  in dotted beats, those with fewer than 16 attacks, and those whose attacks have no
  steady beat. Played to a click, a file keeps its beat: drums keep it when it
  explains them nearly as well as the best one (0.7 of its score), anything else
  as soon as the notes are on its sixteenths or its triplets. A file on its tempo
  but more than a quarter of a sixteenth off its beat only moves.

## Consequences

- Six written drum patterns, each at 30 tempos from 60 to 184 and two amounts of
  human looseness (5 and 12 ms), measured on a prototype of the same search: the
  tempo is right in 334 of 360, and most of the others are read at double or half,
  which is another way to write the same rhythm. On notes at random times, on swing
  and on tunes played to the file's tempo it claimed a beat in almost none.
- Without drums there is less to go by. Of random tunes at another tempo, the same
  prototype found about four in ten at their tempo and one in ten at double or half;
  four in ten stay on the file's beat, as before, and one in ten takes a wrong one.
- Playing that speeds up and slows down has no single beat and is still written on
  the file's. Following it measure by measure would need a tempo for each.
- The notes keep how they were played: `NoteTiming` holds each one's distance to
  where it is written (ADR-0374), now from its own beat.
- Files that need it pay for the search, whose tempo looks at 256 attacks at most:
  ten minutes of played drums take 0.41 s to import in the unoptimised build, against
  0.29 s for the same notes on the grid. The others pay one pass over their events.
