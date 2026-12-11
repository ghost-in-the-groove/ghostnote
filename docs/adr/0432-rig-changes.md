# 0432. Rig changes

- Status: Accepted
- Date: 2026-12-11

## Context

ADR-0410 (section 5, task 17) lets a track hold up to eight rigs and change
between them during the song: a change of rig is a mark on a beat, as a
sound change is (ADR-0208); the sound moves from the old rig's input to the
new one's over 64 frames, the old rig rings on over silence until its tail
ends and then sleeps, a seek or a loop lands in the rig in force from a reset
state, and the audio thread learns nothing new. Two questions were left to
this task: how a track's latency is taken when its rigs are late by
different frames (ADR-0410, section 8), and how the predicted cost of
section 12 counts a track's several rigs.

## Decision

### 1. The model and the format

- `core::RigChange`: a measure, an offset, the rig by identifier and a
  snapshot slot or none. A track keeps them in order (`Track::rigChanges()`),
  at most one a place, each naming one of its rigs; they move with their
  measures, are taken and put back with them, and a measure made shorter
  keeps its change inside it, as mix changes do (ADR-0297). The snapshot slot
  is held and written now, as it costs nothing, and plays as the rig stands
  until macros and snapshots (task 18).
- `Song::setRigChanges()` checks them; `Song::setRigs()` refuses rigs that
  leave a change naming one gone. `core::changeRig()` sets or takes away the
  change at a place (`SetRigChanges`, "Change rig changes"), and
  `core::removeRig()` takes the changes to the rig away with it, as one undo
  step. Renaming a rig a change shows changes the pages.
- `song.json` keeps them under the track's `"rigChanges"`, after `"rigs"`:
  `{"measure", "offset", "rig", "snapshot"}`, the offset only when not 0 and
  the slot only when there is one. Nothing is written for a track without.
- The rigs a track plays are its first and those its changes name
  (`core::usedRigs()`); only those are prepared.

### 2. The drawing

A rig change is named above the track's first staff, where a sound change is,
by its rig's name, a text of its own role (`rig` in the layout's JSON) on the
row the sound changes and beat texts share. A change of snapshot alone is
drawn with task 18.

### 3. The engine

The sequencer works the changes out into a lane into each rig the track
plays (`Sequence::rigLanes()`): ADR-0342's points in seconds, 1 while the rig
is in force and 0 otherwise, every time a change's measure is played. The
track engine holds a track's rigs together (`detail::TrackRigs`):

- A track that plays one rig runs it in place, as before; nothing is copied.
- A track that changes rig gives each rig its lane's share of the sound. A
  sudden point moves the share in a straight line over 64 frames
  (`kRigFadeFrames`) from where it starts, so the two shares add up to the
  whole sound all along: no gap, and no step larger than the sound's own.
  The point is placed `early` frames before the change, where the sound of
  the score there is made (ADR-0410, section 8).
- Each rig fed or still ringing runs on its share, the outputs summed; one
  neither fed nor ringing (`Rig::awake()`) is skipped. A rig's chains already
  sleep after their tails, frame by frame, so skipping one gives the samples
  running it would: asleep, it costs its memory only.
- A seek or a loop puts every rig to sleep, as it does one; the shares are
  a function of the song's frame, so playback goes on in the rig in force
  there, from a reset state, and the same samples come out however the
  frames are cut into blocks, in playback and in the render.
- A mono rig on a track another rig makes stereo puts half its frames on
  each side, which add up to its frames as a stereo sound's do (ADR-0207).

### 4. The level into each rig, and its clips

The probe of ADR-0410 section 12 measures the track's instrument, so it is
asked once a track, and every rig the track plays takes its gain; each rig
adds its own trim (`core::Rig::trim`), so a lead rig can be set hotter than
the clean one it replaces. A rig kept across a load glides to a new level as
before; one made for the load stands at it.

Clips are counted where a block meets the sound: at each rig's input, after
its gain, on the share of the sound it was given, and before its captures.
The sum of two rigs' inputs across a change is never counted, since no block
sees it; a sample clips at the rig whose share of it is over full scale.
`rigs --clips` and `render-audio` report a track's clips as the sum over its
rigs.

### 5. Latency: the latest rig, the others put in step

A track's latency L is that of the latest rig it plays, plus its chain's.
Each other rig is delayed by the difference after it (a short line of its
own, emptied by a seek), as the parallel paths of a rig are put in step
(ADR-0410, section 4). The sound is made L frames ahead once for the whole
track, so every rig's output lands on the song's frame: a change of rig does
not move in time, and the crossfade sums two outputs that are in step. A
latency taken per rig would move the sound by the difference at each change
(a jump back or a repeated stretch), and could not be crossfaded, since the
two rigs would play different moments of the score at once. The cost is a few
frames of delay for the shorter rigs (a lookahead's milliseconds at most)
and a reload when any of them is late by other frames.

### 6. The predicted cost: two rigs at once

Of the rigs a track plays, only the rig in force and the one it replaced,
ringing on, can run at the same time; a third only while two changes fall
within one tail, rarely and briefly. So a track counts its two dearest rigs
(`CaptureChoices::share`), whatever its changes; a track with one rig counts
it. That is an upper bound for the pairs a song plays without following its
order of play, and the choice of capture sizes and the `rigs` command use it.
Section 12's budget of half a core keeps room for the rare third rig, as for
a block's time on a busy machine.

### 7. `ghostnote-cli`

`edit` step `rig-change <track> <m> <rig|none> [at <n/d>]`; `rigs --json`
gives each track's `"changes"` (measure, offset, rig, name, snapshot) and the
rigs it `"plays"`; `render --json` counts the `rig` role.

## Consequences

- A song with rig changes holds, per track that changes, one lane per rig
  played (a few points each) and, while playing, two buffers of a block per
  side and a few frames of delay per shorter rig. The figures are in
  `docs/performance.md`.
- Tracks that do not change rig run exactly as before.
- Macros and snapshots (task 18) add their lanes beside these, and draw a
  change of snapshot lighter.
