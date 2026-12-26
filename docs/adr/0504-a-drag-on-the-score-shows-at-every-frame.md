# ADR-0504: A drag on the score shows at every frame

- Status: accepted
- Date: 2026-12-26

## Context

Dragging a barline or a selection stuttered. Three causes, measured in the
application with a pointer that moves 1000 times a second:

- `JobLane` runs a layout and, when a newer request waits, drops what the running
  one gave. While the pointer keeps moving a newer one always waits, so the layouts
  that got done were thrown away and the barline jumped when the hand paused.
- A line is justified: making a measure 10 % wider does not move its barline 10 %.
  The barline drifted from the pointer, and a measure that no longer fitted sent
  the line's last measure to the next one in the middle of the drag.
- Each step of a selection told every panel that shows what the next edit goes to
  (the symbols, the notes' values, the velocities), several times a frame, and made
  the marks of the selection anew.

## Decision

**A step of a drag that gets done shows.** `JobLane::request()` takes `interim`:
what such a request gives is delivered also when only another interim one waits. The
last request, the one of letting go, still wins over all of them, and `drop()`
silences every one before it.

**The barline stays under the pointer.** `ScoreBarline` asks for a width, sees where
the layout put the barline, and corrects the next one by it. It holds a little at
100 % and where the measure is as wide as the one before it, and says so.
It asks once a frame, since no more than one width of each shows.

**A width tried moves the caret's box, not the caret.** `caretPlaced()` tells where
the caret is drawn, for the page; `caretChanged()`, which some twenty panels hear,
waits for the width that is kept.

**Only the line dragged changes until it is let go.** The preview keeps the breaks
of that line as they were; letting go lays the song out as the new width asks.

**A selection moves once a frame** and its marks stretch instead of being made
again. `ScoreDocument::holdEditPlace()` keeps `editPlaceChanged()` for the end of
the drag. Near an edge the view scrolls at every frame, faster the closer the
pointer is to it.

## Consequences

- The panels show the notes selected when the button is let go, not on the way.
- A measure widened past what its line holds squeezes the others until it is let
  go; then the line may break elsewhere.
- Whoever adds a drag that asks a `JobLane` for each step passes `interim`.
