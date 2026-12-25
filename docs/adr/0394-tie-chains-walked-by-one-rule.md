# 0394. Tie chains walked by one rule

- Status: Accepted
- Date: 2026-12-09

## Context

A tie (`NoteEffects::tiedFromPrevious`) says a note is not struck: it goes on
sounding the note before it. Which note that is was answered in nine places,
each with its own walk: validation, `soundingNotes()`, fretting, three walks
in the caret's edits (toggling a tie, moving a note to another string, the
velocity and timing of a tied note), three in the piano roll, MusicXML import
(played timing) and export (where a tie starts), and four in the app (the
roll's chain length and attack, the notes lane's written end, the timing it
shows). They disagreed:

- over the barline: most crossed it only after a voice that fills its
  measure, as playback does; moving a note to another string crossed it after
  any voice with beats, and the app's chain length skipped empty measures and
  measure repeats altogether;
- on the note continued: the same key and string, the same key only
  (fretting), or the same key and no string on one side;
- at a measure repeat: playback ties into the music it repeats, validation
  read the empty written measure and reported the same tie as
  `TieWithoutPrevious`.

So "Move note to another string" moved a note that playback strikes again,
the export wrote a tie that playback does not play, and a dynamic followed a
tie over a measure rest.

## Decision

`core/tie_chain.hpp` holds the rule; every reader asks it.

1. **What a tie continues.** A tie on a note continues the first note, in its
   order, of the beat before in the same voice that has the same key (MIDI
   number: B#3 continues C4) and, when both have a fret position, the same
   string (`continuesTie()`, `tiedNoteIn()`). Grace notes are outside chains:
   a tie on a beat's note reaches over its graces to the beat before, and no
   tie joins a grace note.
2. **The barline.** The beat before the first beat of a measure is the last
   beat of the measure before only when that voice is not empty and fills its
   measure exactly (`tieCrossesBarline()`). After a short or overfull voice or
   a measure rest the note starts anew.
3. **A tie that continues nothing** (another key, another string, nothing
   before) is no continuation: playback strikes the note, validation reports
   `TieWithoutPrevious`, edits treat the note as the head of its own chain,
   and the MusicXML export keeps its tie stop but starts no tie before it.
4. **Measure repeats.** `TieChains` reads a voice as written (`Written`, what
   edits change: a measure repeat is empty and ends every chain) or as it
   sounds (`Sounding`, what playback, validation and the notes lane read: a
   measure repeat holds the music it repeats, `repeatSource()`). A tie after a
   measure repeat is therefore valid and joined in playback, while an edit of
   it reaches only the measures written.
5. **The chain.** `TieChains` answers `previous()`, `next()`, `head()` (the
   note struck, whose effects and played timing the chain sounds with),
   `from()` and `lengthFrom()`, plus `beatBefore()` and `beatAfter()`. It holds
   references only and allocates only in `from()`; the passes over a whole
   song (`soundingNotes()`, fretting, MusicXML import) stream with the two
   predicates and the same barline arithmetic instead of walking per note.
   (Amended 2026-12-23: what ends the note, a slide out and the breath after its
   beat, is written on the last note of the chain, where an edit over a barline
   puts it (ADR-0407). `endMarksOf()` reads it there for playback, the MIDI
   export and the notes lane; a chain that has it on another note, the head
   included, sounds the same. Only a note with others tied on is walked.)

6. **An edit that cuts a tie strikes the note after the cut** (added
   2026-12-25). An edit of whole measures or voices knows where it leaves a
   beat after another one: measures put in, taken out, pasted, repeated,
   written over or given a measure repeat, part of a song transposed or
   retuned, a voice cleared. Where it finds strings again for the notes it
   moves, that is every beat with a tied note, since another note may have the
   string the first one went to. It names those places to `strikeLostTies()`
   (`src/core/src/lost_ties.hpp`), and the notes left tied to nothing there are
   struck in the same undo step, as loud as the note they were held from (one
   pasted without that note, as it is written). A place in a measure repeat
   stands for the note after the signs, which is held from the music they
   repeat. A tie that continued nothing before the edit stays as it was, and so
   do the ties the edit itself writes. Swapping or moving a voice cuts none:
   the music is still there under another number, and voices are swapped
   through a passage one measure at a time, so the ties over its barlines stay
   written, struck by playback (point 3) until the measure beside it is swapped
   too. An edit of single notes hands on the attack along the written chain
   (point 4) and does not look past a measure repeat.

The edit that adds a tie keeps its own choice of what to tie to (the note on
the string, or a single note of the beat before, whose pitch it takes); it
reaches back by `beatBefore()`. (Amended 2026-12-25: the notes tied on to the
one it ties take that pitch with it, as one held note. It is an edit of single
notes, so that is the chain as written (point 4): a note held over a measure
repeat after it keeps its pitch and its tie, and is struck by playback, as when
a fret is typed over a held note.)

## Consequences

- Tests in `tests/core/test_tie_chain.cpp` pin the rule and the cases where
  the walks disagreed, and check that every note playback strikes heads a
  chain as long as playback sounds it.
- The note-edit module that will serve the caret and the piano roll builds on
  `TieChains` rather than on walks of its own.
- Staff notation still draws ties by staff position (`standard_staff.cpp`),
  and the fretboard's note toggle clears the next tie by its own test: both
  can ask `TieChains` when next changed.
  (Amended 2026-12-25: staff notation joins the noteheads by `continuesTie()`,
  as staff position lost the tie across a change of clef or of octave line.
  A tie that continues no note of the beat before has no arc and its note
  takes its accidental; unlike `TieChains`, the drawing still joins over a
  short or overfull measure.)
