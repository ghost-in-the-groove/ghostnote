# 0496. A panel makes only what it shows, and moving an edge touches only what moves

- Status: Accepted
- Date: 2026-12-26
- Extends ADR-0489 (panes are kept, nothing hidden is painted) and ADR-0494
  (what was not opened is made while the person is still)

## Context

The queue of ADR-0494 hides the first use of a panel from who waits a moment, not
from who opens one at once, nor in a slow machine or a debug build. Measured before
anything was made ahead, on a song of 16 tracks, the first frame of any tab of the
lower panel took 0.2 to 0.3 s, whichever it was: with the panel came the whole piano
roll, the tools of the five tabs and some twenty menus and popups that are hardly
ever opened. Going back to the piano roll took 60 ms, two thirds of them painting
again lanes in which nothing had changed. And Settings made the rows of a category
anew each time it was chosen, 20 to 70 ms.

Dragging an edge had two costs that were nobody's. Qt 6.12 makes every `Text` with
the flag `ItemObservesViewport`, meant for long texts, and takes it away the first
time it is given one. The empty texts of a panel (a field's placeholder, a note that
is hidden) keep it, and at every move each has Qt visit its brothers and those of all
that hold it. With 270 of them, 3,900 of the window's 9,700 items were visited at
each step: about half of what the step cost. And the timeline of the tracks, fitted to its room,
painted every note and measure number at each width.

## Decision

**A menu is made the first time it opens** (`LaterMenu.qml`): a `Loader` that makes
it as it is asked for, places it beside what asked and closes it when what it is of
hides, so that no tab lists the menus the others must close. For the menus of the
lower panel, the tracks, the tracks in view and the track's panel. A menu
that a panel shares with nothing and opens in a frame needs no queue.

**The tools of a tab and its pane are made for that tab.** The piano roll is a pane
as the others are (`rollPaneLoader`). The rest are made after the first frame or
ahead (`LowerPanel.makeMore()`), the piano roll first.

**A painted item that shows again unchanged paints nothing.** `PaintedItem::update()`
asked for while it is hidden waits until it shows, and is the only reason to paint
then. A view no longer asks for it by hand as it shows, nor checks whether it is
visible before it asks. The piano roll keeps the rows it was at too, unless
something changed meanwhile: then it goes to the caret, as before.

**The rows of each category of Settings are kept**, and those of the others are made
ahead, a category at a time (`PreferencesDialog.makeMore()`), by the queue of ADR-0494:
it waits for the pictures of the one shown, which would otherwise come last. What
changed and what a search found are other rows each time, and are not kept.

**The pictures of instruments are worked out beside the frame** (`Shape.asynchronous`
in `Icon.qml`, for the solid ones): their outlines are long, and a panel shows one
for each track. They come a frame or two after their tile.

**The empty texts stop watching the viewport as something starts to move**
(`QuietTexts`): at the first step of a drag and as a window changes size it takes the
flag away from every `Text` with nothing in it, in 2 ms. A click alone pays nothing.
Qt sets the flag again by itself for a text long enough to need it. It is done from
one place and not in each `Text`, because it is what is not thought of that brings it
back; a test says so when Qt no longer needs it.

**The song fitted to its room is stretched while an edge moves**
(`TrackTimeline.paintedWidth`), and painted again as the edge rests or a tenth away.
It is fitted, so stretching it puts every note where it goes. Zoomed in it would not
be, and it is painted at each width. The piano roll goes on being drawn wider than its
room (ADR-0489). The picture of the instrument (ADR-0497) is stretched the same way, in
both directions: painting its wood took 13 ms of each step.

## Consequences

- A test that wants a menu opens it first.
- A `Loader` in a layout takes a place of its own: a `LaterMenu` goes beside the
  layout, not in it.
- The dashed guides of the lanes are filled with a repeated gradient, not stroked with
  a dashed pen, which was most of what painting them cost.
