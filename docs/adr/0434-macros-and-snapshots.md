# 0434. Macros and snapshots

- Status: Accepted
- Date: 2026-12-11

## Context

ADR-0410 (sections 2, 3 and 5, task 18) gives a rig macros and snapshots: a
macro is a named control that moves several parameters together, a snapshot
a named set of what differs from the rig as it stands, and a change of
snapshot within the rig in force is a light case of a change of rig
(ADR-0432). Lanes (ADR-0342), snapshots and a MIDI pedal (ADR-0199) move the
macros. This task settles how core answers "what is this parameter worth
now", how the sequencer turns it into lanes so that the audio thread learns
nothing new, and how it is kept, edited and drawn.

## Decision

### 1. The model

- `core::RigMacro`: a slot (0 to 7, `kMaxMacros`), a name, a value from 0 to
  1, up to eight `MacroTarget`s (`kMaxMacroTargets`) and the macro's own
  changes during the song (ADR-0342, parameter 0, values 0 to 1). A target is
  a block's parameter with a range: its value is `from` at the macro's 0 and
  `to` at its 1; `to` below `from` inverts the macro. Only parameters that
  glide are driven.
- `core::RigSnapshot`: a slot (0 to 7, `kMaxSnapshots`), a name and only what
  differs from the rig: `SnapshotValue`s of parameters, `SnapshotMacro`s
  (the macro's value) and `SnapshotSwitch`es (a block bypassed or playing).
  The files a block plays are not part of a snapshot.
- `Rig::macros` and `Rig::snapshots` hold only the slots in use, in order of
  slot: a rig with none costs two empty vectors.
- A block's effect may now hold changes during the song (ADR-0342: its
  `Effect::changes`), checked as a chain's are. `rigParameterMoves()` says
  which parameters may move (a rig's chain's, not a split's or a mix's, whose
  parameters route the sound, nor those of an octaver or whammy pedal, which
  the sound the notes make reads, but for the whammy's position, section 6);
  `rigBlockSwitches()` which blocks a snapshot may switch on or off.
- **A parameter a macro drives takes its value from the macro alone**:
  `checkRig()` refuses it a lane of its own, a followed score lane (ADR-0427),
  a snapshot value or a second macro. A parameter that follows a score lane
  has no changes of its own either.
- A rig change names a snapshot slot of its rig, or none (the rig as it
  stands): `Song` refuses a change naming a snapshot its rig lacks, and
  `setRigs()` rigs that would lose one a change names. `clearRigSnapshot()`
  resets the changes that name the snapshot first, in the same undo step.
  Removing a block takes what names it from the macros and snapshots;
  clearing or unassigning a macro leaves the parameters it drove where it had
  them.
- The changes of blocks and macros move with their measures, are taken and
  put back with them, and are kept inside a measure made shorter, as the
  chains' are (ADR-0297, ADR-0342).

### 2. One answer for a parameter's value

`core::rigValue(rig, block, parameter, moment)` is the one answer the
sequencer, the command line and, later, the interface use, in this order:

1. its macro's value, through the macro's range;
2. else its own lane, where it has begun;
3. else the snapshot in force;
4. else the rig's value.

A macro's value is its own lane's where that has begun, else the snapshot's,
else its stored value. A `RigMoment` carries the snapshot in force and the
values of the lanes that have begun; the sequencer works them out from the
song's time. `rigBypassed()` answers the same for a block's switch (the
snapshot's, else the block's), and `rigValues()` gives the rig as it stands at
a moment: what a chain made from it plays before any lane moves it.

### 3. The sequencer works them out into lanes

The audio thread learns nothing new. `Sequence::rigMotion(track, rig)` gives,
for each parameter that may move and each block a snapshot switches, a lane
of ADR-0342's points in seconds (`RigMotionLane`; `kBypassLane` for a
switch, 1 while bypassed):

- The moments are the start, each change to the rig and each point of a lane
  or macro lane; the lane's value at each is `rigValue()` there. A point is
  gradual where the lane that gives the value is. A point that says what the
  one before says is left out, and a parameter that stands at the rig's value
  throughout has no lane.
- The snapshot in force for a rig is the one of the last change that names it
  (it holds while the rig rings on after a change of rig, and a change to the
  rig without a snapshot resets it to none).
- The rig is built from `rigValues()` with no moment (the macros' own
  values, no changes), so a parameter no lane moves needs none. A seek or a
  loop lands in the snapshot in force there with no more work, as every lane
  does.
- `EffectChain::lane()` takes such a lane as `follow()` takes a followed one:
  its points moved earlier by the block's `lead` (ADR-0410, section 8), on
  the grid of `kGlideFrames` frames. A change of snapshot is a step of a
  lane, so its values **glide over the 256 frames of the grid**, resetting
  nothing: no filter, delay line or tail is touched.
- A block's bypass moves by `EffectProcessor::moveBypass()`: the flip
  **crossfades over 64 frames counted from the flip**, however the frames are
  split into blocks. The crossfade is now a count kept by the processor, so
  a control-thread bypass, which used to fade over what remained of one
  block, fades the same way. A jump in the song's frames (a seek, a loop)
  flips at once.
- `audio::Rig::carries()` compares the lanes a rig was made with, so a song
  edit that moves a lane makes the rig again, while an edit of values no
  lane moves goes through `update()`.

### 4. Format, steps and command line

- `song.json` keeps, in a rig, `"macros"` (`slot`, `name`, `value`,
  `targets` of `block`, `parameter`, `from`, `to`, and `changes` of
  `measure`, `offset`, `value`, `gradual`) and `"snapshots"` (`slot`, `name`,
  `values` of `block`, `parameter`, `value`, `macros` of `macro`, `value`,
  and `switches` of `block`, `bypassed`), only the slots in use, and a
  block's `"changes"` as a chain's effect writes them. A rig file keeps the
  macros and the snapshots but no change, whose measures are a song's. A
  target or a value of a block or a parameter this Ghostnote does not know is
  left out with a warning (ADR-0139). There is no compatibility with files
  written before this (the project's rule while nobody uses it).
- Edit steps: `macro-set`, `macro-clear`, `macro-assign`, `macro-unassign`,
  `macro-change` (a macro's lane), `block-change` (a block's lane),
  `snapshot-store`, `snapshot-set` (a value, a macro's value or a switch) and
  `snapshot-clear`; `rig-change` takes `snapshot <slot>`. Slots count from 0.
  `ghostnote-cli rigs` lists the macros, snapshots and lanes (`"macros"`,
  `"snapshots"`, a block's `"changes"`, and the snapshot each change names).

### 5. The drawing

A rig change names its rig and its snapshot ("Lead: Solo"), a text of the
`rig` role. A change of snapshot within the rig in force is drawn with only
the snapshot's name, in its own lighter role, `snapshot`, on the same row.
Renaming a snapshot a change names changes the pages.

### 6. The whammy's position

(Added with `feat/rig-whammy-automation`, 2026-12-12; the first version of
this ADR left it undone while the layers were held elsewhere.)

The whammy pedal is not run in the chain: its layer is the track's own sound
struck again, its voices bent by the pedal's position (`LayeredSound`,
ADR-0410, section 7, which already follows a score lane, a bar's curve). Its
position, 0 to 100, now moves by a macro, a lane of the block's own and a
snapshot's value, as any parameter that glides:

- `core::rigParameterMoves()` admits the whammy's `position` and no other
  parameter of the octaver or the whammy pedal. The pedal's heel, toe, level
  and dry level, and the octaver's intervals and levels, still stand by hand:
  they set which sounds are made and at what level, and a level that moves
  would need each of those sounds woken and put to sleep along a lane (the
  layers' toggles are worked out once, from the rigs' shares). That is left
  for a task of its own.
- `Sequence::rigMotion()` already worked these lanes out with the others;
  the sequencer now keeps those of the blocks made at the source apart
  (`Sequence::sourceMotion()`), since the chain does not run them and would
  otherwise carry a lane for a block that does nothing.
- `detail::sourceLane()` hands the pedal its lane in the position's 0 to 1: the
  score lane it follows, or else the motion lane, divided by 100. A rig's
  macros are taken at their values and its blocks' changes dropped before its
  layers are made (`sourceLayersOf()` works on the rig as it stands), so the
  position by hand is the macro's. `SourceLayers::follows` says from the rig
  alone whether the position may move (a lane of its own, a snapshot that
  holds it, a macro that has a lane or that a snapshot sets), so that a live
  edit of what stands still (a macro's value by hand) is taken without
  remaking the sound and a lane that comes or goes remakes it.
- The pedal bends the layer's voices along the lane on the grid of
  `kGlideFrames` frames, each step glided over the next grid's frames: a
  gradual point bends smoothly, a sudden one (a snapshot's value, a switch of
  macro) is glided over one grid step, and no note is struck again. The same
  frames come out in playback and in the render, in any blocks, and a seek or
  a loop lands where the lane stands there.

### 7. What this leaves

- The octaver's intervals and levels, and the whammy's heel, toe, level and dry
  level, by a macro or a lane (see section 6).
- A MIDI pedal (ADR-0199) moving a macro and the interface (a rig's face, the
  assign dialog, the marks on a changed knob) are later tasks.

## Consequences

- One function answers a parameter's value for the sequencer, the command
  line and the interface; the audio thread runs only the lanes it already
  knew.
- A song with macros and snapshot changes costs the lanes it makes at
  prepare time and the lanes' evaluation on the grid, measured in
  `docs/performance.md`.
- A snapshot change is as smooth as any lane's, and a switch as a bypass
  flip is, both the same in the render and in playback.
