# 0425. The saturation's extra styles, cuts, dynamics and bands

- Status: Accepted
- Date: 2026-12-10

## Context

The saturation (ADR-0344) left for later, among others, "fuzz, fold and bit
crushing; low and high cuts and a dynamics control; up to three bands". Its
core has since gone into the compressor, the equaliser, the transient shaper
and the delay (ADR-0412) and the drive pedals (ADR-0411). These are sound
features, written headless (audio, core and `ghostnote-cli`); the
saturation's view, the curve and the crossovers dragged on the spectrum, is
ADR-0413's seventh pull request.

Each must keep the saturation's promises: off by default and free while off;
a tail and a latency that follow the values, never the state (ADR-0342), so
that a render sounds as playback does; nothing allocated, locked or waited on
the audio thread; no more aliasing than the styles before it, oversampled as
they are.

## Decision

### 1. Fuzz, fold and crush: three more styles

`SaturationStyle` gains three values after clip, named `fuzz`, `fold` and
`crush`; `style`'s choices grow, nothing else in the list moves.

- **Fuzz** is the fuzz pedal (ADR-0411), not a second fuzz:
  `saturationSettings()` takes `drivePedalSettings(Fuzz, ...)` at the
  saturation's drive, the pedal's default starve and no tone, then lays the
  saturation's own clean band, tone, mix, output, match and oversampling over
  it. It is the hard curve pushed 12 dB further with a bias that is a share
  of the drive (so it stays lopsided however hard it is pushed: even
  harmonics a clip has none of), the lows cut at 80 Hz before it and the top
  rolled off at 7 kHz; matched, its makeup held to 16 as the pedal's is.
- **Fold** is a new curve of the core, `Curve::Fold`: sin x, driven by π/2
  so that full scale at 0 dB reaches its top, and anything driven past it
  folds back down, again and again the harder it is driven. Symmetric, so odd
  harmonics, their power moving up the series as the drive rises (its curve
  is the only one that does not rise throughout).
- **Crush** is a new curve, `Curve::Steps`: x rounded to the nearest whole
  number, a staircase. The drive sets the bits instead of a gain: 16 at 0 dB
  down to 2 at 48 dB, a bit fewer every 3.4 dB; the core's gain into the
  curve is 2^(bits - 1) (gliding as any drive does) and the makeup brings a
  step back to its size, 1 / 2^(bits - 1). Matched, the makeup is the usual
  estimate but never more than 4 times that, since with few bits a quiet
  sound rounds to almost nothing and matching it would shout. It keeps the
  rate: reducing the sample rate as well is left for later.
- Both new curves are antialiased by their antiderivatives, as the soft and
  hard ones are (ADR-0344, section 2), written so that nothing cancels:
  - fold, F = -cos x: (cos x0 - cos x1) / (x1 - x0) = sin m · sin h / h about
    the two inputs' middle m and half their distance h;
  - steps, F = k x - k² / 2 for k the step at x: the step itself when both
    inputs are on one; across one edge, the two steps weighed by how much of
    the way lies on each; across more, from F in double precision, the two
    inputs then at least a step apart.
- `fastSin()` (`saturation_core.hpp`) takes the whole turns off in double
  precision and sums the odd Taylor series to x¹³ over a quarter turn: within
  1e-7 of `std::sin`, several times as fast, and the same in every build.
  The fold takes two a frame at the high rate.

## Consequences

- **Aliasing**, as ADR-0344's table measures it (a sine at -6 dBFS driven
  24 dB, what folds back below 20 kHz against the harmonics, dB):

  | | | 1x | 2x | 4x | 8x |
  |---|---|---|---|---|---|
  | fold, antialiased | 1 kHz | -122.8 | -117.5 | -108.6 | -110.9 |
  | | 3.9 kHz | -6.9 | -101.1 | -100.2 | -97.2 |
  | | 6.1 kHz | -4.5 | -67.9 | -99.9 | -99.7 |
  | | 9.5 kHz | -4.9 | -26.2 | -102.8 | -104.3 |
  | | 15 kHz | -0.6 | 7.2 | -52.5 | -96.8 |
  | steps, antialiased | 1 kHz | -37.8 | -51.4 | -62.5 | -78.1 |
  | | 3.9 kHz | -37.8 | -48.0 | -54.5 | -68.4 |
  | | 6.1 kHz | -40.6 | -47.4 | -56.9 | -75.2 |
  | | 9.5 kHz | -41.8 | -42.1 | -56.3 | -67.4 |
  | | 15 kHz | -39.5 | -42.9 | -45.7 | -63.1 |
  | hard, antialiased (ADR-0344) | 1 kHz | -45.5 | -67.7 | -84.2 | -103.3 |
  | | 6.1 kHz | -21.7 | -44.3 | -66.9 | -76.9 |
  | | 15 kHz | -18.5 | -28.8 | -44.0 | -93.7 |

  The fold's harmonics at this drive end near the tenth: while they stay
  below the high rate it folds back almost nothing, far less than the clip
  (-68 against -44 dB at 6 kHz, 2x); from about 9 kHz at 2x and 15 kHz at 4x
  they reach past it, and then more than the clip. The steps' edges have
  harmonics without end, so it folds back a little more than the clip below
  4 kHz (-51 against -68 dB at 1 kHz, 2x) and less above. Either is set to
  4x as any style is (`oversampling`), and exports run at 4x. The tests hold
  the limits with a margin (`tests/audio/test_saturation_core.cpp`).

- **Costs** are in `docs/performance.md` ("The saturation").
- The compressor's, the equaliser's and the delay's colours (ADR-0412) keep
  their four styles: `EffectColour` does not grow.
