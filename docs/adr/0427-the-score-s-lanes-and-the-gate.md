# 0427. The score's lanes and the gate

- Status: Accepted
- Date: 2026-12-11

## Context

ADR-0410 (section 6) has the sequencer give each track lanes read from the
score, in seconds like the mixing effects' (ADR-0342), which a block's
parameter may follow, and names a gate keyed by the notes: it opens just
before each note and closes after its release, with no detector for noise to
fool and no lookahead to pay. Its fifth task is the first lane, the notes, and
the gate.

## Decision

### 1. The notes lane

`Sequence::scoreLane(track, LaneSource::Notes)` is a list of `MixPoint`s, as
every lane is, so that the wah marks and the whammy bar's curve (ADR-0410,
tasks 14 and 16) slot in as more `LaneSource` values and more lists, with no
other change. Its value is 0 between notes and, while one sounds, the
velocity of the latest struck over 127 (never 0); a point is made only where
it changes, from the track's events, so a tied or joined note is one stretch.
Times are those of the events (the performance's seconds).

Only a track whose rigs hold a gate, or a block that follows a lane, gets one
(for any other it is "none", which costs nothing); it is part of the
sequence's equality, so adding the first gate makes the sequence another one
and playback reloads, as an edit of the notes does.

### 2. A block's parameter follows a lane

`RigBlock::follows` lists `{parameter, source}`, at most one a parameter, in
the order of the parameters. The lane's value 0 to 1 is the parameter's
minimum to its maximum, in a straight line. Only a parameter that glides
(`EffectParameter::glides()`: not a switch, a choice or a ratio) may follow,
and not a split's or a mix's, which route the sound on a router of their own.
It is in the model, in `song.json` (a `"follows"` array of `"parameter"` and
`"lane"` by name, next to the block), in `ghostnote-cli rigs` and edited with
`block-follow <track> <rig> <block> <parameter> notes|none` (one undo step).

The block takes the value as a change during the song does (ADR-0342): on the
chain's grid of 256 frames, the value at the end of each block of the grid,
glided to. That is 5 ms, right for a level or a tone and not for a gate, which
reads the lane itself, per sample (section 3). The lane is moved earlier by
the block's lead (section 4).

### 3. The gate

A new kind, `gate`, at the end of `EffectKind`, only in a rig, running in mono
(ADR-0410, section 4). Its parameters: `mode` (`notes` or `level`),
`threshold` and `hysteresis` (the level mode's), `attack`, `hold`, `release`
and `range`, how far down it shuts (−90 to 0 dB; 0 leaves the sound as it is).

- **Keyed by the notes.** The notes lane is turned into the frames each
  stretch of notes starts and ends at (`detail::noteSpansOf()`, rounded as
  events are). The gate's gain is a pure function of the song's frame: up in a
  straight line over the attack so that it is all the way open at the frame
  the note starts, open until the note is let go and the hold has passed, then
  down in a straight line over the release, to the range. It has no state, so
  it is the same samples however the frames are cut, after a seek and across
  a loop, and a render is what playback plays. It never looks at the sound: a
  note comes through whole, its first sample included, and what rings between
  notes (a reverb's tail, an amp's feedback) is shut.
- **On a threshold.** A peak follower of the level (instant attack, 10 ms
  release), a Schmitt trigger (opens above the threshold, shuts below it less
  the hysteresis once the hold has run out) and a gain that goes to its target
  in a straight line at the attack and the release. It works on any sound and
  has no lookahead: a sound is attenuated for the attack's first
  milliseconds. Its tail is the hold, the release and the follower's.
- With no lane (a rig run with no score, as in a test) a gate keyed by the
  notes leaves the sound as it is.
- Past the song's end, where a chain holds its parameters at the last frame
  (ADR-0342), a gate does not stand still: the frames of the tail go on
  counting from the end, so a gate shuts after the last note as it does after
  any other, and a reverb's tail does not ring on at full level.

### 4. Where the rig is late

A track whose rig and chain are late plays its notes that much early
(ADR-0410, section 8, `EngineTrack::early`): the sound the rig takes at the
song's frame F is the song's frame F + `early`. A block that follows the
score sees the sound after the latency of what comes before it on its longest
path, `u`, so what it is given at F is the song's frame F + `early` − `u`:
that is its lead, and it reads the lane at the frames moved on by it (a gate
by its position, a followed parameter by moving the lane's points earlier).
The rig works `u` out as it puts its paths in step (the latencies of each
block as they were made). The lead is part of what a rig was made for: a rig
carries over to another song (`Rig::carries()`) only if the notes lane (its
spans, and its points where a parameter follows it) and `early` are the same.

### 5. Costs

Measured in `docs/performance.md` ("The score's lanes and the gate"): the lane for a song, the
rig made from it, and the gate for a second of sound in each mode. A lane point
is 24 bytes (the lane's `MixPoint`) and a span 16: a track of 4000 notes holds
96 KB and 32 KB. No track pays for either unless its rig holds a gate or a
followed parameter; sequencing 20 such tracks costs 0.9 ms over the 15.4 ms of
sequencing them without (6 %). A keyed gate costs 16 % over a utility on the
same second of sound (0.24 against 0.21 ms), a gate on a threshold 2.0 times.

## Consequences

- The wah marks and the whammy curve are more `LaneSource` values, built in
  the sequencer, with a native-format and drawing part of their own.
- A split's or a mix's parameter cannot follow a lane until their routers take
  values from the grid as chains do.
- A followed parameter has the grid's resolution, 5 ms. A parameter that
  needs the sample (a gate's gain) is the processor's own business, as the
  gate's is.
