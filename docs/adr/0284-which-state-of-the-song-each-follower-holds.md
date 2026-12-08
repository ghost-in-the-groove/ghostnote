# 0284. Which state of the song each follower holds

- Status: Accepted
- Date: 2026-12-03

## Context

`ScoreDocument` keeps the song being edited and what is made from it: the
pages, laid out on a worker (ADR-0110); the sequence playback plays, built on
another (ADR-0111); the recovery copy, written on a third (ADR-0106); and the
file a save writes (ADR-0107). Each of these follows the song, and each
arrives after the edits made while it was made.

Before this decision five fields held the song in one state or another:
`song_`, `pagesSong_`, `sequenceSong_`, `sequencing_` and `recoverySong_`.
Four ways decided which state each held: the document's revision, the count
of documents made, the identity of a `shared_ptr` and the lanes' `drop()`.
The rule for what arrives late was written twice, and differently.
`resequence()` kept the song as it was, since the edits made since changed no
sound. `apply()` put back the song it had laid out.

So a layout that ended after an edit which lays nothing out took that edit
away. The edits that lay nothing out are a track's mix, the named loops, and
a volume or pan change. A save then wrote the state laid out and marked the
newer revision saved. The file lacked the change, and nothing said so.

## Decision

- `SongStates` (`src/app/src/song_states.hpp`), with no Qt and no workers,
  holds the song as the last step left it. A step is an edit, an undo or a
  redo. It also holds which of the song's states each follower holds. A state
  is a song, the step that made it and its revision.
- The pages and the sequence follow the song now while no step since the
  state they were made from changed what they depend on: the notation for the
  pages, the sound for the sequence, as each edit says (ADR-0111). Otherwise
  they show or play the last state they were made of until a newer one is
  made. Nothing a worker hands back changes the song: only opening a song,
  making a new one, and the steps do.
- `ScoreDocument` asks `SongStates` for the state to make a follower from
  (`ask()`), and tells it what arrives (`made()`) and what will not
  (`drop()`). The lanes stay in `ScoreDocument`.
- A save writes `now()`, the song and its revision taken as one, and marks
  that revision saved.
- Recovery keeps the step and revision of its copy. The write job and its
  completion hold the snapshot until the write settles. Undo or redo back
  to that revision writes nothing again. Another song's revisions start
  over, so a copy of the song before never holds the song now.
- A preview's pages (ADR-0152) are made from a song that is no state of the
  song edited, step 0, and follow nothing.

## Consequences

- A layout or a sequence that arrives late never moves the song back. A save
  writes what the song holds and marks it saved.
- The rule for what arrives late is written once, in `SongStates`, and its
  tests run any order of steps and deliveries without an event loop
  (`tests/app/test_song_states.cpp`).
- `lockBreaks()` asks whether the pages follow the song, not whether they
  were laid out from the very same object. A change of the mix after a layout
  no longer stops it.
- A new follower, such as a panel or a chat that edits the song, adds a
  `Follower` and what changes it, instead of a field and a rule of its own.
