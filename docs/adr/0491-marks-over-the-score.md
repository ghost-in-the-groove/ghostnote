# 0491. The marks over the score, and writing where one presses

- Status: Accepted; the second click that writes amended by 0522
- Date: 2026-12-24

## Context

Four things are marked over the score and never in it: the measure one is in,
the caret, what is selected and what sounds. All four were the theme's accent at
one strength or another, so the measure and the caret inside it were hard to tell
apart, and a selection looked like either. The numbers of the measures (ADR-0476)
stood in a row of their own with a band that lit and was dragged, which made the
least important thing over the music the most visible one.

Selecting with the mouse took whole measures from that row, or a box of notes
from the page. Nothing selected "from here to there", as text is selected.

Writing on the notation needed a mode (Select and Write, ADR-0200) that writing on
the tablature does not, and had no way in from the keyboard.

A prototype with the options side by side, dark and light, was tried with the
player before this was built.

## Decision

**Each mark has a colour of its own**: the measure is the page's ink, faint; the
caret the theme's accent; the selection blue; playback turquoise. Where the accent
is itself a blue or a cyan the selection is violet. The reader changes any of them
in Settings, from seven colours or one of their own, with its opacity, apart for
dark and light pages. The opacity not chosen is worked out so that any colour
stands out from the paper as much as the first one does. Settings says when two
marks look alike or one hardly shows, by their distance in OKLab, and lets it be:
it is the reader's choice. `ScoreMarks` works all of it out and `Theme.marks`
hands it to the views, so no view mixes a wash of its own.

**The measure and the caret have three looks**: the shade and the frame of
ADR-0173 (the first), the caret's string filled in, and everything else dimmed
under a veil of the paper.

**A drag that starts inside a staff, or between it and its tablature, selects
beats**, since the two are one staff to whoever reads them, across measures and systems,
scrolling at the edges. It is whole measures only once it has every beat of them.
A drag that starts anywhere else draws a box and takes the notes in it, and so
does one with Shift. Where it starts is enough to tell them apart, as in a text
editor whose margin is not its text, so neither needs a mode. A note is still
dragged to move it. The notes of the beats are the document's selection, which
every command already works on; `ScoreGestures` keeps only the beats, for the
rests among them to show, and drops them when the selection is another.

**One writes where one presses.** A click on the notation puts the caret there, on
a pitch, shown as a notehead to come. Enter, a second click or a letter writes it,
Shift adds it to the chord, the arrows move it by steps, and Up from the first
string goes there from the tablature; a digit or Escape goes back. There are no
Select and Write any more, nor a note under the pointer as it moves. One click
never changes the song. `StaffCaret` is only a pitch beside the document's caret:
the beat, the voice and the edit are the document's, as before.

**The numbers are only numbers**: small, in the colour of the staff's lines, over
the barline their measure starts at, or after the clef and the signatures at the
start of a system. They stand at one height and rise only over ink in their place
(`notation::measureNumbers()`). A measure is selected with a double click. The A-B
loop keeps a row over the system for its band and its ends. Every measure has 0.7
of a staff space more before its first note, on paper too, which gives the number
and the barline their air.

**What sounds is painted again** in playback's colour by `NoteInk`: the notehead
filled, the fret on a solid chip. A wash over it only dimmed it.

**A barline that can be dragged lights up itself**, with a grip between the staves,
a dotted line where it was and the width it takes in hundredths. **The scroll bars
are one**, a thin line that grows as the pointer comes near. The pointer's shape
says what a press would do in every place.

## Consequences

- Copying a stretch of beats copies the measures it is in, as with any notes
  selected: the clipboard holds measures.
- A tablature alone and a drum staff have no caret on the notation; drums keep
  their lanes.
- The wider gap after a barline moves every layout a little: a line may hold a
  measure less.
- The place of the caret on the notation, the beats between two points, the veil and
  the barline's pieces are functions of a page and tested without a window
  (`test_score_gestures.cpp`, `test_staff_caret.cpp`, `test_score_marks.cpp`).
- Supersedes the row of numbers of ADR-0476 and the mode of ADR-0200; how a click
  finds the note written there stays.
