# 0343. The compressor

- Status: Accepted
- Date: 2026-12-08

## Context

The fourth pull request of the mixing effects (ADR-0340, section 7) is the
compressor, headless: in the chain ADR-0340 built, heard by playback and the
offline render, driven from `ghostnote-cli`. The roadmap asks for a
threshold, a ratio up to infinity, attack, release, knee, range, a mix and a
makeup with an auto gain; feedforward, the gain worked out in decibels from a
smooth detector (D. Giannoulis, M. Massberg and J. D. Reiss, *Digital Dynamic
Range Compressor Design: A Tutorial and Analysis*, JAES 60(6), 2012); a
release that follows the music, a side-chain high-pass, stereo link; three or
four characters of Ghostnote's own, each changing its curve, none sounding
like another; hold, a short lookahead and 2x oversampling, off until asked
(`docs/effects-study.md`, 3). A character drawn from the saturation's core
waits for that core (ADR-0340, section 7, pull request 5). The meters and the
curve belong to the chain's interface, which this pull request does not
touch; they need the gain reduction from the audio thread.

## Decision

### 1. One more kind and its parameters

`EffectKind::Compressor` ("compressor") lists 16 parameters, in this order
(ADR-0340, section 2: a parameter's place is its identifier):

| Parameter | Unit | Range | Default |
|---|---|---|---|
| `threshold` | dB | -60 to 0 | -18 |
| `ratio` | ratio | 1 to infinity (`inf`) | 4 |
| `attack` | ms | 0 to 300 | 10 |
| `release` | ms | 5 to 5000 | 150 |
| `knee` | dB | 0 to 24 | 6 |
| `range` | dB | 0 to 60: the most it takes off | 60 |
| `mix` | % | 0 (dry) to 100 | 100 |
| `makeup` | dB | -24 to 24 | 0 |
| `auto-makeup` | switch | adds an estimate of the level it takes off | off |
| `link` | % | 0 (each side its own) to 100 | 100 |
| `sidechain-hp` | Hz | 0 (none) to 1000 | 0 |
| `auto-release` | % | how much the release follows the music | 0 |
| `character` | choice | clean, glue, punch, opto | clean |
| `hold` | ms | 0 to 500 | 0 |
| `lookahead` | ms | 0 to 10 | 0 |
| `oversample` | switch | 2x | off |

- Two units come with it, milliseconds (`ms`) and the **ratio**, whose top is
  infinity: a ratio of infinity is a limiter's. JSON has no number for it, so
  `song.json` writes it as the word `"inf"` (`"ratio": "inf"`), read back only
  for a parameter whose top is infinity; `ghostnote-cli` takes and writes
  `inf` in the steps, the listings and `--json`. A model that only ever adds
  parameters at the end keeps every older file readable.
- `changesSound()`: a compressor changes nothing when dry (mix 0), or when it
  takes nothing off (a ratio of 1 or a range of 0) and has no makeup.

### 2. The gain computer and the detector

Feedforward: the detector hears the compressor's input, not its output.
Each sample:

1. the side chain, through a second-order Butterworth high-pass when
   `sidechain-hp` is above 0 (a trapezoidal state-variable filter, in
   double), so that the lows do not drive it;
2. its level: the magnitude, or (glue) the power averaged over 10 ms;
3. the **static curve** in dB (Giannoulis et al., the soft knee): x below T - W/2
   is left as it is, above T + W/2 it comes out at T + (x - T)/R, and
   between, through the knee, at x + (1/R - 1)(x - T + W/2)² / 2W, a
   parabola joining the two lines with their slopes; what it takes off is at
   most the range. Below T - W/2 nothing is worked out: one comparison with
   a level kept in linear terms, no logarithm;
4. the reduction smoothed in dB by the **smooth branching peak
   detector**: a one-pole of the attack's time constant while it rises, of the
   release's while it falls, each α = e^(-1/(τ fs)), so that attack and
   release are time constants, 63 % of the way; hold keeps it where it is
   that long before it releases;
5. the gain, 10^((makeup - reduction)/20), and the output, the dry sound
   times (1 - mix) plus the gain times mix: a parallel mix.

- **Stereo link**: each side's reduction becomes link × the louder side's
  plus (1 - link) × its own. Fully linked, one detector hears the louder side
  (the curve rises with the level, so the louder level gives the larger
  reduction) and both sides get its gain: one logarithm and one exponential
  a frame.
- **A release that follows the music** (`auto-release`): a second, slow
  stage of the detector charges in four release times and lets go in five,
  and the reduction is the larger of the fast stage and the slow one times
  the amount. A short hit never charges the slow stage, so it lets go as fast
  as the release set; a long passage held down charges it and lets go
  slowly: after 50 ms of compression a release of 50 ms falls to 1/e in
  50 ms, after 2 s in 250 ms.
- **The makeup's estimate** (`auto-makeup`): half what the curve takes off a
  level of 0 dBFS, its character's knee and the range included, added to the
  makeup set. It is an estimate: what the music loses depends on how often
  and how far it goes over, which a curve cannot know.

### 3. Four characters

Each changes the curve and the timing, none in the way another does
(`kCharacters` in `src/audio/src/compressor.cpp`):

| Character | Hears | Knee | Attack | Release |
|---|---|---|---|---|
| clean | the peaks | as set | as set | as set |
| glue | the power over 10 ms | 6 dB wider | as set | following the music at least half way |
| punch | the peaks, decoupled (the release rounded by the attack) | half as wide | twice as slow, the hits through | twice as fast |
| opto | the peaks | 12 dB wider, so its ratio grows as it goes deeper | three times as slow | twice as long, in two stages, fully following |

The saturation's core (pull request 5) is to colour a character after its
gain: a `colour` field in the table, 0 for all four now, marks the place; no
shaper is built here.

### 4. Hold, lookahead and oversampling, with their latency

- **Hold** (0 to 500 ms) keeps the reduction after it stops rising.
- **Lookahead** (0 to 10 ms) delays the sound, not the side chain, by that
  many frames, so that the gain comes down before the hit arrives.
- **2x oversampling** runs the detector and the gain at twice the rate,
  through a linear-phase half-band filter of 63 taps (a Kaiser window, about
  80 dB down, passing to 0.42 of the rate), written as polyphase branches: up,
  32 products a frame and one sample copied; down, 32 products and one. The
  gain's fast moves (a fast attack on a high note) then put their sidebands
  between the two rates, where the filter takes them away, instead of
  folding them back into the band: a 15 kHz sine through a fast limiter at
  44.1 kHz folds a sound at 900 Hz 49 dB under it, oversampled 115 dB under.
  Its delay is 31 frames, up and down. The saturation's core will bring its
  own oversampling (polyphase allpasses, pull request 5); this one is the
  compressor's, small and private, until that one is measured.
- **Latency** is reported, not made up for: `EffectChain::latency()` sums
  the frames of the effects that run (the lookahead's frames, 31 more
  oversampled); a compressor that changes nothing is skipped and has none.
  Delay compensation across tracks comes with the effects that need it most
  (the limiter, ADR-0340, section 7, item 9).

### 5. On the audio thread

- Coefficients are worked out when a value changes, at the start of the
  block that takes it (ADR-0340, section 3), never per sample; the mix and
  the makeup glide over 256 frames (the makeup in dB), and a threshold, ratio
  or knee that moves goes through the detector's own smoothing. Turning the
  oversampling on or off clears its state.
- **During the song** (ADR-0342) its values change like any effect's, taken
  on the grid of 256 frames: a threshold, attack, release, knee, range, mix,
  makeup, link, side-chain high-pass, auto-release, hold or lookahead
  gradually or at once; the character and the switches at once, and the
  ratio at once too, since it may be infinity, which nothing glides to or
  from (`EffectParameter::glides()` is false for a ratio).
- **The gain reduction for the meters**: each block stores the most it took
  off in that block, in dB, in an `std::atomic<float>` with a relaxed store,
  which any thread reads through `EffectChain::gainReduction(effect)`: no
  allocation, no lock, no wait. It reads 0 when the compressor changes
  nothing or was reset.
- Nothing is allocated, locked or waited for while it runs: its delay lines
  are made with it for the longest lookahead at twice the rate (7.7 KB at
  48 kHz), the oversampling's histories and its working buffers are arrays
  inside it.
- **Its own logarithm and exponential.** A level's log2 is its exponent
  plus the series of atanh on its mantissa brought between 0.71 and 1.41
  (five terms, within 1e-9); a gain's 2^y a power of two times the Taylor
  series of 2^f for |f| of at most 1/2 (eight terms, within 1e-8 of it): a
  level and a gain within 1e-7 dB, at a quarter of the cost of
  `std::log2` and `std::exp2` with MSVC, and the same on every system. Its
  state stays in locals while a block runs (MSVC would read it again after
  each store to the frames, as the equaliser found, ADR-0341); together they
  took a compressor from 2.9 to 1.4 ms per second of stereo frames.
- **Asleep on silence**: from a reset state, silence in is silence out. Its
  tail (ADR-0340, section 4) is its latency, its hold and the time its slowest
  stage takes to fall from its range to 0.01 dB (ln(range / 0.01) time
  constants), so the chain keeps it running while a reduction still lets go:
  under a second for the defaults, 8.7 s for an opto with a 100 ms release
  following the music. The detector's reductions below 1e-9 dB are 0, which
  is also when it takes its quick way (no logarithm, no exponential); the
  filters' state is flushed below 1e-20 on a grid of 64 samples counted from
  its reset, so that playback and the render flush at the same frames.

### 6. `ghostnote-cli`

`effect-add <chain> compressor`, then `effect-set` for any value, a ratio as
`inf`, the character by name; each one undo step. `ghostnote-cli effects`
lists the parameters, `effects SONG` a song's compressors, `render-audio`
hears them (a limiter at -40 dB keeps a note's peak of 0.2 at 0.01).

## Consequences

- **Accuracy**, measured by the tests (`tests/audio/test_compressor.cpp`)
  through the chain, at 44.1 and 48 kHz:
  - the static curve at every level from -50 to 0 dB and through the knee
    every tenth of a dB, knees of 0, 6 and 12 dB, ratios of 1.5, 4, 10 and
    infinity: within 1e-6 dB of the analytic curve (the test holds 1e-5);
  - attack and release from step responses, 0.5 to 30 ms and 20 to 800 ms:
    the time constant within one frame;
  - a ratio of infinity with no attack: noise peaking at 0 dBFS comes out
    no higher than the threshold (1e-5 relative);
  - mix 0, a ratio of 1 or a range of 0: the frames bit for bit as they came;
  - link: fully linked the quiet side gets the loud side's 15 dB, half linked
    7.5 dB, apart none;
  - the side-chain high-pass at 300 Hz: a 40 Hz sine taken down by 17.9 dB
    without it is left alone, a 3 kHz sine is taken down the same within
    0.1 dB;
  - the characters at the threshold (6 dB knee, ratio 4) take off 0.56,
    1.13, 0.28 and 1.69 dB; their step responses reach 1/e in 240, 408, 480
    and 720 frames and let go in 4800, 5989, 2932 and 11219 (a 5 ms attack
    and 100 ms release at 48 kHz); on hits of noise, what tells any two apart
    is 9.5 to 17.6 dB under what they play;
  - oversampling's delay is 31 frames and leaves a sine below the threshold
    within 2.4e-6 of itself; lookahead's delay is its frames exactly;
  - its output is the same whatever the blocks (1, 37, 512 frames or all at
    once), every character with every option on, sleeping and waking.
- **Costs** (`docs/performance.md`, "Mixing effects", the compressor): 1.3
  ms per second of stereo frames while it compresses (0.13 % of a core), 0.3
  ms below its knee, 5.2 ms oversampled; a compressor on each of the large
  song's 20 tracks, its buses and its master add 24 ms a second of playing
  (2.4 % of a core).
- A compressor holds a 16-value effect (128 bytes) in the model; its
  processor in the player, with its delay lines, about 10 KB at 48 kHz.
- The `effects` listing grew by the compressor's 16 lines
  (`tests/cli/reply_bytes.json`).
- Left for later: the character from the saturation's core and its drive
  linked to the threshold (pull request 5 and after), the side chain heard on
  demand, an external side chain, delay compensation, and the interface (the
  curve with the live level, the meters scrolling under the controls), with
  the chain's interface (ADR-0340, section 7).
