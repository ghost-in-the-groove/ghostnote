# 0348. The limiter, the true peak and the loudness on export

- Status: Accepted
- Date: 2026-12-09

## Context

The ninth pull request of the mixing effects (ADR-0340, section 7) is the
limiter on the master. The roadmap asked for a ceiling, a gain and a release;
a lookahead that cannot overshoot; the gain reduction and the loudness
(LUFS) shown; the true peak when exporting; and the soft clipper at the
output kept as the last guard. Like every effect, its parameters must change
during the song without a click (ADR-0342), its tail must depend on its
values alone, so that the offline render gives what playback gives
(ADR-0287), and the audio thread never allocates, locks or waits.

What exists: every export can be normalised to a peak or to an integrated
loudness (ITU-R BS.1770-4, gated as EBU R 128), measured as the file is
written, the loudness's gain stopping where the sample peak reaches -1 dBFS
(ADR-0252). The master's chain ends in a soft limiter, linear up to 0.75 and
bending to full scale above it (`detail::limit`, ADR-0252). The compressor
(ADR-0343) already has a lookahead, reported by `latencyFrames()`, which
nothing made up for: a master compressor with a lookahead put the whole
render late by it.

## Decision

### 1. The effect

`EffectKind::Limiter` ("limiter") lists five parameters (ADR-0340, section
2); `LimiterParameter` places them:

| Parameter | Unit | Range | Default |
|---|---|---|---|
| `gain` | dB | -12 to 24 | 0 |
| `ceiling` | dB | -24 to 0 | -1 |
| `release` | ms | 1 to 1000 | 100 |
| `auto-release` | switch | on, off | on |
| `true-peak` | switch | on, off | on |

- **Gain** drives the sound into the limiter, the usual way to make a mix
  louder; **ceiling** is the level nothing passes, in dBFS, or in dBTP with
  the true peak on. Both glide during the song (ADR-0342, the gain and the
  ceiling a frame at a time over the grid); the switches change at once.
- A limiter always changes the sound (`changesSound()`): whatever passes it
  comes out late by its lookahead, even untouched.
- It is meant for the end of the master's chain, but goes anywhere, as any
  effect does; only at the end does it take the soft limiter's place
  (section 4).

### 2. How it holds the ceiling

Every frame, the peak of the frame `kDetectorFrames` back (the larger side's
sample, or with the true peak the largest point between samples it is part
of, section 3) asks for the gain that brings it down to the ceiling, 1 when
it is under. The least gain asked for over the lookahead, W frames, is held
(a moving minimum, a monotonic queue: one push and at most one pop a frame).
It then lets go at the release: the release works on what is taken off, 1
minus the gain, which falls exponentially to nothing, since a gain rising
towards 1 in a float stops a step short of it (a readout stuck at 0.001 dB).
With auto release a second, slow stage charges four times slower than the
release while the limiting lasts and lets go five times slower; the deeper
of the two is taken off, so a hit comes back at the release and a long
stretch of limiting comes back gently, as the compressor's two stages do
(ADR-0343). The result is smoothed by two moving means of (W+1)/2 frames
each, whose lengths add up to W, and the sound is read from a line W-1
frames (plus the detector's) behind: by the time a peak comes out, every
frame of both means has seen its gain, so the gain applied to it is at most
the one it asked for. The ceiling is never passed, with no clip; the two
means give an attack shaped like a smooth step, with no corner.

- **The lookahead is 5 ms** (an odd number of frames, at least 3: 241 at 48
  kHz, 221 at 44.1 kHz, 481 at 96 kHz), not the roadmap's 1-2 ms: the gain
  comes down over the whole lookahead, and a fall of 1 ms in the middle of a
  bass's 25 ms cycle bends it audibly; 5 ms is where common mastering
  limiters sit, and its latency is made up for in renders (section 5).
- **The means are summed again from their values** each time they go round,
  in doubles, so rounding never builds up over a long song and each mean
  depends on the values it holds alone (a tail that depends only on values).
- A reduction under 1e-9 is none: the gain is then exactly 1, and an
  untouched sound comes out exactly as it went in, late by the latency.
- **The gain reduction** of each block, the deepest, is kept in an atomic for
  a meter (`gainReduction()`, in dB, as the compressor's).
- **Denormals**: the output of a tiny sound under a deep reduction is
  flushed to 0.

### 3. The true peak

The true peak is the peak of the signal between its samples, as a
digital-to-analogue converter or a lossy encoder rebuilds it: ITU-R
BS.1770-4, Annex 2, finds it four times oversampled. Ghostnote's
interpolator (`true_peak.hpp`) is its own: four phases, at 0, a quarter, a
half and three quarters of the way between two samples, each a sinc over six
samples on each side under a Kaiser window (beta 5), each phase summing to
1; the phase at 0 is the sample itself, so the true peak is never under the
sample peak. It is flat within 0.04 dB up to 0.35 of the rate (16.8 kHz at
48 kHz) and falls 0.6 dB at 0.4: the oversampling's own error dominates
(four points a sample under-read a sine by up to 0.17 dB at a quarter of the
rate), as with the standard's filter. The taps are one SIMD row a sample,
the four phases in four lanes: 12 multiply-adds of 4 floats a channel and a
frame.

- **In the limiter**, a point between two samples is made of the twelve
  samples around it, and a peak there is lowered only by lowering all
  twelve; so a frame is held under the largest point of the twelve
  stretches between samples it is part of, a running maximum of the last
  twelve stretches' largest points. The detector then sees a frame 11 frames
  late (six for the interpolator, five more for the stretches after it): the
  latency is W - 1 + 11, 251 frames at 48 kHz (5.2 ms), 231 at 44.1 kHz.
  With the true peak off the limiter looks at the frame's samples alone, but
  its latency stays the same, so that a switch during the song moves
  nothing.
- **In playback too.** The limiter is the same processor in playback and in
  the render, so that the render is what was heard; the true peak costs
  0.53 ms a second of stereo, nearly half of a limiter's 1.18 ms
  (`docs/performance.md`), 0.05 % of a core, where a limiter on the samples
  alone lets more than 0.9 dB through between them on a quarter-rate sine
  (the test's). A meter of the true peak while playing
  is left for the meters (ADR-0340, section 7, item 11).
- **On export**, `TruePeakMeter` runs the same taps over each file as it
  is written, on the writer thread, beside the loudness meter: every render
  now measures both, normalised or not, and reports them (section 6). Not
  bound to a frame at a time as the limiter is, it works out four frames of
  a phase at once, both channels side by side, about half the instructions.
  Its reading ends with silence, so that the points after the last sample
  are counted, and does not depend on how the frames are split.

### 4. The soft limiter and the limiter at the end

The soft limiter bends everything above 0.75 (-2.5 dBFS); after a limiter at
-1 dBFS it would bend every peak the limiter holds, adding the distortion
the limiter's lookahead avoids. So when the master's chain ends in a
limiter, its last effect that is not bypassed, the soft limiter gives way to
a plain clip at full scale (`EffectChain::limits()`, `detail::clip`): it
stays the last guard against anything over full scale, and never touches
what a limiter's ceiling (at most 0 dB) lets out. A limiter followed by
anything else, a utility's gain after it, keeps the soft limiter. Without a
limiter at the end nothing changes.

### 5. The latency made up for

- **The render** makes up for the master chain's latency, whatever gives it
  (the limiter, a master compressor's lookahead): the engine renders
  `latency` frames ahead of the file, those first frames dropped, so the
  file starts where the song does and is as long as before
  (`OfflineRenderer::latency()`), as the chain stands when the render
  starts: a master compressor whose lookahead changes during the song is
  made up for by its first one. A track's or a bus's own latency is left
  as it is: the tracks would have to be delayed against each other, which
  a later pull request may do (plugin delay compensation).
- **The clicks** of the metronome and the count-in, which come after the
  master's chain, go through a delay line of their own as long as the master
  chain's latency, whenever the master has a chain, in playback and in the
  render, so that they stay on the beat of the music they are heard with
  (and in the render, on the song's own frames). The line holds 100 ms
  (8192 frames a side at 48 kHz, a power of two), allocated with the chain;
  a longer latency is clamped to it.
- **Playback** is late by the latency, 5 ms, as any lookahead is; the
  playhead is not moved for it.
- A master compressor with a lookahead, which made a render late by it, now
  starts on the song's first frame.

### 6. Loudness and the true peak on export

- **Every render** measures the integrated loudness and the true peak of
  each file. `RenderedAudio::truePeak` joins `loudness`, and `render-audio`
  reports them: in the text as `loudness -14.0 LUFS, true peak -1.0 dBTP`,
  as written, after any gain; in `--json` as `"loudness"` and `"truePeak"`
  for each file and for the mix (the loudness null for silence or for stems
  alone).
- **Normalising to a loudness** stops its gain where the true peak, not the
  sample peak, reaches the ceiling: -1 dBTP by default, as streaming
  services ask, or `--ceiling C` (-24 to 0 dBTP, only with `--normalize
  loudness`). It is a gain alone, as before: a loudness the ceiling does not
  allow is not reached, and the reply says where it stopped. A limiter on
  the master is how a mix gets louder than its peaks allow; normalisation
  does not put one in on its own, as that would change the mix behind the
  user's back.
- Peak normalisation stays on the sample peak (dBFS), as its target says.

## Consequences

- **Figures**, measured by `tests/audio/test_limiter.cpp`,
  `test_loudness.cpp` and `test_export_matches_playback.cpp`:
  - No output sample passes the ceiling, at 0, -1, -6 and -12 dB, on a
    mix of tones driven up to 24 dB into it, the release at 1 and 100 ms;
    with the true peak on, the true peak of the output stays within 0.02 dB
    of the ceiling on a quarter-rate sine 45 degrees off its peaks, on 15
    kHz and on the mix of tones, where the samples alone let the first
    through more than 0.9 dB higher.
  - The latency is 251 frames at 48 kHz, 231 at 44.1 kHz, whatever the
    values; an impulse under the ceiling comes out that late and unchanged.
  - A hit 12 dB over the ceiling comes out at the ceiling, the sound 300
    frames before it untouched; the gain is back to 0.999 in ten releases;
    with auto release, after half a second of limiting it comes back slower
    than after a hit, and without it as fast; the readout says 6 dB for a
    sine 6 dB over the ceiling and falls to 0 in silence.
  - A ceiling jumping from -6 to -12 dB and gliding to -3 dB while it
    limits a sine follows it within 0.1 dB, smoother than the jump; at 1e6,
    1e-6, 1e-30 and -1e-35 in, no output is a denormal or not finite, and it
    sleeps one latency after the last sound.
  - Its output is the same however the frames are split (1, 37, 256, 1000
    and 4800), with the true peak and the auto release on or off, a ceiling
    changing and a silence it sleeps in; on a mono chain it limits the one
    side.
  - Export equals playback, made up for its latency, with a limiter at the
    end of the master and its ceiling, release and switches changing during
    the song, at 44.1 and 48 kHz and in blocks of 256, 441 and 4800 frames;
    every sample within full scale. A quiet song through a limiter is the
    song without it, to the sample, its clicks on the same frames.
  - The meter reads EBU Tech 3341's kind of true-peak signals (1 kHz at -6
    dBFS, a quarter-rate sine 45 degrees off its peaks, a sixth-rate sine)
    at -6.02 dBTP within 0.05 dB; one channel of a stereo sine at -23 dBFS is
    -26 LUFS.
- **Costs** are in `docs/performance.md` ("Mixing effects", the limiter).
- **Memory**: at 48 kHz, two lines of 256 floats, a queue of 256 values and
  stamps and two means of 121 floats: about 5 KiB a limiter, twice that at
  96 kHz; the clicks' line, 64 KiB, only when the master has a chain.
- **Not heard.** The tests measure levels and latency; how it sounds driven
  hard is for listening once the chain's interface lets it be heard.
- **Left for later**: the interface and its gain reduction meter; a
  loudness meter while playing (ADR-0340, item 11); the latency of tracks'
  and buses' chains made up for; a release shaped by the program beyond the
  two stages; oversampling the limiter's output (a clipper's job, the
  saturation's).
