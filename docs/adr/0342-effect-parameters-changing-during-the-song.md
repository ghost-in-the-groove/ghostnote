# 0342. Effect parameters changing during the song

- Status: Accepted
- Date: 2026-12-08

## Context

The third pull request of the mixing effects (ADR-0340, section 7) lets
every parameter of an effect change during the song, as a track's volume and
pan do (ADR-0191). ADR-0340, section 5, set the shape: the effect holds its
own changes, core's questions on mix changes (ADR-0297) are made generic, the
sequencer turns the changes into points in seconds, and a processor gets its
values on a grid of the song's frames, so that a render is what playback
plays. The equaliser (ADR-0341) is the effect with many parameters it is
built on.

## Decision

### 1. The model: an effect holds its changes

- `core::EffectChange` has a mix change's shape: a measure, an offset in
  whole notes into it, the parameter by its place in the kind's list, a
  value and whether it is gradual. `Effect::changes` holds them in order of
  measure, offset and parameter (`effectChangeBefore`), at most one per
  place and parameter. Before its first change a parameter is at the
  effect's own value.
- As for a mix change, *gradual* means that from this change the value
  moves in a straight line, in the score's time, to the next change of its
  parameter. A switch or a choice (`EffectParameter::glides()` false)
  changes at once only; `checkEffects` refuses a gradual one, a parameter
  the kind lacks, a value its parameter does not allow, and two at one
  place. The song refuses a change outside its measures.
- The changes live in the effect, so they go with it when its chain is
  reordered and when it is removed, with no bookkeeping of their own; an
  effect with changes changes the sound even at its defaults
  (`changesSound`).
- Core's questions on mix changes are generic over the change
  (`core/placed_changes.hpp`: the changes in a measure, those played in
  order, moved when measures are inserted or removed, set or taken away at a
  place, kept inside measures that shorten). Mix changes and effect changes
  both use them; nothing is copied.
- Measures inserted or removed move the changes of every track's chain and of
  the buses' and the master's; removing measures keeps those it takes for its
  undo, as it keeps the mix changes. A time signature that shortens a measure
  moves its last change of each parameter past the end to the start of the
  next measure, as it does mix changes (ADR-0042), as one more step of the
  same undo.
- `changeEffect` sets, replaces or takes away one change as one undo step,
  "Change effect changes".

### 2. The native format

An effect writes its changes, when it has any, as `"changes"`: an array of
`{"measure", "offset"?, "parameter", "value", "gradual"?}`, the parameter by
its name and a choice's value by its name, as the effect's own values are
written. A change of a parameter, or to a choice, that this Ghostnote does not
know is left out with a warning (ADR-0139); a value out of its parameter's
range fails where it is.

### 3. The sequencer: lanes in seconds

`Sequence::effectLanes(place)` gives, for each parameter of each effect of a
chain that has changes, a lane of points in seconds, every time its measure
is played (repeats, jumps, the speed trainer), as `mixPoints()` does for the
volume and pan, by effect then parameter. A chain without changes has none,
and costs nothing more than before.

### 4. The chain: values on the grid of the song's frames

- An `EffectChain` made with lanes copies them (on the control thread) and
  runs on the song's frames: `process(left, right, frame, held)`. A lane of a
  parameter none of its effects changes, or to a value its parameter does not
  allow, is left out: a sequence made from another song cannot reach a
  processor.
- The grid is 256 frames (`kGlideFrames`, the same as the mix changes'
  `kMixFrames`, a `static_assert` keeping them one) counted from the start of
  the song. At each grid point, the chain takes each lane's value at the end
  of the grid block, and the processor glides to it over the block: a sudden
  change at frame f is heard as a glide over the block that ends at or after
  it; a gradual one as a line of such glides. Coefficients are worked out
  once a grid block, with the per-sample glide inside it.
- The values stand at once (no glide) when nothing can hear a step: while
  the chain is asleep (silent input), after a jump in the song's frames (a
  seek, the loop going back) and while it is held at a frame (paused,
  counting in, past the end), where the values are those at that frame.
  (Amended 2026-12-25: a block the loop goes back in reset the effects at the
  block's start and ran the end of the pass into the next one; the player
  now ends the block at the loop's end, runs the effects, then resets them.)
- A processor marks the parameters that move (`moves()`). For those, what
  the control thread hands over is their value before the first change; the
  lanes give the rest. Other parameters still take what the control thread
  hands over, so a value that does not change during the song can be edited
  while playing. `EffectChain::fits()` compares the changes too: other
  changes need a new chain, made when the sequence is made again, as other
  kinds do.
- Everything depends on the frames alone, as the chain's sleeping does
  (ADR-0340, section 4): the offline render gives each chain the song's frame
  where its block starts (frames held after the song's end stand at the
  last), and the player gives it its position, or the held frame. A render is
  what playback plays, sample for sample, whatever the block size; a test
  checks it on a song whose tracks, buses and master change at once and
  gradually.

### 5. The utility glides as the equaliser does

The utility used to glide a value handed over "over the block", which made
its sound depend on the block size once its values move during the song. It
now glides over 256 frames, a step a frame, across blocks, as the equaliser
does: a value handed over while playing is heard a little later than before
in small blocks and sooner in large ones.

### 6. `ghostnote-cli`

`edit` has the step `effect-change <chain> <n> <parameter> <m> <value|none>
[at <n/d>] [gradual]`, in the effects section of `edit --help`; `effects
SONG` lists each effect's changes under it, and `--json` gives them as the
native format writes them.

## Consequences

- A song whose effects have no changes plays and renders exactly as before;
  its chains take no lane, and `song.json` writes nothing more.
- The changes cost what a grid block's design costs: see
  `docs/performance.md`, "Effect parameters during the song".
- The lanes in the lower panel come with the chain's interface (ADR-0340,
  section 7).
