# 0344. The saturation core and its oversampling

- Status: Accepted
- Date: 2026-12-08

## Context

The fifth pull request of the mixing effects (ADR-0340, section 7) is the
saturation: one core that the saturation effect, the drive of overdriven
guitars (ADR-0203) and, later, the compressor's and the equaliser's
characters, the drives and the amp of Milestone 9 share. A shaper folds back
the harmonics it makes above the Nyquist frequency, so it runs oversampled;
the roadmap asked for an oversampling of Ghostnote's own (polyphase half-band
allpasses, as Laurent de Soras's HIIR) measured against JUCE's
`juce::dsp::Oversampling` before it is kept, and JUCE's used behind an
interface of Ghostnote's own if ours does not clearly win (ADR-0002: only
`ghostnote_audio_juce` sees JUCE). This ADR records the core, the effect and
that measurement.

## Decision

### 1. The oversampling: Ghostnote's own, kept

`detail::Oversampler` (`src/audio/src/oversampler.hpp`) raises a block to 2x,
4x or 8x the rate in stages of two, runs a function on it and lowers it back:

- Each stage is a polyphase half-band filter of allpasses, H(z) = (A0(z²) +
  z⁻¹ A1(z²)) / 2, every section (a + z⁻²) / (1 + a z⁻²). The coefficients
  come from the elliptic design HIIR uses (de Soras, after Valenzuela and
  Constantinides), written anew here from the formulas; no HIIR code is in
  Ghostnote. The first stage has 10 coefficients and a transition band that
  ends at 20 kHz (0.0232 to 0.2 of the rate: 2.27 kHz wide at 44.1 kHz,
  4 kHz at 48 kHz), the second 6 and the third 4, their bands wider as the
  images to remove lie further up.
- The four allpass chains of a stereo stage (left and right, each path) run
  in the four lanes of one SIMD register (SSE2, NEON, or plain code), in
  pieces of 64 frames, in buffers made with the oversampler: nothing is
  allocated while it runs.
- It reports its latency at 0 Hz in frames of the rate: the stage's group
  delay, less half a frame per stage because lowering keeps the later sample
  of each pair. With the core's own (section 2), a saturation is 4.19 frames
  late at 2x and 5.32 at 4x at 44.1 kHz.

Measured in the release build (`ghostnote.py bench -- "[oversampling]"`,
`src/audio/backend_juce/bench/bench_oversampling.cpp`, a target that alone
sees JUCE besides `ghostnote_audio_juce`), per second of stereo at 44.1 kHz,
against JUCE 9.0.6 at its highest quality, the means of 200 samples (a first
run of 100 gave the same order: 1.07 against 1.56 ms at 2x, 2.18 against
5.86 at 4x):

| | Ghostnote | JUCE, IIR | JUCE, FIR |
|---|---|---|---|
| 2x, up and down | 0.73 ms | 1.67 ms | 10.3 ms |
| 2x, a soft curve with antialiasing between | 1.62 ms | 2.48 ms | |
| 4x, up and down | 1.96 ms | 4.37 ms | 22.1 ms |
| 4x, the same curve between | 3.21 ms | 5.28 ms | |
| Images left by 2x up and down | -106.8 dB | -97.7 dB | -101.7 dB |
| Images left by 4x | -106.7 dB | -89.1 dB | -87.0 dB |
| Latency at 2x, frames | 3.44 | 3.14 | 49 |
| Latency at 4x, frames | 4.94 | 4.43 | 59.5 |

Ours takes half to two thirds of JUCE's IIR time at every factor, leaves
lower images, and is as late as JUCE's IIR within half a frame. The aliasing
a hard clip leaves is the same through all three to a tenth of a decibel (at 2x -68.4, -55.6, -43.9 and
-34.7 dB at 1, 2.4, 6 and 11.2 kHz; at 4x -84.2, -72.5, -68.2 and -52.3 dB):
the factor and the shaper's antialiasing decide it, not the filter. Ours is
kept; JUCE's is not wrapped.

### 2. The core

`detail::SaturationCore` (`src/audio/src/saturation_core.hpp`) runs, in order:

1. at the rate, a one-pole low cut (the drive's, section 4) and an
   emphasis: a low shelf at 250 Hz and a high shelf at 3 kHz, first order,
   bilinear with prewarping, their gains set by the style and the clean band;
2. raised to 2x (4x when asked, section 3), per frame: gain and bias into a
   smooth shaper, Vicanek's x / √(1 + x²), or a hard clip, both with
   first-order antiderivative antialiasing (Parker, Zavalishin and Le Bivic,
   2016); a DC blocker at 10 Hz; the style's high loss (one or two one-pole
   low-passes) and head bump (a peaking bell, Q 0.9); the tone, a tilt of
   ±6 dB about 1.5 kHz; then dry and wet mixed, the dry taken half a frame
   late as the antialiased shaper is, so that the two stay in phase at any
   mix; and a three-tap filter (-1/8, 5/4, -1/8) that gives back below
   20 kHz most of what the antialiasing's mean of two samples rolls off;
3. lowered to the rate, the emphasis undone exactly, the output gain.

- The antialiased soft curve is computed as (x + x') / (√(1 + x²) +
  √(1 + x'²)), which has no cancellation when x and x' are close; the hard
  clip's in closed form on each piece, in double precision across pieces.
- Coefficients are worked out when a value changes, never per frame; drive,
  wet and dry gains, output and tone glide linearly over 256 frames. (Amended
  2026-12-25: the drive no longer glides. It and the makeup that undoes it,
  each on its own straight line, gave together a burst half way between two
  drives far apart, from 10 dB in an overdrive to 78 dB in a crush. The curve,
  drive, bias and makeup now change as one: the sound bent as before and as it
  is to be, each through its own shaper and DC blocker, cross over the 256
  frames, so that what is heard lies between the two. One set again while it
  crosses goes on from there once across. The new DC blocker starts from the
  offset the old one had found, moved as a sine at the level match's level
  (or at the one the dynamics follow) would have it and no further than the
  drive moves, or from none after a curve that leaves none; always from none, a
  fuzz's drive rising along the song would carry an offset all the way. The
  second shaper runs only while it crosses, some 15 to 40 % more of
  the core's time; a drive that stands renders as before, bit for bit.)
- Silence in is silence out, exactly: the shaper's rest is taken off and
  follows the bias. States below 1e-20 are flushed to zero every 64 frames,
  counted from a reset, so a long tail leaves no denormal numbers and the
  output does not depend on how the frames are split into blocks.
- The level match is an estimate: the RMS of a sine at -12 dBFS through the
  static curve (drive and bias), its mean taken off, divided into that of the
  sine, worked out from 64 points when the drive or style changes.

### 3. The saturation effect

`EffectKind::Saturation` ("saturation") lists eight parameters (ADR-0340,
section 2):

| Parameter | Unit | Range | Default |
|---|---|---|---|
| `drive` | dB | 0 to 48 | 12 |
| `style` | choice | tube, tape, warm, clip | tube |
| `clean` | choice | none, lows, highs | none |
| `tone` | % | -100 to 100 | 0 |
| `mix` | % | 0 to 100 | 100 |
| `output` | dB | -24 to 24 | 0 |
| `match` | switch | on, off | on |
| `oversampling` | choice | 2x, 4x | 2x |

- The styles are voicings of the core: **tube** soft with a bias of 0.6 (the
  second harmonic); **tape** soft at half the drive, the highs emphasised
  6 dB before the shaper and undone after, a high loss at 16 kHz and a head
  bump of 3 dB at 70 Hz; **warm** soft, a bias of 0.2, the lows emphasised
  6 dB, a high loss at 12 kHz; **clip** hard, symmetric (odd harmonics). The
  tests tell each from the others by its harmonics.
- **clean** keeps a band out of the shaper: `lows` lowers what goes into it
  below 250 Hz by 12 dB, `highs` what goes in above 3 kHz, the emphasis
  raising it by as much after; that band comes out barely driven, at its
  level.
- A mix of 0 is the sound left as it came, bit for bit: the effect then skips
  the core, crossfading over 64 frames into and out of it. (Amended
  2026-12-25: the core stands at its values at once while it is not heard, the
  dry frames' gain where the core's output is when they take over, and a mix
  that leaves 0 crosses in too when its chain slept while the sound passed; out
  of silence the core is heard at once.)
- Its parameters change during the song as any effect's do (ADR-0342): the
  drive, tone, mix and output glide over the grid's 256 frames, the style,
  clean band, match and oversampling change at once. (Amended 2026-12-25: a
  style's curve crosses as the drive does, section 2, its filters change at
  once, and the match glides.)
- A saturation set to `oversampling 4x` runs at 4x; one at 2x runs at 2x in
  playback. Exports run every saturation at 4x (section 5).
- `EffectChain::latency()` (ADR-0343) adds up its effects' latencies in whole
  frames, a saturation's the core's to the nearest frame (4 at 2x, 5 at 4x
  at 44.1 and 48 kHz); the chain does not yet move the dry tracks to match
  (under 0.12 ms). Delay compensation comes with the chain's interface. The
  compressor's own oversampling (a 63-tap FIR, 31 frames late) could move
  onto this one later.
- `changesSound()`: a saturation changes the sound unless its mix is 0 and
  its output 0 dB.

### 4. The drive on the core

`Drive` (ADR-0203) keeps its interface and its voicings and runs on the core
instead of its own `tanh` at 2x with linear interpolation: overdrive is the
soft curve at a gain of 8 and a bias of 0.25 after a low cut at 120 Hz;
distortion at 40 and 0.05 after one at 160 Hz; both with a DC blocker at
20 Hz, two high-loss poles (5 and 4 kHz) as the cabinet and an output of 0.4.
Its tests pass unchanged. A distortion riff on the test guitar library
renders at an RMS of 0.189 (peak 0.602) against 0.200 (0.631) before: the
algebraic curve is a little softer than `tanh` at the same gain, and the
antialiasing and half-band filters take off what the linear interpolation
let through. A clean guitar renders to the same bytes. The drive now sleeps
on silence as an effect chain does, counting where it sleeps and wakes
sample by sample so that its output still depends on the samples alone: a
resting distortion track costs 40 µs a second instead of 0.78 ms.

### 5. `ghostnote-cli`

`effects` lists the kind; `effect-add`, `effect-set` (choices by name),
`effect-bypass` and `effect-remove` edit it, each one undo step;
`render-audio` hears it; the native format writes each value set, choices by
name (`"style":"clip"`, `"oversampling":"4x"`), and leaves a choice it does
not know at its default with a warning.

## Consequences

- **Aliasing**, the power below 20 kHz that is not a harmonic of a sine
  driven by 24 dB at -6 dBFS, against the 8x reference
  (`tests/audio/test_saturation_core.cpp`, `[table]`; dB below the sine):

  | | | 1x | 2x | 4x | 8x |
  |---|---|---|---|---|---|
  | soft, antialiased | 1 kHz | -47.4 | -108.0 | -115.1 | -110.0 |
  | | 2.5 kHz | -30.6 | -63.8 | -111.7 | -111.2 |
  | | 6.1 kHz | -23.5 | -48.3 | -72.2 | -107.2 |
  | | 15 kHz | -19.3 | -31.1 | -48.0 | -80.4 |
  | soft, plain | 2.5 kHz | -22.9 | -48.6 | -92.2 | -111.0 |
  | | 6.1 kHz | -13.5 | -28.4 | -47.5 | -81.0 |
  | hard, antialiased | 1 kHz | -45.5 | -67.7 | -84.2 | -103.3 |
  | | 2.5 kHz | -27.0 | -55.0 | -73.7 | -92.7 |
  | | 6.1 kHz | -21.7 | -44.3 | -66.9 | -76.9 |
  | | 15 kHz | -18.5 | -28.8 | -44.0 | -93.7 |
  | hard, plain | 2.5 kHz | -19.3 | -36.6 | -51.3 | -62.6 |
  | | 6.1 kHz | -11.6 | -24.4 | -41.2 | -48.3 |

  The antialiasing is worth about one factor of two: at 2x it leaves what
  plain shaping leaves at 4x (better for the soft curve). The tests hold the
  limits with a margin: at 2x -45 dB up to 5 kHz and -25 dB up to 15 kHz, at
  4x -58 and -40 dB, at 8x -80 and -65 dB, 4x always below 2x.
- **Costs** are in `docs/performance.md` ("Mixing effects", the saturation).
- A saturation holds about 6 KiB in the player, 4 KiB of them the buffers
  its frames are raised into (sized for 4x), all made with the chain on the
  control thread; in the song, its eight values.
- Exports differ from playback for a saturation left at 2x: they run it at
  4x, as asked, so the file aliases less than what was heard. One set to 4x
  exports as it plays, sample for sample.
- Left for later: fuzz, fold and bit crushing; low and high cuts and a
  dynamics control; the curve drawn with the live input and the harmonics;
  up to three bands; the interface, with the chain's; the compressor's and
  the equaliser's characters on this core.
