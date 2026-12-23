# 0418. Each track shown its own way

- Status: Accepted
- Date: 2026-12-10

## Context

The window showed every track the same way: a switch in the tool row, and the
View menu, chose notation, tablature or both for the whole song. A band score
mixes instruments that read differently: a guitarist wants tablature, the bass
player may want notation above it, and the singer's track is notation only.
Other tablature editors choose this per track.

The layout already works staff by staff (`notation::StaffSelection`), so each
track can show its own way without touching the layout itself.
`notation::selectTracks()` turned one view into the staves of every track,
and the layout memories (ADR-0175) were keyed by that one view.

Which tracks are shown (the eye of each track) is view state: `ScoreDocument`
keeps it while the song is open, and the song file does not hold it.

## Decision

- Each track has a view of its own: notation, tablature or both. A track
  without a tuning shows notation whatever its view, as before.
- The views are view state, like the hidden tracks: `ScoreDocument` keeps one
  per track, by the track's number, while the song is open. They follow their
  tracks when tracks are added, removed or moved, and through undo and redo, as
  the hidden tracks and the tablature rhythm choices do: a track removed and
  brought back shows as it did. The song file does not hold them. A song opens
  with notation and tablature for each track with a tuning and notation for the
  others, and a track added shows the same way.
- `ScoreDocument::setTrackView()` sets one track's view; `trackView()` reads
  it. The `view` property sets every track at once and reads the view the
  tracks with tablature share. `mixedViews` says when they differ.
- The track's panel chooses its view with two switches, notation and
  tablature, at least one on. The tool row's switch goes. The View menu keeps
  its three commands, now named "Every Track as Notation", "…as Tablature" and
  "…as Notation and Tablature", each with its keys, and checks one only while
  the tracks agree.
- `notation::selectTracks()` takes a view for each track. The layout memories'
  key holds each track's view by index (`LayoutMemories::View::views`), so a
  view of the song laid out before is kept as it was, and changing one track's
  view lays out again only the view it changes.
- `ghostnote-cli render --tracks` takes `--track-view TRACK=VIEW`, repeatable,
  for a track shown another way than `--view`.

## Consequences

- Each track reads the way its player wants, and the tool row has more room
  for the track picker.
- Reopening a song shows every track as a song just opened does: the views
  are not saved, as the hidden tracks are not. Saving them with the song would
  change the file format; Guitar Pro files carry such a choice per track,
  which import could then read.
- A layout key now holds one byte for each track of the song.
- Notation and tablature are the only views. Slash (rhythm) and numbered
  notation are new notations, not part of this decision.
