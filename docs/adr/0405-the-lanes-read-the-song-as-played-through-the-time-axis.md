# 0405. The lanes read the song as played through the time axis

- Status: Accepted
- Date: 2026-12-09

## Context

The lower panel's time axis (ADR-0286) holds the sequence it marks and the
song that sequence was built from. Only the ruler read that song. Every lane
(the notes, the dynamics, volume and pan, the effect parameters, the
recording) and the fretboard took the sequence from the axis and the song from
the document, the song as the last edit left it, and converted the axis's
seconds (at the written tempo) into the sequence's seconds by itself: some
fifty multiplications and divisions by the speed in nine files, the played
measures in view found six times over, each with its own guard on a speed the
sequence already clamps.

Two of those pairings were wrong:

- After an edit that changes the sound, the sequence is built on a worker
  (ADR-0111) and the document's sequence stays the one before until it
  arrives (ADR-0284). Meanwhile the lanes looked each played note's written
  place up in the newer song: a wrong fret, string or velocity mark, and,
  after measures were removed, a played measure past the song's end.
- The fretboard took the transport's position in seconds of the sequence that
  plays and looked it up in the axis's sequence, ignoring the speed that
  position counts at: at another practice speed, until the new speed's
  sequence played, it showed the notes of another beat (the fault ADR-0286
  fixed for the cursor).

## Decision

- `PlayedTime` (`lower_panel.hpp`) is the song as a sequence plays it seen
  through a time window: the sequence, the song it was built from, the window,
  and every conversion between pixels and the sequence's own seconds (`x()`,
  `seconds()`, `pixelsPerSecond()`, the window's edges), with the played
  measures in view. It refers to the sequence and the song and copies
  neither; it is made for one paint or one gesture.
- `TimeAxis::played(width)` hands it out for a lane `width` pixels wide, from
  the pair the axis holds. Every lane's geometry function (`notesLaneGeometry`,
  `dynamicsLaneGeometry`, `mixLaneGeometry`, `effectLaneGeometry`,
  `recordingLaneGeometry`, the places under a pointer, `timeMarks`) takes a
  `PlayedTime` instead of a sequence, a song and a window.
- `TimeAxis::cursorSeconds()` gives where playback stands in seconds of the
  axis's sequence, from the position and the speed it counts at. The
  fretboard and the keyboard read it while playing; their `playSeconds`
  property is gone.
- What a lane draws comes from the pair; what it edits goes to the
  document's song, as before. Stopped, the fretboard shows the caret's notes
  in the song now.

## Consequences

- A lane draws what plays. Just after an edit that changes the sound, it
  shows the song as its sequence plays it until the new sequence arrives, as
  the notes' times already did: an edit shows in the lanes when playback
  could play it.
- The conversions and the played measures in view are written once; a lane
  added later takes a `PlayedTime` and converts nothing itself.
- Tests: `tests/app/test_lower_panel.cpp` (the pair and the conversions),
  `tests/app/test_notes_lane.cpp` (a fret edited before its sequence
  arrives), `tests/app/test_instrument_view_item.cpp` (the fretboard at half
  speed and after an edit).
