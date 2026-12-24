# 0492. The tracks in view have a panel, and the Tracks tab is the mix

- Status: Accepted
- Date: 2026-12-24
- Changes ADR-0418 (each track shown its own way), ADR-0460 (short names) and
  ADR-0488 (the lower panel's header)

## Context

Which tracks the score shows, how each is read and how each sounds were in
several places at once: an eye and the notation and tablature buttons in the
Track inspector, the eye again in every row of the Tracks tab, a button for
every track on the tool row, and two mixes of the same track, one in the
inspector and one below. None of them listed the tracks beside the score, where
they are chosen while reading.

The Tracks tab kept its own problems. Its rows had a height that left the panel
half empty with three tracks and scrolled with ten. A narrow mix hid its parts
in an order nobody could guess. The master took a row under the tracks, the
timeline another for a scroll bar, and the table repeated the mix with a trash
can on each row.

## Decision

**Tracks in view, a panel at the left** (`sight`, with an eye on the rail). One
row per track: its eye, its icon, its name, volume, pan, mute, solo and, for a
track with strings, notation and tablature. The eye acts on the press and goes
on over the rows it is drawn down; with Alt it leaves that track alone and,
again, brings back those before. One track always stays in view. The panel's own
eye shows every track and goes back; the button of the bracketed staves shows
every track with its eye open or only the chosen one, whose eye is then lit and
the others' faint. A faint eye brings back every one of them; where none was
closed, or on one that was, the two tracks alone show.

**In a list that is read, a click moves nothing.** The faders of this panel are
`gentle`: a click chooses the track, the wheel scrolls, and a drag moves the
value from where it was. In the Tracks tab they are as they were.

**It shrinks before it hides.** With no room for two lines a row, all of them
take one; by width the name goes short (ADR-0460), then how it is read, then the
pan; under 150 px the panel is a strip of eyes, icons and short names. The Tracks
tab does the same with its mix: first the numbers, then the volume narrows, then
the names go short one by one, then the effects and the pan, and at last a strip
of icons that glow with their level. A row tall enough puts the mix on a second
line, where nothing has to go. The room something leaves goes to the volume.

**The rows share the height out.** `tracksRowHeight` 0, the default, gives every
track the same part of the panel, from 30 to 92 px; an edge dragged fixes a
height and a double click gives it back.

**The master is in the corner**, over the mix and beside the ruler, where nothing
was. The other places stay in the View menu and in Settings. While a track is
muted or soloed it says how many, in a button that takes them all back as one
undo step.

**The timeline says what is where.** Its notes are drawn on the stretches in
which the track plays, as loud as they are written, with the track's volume over
them where it changes. There is no scroll bar: zoomed in, a map of the whole song
appears under the tracks, with a frame to drag and to stretch.

**The table compares.** Sound, tuning, capo and effects are written out, a click
from what changes them, and the names stay while the rest slides under them.

**Each control has one home for each task.** How a track is read is in Tracks in
view alone. The inspector keeps what a track *is*: names, sound, tuning, effects
and the lanes of what changes. The tool row's button for every track is gone.
What a row does not show is in its menu, the same one in both panels.

## Consequences

- `ScoreDocument` gains `showOnlyTrack()`, `toggleAllTracks()` and
  `clearMutesAndSolos()`. It remembers the tracks shown before by their number, so
  that adding or removing one between does not mix them up.
- Hiding the caret's track takes the caret to the next one shown, not the first.
- `TrackHand`, `TrackVolume`, `TrackPan`, `MuteSolo` and `TrackNameLabel` are the
  parts of a row in every list of tracks. `TrackStrip`, which served two layouts
  at once, is gone.
- `TrackOverview` indexes the stretches of each track when the sequence changes,
  in the pass that found its range of pitches; painting is still only of what is
  on screen, and moving the caret paints no note.
- Meters are asked for only by the rows on screen, and by a strip only for its
  icons.
- The Tracks tab makes its rows a few at a time, 8 ms of them in each frame, as
  the console makes its channels (ADR-0494): a song with many tracks, opened or
  chosen with the tab showing, held the window for all of them. They come from the
  first, or from the chosen track where the first ones would leave it out.
- With both panels open the volume, pan, mute and solo of a track are on screen
  twice. They are the same edit, and they move together.
