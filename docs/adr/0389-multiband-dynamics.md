# 0389. Multiband dynamics

- Status: Accepted
- Date: 2026-12-09

## Context

The twelfth and last pull request of the mixing effects (ADR-0340, section 7)
is multiband dynamics: the roadmap asks for up to three bands whose crossovers
sum flat (Linkwitz-Riley with allpass compensation) and one depth control for
the common case. The study (`docs/effects-study.md`, 7) notes that
Linkwitz-Riley splits need that allpass beyond two bands, or neighbouring
bands make peaks and notches; that OTT's single depth control is loved and its
flattening hated; and that in a guitar band's mix it is a last resort.

Two pieces exist already and must not be written twice: the phase-coherent
crossover that keeps the utility's lows mono (ADR-0386), and the compressor's
gain computer and detector (ADR-0343). The bands must add up flat when nothing
is compressed; the meters must give each band's gain reduction (ADR-0386); the
values change during the song (ADR-0342); the tail depends on the values
alone, so that the render gives what playback gives (ADR-0287); and the audio
thread never allocates, locks or waits.

## Decision

### 1. The effect

`EffectKind::Multiband` ("multiband") lists sixteen parameters (ADR-0340,
section 2); `MultibandParameter` places them, and `threshold(b)`, `ratio(b)`
and `gain(b)` give band b's (0 low, 1 mid, 2 high):

| Parameter | Unit | Range | Default |
|---|---|---|---|
| `bands` | choice | two, three | three |
| `low-crossover` | Hz | 40 to 1000 | 150 |
| `high-crossover` | Hz | 1000 to 12000 | 2500 |
| `depth` | % | 0 to 100 | 50 |
| `attack` | ms | 0 to 300 | 10 |
| `release` | ms | 5 to 5000 | 150 |
| `low-threshold`, `mid-threshold`, `high-threshold` | dB | -60 to 0 | -24 |
| `low-ratio`, `mid-ratio`, `high-ratio` | ratio | 1 to inf | 3 |
| `low-gain`, `mid-gain`, `high-gain` | dB | -24 to 24 | 0 |
| `mix` | % | 0 to 100 | 100 |

The two crossovers' ranges meet at 1 kHz, so the low one is never above the
high one. Everything glides during the song but the number of bands (a
choice) and the ratios (as the compressor's). No unit is new, so the format,
the listing, the steps and the lanes needed no code; a ratio of infinity is
written "inf" as the compressor's. `multibandBands(values)` gives the bands
heard, two or three. `changesSound()` is true when some of it is mixed in and a
heard band either compresses (depth above 0 and a ratio above 1) or has a
gain.

### 2. The split

The crossover of the utility's lows moved to `src/audio/src/effect_parts.hpp`
as `CrossoverState`: one state-variable filter of the Butterworth's Q gives
the low-pass and high-pass halves, and a second section on each squares them
into Linkwitz-Riley of the fourth order (24 dB/oct), whose two halves add up
to an allpass at the crossover. `CutState::allpass()` is that allpass alone,
from the same filter. `Cut::at(g)` is a cut's coefficients from its
`tan(pi f / rate)`, so a crossover that glides works them out each frame from
a gliding tan; the utility's lows use the same parts, and its own copy of the
filter went.

A side splits in three: the low crossover first, then the high crossover on
what is above it. The lows go through the high crossover's allpass, so the
three bands add up to the allpass at the high crossover times the allpass at
the low one: flat in level at every frequency, only the phase turned (tested
from 20 Hz to 19 kHz to 0.01 dB, with three bands and with two). The split
always runs in three; two bands are the high band joined to the middle one
(section 4), so that switching does not click.

The crossovers keep between 10 Hz and 45 % of the rate whatever the rate, and
glide over 256 frames when moved by hand, by a lane or a change.

### 3. Each band's dynamics

The compressor's curve and detector moved to `src/audio/src/dynamics.hpp`
(`Curve`, `Detector`, `Timing`, `Moving`, `pole()`) so both effects run the
same code. Each band has its own curve, a soft knee of 6 dB and a range of 60
dB as the compressor's, and its own detector, with the effect's attack and
release (no hold, no auto-release, no slow follower: the compressor's clean
character). A band hears the louder side's peak of its own signal, so the
sides get the same gain and the image does not move; a mono chain hears its
one side. A band whose level is under its knee's lower edge only lets go of
what it took, without working out the curve.

**Depth** scales what every band's curve asks for: at 100 % each band takes
off what its threshold and ratio say, at 50 % half of it in dB, at 0 %
nothing. It is the one control for the common case: set the bands once, turn
the depth.

Each band's **gain** comes after its reduction, and `mix` blends with the dry
band as the compressor's does: a band's share is `(1 - mix) + mix *
2^((gain - taken) / 6.02)`. At mix 0 the bands add up to the dry sound
through the two allpasses; nothing makes up for the phase they turn (they are
what makes the sum flat), which is why there is no mix knob of the dry signal
outside the split.

### 4. Two bands

With two bands the high band is not heard on its own: its level is the middle
band's plus its own (what a two-way split would put above the low crossover),
it hears through the middle band's detector, which it copies every frame, and
takes the middle band's curve and gain. The sum of the middle and high bands
is the high-pass of the low crossover through the high allpass, so a two-band
split is flat too, and turning to three bands or back during the song carries
the detector over: no click, no restart (tested: a lane switching it mid-song
leaves no step larger than the input's own). The high band's settings are
kept, unheard, for when three bands come back.

### 5. Values, sleep and tail

Depth, mix and the gains glide over 256 frames; the crossovers glide by their
tan; attack, release, thresholds and ratios are taken at once, as the
compressor's (its detector carries the gain over). The tail, from the values
alone: the release letting go from the 60 dB range to 0.01 dB
(`release * ln(6000)`), plus the low crossover's ringing (16 time constants of
its poles, as the utility's lows count it). A chain whose multiband compresses
nothing and has no gain sleeps through it as through any effect that changes
nothing; a band's detector is reset when the chain wakes from silence.
(Amended 2026-12-25: the split turns the phase at its crossovers even with
nothing compressed, so one that starts or stops changing the sound while the
sound passes crosses between the frames as they came and its own over 256
frames; out of silence or after a jump it is heard, or not, at once.)

### 6. What the meters read

`EffectChain::bands(e)` is the bands an effect reports (1 for any other
effect, two or three for multiband dynamics) and `bandReduction(e, b)` what
band b took off in the last block; `gainReduction(e)` stays the deepest of
them. The meters (ADR-0386) carry each band's: a tap holds the deepest of each
band of each effect since the last reading (`kMeteredBands` = 3), the reader
taking it with an exchange to 0 as before, and `MeterReading` gives
`bandReduction[e][b]` and `bands[e]` next to `gainReduction[e]`.
`ghostnote-cli meters` prints "by band" after an effect with more than one and
adds `bandReduction` (one list an effect) to its JSON.

### 7. Where it lives

`src/audio/src/multiband.cpp` holds the processor: two sides' filters (two
crossovers and one allpass each), three detectors, a few gliding values; all
kept in locals while a block runs (ADR-0343), no buffer and nothing
allocated after it is made. A processor is a few hundred bytes.

## Consequences

- Milestone 8's headless effects are complete: every effect of ADR-0340's
  plan runs in the chain, during the song, in playback and render alike. What
  is left of the milestone is the app's interface for them and the roadmap's
  open sub-items.
- Timings and memory are in `docs/performance.md` ("Multiband dynamics").
- Three bands cost about four compressors, half a percent of a core for a
  second of stereo: mostly the three detectors, the rest the split's seven
  filter sections a side. A crossover that glides works out its coefficients
  each frame from a gliding tangent (a division, no `tan()`), barely more.
- Bands are split, not filtered dynamically (Pro-MB's way): the phase turns at
  the crossovers even with nothing compressed, the price of a flat sum without
  latency. A linear-phase split would add latency the chains cannot make up
  for yet.
- With the sides linked, a band compresses both sides alike; there is no
  mid/side or per-side mode, no lookahead and no side chain from another track.
- The app gets no interface in this pull request, like the effects before it;
  a lane for every parameter exists since ADR-0342.

## Alternatives considered

- **A second crossover and a second detector written for this effect.** Two
  copies drift; moving the utility's and the compressor's parts into shared
  headers cost nothing at run time (the same code, inlined) and is what the
  plan asked.
- **Two bands as a two-way split** (the high crossover skipped): switching
  between two and three bands would change the filters the sound goes through
  and click. Always splitting in three and joining two of them costs one
  crossover's work and is seamless.
- **Each band's own attack and release.** Twelve more parameters, for a last
  resort in a guitar band's mix (the study); one attack and release for all
  bands is what OTT and most quick multibands offer.
- **Dynamic filters (Pro-MB).** Bell filters whose gain follows each band's
  level: no phase turned when nothing is compressed, but every band's
  coefficients worked out per frame or per few frames, and bands that overlap.
  The Linkwitz-Riley split is cheaper, exactly flat, and reuses what exists.
