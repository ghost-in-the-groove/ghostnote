# 0448. Points and clips inside a rig

- Status: Accepted
- Date: 2026-12-16
- Adds to: [ADR-0386](0386-the-utilitys-swap-lows-in-mono-and-the-meters.md),
  [ADR-0424](0424-the-equaliser-s-own-view.md) (points around an effect of a
  chain) and [ADR-0410](0410-the-guitar-rig-blocks-cables-and-the-order.md),
  section 12 (the clips a rig counts)

## Context

A meter could be asked around any effect of a mixing chain, and nowhere inside
a rig. A rig's equaliser, compressor and saturation were edited as the chain's
are, without the spectra and the reduction their views draw. Clips were
counted at a rig's input and before its captures, summed over the track:
something went over, and nothing said which block. What the probe of the level
found (ADR-0410, section 12) was known only while a song was prepared.
[ADR-0441](0441-the-guitar-rig-in-the-window.md) needs all three before the
window shows them.

## Decision

### The points and their names

A `MeterPoint` may name a rig of a track and, in it, a block, each by its
identifier:

| Point | In the app | `ghostnote-cli meters --at` |
|---|---|---|
| the rig's input, once the probe's gain and the trim are applied | `track:N:rig:R:in` | `N:rig:R:in` |
| its output | `track:N:rig:R:out` | `N:rig:R:out` |
| what reaches a block | `track:N:rig:R:before:B` | `N:rig:R:before:B` |
| what it gives | `track:N:rig:R:after:B` | `N:rig:R:after:B` |

`rig:R` is always there, so that block 3 of a rig is never taken for effect 3
of the track's chain (`track:N:before:3`): the two count their identifiers
apart.

A point is a place in the song, not in an engine. It follows its block when the
rig is edited, reordered or prepared again, and when the song changes rig. It
gives silence, every frame of it, while its block is not playing: gone, in a
rig that is asleep or that the song is not on, or on a track kept quiet. It
never gives another block's sound: a rig prepared for playback is used again
for an edited one only if its blocks have the same identifiers, where the same
kinds and cables were enough, and a block put in another's place found the old
one's name. A rig replaced by another keeps its
identifier and brings the blocks of the new one, which count from 1: there,
`before:3` is the new rig's block 3, and a view open on a block asks again.

A block's frames are read at the width it runs at, mono ones on both sides, so
that before and after a block compare. Two kinds have more than one input or
output: before a **mix** is the sum of its inputs as the mix gives it when it
is bypassed, and after a **split** is its first output. The paths themselves
are read at the blocks on them.

### The gain reduction

A rig's **output** carries what each of its blocks takes off, as the point at
the end of a chain does for its effects. The reading itself says whose each
one is (`MeterReading::blocks`), since the blocks may change between the sound
and its reading. It is the deepest since the last reading over every piece the
rig ran in. The gate now tells its own: how far it was shut.

### The clips

A rig counts, all the time, the samples above full scale at its input and in
what each block gives, and for a capture those that reach it. A block that
leaves the sound as it is (bypassed, at neutral settings, its file missing)
counts none: what another block made is not its doing.

The counts are latched. They stand until `Player::resetRigClips()` puts one
block's, the input's or the whole rig's back to 0, and no reading changes them.
An edit that makes the rig anew keeps the counts of the blocks it keeps, the
same counters and not copies, so that nothing the old rig clips until the swap
is lost.

Above full scale is not a fault in a rig by itself: the sound is in floating
point, and only what is made for a level (a capture, the mix's last guard) is
hurt by it. The count says where the level went up.

### What the probe found

`Player::rigLevels()` gives for each rig what was measured, the gain set,
whether the gain stopped at its limit of 30 dB, whether the sound was silent,
and the player's trim.

### What it costs

With no point asked the rig does what it did, behind one plain pointer its own
thread wrote: the one atomic load a block is the meters' own (ADR-0386). Asked,
its frames are copied into buffers the meter made. The counts are looked for
four samples at a time and touch an atomic only when something is over. The
figures are in [docs/performance.md](../performance.md).

## Considered

- **`track:N:before:B` for a rig's block too**, told apart by the identifier:
  both count from 1.
- **The reduction on a block's own points.** A view of one block would ask for
  one point less, but the strip wants every block's, and would spend one of
  the 16 meters on each.
- **Counting only while a view asks.** What clipped before the view was opened
  is what a player opens it for.
- **Copying the counts into a rig made anew.** The old rig plays until the swap,
  and what it clipped in between would be lost, or counted twice.
