# 0341. The equaliser: matched filters and bands

- Status: Accepted
- Date: 2026-12-08

## Context

The second pull request of the mixing effects (ADR-0340, section 7) is the
equaliser, headless: its filters and bands, in the chain ADR-0340 built, heard
by playback and the offline render and driven from `ghostnote-cli`. The
roadmap asks for bells, low and high shelves, low and high cuts of 12 to 48
dB per octave and notches, up to 24 bands, an output gain; filters matched to
the analog response so that they do not cramp near the Nyquist frequency
(Vicanek), on state-variable filters retuned without zipper noise; minimum
phase and no latency; coefficients worked out when a value changes, not every
frame; bands at 0 dB skipped (`docs/effects-study.md`, 3).

At 44.1 and 48 kHz the bilinear transform behind the usual cookbook filters
narrows a bell near the top of the spectrum and steepens a cut: measured as
below, a cookbook bell centred at 10 kHz misses its analog prototype by up to
11 dB at 44.1 kHz.

## Decision

### 1. One more kind, one row of parameters

`EffectKind::Equalizer` ("eq") lists 145 parameters (ADR-0340, section 2):
`output` (dB, -24 to +24), then 24 bands of six, each named
`band<n>-<name>` with n from 0, as every list of `ghostnote-cli` counts:

| Parameter | Unit | Range | Default |
|---|---|---|---|
| `band<n>-shape` | choice | none, bell, low-shelf, high-shelf, low-cut, high-cut, notch | none |
| `band<n>-frequency` | Hz | 10 to 22000 | 1000 |
| `band<n>-gain` | dB | -30 to +30 (a bell's and a shelf's) | 0 |
| `band<n>-q` | Q | 0.1 to 40 (a bell's, a notch's and a cut's resonance) | 0.707 |
| `band<n>-slope` | choice | 12, 24, 36, 48 dB/oct (a cut's) | 12 |
| `band<n>-bypass` | switch | on, off | off |

- A band of shape `none` is a free place. Bands keep their numbers: removing
  one frees its place, which the next band added takes; nothing moves.
- Two units come with it, the frequency (`Hz`) and the quality (`Q`), and a
  third kind of value, a **choice**, held as the place of one of its names
  (`EffectParameter::choices`) and written by name: in `song.json`
  (`"band0-shape": "bell"`), in the steps (`effect-set 0 0 band0-shape
  bell`) and in the listings. A name this Ghostnote does not know is left at
  its default with a warning, as an unknown parameter is (ADR-0139), so a
  later shape can be added at the end of the list.
- `repeatedParameters()` says a kind repeats a group (the eq's 24 bands), so
  `ghostnote-cli effects` lists a band once (`band<n>-gain`) and a song's
  listing gives only the bands in use, under `"bands"`.
- An eq at its defaults holds a vector of 145 doubles, 1,160 bytes; the
  native format writes only the values off their defaults.

### 2. The filters

Each band is one second-order section, or two to four for a cut of 24 to 48
dB/oct. Their coefficients are worked out in double precision, as the papers
ask, from closed forms that match the magnitude of the analog prototype
rather than map its frequency axis:

- **Bell, cut and notch**: the poles by impulse invariance and the zeros by
  matching the magnitude at chosen frequencies (M. Vicanek, *Matched Second
  Order Digital Filters*, 2016): the bell matched at DC and at its centre,
  where it is flat (section 4.4); the low-pass at DC and at its cutoff
  (4.1); the high-pass with a double zero at DC, matched at its cutoff (4.2).
  A bell that cuts is designed as the boost by the inverse gain and turned
  over: the boost's poles are resonant where the cut's would be overdamped,
  and the result keeps twice as close to the prototype in the top octave;
  the boost's zeros lie inside the unit circle, so the cut is stable and
  minimum phase. The notch puts its zeros on its frequency exactly, unity at
  DC.
- **Shelves**: Vicanek's matched two-pole Butterworth shelves (*Matched
  Two-Pole Digital Shelving Filters*, 2024): unity at DC, the gain far above
  (the low shelf the other way round), maximally flat at DC and matched at
  the Nyquist frequency and two more points; they work even with their
  frequency above the Nyquist frequency. Their slope is Butterworth's: a
  shelf's Q is not used yet (a resonant shelf needs a design of its own).
- **Cuts** are Butterworth cascades of order 2, 4, 6 or 8, each section at
  the band's frequency with Butterworth's quality; the band's Q scales the
  last, sharpest section by Q / 0.707, so Q 0.707 is Butterworth and a
  higher Q a resonance at the cutoff.
- A section's frequency stays below 0.495 of the sample rate, where impulse
  invariance would fold; the shelves need no such limit.

Each section runs as a trapezoidal state-variable filter (A. Simper,
*SvfLinearTrapOptimised2*): any second-order response is the input, the band
and the low output mixed, so the matched biquad becomes the filter's tuning
`g` and damping `k` (from its poles: g² = (1 + a1 + a2) / (1 - a1 + a2)) and
three mix coefficients (from its zeros). Its state stays meaningful while it
is retuned, where a direct-form biquad's does not. Its sums are gathered on
the input and the two states (three products for the output, five for the
state), which leaves the chain from one frame's state to the next three
operations long instead of five: the filter runs as fast as that chain, and
the regrouping takes 40 % off its cost (`docs/performance.md`). State and
coefficients are doubles; the frames stay floats. There is no latency and no look-ahead: the
filters are minimum phase.

### 3. Retuned without zipper noise

- At the start of a block that takes new values (ADR-0340, section 3) only
  the bands whose values moved are designed again: one band dragged on the
  curve costs one design, not 24.
- A section's five coefficients then glide in a straight line to their new
  values over 256 frames (about 5 ms, the grid mix changes move on,
  ADR-0191), a step each frame; the output gain glides the same way. A
  section that comes in from nothing starts from a reset state, tuned where
  it goes, only its mix gliding in; one that goes out keeps its tuning while
  its mix glides to passing the sound through.
- Offline renders take their values once and never glide, so ADR-0340's
  promise holds: the render plays what playback plays.

### 4. Nothing computed that changes nothing

- A band of no shape, bypassed, or a bell or shelf at 0 dB has no section;
  an eq with no band that changes the sound and its output at 0 dB is
  skipped whole (`changesSound()`, ADR-0340, section 4), not one bit
  touched.
- **Its tail**: each section rings until 100 dB below the loudest it can
  sound (its gain or its resonance), from the radius of its slowest pole; the
  sections run one after another, so their tails add up. A bell of Q 4 at
  100 Hz boosted 12 dB sleeps about a third of a second after its input;
  the extremes ring far longer (a bell of Q 40 at 10 Hz boosted 30 dB, close
  to two minutes), as the analog filter would.
- **Denormals**: the state is flushed below 1e-20 on a grid of 64 frames
  counted from the section's reset, not at the end of each block: a flush at
  each block's end made the render, in blocks of its own, differ from
  playback in the last bit, which `audio.export matches playback` caught.

### 5. `ghostnote-cli`

- `effect-add <chain> eq`, then `eq-band-add <chain> <n> <shape>
  <frequency> [gain <dB>] [q <q>] [slope <12|24|36|48>]` (the first free
  place, "Add band"), `eq-band-set <chain> <n> <band> <parameter> <value>
  [...]` (any of a band's values in pairs, "Change band") and
  `eq-band-remove <chain> <n> <band>` ("Remove band"), each one undo step;
  `effect-set` sets any single value, a choice by its name.
- `ghostnote-cli effects` lists the eq's parameters, the band's once;
  `ghostnote-cli effects SONG` lists the bands in use; `render-audio` hears
  them.

## Consequences

- **Accuracy**, measured by the tests from the impulse response the chain
  renders, against the analog prototype from 20 Hz to 20 kHz wherever the
  prototype stands above -24 dB (bells from -24 to +18 dB and Q 0.5 to 8,
  shelves from -24 to +18 dB, cuts of every slope at Q 0.707 and 2, notches
  of Q 0.5 to 8), the largest difference by the band's frequency:

  | Band at | bells 44.1 / 48 kHz | shelves | cuts | notches |
  |---|---|---|---|---|
  | 200 Hz to 1 kHz | 0.17 / 0.12 dB | 0.00 / 0.00 dB | 0.01 / 0.00 dB | 0.01 / 0.01 dB |
  | 5 kHz | 0.80 / 0.55 dB | 0.07 / 0.06 dB | 0.95 / 0.58 dB | 0.33 / 0.22 dB |
  | 10 kHz | 0.73 / 0.46 dB | 0.38 / 0.24 dB | 1.61 / 0.96 dB | 1.34 / 0.90 dB |
  | 16 kHz | 0.72 / 0.47 dB | 0.38 / 0.26 dB | 1.23 / 0.78 dB | 3.72 / 2.43 dB |
  | 20 kHz | 2.30 / 1.48 dB | 0.31 / 0.28 dB | 3.07 / 2.22 dB | 5.05 / 3.61 dB |

  The worst are the widest bands at the most extreme settings (a bell of Q
  0.5 cut by 24 dB, a notch of Q 0.5), whose prototype goes on above the
  Nyquist frequency, where no second-order section can follow it. The same
  set of bells through the cookbook's bilinear transform misses by 6.6 dB
  at 5 kHz, 11.1 at 10 kHz and 14.1 at 20 kHz (44.1 kHz). The tests hold
  each figure with a margin (`tests/audio/test_equalizer.cpp`).
- **Zipper noise**, measured on a sine at 1 kHz: a step leaves in the sound
  what the two frames before do not predict (for any steady sine, y[n] = 2
  cos(w) y[n-1] - y[n-2] exactly). A band that jumps (a gain from 0 to 18 dB,
  a frequency from 200 Hz to 5 kHz, a bell turned into a cut of 48 dB/oct and
  the cut into a shelf, a band bypassed or taken away) leaves less than 2 % of
  the sine's level so, and the same jumps spliced without a glide more than
  five times that; with the glide shortened to one frame the test fails, the
  steps leaving 20 to 47 %. Bands swept while the sine plays (a bell across
  two decades, a gain from -24 to +24 dB, a resonant cut down through the
  sine) leave under 0.1 %.
- **Costs** are in `docs/performance.md` ("Mixing effects", the equaliser).
- The `effects` listing and the steps grew: `edit --help` by 53 bytes, its
  effects section by 360 (`tests/cli/reply_bytes.json`).
- Parameters during the song (ADR-0340, section 5) come next, built on this
  effect's 145 parameters; a band's coefficients then move on the grid of
  256 frames the glides already use.
- Left for later: a resonant shelf (its Q), proportional Q, a band on the
  left, right, mid or side, dynamic bands, the spectrum, and the interface
  (the curve, its nodes), with the chain's interface (ADR-0340, section 7).
