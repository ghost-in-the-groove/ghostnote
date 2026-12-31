# 0286. The lower panel's time axis in one module

- Status: Accepted
- Date: 2026-12-03
- Amended by ADR-0405, and on 2026-12-30 (the last section)

## Context

The lower panel (ADR-0265) shows the song as it is played, at the written
tempo. What it shows is a window of that time: where the view starts and its
scale. Its ruler, its grid and its cursor are drawn on that window, and the
lanes to come (the notes, volume and pan, the dynamics) are drawn on it too.

Before this decision the window lived in `LowerPanel.qml`, as properties and
functions over them: the zoom about a point, the scroll, the view kept within
the song, following playback with a pause after a scroll by hand, and the
seek from a click. The ruler and the grid each took the document, the start
and the scale, and each worked out the same marks from them. None of it had a
test; only the smoke test crossed it.

The speed was taken from two places. QML scaled the playback position by the
document's speed, which another speed changes at once. The ruler scaled the
sequence by the sequence's own speed, and the sequence at the new speed is
made on a worker, while playback still plays, and counts its position in, the
one before. Until it came, the cursor stood away from the marks: at half the
speed asked for, it stood at half its place in the music.

## Decision

- `TimeAxis` (`src/app/src/lower_panel.hpp`, in `ghostnote_app_view`) holds
  the panel's time: the window, the marks in it, the playback cursor and every
  move of the view. Its seconds are at the written tempo, as ADR-0265 asks.
  - It is given a sequence and the song it was built from, its width, and the
    playback position with the speed of the sequence that position counts in.
  - It gives the marks in view, worked out once for the ruler, the grid and
    the lanes, and where the cursor stands.
  - Its moves are those ADR-0265 names: zoom about a point, zoom in and out,
    the whole song, a time or a measure a third of the way in, a scroll by
    hand, and the turn that follows playback, 300 ms long, held for 1.5 s
    after a scroll by hand. The clock it reads can be replaced, so that its
    tests need no waiting.
  - A click's place is turned into a time of the sequence that plays.
- In QML it is `TimeAxis`, made on the score's sequence (`ScoreTimeAxis`,
  `time_ruler.hpp`). The ruler, the grid and the cursor read it, and the View
  menu's commands reach it through the panel's `axis`.
- The transport tells the speed of the sequence its position counts in
  (`AudioController::positionSpeed`) with the position. Each side converts its
  own sequence's time with its own speed. Another speed then moves neither the
  marks nor the cursor while its sequence is made.

## Consequences

- A lane is drawn from the axis's marks and window. It holds no window of its
  own and works out no marks again.
- The moves of the view and the cursor's place are tested through the axis,
  without QML (`tests/app/test_lower_panel.cpp`). The smoke test still opens
  the panel and zooms it through the axis.
- QML keeps the panel's layout and its input: the wheel, the clicks and the
  scroll bar call the axis.
- Anything else that shows a time from the transport's position, at a speed
  other than 1, takes `positionSpeed` with it. The document's speed is the
  one asked for, not the one that plays.

## Amendment, 2026-12-30: the transport speaks in the document's time

The lower panel gave and took times of the sequence that plays; the score, the
song string, the tempo map and the named loops, times of the document's. Until
another speed reached the player, a few milliseconds, a jump or a loop asked
there landed elsewhere in the music, and the arrows of the song string stepped
from another measure.

`AudioController` now asks for and tells every time in the document's sequence:
`seek`, `setLoop`, `position`, `positionSpeed`, `loopFrom` and `loopTo`. It
alone knows what plays, and carries each time to and from it with
`audio::carriedPosition`. The axis and the panel are as they were, since
`positionSpeed` is now the speed of the sequence they mark. A tempo edit is
covered as another speed is. While an edit that adds or removes measures is
prepared, a time is passed as it is, as before: neither sequence has the other's
measures.
