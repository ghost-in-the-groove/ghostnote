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
  curve is 2^(bits - 1) (crossing over as any drive does) and the
  makeup brings a step back to its size, 1 / 2^(bits - 1). Matched, the makeup is the usual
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

### 2. Low and high cuts, and a drive that follows the level

Three parameters at the end of the list:

| Parameter | Unit | Range | Default |
|---|---|---|---|
| `low-cut` | Hz | 0 (none) to 1000 | 0 |
| `high-cut` | Hz | 1000 to 20000 (none) | 20000 |
| `dynamics` | % | -100 to 100 | 0 |

- **The cuts are on the shaped sound only**, the dry left as it came: the low
  cut is a 12 dB/octave high-pass on what goes into the curve, so that the
  lows do not drive it (no mud, no flubbing), the high cut a 12 dB/octave
  low-pass on what comes out of it, so that the fizz it adds stays out. Both
  are the Butterworth state-variable filters the other effects use
  (`effect_parts.hpp`'s `Cut`), at the high rate, inside the oversampled
  stage where dry and wet are mixed. All wet, they cut the whole sound;
  half wet, the dry half keeps what they took.
- **They glide in and out.** Turned on, the low cut starts at 0 Hz, where it
  passes everything, and the high cut at the highest it may sit (0.45 of the
  high rate), its state started on the first sample it hears, and each glides
  to its frequency over the grid's 256 frames; turned off, each glides back
  there before it stops. A frequency that moves glides over the grid's
  256 frames. Their ringing is added to the tail while they are on, at the
  last frequency each was set to.
- **`dynamics` is the drive following the level.** A peak follower on the
  louder side, rising in 3 ms and falling in 120 ms, measures what goes in at
  the high rate; at each 64-frame grid point the gain into the curve moves by
  `dynamics` % of a dB for each dB that level is above -12 dBFS (the level
  match's reference: a sine at -12 dBFS meets the drive set), at most 24 dB
  either way, and the gain moves in a straight line from one grid point's
  value to the next's. Positive, loud passages are driven harder and quiet
  ones cleaner, an expander of distortion; negative, the reverse, quiet notes
  and tails gaining grit as they die away. The crush follows in bits (its
  drive is bits, section 1): a dB of drive is 0.29 of a bit.
- **The level match follows it**: at each grid point the makeup for the drive
  reached is estimated again, from 16 points of the sine instead of 64, and
  divided by the same estimate for the drive set, so that the level stays
  where the match put it (`makeupAt()`: the fuzz's makeup held to 16 and the
  crush's to 4 steps, as in section 1). With the match off, nothing follows
  but the crush's step size.
- Turned off, the gain and the makeup glide back over the next grid piece;
  turned on, and after silence, the follower starts at the reference, where
  the drive is the one set, and the level pulls it from there. Both depend on the frames since a
  reset and the grid, never on how the frames are split. (Amended 2026-12-25:
  while a style or a drive crosses into another (ADR-0344, section 2), each of
  the two is pushed and made up for by its own dynamics, the new one's from
  the start where the level then takes them. A crush's go the other way: one
  push for both would burst many times over both ends.)
- With no cut and no dynamics, the core runs its loop as before them (a
  template parameter): the drive pedals, the colours (ADR-0412) and a plain
  saturation take not one instruction more.

### 3. Up to three bands

Eleven parameters at the end of the list:

| Parameter | Unit | Range | Default |
|---|---|---|---|
| `bands` | choice | one, two, three | one |
| `low-split` | Hz | 40 to 1000 | 250 |
| `high-split` | Hz | 1000 to 12000 | 3000 |
| `low-drive` | dB | 0 to 48 | 12 |
| `low-style` | choice | the styles | tube |
| `high-drive` | dB | 0 to 48 | 12 |
| `high-style` | choice | the styles | tube |
| `solo` | choice | none, low, mid, high | none |
| `low-mute`, `mid-mute`, `high-mute` | switch | | off |

- **The middle band is the saturation's own.** `drive` and `style` are the
  whole sound's with one band and the middle band's with more, so a song
  that never splits reads as before and the drive macro (ADR-0417) still
  moves the main band. With two bands the middle band is everything above
  the low split, and the `high-*` values are not heard.
- **The splits are the multiband dynamics' crossovers** (ADR-0389): two
  Linkwitz-Riley crossovers of the fourth order, the lows put through the
  high split's allpass, so that the bands add up flat (within 0.15 dB up to
  5 kHz, 0.6 dB at 15 kHz once each has been through its core). The
  frequencies glide a frame at a time, as the multiband's do. Named
  `low-split` and `high-split`, not the multiband's `low-crossover`, so that
  the saturation's listing keeps its column (the longest name, `oversampling`,
  is 12 characters). The saturation's view (ADR-0413) drags them.
- **Each band runs through a core of its own**, set as the whole saturation
  would be at that band's drive and style: its clean band, tone, mix, output,
  match, cuts and dynamics are the saturation's, its dynamics following its
  own band's level. The three cores run at the same factor and are as late as
  one, so the bands meet in phase and the latency reported does not change.
  The low and high bands' cores are made with the effect, on the control
  thread, since its bands may change while it plays (an interface moves its
  values without making it again); a drive pedal, which has no bands, does
  not make them.
- **Solo and mute** are listening aids, in the song as the compressor's
  `listen` is (ADR-0412): each band's share heard glides over the grid's 256
  frames to 1 or 0. A solo wins over the mutes; a solo of a band it has not
  (the highs, with two) is no solo. Muting or soloing changes the sound even
  all dry, so `changesSound()` says so (`core::saturationSilences()`), and
  the dry path, bit for bit, is taken only with every band heard.
- **`bands` changes at once**, as `style` does: a band that starts to be
  heard starts from a reset core and reset splits, the middle core going on
  from where it was with the band it now hears.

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
