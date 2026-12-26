# 0488. The lower panel has one header, which folds

- Status: Accepted
- Date: 2026-12-23
- Changed by ADR-0497 (the colours of the neck, the hand's place) and ADR-0501
  (its menu, the heights by name, the default style of the tabs)
- Changes ADR-0265 (the lower panel) and ADR-0421 (panels that move)

## Context

Every tab of the lower panel had grown its own tool row. What the user met:

- The tabs were text in a pill, all of the same weight, and their icons were
  borrowed from other places: the piano roll's was a page.
- The tools stood left on one tab and right on another, and a narrow panel hid
  them under a scroll nobody saw.
- Opening and closing had a chevron on the status bar, away from the panel, a
  double click on its edge that nothing announced, and a cross. None of them
  left the tabs in sight.
- The neck and the rig of a track with nothing at the caret were empty.

## Decision

**One header for every tab.** From the left: the tabs, the track shown, room to
drag, the tools of the tab, the buttons of the panel. "Show" is always the last
tool. The track is a chip that steps to the one before or after and opens the
list; it stands in the same place on every tab.

**What does not fit gets shorter before it goes.** The header measures its parts
and takes the first level that fits: the tools' words, the track's name, the
tabs' names but the open one's, the track, a second row for the tools. Nothing
is cut and nothing scrolls. `HeadTools` tells its width at each level without
being laid out there, so the choice is one pass and never swings back.

**Folded, the panel is its tabs.** They stay under the score at the height of the
header, and a click on any opens it there. A drag of the edge or of the header
under 96 px folds it and keeps the height it had. Folding is not closing: the
panel is still open for playback to follow, and what its tab shows stays made
and as high as it was, out of sight. Without a height its lists let their rows
go, and unfolding made them again: 3.1 s in the console of a song of 18 tracks
and 0.6 s in the tracks, now 0.14 s and 0.07 s (debug build). When another
song comes in, a folded panel does as a closed one (ADR-0489): it lets go of the
list of tracks, which is made ahead (ADR-0494) or as the panel unfolds, and keeps
the console. Whatever asks for a panel by name unfolds it (`PanelLayout::asked`).

**Heights are named.** Low, medium, high and all of it, in the panel's menu, and its own
height between them. At full height the score folds to its line of tablature
(ADR-0487) where the track has strings.

**The look is the user's.** Settings has the tabs' style (folder, the default,
pill or line) and the fold button's: a drawing of the window with its panel (the
default), a grip on the edge, a round arrow, or none. With none, the edge, the
header and the open tab still fold it, and so does a command. The chevron on the
status bar is gone.

**A tab goes where it is dropped.** Among the tabs it changes their order, over an
edge of the window the panel docks there, with the place drawn first, and
elsewhere it opens in a window.

**The neck is never empty while there is something ahead.** On a rest it shows
the next notes in outline. Each string and its notes have the colour the piano
roll gives them (ADR-0487), and a band shows the hand's place: the frets of the
notes shown and those of the measure within reach. The strings keep at most 38 px
between them, however high the panel.

## Consequences

- A tab adds its tools as a `HeadTools` with `HeadTool`, `HeadChoice` and
  `HeadSplit`; the header does the rest. A test goes over each tab, each style
  and the widths from 320 to 1640 px and checks that nothing is cut or overlaps.
- The settings `lowerPanelFolded`, `lowerTabStyle` and `lowerFoldButton` are the
  window's, not the song's.
- The master keeps its four places. Hiding it would leave a song whose level
  nothing shows.
