# 0386. The utility's swap, the lows in mono, and the meters

- Status: Accepted
- Date: 2026-12-09

## Context

The eleventh pull request of the mixing effects (ADR-0340, section 7): the
utility's swap of the sides, the lows kept mono below a frequency, and the
meters (loudness, stereo correlation, the spectrum) from a ring the audio
thread fills, read only while shown.

What exists: the utility (gain, phase, mono, width, ADR-0340) is a stereo
matrix that glides over the grid (ADR-0342). Every export measures the
integrated loudness (`LoudnessMeter`, ITU-R BS.1770-4 gated as EBU R 128) and
the true peak (`TruePeakMeter`) on its writer (ADR-0252, ADR-0348). The
compressor, the limiter and the transient shaper keep their gain reduction in
an atomic (`EffectChain::gainReduction()`), which nothing reads while
playing. `SampleRing` (ADR-0029) is a single-producer, single-consumer ring of
floats that drops what does not fit. The meters' faces belong to the lower
panel, whose interface is other work: this pull request gives them a C++
interface the app polls and a command that reads them headless.

## Decision

### 1. The utility's swap and lows

Two parameters go at the end of `UtilityParameter` (ADR-0340, section 2):

| Parameter | Unit | Range | Default |
|---|---|---|---|
| `swap` | switch | on, off | off |
| `mono-below` | Hz | 0 (off) to 500 | 0 |

- **Swap** exchanges left and right. It is one more term of the utility's
  matrix (`ll`, `lr`, `rl`, `rr`, and the gain), which glides over
  `kGlideFrames` like the rest, so switching it during the song crosses
  over in 256 frames instead of jumping. A mono sound is not swapped: it has
  no sides. The matrix is skipped when it stands at unity.
- **Mono below** keeps everything under the frequency in mono, so that a
  bass and a kick sit in the middle whatever the width or the reverb did to
  them. The sound is split into mid and side; the side goes through a
  Linkwitz-Riley high-pass of the fourth order (two Butterworth high-passes
  of the second, state-variable filters), and the mid through a
  second-order allpass at the same frequency. The LR4 high-pass has the
  phase of that allpass, so above the crossover mid and side stay in step
  and the image is untouched, and mid plus side sums flat: L+R is the mid
  alone, only delayed by the allpass, flat within 0.01 dB from 20 Hz to 12
  kHz (the test's), and below the crossover the sides are equal
  (correlation 1). A linear-phase split would add latency; a plain
  high-pass on the side would bend the image above the frequency.
- **No click.** The filters' coefficients come from `g = tan(πf/rate)`,
  which glides on the grid frame by frame as any value does (ADR-0342), so
  a frequency moved during the song sweeps; turning it on or off fades an
  amount between the dry side and the filtered one over 256 frames, the
  filters running through the fade. The frequency is kept between 10 Hz and
  0.45 of the rate.
- **The tail** is the filters' ring-out, 16 time constants of the
  crossover (`ceil(16 / (2πf/√2) · rate)` frames), a function of the value
  alone (ADR-0287); the utility then sleeps as before.

### 2. Where the meters listen

A `MeterPoint` is one of:

- **The master**: the mix after the master's chain, before the clicks and
  the last guard (the soft limiter or the clip, ADR-0348), so that the
  metronome never counts in the song's loudness and the reading is what the
  master's effects make of it.
- **A bus**: what the reverb's or the delay's bus returns into the mix, after
  its chain.
- **A track**: after its chain, before its fader and pan, where a channel
  strip's meter sits; a mono sound reads on both sides (correlation 1).

A reading also carries the deepest gain reduction of each effect of the
point's chain since the last reading (up to `kMeteredEffects`, core's longest
chain). The audio thread raises an atomic of the tap to each block's
`EffectChain::gainReduction()` when it is deeper (a compare-and-swap that the
reader, which only ever puts 0 back, can make retry once), and the reader
takes it. A meter read every 50 ms thus sees a limiter's deepest moment, not
whatever block happened to come last, as the peaks do.

### 3. The ring and the audio thread

`Player::meter(point)` gives a `Meter`, or none when sixteen meters already
read the player (`detail::kMeterTaps`): a lower panel shows a few, and a
fixed table keeps the audio thread's walk bounded.

- **A tap for each meter.** Each of the sixteen taps has its own
  `SampleRing` of interleaved stereo frames, which the audio thread alone
  fills and the meter alone empties. A tap is made, its ring with it, the
  first time a meter takes it, on the caller's thread, and is kept for the
  player's life; a later meter reuses it. Nothing the audio thread may still
  be writing to is ever freed.
- **Sized when made.** A ring holds about 150 ms and at least two of the
  player's largest blocks, rounded up to a power of two: 8192 frames at 48
  kHz with blocks up to 2048, 64 KiB.
- **Paid for only while read.** A mask holds a bit for each tap a meter
  holds. The audio thread loads it once a block (acquire); with no meter
  that is all it does, and the points' calls test a register. With meters,
  it copies each read point's frames once (interleaving them) and, at the end
  of the block, gives silence to every read point it did not feed (a track
  that played nothing, a bus asleep, a paused player), so a meter always gets
  every frame, in order, and its time runs with the song's.
- **Real-time safe.** The audio thread never allocates, locks, logs, throws
  or waits: writing a ring is two atomic loads and a store, the rest are
  relaxed loads and stores of the tap's atomics. The real-time tests play
  metered points and a moving `mono-below` under the allocation and lock
  checks.
- **Changing hands.** A meter asks for its point through the tap's `want`,
  its point with a generation counted per tap; the audio thread answers in
  `serving` and says in `since` where in the ring (its `written()` count) the
  new meter's frames begin. The meter takes nothing until its `want` is
  served, then skips to `since` (`SampleRing::skipTo`): frames copied for the
  tap's last meter, even those being written when it changed hands, are
  never read by the next. Letting a meter go clears its bit, then its ring.

### 4. A reader that falls behind

When the ring is full the audio thread drops the newest frames and counts
them (`SampleRing::dropped()`, as ADR-0029 does), and never waits or
overwrites what the reader is reading. `Meter::read()` reads the count's
growth since its last call and passes it on in the reading: `dropped`, the
frames missed since the meter began, beside `frames`, those measured. The
analysis goes on with the frames after the gap as if they followed: a gap is
not taken for silence, which would pull the integrated loudness down, and the
two counts say how much of the time was measured. A reader that keeps up (a meter shown at 20 to 60 readings a
second) never misses; one read only every half second misses most of each
half second, and says so.

### 5. The readings

`MeterAnalysis`, on the reader's thread, works the readings out from the
frames, keeping one number per 100 ms and the last spectrum's frames, never
the audio:

- **Loudness**: momentary (400 ms), short-term (3 s) and integrated (gated),
  by the same `LoudnessMeter` the export uses, so the master's integrated
  loudness read while playing is the export's to within rounding (the test
  compares them to 1e-9). `momentary()` and `shortTerm()` were added to it:
  the mean of its last 4 and 30 steps of 100 ms.
- **Peaks**: the sample peak and the true peak since the last reading, and
  held since the meter began, by the export's `TruePeakMeter` (`takePeak()`
  added: the peak since the last call).
- **Correlation**: the sides' normalised cross-product over the last 400 ms
  (the same four steps as the momentary loudness), +1 the same, 0 unrelated,
  -1 opposed; 0 while either side is under -100 dBFS, where it says nothing.
- **The spectrum** of the sides' mean, on request (`spectrum()`), in 31
  third-octave bands centred from 20 Hz to 20 kHz (centre 1000 · 2^((b-17)/3)):
  a Hann window over the last 8192 frames at 48 kHz (a power of two near a
  sixth of a second at any rate), a real FFT made of a half-size complex
  one, each bin's power shared between the bands its width overlaps, scaled
  so that a full-scale sine reads 0 dB. A third-octave view is what a mix
  is judged by; finer views can be had from the same frames later. Its
  tables are made at the first call, so a meter that never shows a spectrum
  never pays for them.

### 6. The command

`ghostnote-cli meters FILE [--at master|reverb|delay|<track>]... [--from S]
[--length S] [--every S] [--block N] [--timeline] [--spectrum] [--json]`
plays the song headless in blocks as a device would, reads each point every
`--every` seconds (0.05 by default), and reports each point's integrated
loudness, its loudest momentary and short-term readings, its held peaks, its
correlation, the frames measured and missed, the deepest reduction of each
effect of its chain, and with `--spectrum` its last spectrum; `--timeline`
adds every reading. A late `--every` shows the falling behind of section 4
in `missed`.

## Consequences

- A player that no meter reads pays one atomic load a block, 94 a second
  (`docs/performance.md`, "The utility's lows and the meters").
- Four metered points (the master, both buses, a track) read every 100 ms
  cost the audio thread 0.3 ms a second of copying and the reader 0.7 ms a
  second of analysis each; a spectrum costs 72 µs; the lows in mono cost
  0.35 ms a second. Memory: 64 KiB a tap at 48 kHz, made at
  its first meter and kept; the analysis keeps 32 KiB of frames for the
  spectrum, and its loudness history grows by 8 bytes per 100 ms (about 280
  KiB an hour); the spectrum's tables and work take about 370 KiB more once
  asked for.
- The interface (the meters in the lower panel, the chain's cards) reads
  `Player::meter()`, one meter per shown point, and lets it go when hidden.
- The buses' and the master's taps sit in the mix's end (`Buses::end()`,
  ADR-0387), which the player hands its block of taps: each bus's after its
  chain, the master's right after the master's chain, before what goes past
  it (the clicks) and the guard. The offline render hands it none.
- Left for later: a meter on an effect's input or output inside a chain,
  phase scopes and finer spectra, and a meter of the offline render.
