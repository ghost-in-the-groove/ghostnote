# 0477. The symbols beside the score: found, seen and explained

- Status: Accepted
- Date: 2026-12-22

## Context

The panel at the left of the score (ADR-0109) held every technique as a tile
with a sign, in groups that fold. Three things were hard:

- **Finding one.** A sign says little to who does not know it, a tooltip has to
  be waited for, and two groups held most of them.
- **Knowing which one it is.** A slide has six forms and a bend five. A name does
  not say what a mark does or how the score will write it.
- **Knowing whether it can go there.** A tile that did nothing on a rest looked
  like one that did. Nothing said that a hammer-on takes the place of a slide.

It also offered a drummer the same tiles as a guitarist, less a few.

## Decision

**One catalogue.** `symbol_catalogue` says, for each symbol, its forms, what each
does in a sentence, the words it is looked for by, its sign, how far it goes
when it goes somewhere, and which effect's key puts it on. It is the one place
that reads what the caret's note has, says why a form cannot go there, says what
it would replace, and makes the edit. The panel asks it, and so does the menu of
a symbol on the score (ADR-0476), which also asks it which symbols a mark is
drawn for (`symbolsOf()`) and makes its edits as the panel does, on every note
chosen. With several chosen the panel lights what all of them have, as a press
puts a symbol on until every one has it (2026-12-25).

**The command palette lists it too** (ADR-0135): a command for each form and for
each amount of a bend or of the whammy bar, with the key of the usual form,
found by the names and the words of the catalogue in the window's language and
in English. An amount goes on the form each note has. A command is on when every
note chosen has it. One that cannot go on the note is dimmed and says why; with
several notes chosen it goes on those that take it, as from the panel. A symbol
of another instrument is there once, dimmed, with whose it is: a name typed is
looked for. What opens a dialog is the menus'. The note is read once for the
whole list, when it is made.

**Who plays decides what is offered.** Seven players (guitar, bass, keys, bowed
strings, winds, voice, drums), from the track's kind and its General MIDI
program, each with their own groups, names and order. A symbol of another
instrument is not shown. Looking for it says who has it. One that a file brought
is shown among the note's own, to be taken off.

**Three states, not two:**

| The symbol | Shown | A click |
|---|---|---|
| Can go on the note | As it is | Puts it on, or takes it off |
| Would replace another | As it is, and says which | Replaces it, as one undo step |
| Cannot go there whatever is taken off | Dimmed, and says why | Says why |

**Three ways to see them:** cards with a drawing and a name, a list, and all at
a glance: signs alone, a family on each row, short bars between the kinds of a
family. The first two have an index of the groups and what the note has over
them, and under them what the symbol pointed at is and does. When what the note
has takes one more row, the list scrolls by as much: the card just pressed stays
under the pointer, and a second press takes its symbol off.

**The drawings are the score's.** A card shows two or three notes written on the
player's own staff, with the symbol put on by the catalogue's own edit, laid out
and painted as the pages are. A drawing cannot say what the score does not do.

**A symbol shows on the score before it is put on.** Where the pointer rests,
the score is laid out as the click would leave it, with what the click would draw
in the accent. It is the layout of a copy that shares every measure but the one
changed (ADR-0110), so the song is not edited, heard, saved or undone, and
leaving lays out the song again. What is new is read from the two layouts, not
from the symbol: an item drawn alike at the same column of notes is an old one,
wherever the spacing moved it. The marks found so take a voice of their own
(`notation::kTriedVoice`), which only the painter reads. The breaks draw nothing
and are not shown so.

**A bend and the whammy bar are drawn by hand** over what the note lasts: points
dragged in half semitones, with the fret each height sounds like. A drag is one
undo step, written when it ends. The form is read from the shape, as for a file
(ADR-0055).

**Its width settles where the cards fit** (236, 332, 428 and 524 px). Dragged
under 150 it closes down to a strip with those pinned and used lately. The score
keeps 400 px.

## Consequences

- A new symbol is an entry in the catalogue and its table: the panel, the search,
  the command palette and the drawings follow, and `ghostnote-cli app-commands`
  asks for its step (ADR-0233). The tests put every form of every symbol on a note of
  every player, take it off and undo it.
- The song is read once for each move of the caret, for all the symbols; a symbol
  tells the window only when it changed. Cards near what is in sight are made,
  the others when they come near.
- Resting on a symbol costs what an edit's layout does, on the worker, and one
  system painted; leaving, the same. Crossing the panel costs nothing, and only
  the last symbol rested on is laid out.
- A drawing costs a small layout the first time it shows. It is not kept: a card
  paints once and stays as a texture.
- The folded groups and their summaries of ADR-0109 are gone.
