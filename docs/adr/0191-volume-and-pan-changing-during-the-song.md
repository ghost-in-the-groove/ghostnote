# 0191. Volume and pan changing during the song

- Status: Accepted
- Date: 2026-11-28

## Context

A track's mix (ADR-0020) is one volume and one pan for the whole song. Guitar
Pro songs move them while they play: Guitar Pro 6 to 8 keep automations of
the channel strip's volume and pan at a bar and a position in it, and Guitar
Pro 3 to 5 a mix table on a beat that sets the volume and balance, each
reached at once or over some beats. A string section that fades in, a lead
that swells for its solo, a guitar panned from side to side: the importers
kept only the values at the start and warned "volume and pan changes dropped".
A Guitar Pro 6 song of 16 tracks lost 108 of them, so it played back flat.

## Decision

**In the model.** Each `core::Track` keeps, beside its `TrackMix`, a list of
`core::MixChange`s, in order:

| Field | Meaning |
|---|---|
| `measure`, `offset` | Where it happens: whole notes into the measure, inside it |
| `parameter` | `MixParameter::Volume` or `MixParameter::Pan` |
| `value` | The new value, in `TrackMix`'s range (volume 0 to 1, pan -1 to 1) |
| `gradual` | The value moves from here, in a straight line in time, to the next change of the same parameter |

- `TrackMix` is the fader: it holds from the start of the song until a
  parameter's first change. Mute and solo do not change during the song.
- A gradual change moves as a gradual tempo does (ADR-0082): from its own
  value to the next change's value, reached at that change. With no change
  after it, it holds.
- `Song::setMixChanges()` sorts the list and rejects a change outside the
  song's measures, a value outside the range, or two changes of one parameter
  at one place. The changes move with their measures when measures are inserted
  or removed, and come back when removing them is undone.
- They are part of the song: saved in the native format under `"mixChanges"`
  (only when there are some, so the format stays version 1 and older files are
  unchanged), counted for `Song` equality, and edited through the undoable
  `core::SetMixChanges` ("Change mix changes"), which changes the sound and not
  the notation.

**Playback.** The sequence turns each change into a point in seconds every time
its measure is played, repeats unrolled (`Sequence::mixPoints()`), and
`mixValueAt()` gives a parameter's value at any time. The offline renderer and
the player take the level of each track from them:

- The offline renderer works on a grid of 256 frames (about 5 ms) counted from
  the start of the song, and moves the level frame by frame across each block of
  it, so its output does not depend on how the song is split into blocks.
- The player copies the points when it loads a song, so the audio thread reads
  them without allocating. While a track's fader stands still, it moves the
  level along the same grid as the offline renderer, through the same function
  (`detail::mixAlong()`), and both hold it where playback pauses or ends, so a
  render is what playback plays, sample by sample (since 2026-12-02, when
  Export as audio was tested against playback; until then the player took the
  level at the start of each of its blocks). A fader moved while the song plays
  takes the track to its new level in a straight line over the block
  (ADR-0020), so a change never clicks. Moving a fader while the song plays
  changes the values before the first change, as the fader does in the
  formats.

**Imports.**

- Guitar Pro 6 to 8: the channel strip's automations of parameters 12 (volume)
  and 11 (pan) after the very start, at their bar and position (a share of the
  bar, rounded to 960ths of it). One at the very end of a bar is at the start
  of the next; one the strip bypasses (`ByPassedAutomations`) is left out with
  its fader value; a `Linear` one is gradual. At one place, the last one in
  the file counts.
- Guitar Pro 3 to 5: a mix table's volume and balance (in sixteenths, as the
  track's own, ADR-0020) at its beat. A table that reaches them over some beats
  is written as a sudden change, with the warning "gradual volume and pan
  changes written as sudden ones" (since ADR-0194, a gradual change that
  reaches the value over those beats); a table's instrument change is dropped
  with "instrument changes dropped".
- MIDI: channel volume (controller 7) and pan (10) sent after the channel's
  first note, at their tick in the measures, valued as at the start (ADR-0020).
  Of several at one place the last counts, one that leaves the value as it was
  is no change, and one at or past the song's end changes nothing. A fade
  written as many small steps comes in as many sudden changes, which play the
  same.
- MusicXML: a `<sound>` in the music, on its own or in a `<direction>`, that
  gives a MIDI instrument's `<volume>` or `<pan>` (valued as in the part list,
  ADR-0020), at its place in the measure; the sound's own `<offset>` counts
  over its direction's. One at the very start of the part sets the track's mix
  in place of the part list's, and one at or past the end of a measure is at
  the start of the next. Of several at one place the last counts, and one that
  leaves the value as it was is no change. All are sudden.

**Exports.** MIDI writes each change as its controller where it is played,
every time its measure is played. A gradual change steps the controller one
value at a time, evenly in the score's time, until the next change sets the
value it reaches; read back, those steps are sudden changes. MusicXML writes the
changes at one place as a `<sound>` of their own in the part's first voice,
before the note they fall on, with an `<offset>` when they fall inside it. It
sets the `<volume>` and `<pan>` of every MIDI instrument of the part (each
drum of a kit), as the part list does; a `<direction>` would need something to
show. MusicXML 4.0 has no way to move a MIDI volume or pan over time, so a
gradual change is written as a sudden one ("gradual volume and pan changes
written as sudden ones"), and one at the very start comes back as the start
mix ("a volume or pan change at the start replaces the start mix").

**Headless.** `ghostnote-cli import` and `dump` show the changes in `song.json`
and how many each track has in the report; `ghostnote-cli sequence --json` lists
them as `"mixPoints"` (track, parameter, time, value, gradual); and the `edit`
step `mix-change <track> <m> <volume|pan> <value|none> [at <n/d>] [gradual]`
sets or removes one (ADR-0003).

## Consequences

- An imported Guitar Pro song plays its fades, swells and pans as written, in
  the app and in `render-audio`.
- A level that changes inside a block of 256 frames is reached by the end of
  that block: up to about 5 ms early, which no one hears, and the price of
  output that does not depend on the block size, in playback as in a render.
- The song panel's faders set the values at the start. The app shows a
  track's changes in the song panel and edits them at the caret (ADR-0193).
- Guitar Pro 3 to 5 transitions write gradual changes into the same list
  (ADR-0194). MusicXML files keep sudden changes both ways;
  gradual ones come back from them sudden.
- A gradual change moves linearly in time when played and linearly in the
  score's time when exported to MIDI; they part only where the tempo changes
  during the ramp.
- A meter edit that moves mix changes swaps the validated lists with its undo
  step. Reverting the mix after restoring the measure headers needs no new
  list allocation.
