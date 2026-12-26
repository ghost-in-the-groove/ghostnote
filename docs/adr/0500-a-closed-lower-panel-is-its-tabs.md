# 0500. A closed lower panel is its tabs, and icons that say what they open

- Status: Accepted
- Date: 2026-12-26
- Changes ADR-0421 (the buttons at the foot of the right rail) and ADR-0488
  (closing the lower panel, and the drawings of the panels' icons)
- Changes ADR-0024 (the count-in's button)

## Context

Closed, the lower panel left no trace under the score, so the right rail had a
button for each of its five tabs at its foot. Open, the same five drawings were
in the tabs. The rail changed as the panel opened, and the same thing was in two
places depending on when one looked.

Some icons said something else. Note effects had the sign of the vibrato, one of
the many symbols in it. Tracks in view had the eye that each of its rows has.
The lyrics had a microphone, which reads as recording, the count-in had bars and
an arrow, and the three dots of "more" were three rings that blurred into dots
of different sizes.

## Decision

**Closed, the lower panel stays as its tabs**, as when it is folded. There is one
way to look at it closed, and one place for its tabs. What opens it is what
unfolds it: a tab, its button, its commands, a drag of its edge. Whether it is
open is still kept, for the menus' check marks and for playback.

**The rail has a button for them only when the tabs are not there**: another panel
is docked under the score, the window has no room for the panel, or the tab is in
a window of its own.

**Each side panel's icon has a piece that lights** (ADR-0488), those at the left
too: a note with its marks, and an eye over the lines of the tracks.

**The count-in's button says how many clicks sound**: the beats of the measure
playback starts in, as the player counts them, so 6/8 says 2. With two measures
of count-in it still says the beats of one.

**The track being worked on is one chip**, on the tool row and in the lower panel:
in its colour, with an arrow at each side. It is as wide as the song's longest
name (up to 150 px), not as the name shown: an arrow that moved from one track to
the next left the pointer, and going back several took aiming each time. The list
says what each track is and which are not heard.

**The score's view is one choice of four**, drawn, instead of two of two: pages or
one strip, down or across. The View menu keeps the two commands of each.

## Consequences

- A new window makes the header of the lower panel with its first song, in steps
  after its first frame, which has their room (START-1, ADR-0247). What its tabs
  show is still made when it is first opened, or while nothing happens (ADR-0494).
- The menus of the view and of the track are made when they first open; that of the
  view was made with the window.
- The score loses the height of the header (40 px) where the panel was closed.
- `AudioController::countInClicksAt()` answers from the document's sequence, so
  the number is there before anything is played.
