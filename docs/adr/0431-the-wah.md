# 0431. The wah

- Status: Accepted
- Date: 2026-12-11

## Context

ADR-0410 (task 14) asks for the wah as one filter swept by a position, which
the marks of ADR-0429 can move, and an auto-wah opened by each note or by the
level of the sound.

## Decision

`EffectKind::Wah`, in a chain or a rig, with `WahParameter`: `mode`,
`position`, `low`, `high`, `resonance`, `sensitivity`, `attack`, `release`,
`lag`, `mix`.

### 1. The filter

A resonant band-pass: a trapezoidal state-variable filter, which stays stable
while its centre moves, scaled to a peak of 1 at the centre. The centre is
`low * (high / low) ^ position`, the exponential sweep a rocker gives. The
ends default to 350 Hz (heel, position 0) and 2.2 kHz (toe, position 100 %),
the range Dunlop publishes for its Cry Baby GCB95 ([Dunlop, via
Sweetwater](https://www.sweetwater.com/feature/dunlop/wah-pedals/)); `low`
and `high` move them (200 to 800 Hz, 1 to 4 kHz), as the models differ
(300 Hz to 1.8 kHz for one, 410 Hz to 2.2 kHz for another). The Q of the
inductor circuit is set by a 33 k resistor and rises across the sweep; `resonance` is one
value, 5 by default, 1 to 12, not measured from a pedal (the published
sweeps of a Cry Baby, such as the one at CCRMA, fit it per pedal angle).
Both sides of a stereo sound go through the same filter.

### 2. What moves the position

`mode` chooses:

- **pedal**: the position as it is set, or as a lane it follows
  (`block-follow ... position wah` follows the wah marks of ADR-0429: 0 closed,
  1 open; a mix lane moves it in a chain);
- **notes**: in a rig, the position follows the track's notes lane (ADR-0427):
  each note opens it as hard as it is struck, and it falls between notes. It
  is the same follow `block-follow ... position notes` makes, made by the rig
  for a wah in this mode (`followsOf()`), so the lane's lead and the frame-pure
  reading are those of ADR-0427; the sequencer builds the notes lane for such a
  track. In a chain, which has no notes, it is the pedal mode;
- **envelope**: the level of the sound (a one-pole follower with `attack` and
  `release`) opens it from where `position` stands, by `sensitivity`: the level
  times 2 up to 40, held to 1, closes the gap to the toe.

### 3. Glides must not zip

Whatever moves the position, a step in it (a mark, a struck note, a lane's
point) goes through `lag` (a one-pole, 20 ms by default, 0 to 200) before it
moves the filter, so the centre sweeps; the filter's coefficients are made every
16 samples from that smoothed position, counted from the last reset, and the
filter's memory carries across. A set value also glides over the usual
256 frames. Nothing depends on how the frames are split.

### 4. The rest

`mix` is a dry/wet blend (the filter's own gain at its centre is 1, so a wah
is quieter than the dry off its centre, as a pedal is). No latency, a tail of
0.1 s. One macro set: `mode`, `position`, `mix`. In the effect menu after the
rotary speaker; panels group `mode, position, resonance, mix`, then the sweep
(`low, high, lag`) and the envelope (`sensitivity, attack, release`) as expert.

## Consequences

- Playing a score with wah marks through a rig whose wah follows them (or an
  auto-wah on the notes) is a render that equals playback.
- A change of `mode` in a rig changes which lanes it reads, so the player
  rebuilds that track's rig as it does for any structure change.
