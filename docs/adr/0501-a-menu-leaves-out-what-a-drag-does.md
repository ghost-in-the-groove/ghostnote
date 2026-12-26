# 0501. A panel's menu leaves out what a drag does

- Status: Accepted
- Date: 2026-12-26
- Changes ADR-0488 (the lower panel's menu, its heights by name, the style of its
  tabs), ADR-0492 (the rows of Tracks and its View menu) and ADR-0421 (a rail
  button's menu)

## Context

The lower panel's menu had twelve choices: four places, four heights, the width,
every panel back, settings and close. A tab is dragged to its place, the edge is
dragged to its height, and the fold button is beside the menu. The menu repeated
all that and hid the three things only it had.

View in Tracks had the same three dots as that menu, in the same header. In the
other tabs it had the eye that Tracks in view has. It held five places for the
master that Settings and the master's own menu have too.

In both lists of tracks the pan was the smallest control, 24 and 20 px, beside
bars and buttons that were easy to hit. A button to the track's effects took the
room it needed, one click from the Effects tab.

## Decision

**A menu asked for on a panel has what no drag does.** For the lower panel: a
window of its own, the whole width, the full height and its settings. For a side
panel, from its rail button: a window of its own and every panel back. The width
and the height are switches. **View ▸ Panels keeps every place and the rest**, for
whoever does not drag, and the lower panel's edge still takes the arrow keys.

**The heights have no names.** Full height is the one that is a state, with the
score in one line; the others were points along a drag.

**View has one icon in every tab**, layers one over another. In Tracks it has the
height of the rows, drawn side by side, the volume changes and a door to the
settings, which have the master's place; the master's own menu, a right click on
it, still moves it.

**The pan's dial is as large as its row lets it be**: 36 px over both lines of a
tall row, with its number under it, 30 in one line, 24 in the lowest; 34 and 22 in
Tracks in view. The rows are as high as before. The button to the effects goes.

**By default the lower panel spans the window, and a line marks its open tab.**
Closed it is a strip of tabs (ADR-0500), which reads as the foot of the window, and
open the tracks and the piano roll show more measures. The side panels end at its
top.

## Consequences

- `PanelMenu` has a `brief` form instead of a drawn one, and an `AppMenuItem` that
  `turns` shows a switch.
- A window's state writes its preferences the first time it is kept, so who has
  opened the app before keeps the style and the width they had.
- The side panels lose the height of the lower panel while it is open.
