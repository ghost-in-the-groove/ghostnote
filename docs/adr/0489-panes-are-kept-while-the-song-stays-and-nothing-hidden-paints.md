# 0489. Panes are kept while the song stays, and nothing hidden paints

- Status: Accepted
- Date: 2026-12-23
- Changes ADR-0484 (the console made only while its tab shows)

## Context

Two things made the panels feel heavy, both worse the longer the song:

- Dragging the edge of the symbols panel laid its 64 cards out again on every
  step, and each card composed its sample and painted it again, with about 15 of
  them in sight.
- The Tracks and Effects panes of the lower panel were destroyed when their tab
  was left and made again when it came back: on a song of 16 tracks, 0.2 s for
  the effects in an optimised build and 2.4 s in a debug one, each time.

Keeping the panes has two costs of its own. Qt Quick paints a
`QQuickPaintedItem` whose size or content changed whether it is visible or not,
so what a hidden pane holds is painted again at every step of a drag. And a song
that comes in is read by every pane there is, shown or not.

## Decision

**A pane is made once and kept while the song stays.** The first time its tab
shows, or a moment after the pointer rests on the tab, which makes it in slices
between frames. Closing the panel keeps them too, at the height it had. When
another song comes in, the list of tracks out of sight, or in a panel that is
closed, is let go, and is made again when its tab shows. The console stays: out of
sight it does not follow the tracks that come (ADR-0494).

**Hidden, a pane works on as little as it can.** The meters stop being asked, the
console's columns read nothing until they show, and painted items wait:
`PaintedItem` paints when it shows again, once, and only if something changed.
Every item painted by hand in the lower panel comes from it. What a list of a
pane holds depends on its height and not on `visible`, which is false for
everything in a hidden pane and would empty it.

**A list of a pane keeps its rows too.** Its model changes in place: a new array
for a model makes every row again for a track that comes, goes or moves, as the
console's channels were. The symbols panel keeps a page of cards for each kind of
player met, as each has its own symbols: the caret goes between a guitar and a
bass far more often than there are kinds.

**What follows an edge is what is in sight.** While the symbols panel's edge
moves, the groups in sight follow it and the rest keep the layout they had, one of
them laid out every 15 ms once the edge rests. The cards' pictures keep the size
they were painted at, scaled to their cards, and are painted again then: Qt paints
a painted item each time its size changes, whatever size its texture is given.
In the lower panel the panes of the other tabs keep their size until the edge has
rested, and at a side each panel has its own width, not that of the one that hides
it.
The piano roll's time is drawn a little wider than its room while an edge moves,
and cut off there: its ruler, notes and lanes are painted as it starts to move and
when it rests, not at each width between. What is out of sight past the cut does
not count: not for the rows shown, nor for the notes said to be above and below.
The song in little follows its room all along, as it costs next to nothing.

## Consequences

- Coming back to a tab costs a layout, not its construction. The first showing
  costs what it did, less what was made ahead, as the pointer rested on the tab or
  while the person was still (ADR-0494).
- An item painted by hand that can be hidden comes from `PaintedItem`, not from
  `QQuickPaintedItem`.
- A property of a pane that must not run while it is hidden says so with
  `visible`; one that holds contents must not.
