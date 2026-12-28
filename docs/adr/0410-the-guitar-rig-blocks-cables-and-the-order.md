# 0410. The guitar rig: blocks, cables and the order of the work

- Status: Accepted
- Date: 2026-12-10

## Context

Milestone 9 (`docs/roadmap.md`, "The guitar rig") gives a track the sound of
the instrument itself: pedals, an amp and a cabinet, saved as the track's
sound, changed during the song, picked by name in a quick view and opened as
a board of blocks and cables (`docs/effects-study.md`, 7, 8 and 10;
`docs/depth-study.md`, 5 and 9). Each pedal, the amp, the captures and the
cabinet are tasks of their own. They all need the same things first, which
this ADR settles once, as ADR-0340 did for the mixing effects:

- what a rig is in the model and the native format, with parallel paths,
  macros, snapshots and files it carries, and how a song without one does
  not grow;
- where it runs, and how playback and the offline render keep giving the
  same samples (ADR-0287) with the audio thread as it is (golden rule 3);
- how the heavy parts (a capture's network, an impulse response's spectra)
  reach the audio thread, and which libraries play them, since
  `ghostnote_audio` sees neither JUCE nor Qt;
- what only a score editor can do: blocks moved by the score's marks and
  made from its notes;
- how a rig's latency is made up;
- the order of the pull requests.

What exists: a chain of `core::Effect` values per track, bus and master, made
into `detail::EffectProcessor`s whose values cross to the audio thread
through atomics, asleep in silence, their parameters changing during the song
on a grid of 256 frames (ADR-0340, ADR-0342); the saturation core and the
oversampler (ADR-0344), on which the drive of overdriven guitars runs inside
the track's sound (ADR-0203); a track's program changing during the song, a
set of sounds played side by side (ADR-0208); the costs of amp captures
measured and their sizes chosen (ADR-0212); payloads handed to the audio
thread through three slots (ADR-0403); the player preparing a song on a
worker and keeping the sounds that still fit (ADR-0112, ADR-0120).

## Decision

### 1. Where a rig runs

```
track sound (its layers, section 7) -> input level -> rig
    -> track chain (ADR-0340) -> fader and pan
```

- A track's **rig** runs after its sound and before its chain of mixing
  effects, in the track engine, in playback and in the render alike.
- A track with a rig plays its sound undriven: the drive ADR-0203 adds for
  programs 29 and 30 stays for tracks without a rig, so songs made before
  sound as they did. Ghostnote's own crunch and lead rigs are what replaces
  it, by the player's choice.
- A track without a rig costs one test a block and holds one empty vector.
- Recordings do not go through rigs in this milestone.

### 2. The model

- **A block is an effect.** A rig's blocks are `core::Effect` values of new
  kinds added at the end of `EffectKind`: one catalogue of kinds, one list of
  parameters each (`effectParameters()`), one way to write, check, undo, list
  and change them during the song. "Block" names an effect placed in a rig.
  A kind that needs only the sound (a gate, a drive, a wah, modulation, the
  amp, a volume pedal) may also sit in a chain of ADR-0340; a kind that needs
  a file, a cable or the track's notes (capture, cabinet, split, mix,
  octaver, whammy) sits only in a rig.
- `core::Rig`: an identifier, a name, at most 24 blocks, 8 macro slots and
  8 snapshot slots. `core::RigBlock`: an identifier unique in its rig and
  never used again in it, its `Effect`, the cables into it, the file it
  plays if its kind plays one, and where the player put it on the board if
  they moved it.
- **The list is the running order.** A cable goes from a block earlier in
  the list (or from the rig's input) to a later one, so no loop can be
  written and nothing is sorted to run it. A block with no cable written
  takes the block before it (the first, the rig's input); the rig's output
  is its last block's; every block reaches the output. A rig in a row
  therefore holds no cable at all. One output may feed several inputs;
  several cables into one input are summed. Only a `split` has two outputs
  (both, a balance, or below and above a frequency) and only a `mix` has
  several inputs (up to four, each its level and pan), so a cable names a
  block and a port at each end. At most four paths side by side.
- **Stable identifiers** (`docs/depth-study.md`, rule 10): a block by its
  identifier, a parameter by its place in its kind's list (ADR-0340), a
  macro and a snapshot by their slot, which never shifts when another is
  emptied, a rig by an identifier unique in its track. Sound changes, lanes
  and files point at these, never at a place in a list.
- **Macros.** A slot holds a name, a value from 0 to 1 and up to 8 targets:
  a block, a parameter and the two ends of its range, the second below the
  first to invert it. A parameter a macro drives takes its value from the
  macro alone: it has no lane and no snapshot value of its own, and its knob
  shows the macro's hand. Lanes, snapshots and a MIDI pedal (ADR-0199) move
  the macro.
- **Snapshots.** A slot holds a name and only what differs from the rig as
  it stands: values of parameters and macros, and blocks switched on or off.
  A file a block plays is not part of a snapshot: two cabinets and a
  snapshot that switches between them do that, crossfaded as any bypass is.
- **What a parameter is worth** at a place in the song, in this order: its
  macro's value through its range; else its own lane where it has changes
  (ADR-0342); else the snapshot in force; else the rig's value. Core answers
  it once (`rigValues()`), for the sequencer, the app and `ghostnote-cli`.
- **A track holds up to 8 rigs**, the first its sound from the start, and
  its rig changes: a place (a measure and an offset), a rig and a snapshot
  slot or none. They are placed changes as mix changes are (ADR-0297): they
  move with their measures and are undone with them. A change to another
  snapshot of the rig in force is the light case; a change of rig the heavy
  one, and the score says which (section 5).
- **Files a rig carries.** `core::Asset`: the bytes of a capture or an
  impulse response as the player gave them, their SHA-256, a kind, a name,
  an author and a licence. The bytes are immutable and shared: a block holds
  a shared pointer to its asset, so copies of the song for undo share them,
  an asset no block uses any more goes away by itself, and core never reads
  inside them. At most 8 MiB each. Core computes SHA-256 itself (the
  published algorithm, checked against its standard vectors).
- Edits are core's checked edits, one undo step each, through two commands:
  `SetRigs` (a track's rigs swapped whole, as `SetEffects` swaps a chain)
  and `SetRigChanges`. They change the sound, not the notation, but for the
  name a rig change shows.
- A song without rigs grows by one empty vector a track; nothing on a note.

### 3. The native format and a rig's own file

- `song.json` stays at `formatVersion` 1 (ADR-0139). A track writes `"rigs"`
  and `"rigChanges"` only when it has some. A block is written as an effect
  is (its kind, `"bypassed"` when it is, the parameters away from their
  defaults by name) with its `"id"`, `"from"` only where a cable is written,
  `"assets"` (their hashes) and `"at"` only when it has them; an amp also has
  `"circuit"`, the name of the preset chosen last, which it is shown as while
  its knobs turn and which never changes the sound; `"macros"` and
  `"snapshots"` hold only the slots in use.
- Each asset is one entry of the song's archive, `assets/<hash>` with its
  extension, written once however many blocks play it, and listed with its
  name, author and licence in `song.json`. Reading checks each entry against
  its hash and the reader's budgets.
- A block of a kind this Ghostnote does not know is left out with a warning
  and the cables through it joined, so the rest of the rig plays; an asset
  that is missing or does not match its hash leaves its block switched off,
  and says so.
- **A rig file** is the same archive with a type of its own: one rig as
  `song.json` writes it and the assets it uses. Nothing needs a cloud.
  Ghostnote's own rigs are such files in the packages, read-only, copied
  into the song when chosen.

Settled by task 9 (amended, [ADR-0414](0414-files-a-rig-carries.md)): a
block lists its files as `"assets"`, a list of hashes, since a cabinet plays
two; the song lists each asset once at its end and holds it as
`assets/<hash>.<type>`; a rig file has the extension `.ghostrig`, the
mimetype `application/vnd.ghostnote.rig+zip` and its JSON in `rig.json`.
`rig-save` is a command of `ghostnote-cli` rather than a step, since it
changes no song.

Settled by the first task (amended): a rig writes `"nextId"` only when a
block removed from its end would otherwise give its identifier again, so
identifiers stay unused once the song is saved and opened; a cable is written
as the block's identifier or `"input"`, an object (`"block"`, `"port"`,
`"into"`) only for a port other than the first. Until macros and snapshots
(task 18), a block's parameters do not change during the song: a block's
`"changes"` are left out with a warning. Adding a block in front of another,
or moving it there, gives it what that block took and that block the new one,
so a block dropped into a row stays in the row; a block taken out has the
cables through it joined, as one of an unknown kind is when read.

### 4. The engine

- `audio::Rig` turns a `core::Rig` into a plan on the control thread or the
  preparer's worker: the blocks in order as `EffectProcessor`s (the same
  atomics, bypass crossfade, tail, latency and sleep as ADR-0340), each told
  which buffer it reads and which it writes. Buffers are given out by one
  pass over the list, so a rig in a row runs in place in the track's own
  frames, with no copy, and each path side by side adds one buffer, made
  with the rig. Nothing of the model is read on the audio thread.
- **Width.** A guitar is mono, and a rig stays mono until a block that makes
  two sides (chorus, flanger, phaser, rotary speaker, delay, reverb, a mix
  with pans); from there it is stereo. Which kinds do is fixed by kind, not
  by a value, so a knob never changes the rig's structure. Gates, drives,
  the amp, captures and cabinets run in mono: two sides reaching one are
  summed first, and the board shows it. A track whose rig ends in stereo is
  a stereo track (ADR-0207).
- **Asleep in silence**, as a chain is (ADR-0340, section 4): a rig's tail is
  its longest path's; every block keeps the rule "from a reset state,
  silence in is silence out"; a bypassed block is skipped.
- **Paths that meet are in step.** Where paths join, the shorter are delayed
  by the whole frames the longest is late, in delay lines made with the rig,
  so a clean path beside a driven one does not comb.
- **Saturating blocks in a row share one oversampled section.** A kind that
  shapes gives its stages to run at the raised rate, its filters designed
  for that rate; neighbours in a row with no cable in or out between them
  are raised once and lowered once. The amp's own two or three stages are
  the same thing inside one block. A section of one stage runs at 2x, of
  more at 4x in playback, since a stage's harmonics above the band would
  fold in the next; exports run one factor higher (ADR-0344). The sharing
  is kept only where it is measured to alias no more than the same blocks
  each on its own section, by ADR-0344's test extended to stages in a row,
  and to cost less. Captures are never oversampled and cabinets are
  convolved outside the section.
- **Values and structure.** A value, a bypass, a macro and a snapshot move
  live through `Player::updateEffects()`. A block added, removed or moved, a
  cable or a file changed is a change of structure: the song is prepared
  again on the worker (ADR-0112). A reload carries over, as they are, the
  chains and rigs of every track the edit did not touch, as it already
  carries their sounds (ADR-0120), so their tails ring on; this holds for
  the chains of ADR-0340 too. The blocks a change of a rig's structure
  leaves in place keep their state as well (settled by task 22, below).

Settled by task 22 (amended): **the blocks an edit leaves in place keep the
sound they hold.** When a change of structure makes a rig anew, each of its
blocks with the identifier and kind of a block of the rig it replaces (the
same track's, of the same rig identifier) runs that block's processor
instead of the one made for it, wherever it moved to: a delay's echoes, a
reverb's tail, the filters', the amp's, the capture's and the cabinet's
memory ring on, and a split keeps its crossover's. The new rig runs the
kept processor itself: nothing is copied or swapped on the audio thread.
What a block was made of that is not a value makes it anew, as a block of
another kind does: a capture of another file or size, a cabinet of other
files or blend, a
delay made with other room for the slowest whole note of its tempi (the
processor weighs it, `madeAs()`), and a block keyed by the notes (a gate, which was handed the notes
and its lead as the rig was made). A track whose sound is made anew for
its layers (section 7) lends its rigs' blocks too; a track whose sound
changed otherwise does not. Rig changes during the song (ADR-0432) are
matched rig by rig. A track's chain (ADR-0340) made anew keeps its effects
by the same rule (`EffectChain::keep()`), on the same path: the player hands
the chain it played to the new one as it hands a rig; the send buses' and
the master's chains keep theirs from the buses the player last loaded
(ADR-0340).

Why it is safe, thread by thread:

- *Where.* The worker preparing the song decides it: it makes the new rig
  whole, then, for each block kept, puts the older processor in the place of
  the one it made (`Rig::keep()`, `EffectChain::keep()`), only if both move
  alike (the same parameters along lanes, the bypass along one or not), so
  that the chain made for the new one fits the old. The new rig is not
  running: no thread but the worker sees it until it is handed over.
- *The old processor while the old rig plays.* The worker touches it only as
  the control thread may touch a running processor: it hands it the new
  values through its atomics (`set()`, as `Player::updateEffects()` does)
  and reads what was fixed when it was made (its kind, which parameters
  move). It never calls what must happen before a chain runs (`moves()`,
  `keyTo()`, `forExport()`).
- *The handover.* The audio thread runs only the song it holds: the old rig
  until it takes the new song (ADR-0112, ADR-0120), the new one after. A
  processor shared by both is therefore run by one thread, in one order,
  never by both in the same block. A song handed over and replaced before
  the audio thread took it never ran; a later one keeps the same processor
  from it.
- *Asleep or awake.* A chain asleep forgets the sound its effects hold the
  next time it wakes. Each processor carries whether the chain it last ran
  in is asleep, written by the audio thread; the new chain, as it first
  runs (or is asked whether it is awake), takes from the processors it kept
  whether to be awake, counting its silence anew, so a tail rings on and a
  stale sound stays forgotten. A seek before that puts it to sleep with
  them.
- *Ownership.* The chains hold their processors by shared pointer. Only the
  worker (making a rig) and the control thread (freeing a song let go of)
  copy or drop those pointers; the audio thread only follows them, so it
  never frees a processor. A processor lives as long as one song holds it.
- *Cost.* Nothing is allocated, locked or read from disk on the audio
  thread: taking the sleep of a chain's kept processors is one pass over
  them, once; a chain that kept none checks one flag a block. The new rig's
  own processor of each block kept is made and dropped on the worker.

What does not carry over: the delay lines that put a rig's paths in step,
and the delays that put a track's rigs in step (both made anew with the
rig and the track's rigs, as before); a split's or mix's paths are kept,
their lines are not.

Settled by the second task (amended): a rig in a row is the blocks of each
width as one chain of ADR-0340 (a section), so it runs in place in the
track's frames; where the width turns, mono frames are widened half on each
side, as a stereo sound's are (ADR-0207), and two sides are summed into the
mono frames they add up to, so a turn there and back changes nothing. Of
the kinds that exist, a delay and a reverb make two sides; none runs in mono
yet. A rig that ends mono over a stereo sound gives its frames widened, so
its track stays stereo. A track's first rig plays only when its blocks run
in a row: until paths side by side have their engine (task 4), a first rig
that has them is not played, the track plays as one without a rig (its
drive too), and `rigs` (`"plays": false`) and `render-audio` warn of it. A
track with a rig plays the sound `SoundBank::make()` gives undriven, which
the player keeps apart from the driven one. A rig or chain is carried over
when the track's sound is kept and it is made of the same kinds in the same
order, with the same changes during the song and, where a kind follows the
tempo, the same tempo map (`EffectChain::carries()`, `Rig::carries()`); the
worker preparing the song hands it the new values through its atomics, and
the audio thread, taking the song, silences the sounds but lets the rigs
and chains ring on; a seek still puts them to sleep.

Settled by the fourth task (amended): two kinds exist only in a rig, at the
end of `EffectKind`: `split`, two outputs (port 0 and 1) given the frames
both whole, shared by a balance (−100 % all to the first, +100 % all to the
second, the two shares adding up to the input), or below and above a
crossover from 40 Hz to 12 kHz (Linkwitz-Riley of the fourth order, whose
two bands sum to an allpass, so flat); and `mix`, up to four inputs (ports 0
to 3), each with its level (−60 to +12 dB) and pan, giving two sides. A
cable names the port it leaves and the one it enters; how many each kind has
comes by kind (`core::blockInputs()`, `core::blockOutputs()`), so
`checkRig()` refuses a port a block has not. The plan is made in one pass:
blocks in a row are one chain run in place in the track's frames; each
split, mix or block where paths meet is a step of its own, its input
gathered into the buffer of the output it takes last, the lowest buffer when
several end there; a rig with more than one buffer runs its frames in pieces
of 256. Each block's latency is probed when the rig is made, as its values
then stand; a cable whose path is earlier than the latest into the same step
goes through a delay line that long, and `Rig::pathLatency()` gives the
rig's latency along its longest path, which is the rig's part of the track's
lead (section 8): a value that would move any block's latency asks for a
load, even off the longest path, since the lines are made with the rig. A
mono input to a mix is shared between its sides so that they add up to it
(left `(1 − pan) / 2`, right `(1 + pan) / 2`); a stereo one keeps its sides,
the one away from the pan turned down. A mix makes two sides; the drives,
the amp and the cabinet run in mono, so two sides reaching them are summed;
`ghostnote-cli rigs` gives each block's width over a mono sound (`"stereo"`,
`"summed"`, `"widened"`) for the board to show. A rig whose paths run side
by side plays; the refusal of the second task is gone. A rig that widens and
sums again over a mono sound keeps a right side of its own, so the track
stays mono.

Settled by the eighth task (amended): saturating blocks in a row are not
shared; each keeps its own oversampled section, as it runs alone (a drive at
2x, the amp at 4x, a saturation at its own factor, one factor higher
exporting). The sharing was measured with the cores themselves, each made at
the raised rate so that all its filters are designed for it, in one
oversampler (`tests/audio/stages_in_a_row.hpp`): ADR-0344's aliasing table
extended to stages in a row (a sine swept from 1 to 15 kHz at −20 and −6
dBFS, drives at 12 and 30 dB, the amp's gain at 50 and 80 %), and benchmarks
of both ways. It wins on neither count at once. Drives into the amp alias
less shared (the worst of the sweep −36.5 dB apart, −45.3 dB shared for an
overdrive into the amp driven hard; −31.4 and −38.1 dB for an overdrive and
a distortion), but only because each drive then runs at 4x rather than 2x:
that adds about 1.0 ms a second of sound for each drive, and saves the 0.3
to 0.5 ms of its own section's filters, so an overdrive into the amp costs
about 0.6 ms more a second shared (exporting, 2.2 ms added against 0.76 ms
saved). The same aliasing is had apart by setting a drive's own section
higher, at the same price. Where the first block already runs at the
section's factor (a saturation set to 4x into the amp), sharing would save
its filters but aliases up to 22 dB more (−52.6 dB apart, −30.1 dB shared at
15 kHz): the amp then shapes the harmonics above the band that the first
section's filter down would have taken off. The figures are in
`docs/performance.md` ("Saturating blocks in a row"); the table runs with
`ghostnote_audio_tests "saturation core: aliasing table of drives*"`.

### 5. Rigs and snapshots during the song

- A track prepares each rig its rig changes use, and only those. At a
  change of rig the sound moves from the old rig's input to the new one's
  over 64 frames; the old rig goes on running on silence until its tail has
  ended, then sleeps, and both are summed. No gap, no click, the echoes of
  the rig before ringing on. Rigs asleep cost memory only.
- A change of snapshot resets nothing: its values reach the blocks as
  lanes do, gliding over the grid's 256 frames, its switches crossfading
  over 64.
- **The audio thread learns nothing new.** The sequencer works macros,
  snapshots and rig changes out into what ADR-0342 already plays: for each
  block, lanes of its parameters (a macro's lane through each target's
  range, a snapshot's values as steps at its place) and one more lane for
  its switch. The rig then takes values on the grid as any chain does.
- A seek or a loop lands in the rig and snapshot in force there, from a
  reset state.
- The score names a rig change above the track's first staff, where a sound
  change is named (ADR-0208), by the rig's name and the snapshot's when it
  has one; a change of snapshot alone is drawn lighter.

Settled by the eighteenth task (ADR-0434, 2026-12-11): macros and
snapshots are `core::RigMacro` and `core::RigSnapshot`, held by the rig in
their slots; one core function, `rigValue()`, answers a parameter's value
(its macro's through the range, else its own lane, else the snapshot in
force, else the rig's), and the sequencer works the answer out into
ADR-0342's lanes per block (`Sequence::rigMotion()`), a switch into one more
lane, so the audio thread learns nothing new. The whammy's position moves
by a macro, a lane or a snapshot too (ADR-0434, section 6): the pedal is read
by the sound the notes make, so its lane goes to the track's layers, which
bend their voices along it; its other parameters and the octaver's stand by
hand.

Settled by the seventeenth task (ADR-0432, 2026-12-11): the changes are
`core::RigChange`s, kept in `song.json` under `"rigChanges"`; the sequencer
gives each rig a track plays a lane into it (`Sequence::rigLanes()`), and
the track engine sums the rigs fed or still ringing (`detail::TrackRigs`).
**Latency** is the latest rig's (section 8), the shorter ones delayed into
step with it, as the parallel paths of a rig are: the sound is then made
early by one amount for the whole track, so a change neither moves the sound
in time nor crossfades two rigs playing different moments of the score,
which a latency taken per rig would do at each change. **The predicted
cost** (section 12) counts, of a track's rigs, its two dearest: the rig in
force and the one it replaced, ringing on, are all that run at once but for
the rare moment two changes fall within one tail.

### 6. What the score moves

The sequencer also gives each track lanes read from the score, in seconds
like any other, and a block's parameter may follow one by a choice among its
own parameters:

- **the notes**: whether a note of the track sounds, known ahead of time. A
  gate keyed by it opens just before each note and closes after its
  release, with no detector for noise to fool and no lookahead to pay; an
  auto-wah is opened by each note at its velocity;
- **the wah marks** (open and closed, new in the model, the native format
  and the drawing, and read from Guitar Pro files, which drop them today):
  a wah's position;
- **the whammy bar's curve**: a whammy pedal's position.

A block that follows the level instead (a gate on a threshold, an auto-wah
on an envelope) works on any sound.

Settled by the fifth task (amended, ADR-0427): the sequencer's `scoreLane()`
gives the notes lane (0 between notes, the velocity over 127 while one
sounds) to the tracks whose rigs hold a gate or a followed parameter; a
block's parameter that glides follows it (`block-follow`, `song.json`'s
`"follows"`), on the chain's 5 ms grid, not a split's or a mix's. The `gate`
kind has two modes: keyed by the notes it reads the lane itself, per sample,
as a pure function of the song's frame (open all the way at the note's first
frame, so the attack is whole; shut after the hold and release), and on a
threshold it follows the level with hysteresis, hold and release. Where a rig
is late the block reads the lane `early − u` frames on, `u` being the latency
ahead of it on its path.

### 7. Pitch made from the notes

An octaver and a whammy pedal are not processors of audio. They are layers
of the track's own sound: the notes struck again, moved by an interval
(fixed, or following a position that a lane, a pedal or the whammy bar
moves), each layer at its level beside the dry one. A chord stays a chord,
with no latency and no artefact, which no pitch shifter of audio gives.

- `TrackSound` gains a pitch offset for the whole track; a layered sound
  wraps the track's sound as the driven sound and the set of programs do
  (ADR-0203, ADR-0208). A SoundFont shares its samples between layers
  (ADR-0146): a layer costs voices, not memory.
- Being made at the source, these blocks stand at the rig's input, and the
  board shows them fixed there.
- **Settled by task 16 (2026-12-11).**
  - **Two kinds.** `octaver` (`dry`, then `first` and `second`, each an
    interval of -24 to 24 semitones with its level; made as an octave down
    beside the dry sound) and `whammy` (`heel` and `toe` intervals, the
    `position` between them, 0 heel to 100 toe, its layer's `level` and the
    `dry` level, 0 as made, the classic pedal). Parameters in semitones are a
    unit of their own (`st`). Both sit only in a rig (`madeAtSource()`), in
    a row at its input before every other block, one of each at most:
    `checkRig()` refuses them anywhere else with a message that says so,
    which `ghostnote-cli` shows, and `addRigBlock()` with no place puts one
    there. The board has nothing to do but follow the core.
  - **Layers, not a pitch offset.** Instead of an offset on `TrackSound`,
    a `LayeredSound` (`src/audio/src/source_layers.cpp`) wraps one sound of
    the bank per layer, made by `soundFor()`, so each layer carries its own
    set of programs and its own driven sound (ADR-0203, ADR-0208). The layers
    are the octaver's dry sound and layers times the whammy's dry sound and
    layer, a pair only when its level (the product) is not 0: at most six. A
    rig with neither, or both bypassed, or levels that leave the dry sound
    alone at full level makes the track's sound as it was, no wrapper.
  - **Struck on the nearest key.** Each layer strikes its notes on the key
    its interval moves them to, in whole semitones, so that a sampled
    instrument plays the sample made nearest that pitch and FluidSynth's 24
    semitones of pitch wheel stay free for the bends; the fraction left over
    is glided at once. A whammy following a lane is struck at the middle of
    its range, one set by hand where it stands. Every glide and legato of a
    note is passed to each layer on its key with the layer's rest added; a
    key an interval takes off the keyboard is not played on that layer.
  - **The whammy's position** follows a score lane with `block-follow`
    (`RigFollow` on `position`), read by the sound rather than the rig's
    chain. The new lane `whammy-bar` (`LaneSource::WhammyBar`) is the whammy
    bar's curve of each beat over its notes as a value from 0 to 1, 0.5 at
    rest, 0 and 1 two octaves down and up (`BendCurve::kMaxCents`), moving in
    a straight line between points and at rest after the beat; so a pedal
    from -24 to +24 follows the bar exactly in semitones. When the played
    rig's whammy follows the bar, the bar moves the pedal and no longer bends
    the notes, otherwise the layer would bend twice. A position set by hand
    and the levels change live through atomics; an interval, a layer coming
    or going, or a lane that changed makes a new sound at the next load, as
    a rig's structure does. The ADR-0342 automation of rig blocks waits for
    task 18.
  - **Several rigs (ADR-0432), amended 2026-12-11.** One `LayeredSound`
    holds the layers of every rig the track plays (`TrackLayers`). A layer
    of the same fixed interval is one sound, whichever rigs make it, the dry
    sound among them; each whammy's layers are its own rig's, moved by its
    pedal. A layer sounds at the sum of its rigs' levels times their shares
    of the sound (`RigShare`, the lanes `TrackRigs` feeds the rigs by), so
    at a change it moves with the rigs' inputs over the same 64 frames: the
    old rig's layers fade with its input, and what entered it before rings
    on in its tail (a delay, a reverb) as the rest of its sound does.
    - **Voices bounded by the rig in force.** A layer no fed rig makes holds
      no voice and is not run: once its rigs' shares are down it is cut
      (`reset()`), silent already. When one of its rigs is fed again, from
      the frame its share starts to rise, the layer strikes the notes held
      then on its keys, at the velocity and with the bend they have, so that
      a note held over a change is heard through the new rig's octaver at
      once, as stepping on a pedal mid-note does; waiting for the next note
      would leave a chord held over a change without its layer. So the
      voices at any time are those of the rig in force, and of both rigs for
      the 64 frames of a change, never every rig's; the sounds made are one
      per distinct layer (a SoundFont's: a FluidSynth instance each, about
      2 MB). Where each layer wakes and sleeps is worked out from the lanes
      when the sound is made: the audio thread learns nothing new.
    - **The whammy bar** moves the pedal rather than the notes where the rig
      in force when a note starts has a whammy that follows it; under
      another rig it bends the notes as before.
    - **Seek and loop** stand each layer as its rigs' shares are there: one
      no rig feeds is cut, one that is fed waits for the next note (a seek
      strikes no note held from before, as the rest of the engine does).
    - A change of the rig changes' times (or of the tempo moving them) makes
      a new sound at the next load, as a lane's change does; levels and
      positions by hand still change live.
  - **Smooth and split-free.** The sound learns the song's frame before each
    block (`TrackSound::position()`, which the engine calls with the frame
    the sound renders, `early` included) and moves the whammy on a grid of
    256 frames of the song: at each step it glides every held note of the
    layer to where the lane will be at the next, over that step, with the
    note's own bend tracked so that both move together; never struck again.
    Level changes ramp over a step. A frame other than the expected one (a
    seek, a loop, a range rendered) is a jump: the layer stands at once
    where the pedal is there. Rendering is the same however the frames are
    cut into blocks, in playback and the render alike.
  - **What a layer costs.** The voices of its notes, and the time they
    take: about the dry sound's again per layer. No sample memory: every
    layer's sound comes from the same bank, which holds one copy of the
    samples (a SoundFont's `LoadedSoundFont`, ADR-0146; an SFZ's
    `SfzData`); a SoundFont layer adds a FluidSynth instance and its voice
    pool. Figures in `docs/performance.md`. In the rig the two blocks pass
    the sound through and cost nothing, so the predicted costs of section 12
    (#668), which time a block's processing of sound, have nothing to count
    for them; a layer's voices belong to the sound, which that table does
    not model.

### 8. Latency made up at the source

A track whose rig and chain are late by L whole frames, as loaded, plays its
notes L frames early: its events and its sound are the score's, so they can
be. No other track is delayed and the playhead does not move.

- After a start or a seek, the notes of the first L frames are struck at
  once, at most L frames late; playback and the render do the same, so they
  still give the same samples.
- A value that would change L (a lookahead, a capture's rate) is a change
  of structure. This makes up ADR-0343's and ADR-0344's latencies on tracks
  as well; the master's stays as ADR-0348 left it.
- At its defaults a rig is late only by its shapers' filters (4 or 5
  frames). A capture resampled around (ADR-0212) must stay under 256
  frames, with the resampler's minimum-phase form if its linear one is
  later than that.

Settled by the third task: a track's events stay at the song's frames and
the track plays them `early` frames ahead of the song, L worked out from its
rig's and chain's values as they stand when it loads, their changes during
the song left out (`Rig::latencyOf()`, `EffectChain::latencyOf()`); a seek
seats it as before, and the events of its first L frames, already behind,
are dispatched at the start of the block. A render works L out from the
values an export runs at, so a saturation left at 2x is made up for at 4x,
as it is exported (ADR-0344). At a range's end what is held is let go L
frames on in the track, as a pause there does, and nothing from the end on is
struck (since 2026-12-25; the notes of those L frames were, and rang in the
tail of the file). Bypassing an effect that is late, or a value that
turns its delay on or off (a compressor's mix or ratio at the edge where it
stops compressing), changes L too, so it reloads. At a loop's end the last
L frames strike notes past it into a chain that the jump puts to sleep, so
they are not heard.

### 9. Captures

- A new module, `src/audio/backend_nam` (`ghostnote_audio_nam`): std, core,
  audio, NeuralAmpModelerCore with Eigen and nlohmann-json, and
  r8brain-free-src; never Qt or JUCE, none of them in its public header.
  Sources pinned by commit and hash, as `tools/nam-bench` pins them, their
  licences in `THIRD_PARTY_NOTICES.md` (MIT, MPL-2.0, MIT, MIT).
- `ghostnote_audio` sees an interface: `audio::Capture` (process a block in
  place, at the song's rate, the resampling hidden inside; its rest output,
  its settle time, its latency, its loudness and what its file says of its
  maker and settings) and a source of captures given to the player and the
  render as the sound bank is. Without one, a capture block passes the sound
  through and says captures are not available; `ghostnote_audio`'s own tests
  use a stand-in.
- Sizes, quality, the worker and the rate are ADR-0212's. A capture, each
  size, is prepared on the worker for the largest block and reaches the
  audio thread with the prepared song; a change of size is a change of
  structure.
- **Asleep without a reset.** `Reset()` allocates, so a capture is never
  reset on the audio thread. It sleeps once its input has been silent for
  its settle time (a WaveNet's receptive field; for another kind, measured
  when prepared) and wakes as it slept; its rest output, measured then too,
  is taken off, so silence in stays silence out and where it sleeps depends
  on the samples alone.
- A capture's loudness, where its file gives it, levels its output, so one
  capture for another does not jump.
- **Settled by task 11 (2026-12-11).** NeuralAmpModelerCore reads a capture
  from memory (`nam::get_dsp()` on parsed JSON), so the bytes the rig
  carries are never written to a file. Its arithmetic rounds differently
  with the number of frames it is given, so the network always runs on
  steps of 64 frames at 48 kHz, counted from when it was prepared: what
  comes out depends on the samples alone, whatever the device's blocks, at
  63 frames of latency. r8brain-free-src's filters run in blocks and give
  their output in bursts, so a pair of resamplers is late by its longest
  burst, not by its filters' delay: about 1,700 frames at 44.1 kHz with a
  2 % transition band and 136 dB, and the minimum-phase form saves only a
  fifth. Each rate therefore takes the first design whose pair is late by
  less than 256 frames, linear phase before minimum phase, then the
  narrowest transition band (8 to 40 %), then the most attenuation (136,
  110, 90 dB): at 44.1 kHz 16 % and 110 dB, linear (-3 dB near 18.5 kHz),
  255 frames in all with the step; at 32 kHz 20 % and 90 dB, 177 frames; at
  88.2 and 96 kHz 25 % and 90 dB, 316 and 324 frames. At 176.4 and 192 kHz
  no design is under 256, and the least late is used (544 and 576 frames).
  A rate's design and latency are found once (about 70 ms, by feeding the
  pair silence) and kept, so `CaptureSource::latencyAt()` gives L without
  the file. The way back gives into a ring primed with that many zeros. The
  rest output is measured when prepared (the output for silence once it
  stops moving) and taken off at 48 kHz, before the way down. The settle
  time is a WaveNet's reach, or for another kind when its output for
  silence stops moving, at most 200 ms, plus a step and twice the latency.
  A file of two sizes (`SlimmableContainer`) is given its size before it is
  warmed (`SetSlimmableSize()` allocates); Automatic plays Light until task
  12 chooses (section 12).

### 10. The cabinet

- **A convolution of Ghostnote's own**: the first partition direct, in
  SIMD, the rest in equal FFT partitions (128 frames unless the benchmark
  says 64 or 256), counted from the block's reset and not from the device's
  blocks, so the output does not depend on how frames are split and the
  load is even. No latency. Unequal partitions are for responses far longer
  than a cabinet's and are not written.
- **`ghostnote_audio` may use pffft** (BSD-like; the module table and the
  guard gain the row), behind one header of its own, `detail::Fft`.
- Measured with `ghostnote.py bench` beside `juce::dsp::Convolution` in the
  backend's benchmark, as the oversampling was; if ours does not clearly
  win, JUCE's is used behind an interface of Ghostnote's own (ADR-0002).
  Checked sample by sample against direct convolution at every partition
  and block size.
- **Measured (2026-12-10, task 10's first pull request).** Ours clearly
  wins, so it is kept and JUCE's is not used: at partitions of 128 frames,
  a second of mono frames at 48 kHz takes 0.87 ms through a 20 ms response,
  1.3 ms through 100 ms and 3.5 ms through 500 ms, in blocks of 64, 128 or
  512, where JUCE's at zero latency takes 5.3 to 6.6 ms, 5.5 to 7.0 ms and
  6.7 to 12.8 ms (6 to 7.6, 4.4 to 5.5 and 2 to 3.6 times as long), and its
  slowest block is shorter than JUCE's in eight of the nine cases. Partitions
  of 64 are 11 % faster for 20 ms and nearly twice as slow for 500 ms;
  partitions of 256 are 20 % faster for 500 ms and nearly twice as slow for
  20 ms: 128, best for the 100 ms of a usual cabinet, is the default. Figures in
  `docs/performance.md`.
- **pffft comes from its maintained fork** (github.com/marton78/pffft, the
  same code and licence): vcpkg's port downloads the original from
  Bitbucket, which no longer serves it, so an overlay port builds the fork's
  single-precision transforms only.
- An impulse response is prepared on the worker: read (any rate, any
  length), its microphones summed into one, resampled to the song's rate by
  a windowed-sinc resampler of Ghostnote's own, the silence before it and
  the tail no one hears trimmed (500 ms at most), levelled by its weighted
  energy so that one cabinet for another does not jump, and transformed.
  The result is immutable, kept once by hash and rate, and shared by every
  track that plays it.
- A cabinet holds one or two impulse responses and their blend, worked into
  one response on the worker whenever it moves and handed over through
  ADR-0403's slots, crossfaded over 64 frames: two convolutions only during
  the fade.
- **Settled by task 10b (2026-12-11).** The resampler is a Kaiser-windowed
  sinc (beta 8.96, 48 zero crossings on each side, cut at 0.94 of the lower
  Nyquist) read from a table of 512 steps per crossing. Trimming starts
  where a file first reaches -60 dB of its peak, the same instant for both
  files so that their microphones stay aligned, and ends where -60 dB of
  the energy is left, 500 ms at most, with a 2 ms fade where a tail is cut.
  Levelling is by A-weighted energy over sixth-octave bands from 62.5 Hz to
  8 kHz: each file first, then the blend (linear, `blend` percent of the
  second), so that the blend does not move the level. The prepared
  responses are kept by their files' hashes, the blend (when there are two)
  and the rate, held weakly so that one no track plays is freed. A
  cabinet runs in mono (section 4). A file or blend change no longer fits
  the rig the player holds, so the player takes its worker path: the rig is
  kept (its kinds are the same), its cabinet is offered the new response
  there (`Rig::offerResponses()`), and the audio thread fades it in over 64
  frames; the engine it gave up returns to the worker, which frees it at
  its next offer. A block with no file, or whose file is not a response it
  reads, passes the sound through, and `ghostnote-cli effects` says so.

### 11. The amp of Ghostnote's own

Two or three stages of the saturation core with filters between them, in
one oversampled section, and a tone stack after them: gain, bass, middle,
treble, presence, master. The tone stack is the passive network real amps
use, as one third-order filter worked out from its components (Yeh and
Smith), so the knobs lean on each other as they do on an amp; a few voicings
named for what is heard. No maker's name, model's name or look is used.

### 12. The level into the rig, and costs in view

- **Level.** An amp and a capture expect a guitar's level, and sound banks
  differ in loudness. When a song is prepared, each instrument a rig plays
  is probed once, off the audio thread (a few loud notes of its range,
  rendered and measured), and the rig's input gain is set so that those
  notes arrive at the reference level; the result is kept by bank and
  program. It is a fixed gain: nothing pumps, and playback and the render
  agree. A trim of the player's own adds to it. The rig counts clips at its
  input and before each capture, for the app and `ghostnote-cli`.
- **Settled by task 19 (2026-12-11).**
  - **The probe.** `probeInputLevel()` plays four loud notes (velocity 110)
    of the instrument's range: E2, E3, E4, E5 for a fretted one, the
    kick, snare, hi-hat and crash for a kit, C3 to C6 otherwise. Each note
    is rendered for half a second at 48 kHz (whatever the song's rate, so
    that a render at another rate agrees), without the bank's drive. It
    measures the RMS of all of it and sets the gain that brings it to
    **-18 dB**, within 30 dB either way; a silent sound gets 1.
  - **The reference** is `kCaptureLoudness`, what a capture brings its own
    output to (its maker's plugin does the same), so that what goes into a
    rig and what comes out of a capture are one level, and an amp's input
    is the level the amp's voicings were tuned at (below).
  - **The cache** (`InputLevels`) keeps each probe by bank, the instrument's
    kind, the programs it plays and what makes each sound (`SoundChoice::sources`).
    The player keeps one across songs and forgets it when its bank
    changes; a render makes its own, or shares `RenderOptions::levels`. A
    probe is about 0.4 ms on a release build for the built-in guitar
    (`bench -- "[rigcost]"`), so that it runs once, off the audio thread,
    when a song is prepared; a SoundFont or SFZ costs what rendering two
    seconds of it does.
  - **A fixed gain.** `Rig::setInputLevel(probeGain, trimDb)` sets one gain
    at the rig's input; a new rig stands at it from its first frame, so
    playback and the render give the same samples whatever the block size,
    and a change (the player's trim moving) glides over the next block. The
    player's trim is `core::Rig::trim`, in dB within 24 either way, kept in
    `song.json` as `"trim"` when not 0, set by `trimRig()` ("Trim rig") and
    `rig-trim`; the gain is the probe's times the trim's. A rig with no
    block has nothing to feed and takes the trim alone (ADR-0435).
  - **Clips.** The rig counts the samples above full scale after its input
    gain, and before each capture block (after the capture's own input),
    with relaxed atomics added once per block; `Rig::inputClips()` and
    `captureClips()` read them from any thread, `Player::rigClips()` and
    `OfflineRenderer::rigClips()` for a song. `ghostnote-cli rigs --clips`
    renders the song and reports them, `render-audio` reports them for each
    track that plays a rig, and `rigs` shows each rig's trim and what the
    probe measured and the gain it set.
  - **The amp's makeup** was tuned on one note. At the reference level a
    guitar through the amp, measured as the same notes through a block that
    leaves them alone, came out 1.6 dB under for clean, and 7.3 and 11 dB
    over for crunch and lead, which saturate. The voicings now carry a
    makeup (1.2, 0.43, 0.28) that brings each within 0.1 dB of the level
    that went in; the master knob still moves it from there.
- **Costs.** Predicted: each heavy kind timed once on the player's machine
  while the app is idle, as ADR-0212 times captures, kept with the settings,
  shown in the browser and used to say that a block will not fit. Measured:
  each block's time taken on the audio thread only while its rig is on
  screen, read through a ring as the meters are (ADR-0386).
- **Settled by task 12 (2026-12-11).** `audio::CostStore` keeps timings by
  key (`costKey()`): the kind, what changes its cost (a capture's file and
  size, a cabinet's response length in buckets of 4,096 frames, an amp's
  voicing at the factor it plays at) and the rate and block size (128) they
  were timed at. Only a block that costs **0.2 % of a core or more** has a
  key: every kind was timed on the release build (`bench -- "[rigcost]"`,
  `docs/performance.md`), and apart from the capture (1.6 to 6.7 %) and the
  cabinet, the reverb (0.5 %, of any type), the rotary speaker (0.29 %), the
  multiband (0.26 %), the amp (0.24 to 0.30 %) and a compressor with
  oversampling (0.23 %) were the only ones above it; the others are at most 0.14 %. A rig of eight of those is
  at most 1.2 % of a core, 2.4 % of the budget: they are left out of the sum
  rather than timed, so that it does not wait for a probe of kinds that
  cannot change an answer. A split, a mix, a bypassed block and a
  block with no file to play cost nothing and have no key. `probeCosts()` times what the store lacks by
  running a rig of that one block over a quarter of a second of a
  guitar-like sound that never falls silent, three times, keeping the
  shortest (a busy machine only adds time); a capture is timed at both
  sizes. It runs on the calling thread, off the audio thread, while the
  machine is idle; the app keeps the store with its settings, and the CLI in
  a file (`rig-probe --costs FILE`). A rig's predicted cost is the sum over
  its blocks (`predictedCost()`), a share of one core, with a count of the
  blocks the store does not hold.
  The automatic quality is chosen by `chooseCaptureSizes()` when the song
  is prepared, with the song's rigs as the player plays them (each track's
  first), and handed to each rig (`RigLanes::sizes`); a rig kept from the
  song before is kept only if its sizes are still those. A quality of
  Light or Full is that and counts as it is. An automatic capture plays Full
  in a render to a file, and Light where the store holds no cost for it.
  Otherwise the captures take Full one at a time in track order, each
  while the whole song, the captures after it on Light, stays within the
  budget; the first that would pass it, and every one after it, plays Light.
  So the fall back is one capture at a time from the last track, and a
  larger budget never takes a size away. The budget is **half a core**
  (`kRigBudget`), a share of the time of one block: the audio thread also
  runs the synthesizer, the mix, the buses and the device's own callback,
  and a block's time on a machine doing other things reaches twice its
  median, so a song planned for half stays under the deadline. When even
  the smallest choices pass it, the song will not fit: `rigs` says so with
  the predicted figures, and everything plays Light, as it would on a
  machine with no timings. The choice, with its reason (`chosen`,
  `exporting`, `unmeasured`, `fits`, `over-budget`), is in `rigs --json`
  under each capture block, and the problems of `Rig::problems()` (a
  capture the source refused, no source) under each rig with a capture.
  Timings of the measured kind (the audio thread's, through a ring) and the
  clips stay with tasks 22 and 19.
- **Settled by task 22 (2026-12-12): costs measured.** A rig times its
  blocks only while a flag says so (`Rig::measure()`; the app sets it while
  the rig is on screen, `Player::measureRig()` by track and rig identifier,
  kept across loads). Off, `Rig::process()` pays one relaxed atomic load;
  a chain's effects are run as before, behind a null pointer's test. On,
  each block's run (a chain's effect, a split or a mix) is wrapped in two
  readings of the steady clock and added up per block; about every 50 ms of
  frames the audio thread hands a reading (the frames, then each block's
  nanoseconds) through a ring of its own, one writer and one reader as the
  meters' (ADR-0386): 64 readings, about 3 s, made once by the first call
  that turns it on, never on the audio thread; a reading that finds no room
  is dropped and counted. `Rig::takeCosts()` (`Player::rigCosts()`) sums
  what came since the last call into each block's seconds and share of a
  core. Headless: `rigs FILE --measure` renders the song with every played
  rig timed (its ring made for the whole song, read once at the end) and
  shows each block's share, with `--json`; `docs/performance.md` holds what
  the timing itself costs.

### 13. `ghostnote-cli`

`effects` lists the new kinds. `rigs SONG` lists a song's rigs: blocks by
identifier, cables, macros, snapshots, assets, latency and predicted cost,
with `--json`. `edit` gains steps in a help section of their own, each one
undo step, blocks named by identifier and never by place: rigs added,
copied, renamed and removed; blocks added, removed and moved; cables made
and removed; parameters, switches and files set; macros and snapshots;
rig changes at a place; a rig saved to a file and loaded from one.
`render-audio` hears all of it; each block is tested by rendering it.

### 14. What comes with Ghostnote

- Rigs for clean, crunch, lead, metal, bass and acoustic on the amp of
  Ghostnote's own and cabinets of its own, with gain, tone, ambience and
  level on their macros; presets for each block.
- Cabinets are designed responses, made for Ghostnote and CC0, not
  measurements of speakers, and are said to be so.
- No capture is included until one is made for Ghostnote with an amplifier
  and released as CC0 (none published under CC0 or CC-BY was found); the
  player's own files load from disk.
- Guitar Pro's pedals and amps are read by their identifiers into the kinds
  Ghostnote has, at a preset's values, since the file's own numbers have no
  published scale (ADR-0347); the rest is told.

### 15. The pull requests, in order

Each headless, with its `ghostnote-cli` steps and rendered tests, measured
with `ghostnote.py bench` and recorded in `docs/performance.md`; none
touches the app until the interface.

1. The rig in the model, the native format and `ghostnote-cli`: blocks,
   identifiers and cables (sections 2, 3 and 13), holding the kinds that
   exist.
2. The engine in a row (section 4): `audio::Rig` before the chain in
   playback and the render, width, sleep, the drive left out for a track
   with a rig, a reload carrying over what an edit did not touch.
3. Latency made up at the source (section 8).
4. Parallel paths: cables, `split` and `mix`, paths in step.
5. The score's lanes and the gate (section 6).
6. Drives: overdrive, distortion and fuzz on the saturation core.
7. The amp (section 11), its stages run at the raised rate.
8. The shared oversampled section across blocks, kept if it measures
   better.
9. Assets: `core::Asset`, SHA-256, the archive's entries, the rig file.
10. The cabinet (section 10): the FFT, the convolution, its benchmark.
11. Captures (section 9): the module, the block, sizes, rate, sleep; ADR-0212's
    figures measured again on an idle machine and inside the chain.
12. Captures' automatic quality and the predicted costs (section 12).
13. Modulation: chorus and flanger on one modulated delay, phaser with a
    vibe, tremolo, their rates in note values; then the rotary speaker.
14. Wah marks in the model, the format, the drawing and the Guitar Pro
    readers; then the wah and the auto-wah.
15. The volume pedal and the compressor pedal's presets.
16. Pitch from the notes (section 7): layers, the octaver, the whammy pedal.
17. Several rigs on a track and rig changes (section 5).
18. Macros and snapshots: core's answer, the sequencer's lanes.
19. The level into the rig and the clips (section 12).
20. Ghostnote's own rigs, cabinets and presets (section 14).
21. Guitar Pro's pedals and amps read.
22. Blocks an edit leaves in place keep their state; measured costs.

The interface (the quick view, the board, the browser, the assign dialog,
the load in the status bar) follows the headless work: what it is, what it
still needs headless and the order of its pull requests are ADR-0441. The
spring reverb waits for its patent check, after 1.0.

## Consequences

- A song without a rig plays, renders and saves exactly as before: the same
  samples, the same bytes.
- Every pedal, the amp, a capture and a cabinet are a processor and a row
  of parameters, as every mixing effect is: the model, the format, the
  undo, the steps, the listing, the lanes, playback, the render and the
  stems need no new code for each.
- Macros, snapshots and rig changes cost the audio thread nothing new: they
  are lanes by the time they reach it.
- A rig in a row adds no buffer and no copy to its track. The budget each
  task holds to: the amp of Ghostnote's own with a cabinet under 1 % of a
  core a mono track at 48 kHz on the reference machine, captures as
  ADR-0212 measured them, nothing in silence.
- The rule that a cable only runs forward in the list makes loops
  impossible to write and the running order free, at the price of moving a
  block in the list when the board reorders it; the board lays itself out
  from the list.
- An octaver and a whammy pedal work on notes, not on a recording or on a
  sound that is already audio; they always stand before every pedal. An
  octave made after a drive is not offered.
- A parameter a macro drives cannot have a lane of its own. One rule
  instead of two sources fighting over a knob.
- Assets make a song's file larger by what its rigs play (kilobytes for a
  capture, up to megabytes for a long impulse response as given), once
  each. Core gains SHA-256; `ghostnote_audio` gains pffft; a new backend
  module carries NeuralAmpModelerCore, Eigen and r8brain, and only it
  compiles them.
- A structural edit of a rig still cuts that rig's own tails until task 22.
- Not verified here: the latency of the resampler around a capture, the
  factor at which a shared section stops aliasing, the partition size and
  whether NeuralAmpModelerCore reads a capture from memory rather than from
  a path. Each is measured or checked in its own task, which amends this
  ADR if the answer changes a decision.
