# 0522. The mouse selects until it is told to write, and the loop takes the selection

- Status: Accepted
- Date: 2026-12-31

## Context

A second click on the notation wrote the note the first had marked (ADR-0491), and
one click on a gap of the piano roll wrote a note there. Clicks meant to look
around, to select or to let go of a selection left notes in the song.

A loop had three ways in. Ctrl+L marked A where playback was and then B, whatever
was selected. The button of the command bar looped the selected measures, but not
selected notes or beats, and only with no loop on. A third command, Loop selection,
did the same for measures. Someone who selected a phrase and pressed Loop got an A
somewhere else.

## Decision

- **Writing with the mouse is an option, off at first**: "Write notes with the
  mouse" in Settings ▸ Editor (`mouseWriting`). Off, a click marks, selects or lets
  go, and a double click on the notation selects the measure. The keyboard writes
  what is marked, and Add note here stays in the piano roll's menu. The neck, the
  drum pads and the pattern grid go on writing: they are instruments to play.
- **One loop command**, `AudioController::markLoop()`, for the key, the button and
  the menu. What is selected, notes, beats, measures or a section, is looped at
  once, also in place of another loop. Once that is the loop, the command ends it.
  With nothing selected it marks A and then B as before. Its name says which it is.
- A click on a section in the Song panel selects its measures.
- The band over the score goes from the first note the loop plays to the last, not
  over the whole of their measures.

## Consequences

- Those who wrote with the mouse turn it on once.
- Play loops a section clicked in the Song panel, as it does any selection
  (Escape lets go of it).
- A loop with a name is still of whole measures (ADR-0197), and so are the places
  its handles are dragged to.
