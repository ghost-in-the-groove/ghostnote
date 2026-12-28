# 0503. The string of a note written on the staff, and nothing moved by accident

- Status: Accepted
- Date: 2026-12-26

## Context

Writing on the notation (ADR-0491) says a pitch. On a guitar that is not enough: the
same note is on up to six strings, and which one it goes on is half of what a
tablature says. The program took the string of the caret, or the nearest that had
the note, and showed it once written. So a note went where nobody asked, often far
from the hand, and moved the others of its chord out of the way without a word.

Other things happened without being asked for. The room between the staff and its
tablature belonged to the nearest of the two, so low notes on ledger lines put the
caret on the tablature. A digit left the staff. A drag that began on a note moved it
twelve pixels later, by semitones, though the staff has lines. A barline dragged a
little down broke the line. In a chord drawn small there was no telling which note a
press would take.

A prototype with every option side by side was tried with the player before this was
built.

## Decision

**The string proposed is the one nearest the hand.** `core::planString()` weighs
each string that has the note with the costs of ADR-0196: how far the hand moves
from the notes around it, how wide it opens with the chord, and whether another
voice is on the string. `core::StringRules` says what else it may do when the best
one is taken: go to another free string (the default: nothing written moves), make
room by moving as few notes as it takes, or take the place of the one there.
`enterWritten()`, `enterPitch()` and what is shown before writing use the same plan,
so what shows is what is written. On a tablature a letter still goes on the caret's
string.

**It shows before it is written.** With a note marked on the staff its number stands
in outline on the tablature, with the notes it would move or take away. The player
picks another string with its number, by pointing at it, or with Control and Up or
Down, which are the keys that move a written note between strings. 0 goes back to
the proposal. A digit is the string and not the fret because the note already says
the fret once the string is known, and there are six strings to twenty-four frets.
The part of the neck picked stays while the note changes.

**What cannot be played is not written; what is awkward is, and says so.** A note
under the open string has no fret, so it is refused by name of the strings that do
have it. A wide stretch, a very high fret or another voice's string only say so. A
notice is a few words by the note: red for not written, orange for worth a look,
purple for told. The status bar has the keys that do something at that moment, and
only then.

**The caret goes on by itself** after a letter, Enter or a second click on the
staff, and Shift adds to the chord it has just left. A click or Enter joins the
chord that is there; a letter takes its place, and says what was lost with a button
that takes it back.

**The room over the tablature is the staff's while one writes there**, and Down goes
on to the lowest note the strings have before it goes to the tablature.

**A press never moves what was not chosen.** A drag moves only notes chosen before
it, and selects from any other. A note dragged goes to the line pointed at, with the
key's accidental, or to the string pointed at, where it sounds the same. The barline
only changes a width: a line is broken from its menu. Whatever a drag, a deletion of
several notes or a letter over a chord did is said by the note with a button that
undoes it.

**A chord is picked by its parts.** What a click would take lights up first. A click
on the stem takes the whole chord; a drag up or down takes some of its strings, and
sideways goes on to beats; Shift and the arrows add the next note. When its heads
are less than ten pixels apart, resting the pointer there offers them one under
another. The two ends of a selection can be dragged.

**One setting, three ways.** Guided, Discreet and Free set at once the preview, the
keys on the status bar, the notices, what can be dragged and what a taken string does;
each of them, and the other options of writing, can be changed below (`WritingAids`).
None of them writes a note under the open string or two numbers on a string, and undo
is always there.

**A measure short of beats with a single voice has only its shade.** The badge says
which voice it is, which one voice alone does not need. Pointing at it says how much
is missing and fills it. With two voices or more the badge stays.

## Consequences

- `pitch` in the command line takes `string <n>`, and `string` a number, so that
  every string rule is tested without a window
  (`tests/core/test_string_choice.cpp`).
- `StaffCaret` holds what is not written yet: the note, the string asked for and the
  part of the neck. The document still holds the beat, the voice and the edit.
- Since 2026-12-28 a note put or moved on the piano roll takes its string by the
  same measure: the hand as the notes before left it, the effort from there, and
  no string another voice sounds on while there is another.
- The proposal looks at the notes before (at the next ones when there are none),
  up to the reach of ADR-0196, not at the whole song: a passage entered from its middle may want `optimize fretting`
  later.
- Changes the string rule of ADR-0200 on the notation, and a digit on the staff and
  the break by a drag of ADR-0491.
