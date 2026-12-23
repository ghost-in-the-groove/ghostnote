# 0400. Edits say how they moved the tracks and measures

- Status: Accepted
- Date: 2026-12-09

## Context

The window holds tracks and measures by index: the track shown, the one shown
alone last, the hidden tracks, the notes selected in the piano roll and the
caret. `core::Changes` (ADR-0111) said only whether an edit changed what the
pages show and what plays, so after an edit `ScoreDocument` could not tell a
removed track from an edited one. It only kept its indices inside the song.
With tracks A, B and C and B shown, removing A showed C: the shown index
stayed 1. A hidden track's index went to the track after it the same way, and
removing a measure left a roll selection naming the notes of the next one,
which Delete then removed.

## Decision

- `core::IndexMove` says how an edit moved the indices of the song's tracks,
  or of its measures: none, `count` inserted before `at`, `count` removed from
  `at`, or unknown. `follow()` gives the index an index has after the move,
  none for one removed; `followOrNext()` gives one removed the index the
  removed ones started at, as a caret lands. `undone()` is the move that undoing
  it makes, and `then()` composes two moves: either when the other moves
  nothing, unknown when both move.
- `core::Changes` holds `tracks` and `measures`, two such moves, beside
  `notation` and `sound`. A command says them in `changes()`:
  `InsertMeasures`, `RemoveMeasures`, `InsertTrack` and `RemoveTrack` the move
  they make, `ReplaceSong` unknown for both, `CommandGroup` its commands' moves
  composed in order. Every other command moves nothing.
- `core::Document::lastChanges()` gives the moves undone after an undo. When
  the track or measure count changed and the command said it moved nothing
  there, the document reports that move as unknown, so a command that does not
  say how it moved them cannot make held indices look unmoved.
- `core::EditSession::songChanged()` takes the changes: the caret, the
  selection's anchor and the track shown follow the moves before they go back
  inside the song. Edits the session makes itself place the caret themselves,
  so they do not follow a second time.
- `ScoreDocument::followMoves()` is the one place in the app where the
  document's indices follow an edit, an undo or a redo: the track shown, the
  one shown alone last and the hidden tracks follow the tracks moved, and the
  notes selected in the roll follow both moves, those in a track or measure
  removed leaving the selection. After an unknown move the track indices are
  only kept inside the song, as before, and the roll's selection is cleared.
- What the window remembers of a track beside the song (the other setting of
  A/B, a chain switched off, the solos to recall, a rig's look) goes by a number
  of the track's own, which `SongMemory` gives it while the song is open and
  `SongMemory::follow()` keeps with it: a track removed and brought back by an
  undo has its number again.

## Consequences

- An edit's moves cost four words beside two flags, and following them is one
  pass over the few indices held: no copy of the song and no pass over it.
- A new command that inserts, removes or reorders tracks or measures says so
  in `changes()`; until it does, the document reports its moves as unknown and
  the window falls back to keeping its indices inside the song.
- Reordering tracks has no command yet. When it gets one, `IndexMove` grows a
  kind for it instead of the command reporting unknown.
- Undo and redo still clear the roll's selection, since they can take its
  notes away; the caret and the tracks shown follow them back.
