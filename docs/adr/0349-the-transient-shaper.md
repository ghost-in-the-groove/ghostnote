# 0349. The transient shaper

- Status: Accepted
- Date: 2026-12-09

## Context

The tenth pull request of the mixing effects (ADR-0340, section 7) is the
transient shaper, a track effect for drums and picked guitars. The roadmap and
the study (`docs/effects-study.md`, 7) asked for what the SPL Transient
Designer does: the attack and the sustain of a sound raised or lowered with no
threshold, from the difference of a fast and a slow follower of its level;
speed, as Kilohearts adds; a clip at the output. The study lists what players
dislike: it boosts the top without low punch, and followers that track the
waveform distort.

It must be level independent (the same at -30 and -6 dBFS), free of zipper
noise when a value moves, and its parameters must change during the song
(ADR-0342). Its tail must depend on its values alone, so that the offline
render gives what playback gives (ADR-0287), the audio thread never allocates,
locks or waits, and a chain that holds it must give the same output whatever
the blocks.

## Decision

### 1. The effect

`EffectKind::TransientShaper` ("transient-shaper") lists seven parameters
(ADR-0340, section 2); `TransientShaperParameter` places them:

| Parameter | Unit | Range | Default |
|---|---|---|---|
| `attack` | dB | -24 to 24 | 0 |
| `sustain` | dB | -24 to 24 | 0 |
| `speed` | % | 25 to 400 | 100 |
| `link` | % | 0 to 100 | 100 |
| `clip` | switch | off, on | off |
| `output` | dB | -24 to 24 | 0 |
| `mix` | % | 0 to 100 | 100 |

All glide during the song but the clip, a switch. No unit is new, so the
format, the listing, the steps and the lanes' formatting needed no code.
`changesSound()` is true when attack or sustain is not 0 and some of it is
mixed in, or when the output gain is not 0 dB, or the clip is on.

### 2. What it hears

The processor works on the power of the sound, sample by sample, with no
lookahead, so it adds no latency (the chains have no delay compensation yet:
an effect that delayed a track would misalign it with the rest).

- The **fast follower** is a symmetric one-pole of the power (x squared),
  15 ms at a speed of 100 %.
- The **slow follower** chases the fast one: 25 ms up, 300 ms down.
- Their ratio, in dB, is `D`: above 0 while the level rises faster than it
  has been, below 0 while it falls faster than it has been. A ratio is the
  same at any level, which is what makes it level independent: -30 and -6
  dBFS plucks are shaped alike to 0.02 dB (tested), and no threshold
  exists. A power of 1e-12 (-120 dBFS) is added to both before their ratio, so
  that silence is not a start.
- The speed divides all three times. At 400 % they are 3.75, 6.25 and 75 ms.

The gain, in dB, is zero within a **dead zone** of 0.8 dB of `D` either way. Past
it the attack is `attack` times `(D - 0.8) / 5`, at most `attack`; the sustain
is `sustain` times `(-D - 0.8) / 2.5`, at most `sustain`. So the full
amount is reached for a start 5.8 dB sharper than the level it follows, and
for a fall 3.3 dB steeper (the slow follower lags a fall by about its time
times the pace of the fall, so the sustain is the pace of the fall, not its
length).

On a pluck falling 20 dB a second the attack gets all of its amount in the
first 10 ms, two thirds of it at 20 ms, a fifth at 40 ms and none by 80 ms; the
sustain gets none for the first 100 ms, half of it at 0.2 s and all of it from
0.4 s on; at 10 dB a second, half of it at 0.4 s and all of it by 0.8 s. A
cut works the same, in the other direction (the tests).

The dead zone is what keeps a steady sound alone: a steady sine keeps its
level to 0.001 dB from 82 Hz up, however much attack and sustain are asked,
because the followers' ripple on the waves of a note (a half wave of 82 Hz is
6 ms) stays under 0.8 dB. The waves of a note below 55 Hz (a bass's low E at
41 Hz) are longer than the fast follower and move the gain by up to 0.7 dB at
12 dB asked: that is the limit of "the followers that track the waveform
distort" this design accepts, and the speed lowers it further.

### 3. Stereo and mono

A stereo effect listens to the sound as `link` says: at 100 % both sides
share one pair of followers fed with the louder side's power, and the same
gain goes to both, so that the image does not move; at 0 % each side has its own
pair; between, each side hears `link` of the louder side's power plus the rest of
its own. A mono chain has the one side. With the sides apart, the left of a
stereo pair is what a mono chain gives its one side, to the bit.

### 4. Mix, output and clip

`mix` blends the shaped sound with the dry one as `(1 - mix) + mix * gain`
(the compressor's blend), so that at 0 % the dry sound comes out to the bit
whatever attack and sustain say. `output` is a gain applied after the blend.
The clip, when on, bends what is over 0.75 smoothly toward full scale
(`0.75 + 0.25 tanh((|x| - 0.75) / 0.25)`, the knee of the master's soft limiter),
so that what an attack of +24 dB raises never goes beyond 0 dBFS; below the
knee the sound passes bit for bit. The clip is not oversampled: it is a soft
knee, and the shaper is not meant to drive it.

### 5. Values, sleep and tail

Values glide over the grid as every effect's do: attack, sustain, output and
mix by a glide of 256 frames, no step in the gain whatever the block. A new
speed changes the followers' steps at once; their state is continuous, so the
gain is. The clip changes at once.

The shaper holds no sound, only what it remembers of its level, so its tail
is that memory: four times the slow follower's time, 1.2 s at a speed of 100
%, from the values alone. With attack and sustain at 0 and no value moving
during the song, there is nothing to remember and the tail is 0. What it hears
is reset when the chain wakes from silence, as the others'.

An effect whose values move during the song runs all the time (like a
compressor's, except that the shaper would otherwise turn on from nothing in
the middle of a sound, its followers cold, and take the sound for a start
that raises the attack by its full amount for 60 ms): `changes()` is true
when any parameter has changes, so its followers always know the sound,
playback and render alike. A shaper turned on by hand while a sound plays
(from attack and sustain at 0 to something else) still hears its followers
start from nothing and the sound as a start for about 60 ms; no remedy
comes without a lookahead or a block-dependent estimate, and the chain's
design (ADR-0340) is that an effect turned on starts from a reset state.

### 6. Where it lives

`src/audio/src/transient_shaper.cpp` holds the processor; its state is a pair
of doubles a side, kept in locals while a block runs (MSVC has no
type-based alias analysis, ADR-0343), flushed under 1e-20 every 64 samples
counted from the last reset. The logarithm and the power of two moved from the
compressor to `src/audio/src/effect_parts.hpp`, where the other effects
share them (`fastLog2()`, `fastExp2()`); the gain is worked out only when `D`
is outside the dead zone, which for a steady sound is never.

## Consequences

- Timings and memory are in `docs/performance.md` ("The transient shaper"):
  a second of stereo plucks, shaped throughout, costs 0.6 to 0.9 ms (about
  18 ns a frame, under a tenth of a percent of a core), a steady sound a
  quarter of that, and a second of 40 % linked sides with the clip on about
  1.1 to 1.6 ms. On the large song a shaper on each of the 20 tracks adds
  about 25 ms to every second played (15 to 40 ms) and 28 ms to every second
  rendered (2.8 ms a second of audio): a processor is a few hundred bytes
  and holds no buffer.
- It shapes the whole band. The lows are not left alone on demand (the roadmap
  keeps that as a separate item), and the clip is a soft knee, not the
  saturation core's shaper.
- A start over a ringing tail is heard late and weaker than one from silence
  (the slow follower holds the level: over a tail 12 dB down, the first 10 ms
  of a new pluck get a few dB of the attack at a speed of 100 % and more at
  300 %): the shaper hears levels, not waveforms. Speed is the control for it.
- A tail that falls slowly gets less of the sustain asked, and a perfectly
  steady sound none: the sustain is the pace of the fall, not its length.
- Raising attack or sustain by hand, mid-sound, from nothing makes a bump of
  about 60 ms (section 5).
- The app gets no interface for it in this pull request, like the effects
  before it; a lane for every parameter exists since ADR-0342.

## Alternatives considered

- **Peak followers with an attack and a release time** (the classic
  detector): on a steady low note the fast follower falls by a quarter between
  waves and the slow one stays at the peak, so the ratio sits at -2 dB and
  the sustain acts on every steady note. The symmetric power followers have
  the same mean whatever their time; the chase's asymmetry is applied to the
  already smooth fast follower, where it biases by a fraction of a dB, inside
  the dead zone.
- **The gain smoothed after the ratio.** It blurs the attack, which is the
  point of the effect, in exchange for an extra pole; the dead zone does the
  job with no state.
- **A lookahead**, so that the attack can be raised before the first wave:
  it adds latency, and the chains have no delay compensation.
- **The ratio of two followers on `|x|`** instead of the power: no clear gain;
  the power's ripple is smaller per dB of ratio at the same time.
- **A dead zone that follows the frequency**, to leave a bass alone: the
  followers do not know the frequency, and the speed already lowers the ripple.

## Left

- The lows left alone on demand (a crossover or a side-chain high-pass in the
  detector), and the saturation core's clip.
- Track and bus latency compensation (the limiter's, ADR-0348, and the
  compressor's lookahead would use it).
- Its interface in the chain, with a curve of the gain a pluck gets.
