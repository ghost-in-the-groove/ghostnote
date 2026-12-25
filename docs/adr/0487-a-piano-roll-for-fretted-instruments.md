# 0487. A piano roll for fretted instruments

- Status: Accepted
- Date: 2026-12-23

## Context

The piano roll (ADR-0265 to ADR-0274) showed pitch and time only. A guitarist
could not see in it which string a note is on, where the hand is, or how a note
is joined to the next one, and had to read the tablature beside it. The model
knows all of that: a note keeps its string, and its fret follows from its pitch
and the tuning.

## Decision

**The aids belong to fretted instruments.** A track with a tuning gets a button,
a pick, that turns them on and off together. A piano or a drum kit has no such
button, since there it would mean nothing.

**A string is a number in a disc, with a colour of its own.** The same disc is on
the notes, beside the keys at the pitch of each open string, and at the head of
its row. A note keeps the colour of its track, which is the same all over the
window; "Colour of the string" is a choice in the Show menu.

**The rows are keys or strings.** By strings a row is a string and a note says its
fret first. Dragging a note to another row keeps its pitch and changes the string;
where a string cannot give that pitch the row turns red while the note is over it
and the drop does nothing. (Amended 2026-12-25: a natural harmonic keeps the key it
sounds, at the node of the new string, ADR-0196.)

**What is not a note goes in the ruler.** `rollGuide()` (`roll_guide.hpp`) reads it
from the song and the played notes, without Qt:

- the sections as they play, "Verse · 2 of 2" when it repeats;
- the chords over the measures;
- the position of the hand, the frets its first finger covers, which changes only
  when the notes ask for it, with a jump of five frets or more in the warning colour;
- the technique: spans of palm mute and let ring, and the strokes of the pick,
  which turn round with a click and open with a drag.

Nothing of it is kept in the song: it follows from the notes, so it cannot differ
from them.

**Joins are drawn on the notes.** A thin line goes from a note to the next on its
string; a hammer-on, a pull-off or a slide is a plain line with its sign. A bend is
its own curve over the bar, with a handle at each point.

**Everything folds and still reads.** Each lane has an arrow, and folded it is a line
22 px high that shows its shape. The keys fold to a narrow column, the ruler to one
row. The score folds to a line of tablature on the time of the piano roll, so each
number is over its note, and the piano roll to a map of the whole song. A panel too
low for its lanes folds the ones not touched last by itself. What is folded and what
shows is kept with the window as words, `;roll=…`, only where it is not the first
choice.

**It is two ways because there is one model.** The line of tablature is the same
`NotesLaneView` as the notes, drawn in another way (`tablature`), so a gesture in
either is the same edit and the same undo step. The note to come shows under the
pointer in both, and a digit typed on a selected note is its fret in both.

**In the piano roll a copy is of notes.** Ctrl+C, Ctrl+X and Ctrl+V were for whole
measures everywhere (ADR-0027). With notes selected and the keys in a lane they are now
for those notes: `clipNotes()` keeps them with the song as it was, whose measures it
shares, and `pasteNotes()` writes them right after, at the caret when it has moved, or
where the menu was opened, on the same track or another of its kind. What they meet
there goes, since a voice sounds one thing at a time, but for a chord they join. The
score and Edit ▸ Copy still take measures, and a later copy of either kind is the one
that is pasted. The clipboard holds both (`core::Clipboard`), so notes too go from one
song open to another.

**Playing does not paint the lanes.** The notes that sound are drawn by an item of
their own (`LitNotesView`) over the lane, which paints only when the set of lit notes
changes. The guide is worked out once for each song and sequence.

**The wheel.** Alone it moves over the rows, with Shift along the time, with Ctrl it
zooms the time and with Ctrl and Shift the rows, about the pointer.

## Consequences

- The volume lane shows from the start, folded: the panel says what it holds without
  a menu.
- The lower panel opens 460 px high, not 300, so that the notes and the dynamics have their room.
- Rows are never fitted lower than 16 px, where a string and a fret still read: a song
  with a wide range scrolls instead, and Ctrl+Shift+wheel goes as low as 6 px.
- A note wholly out of the time in view draws no line to those in view.

## Rejected

- Notes coloured by string at first: two tracks would then look the same.
- A guess of the string for a note that has one. The song's own string is shown, and
  `fretting` (ADR-0196) only offers one for a new note.
- Keeping the position of the hand in the song: it would be a second truth beside the
  notes.
