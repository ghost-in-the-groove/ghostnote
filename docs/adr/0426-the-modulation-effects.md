# 0426. The modulation effects: chorus, flanger, phaser and tremolo

- Status: Accepted
- Date: 2026-12-11

## Context

Task 13 of the guitar rig's plan (ADR-0410, section 15) is the modulation
pedals. Like the drives and the amp they are mixing effects first (a rig block
later), so they join `EffectKind` at its end and follow the delay's way of
timing in note values (ADR-0346).

## Decision

1. **Four kinds**, appended after `Amp`: `chorus`, `flanger`, `phaser`,
   `tremolo`. A rotary speaker follows in its own change.
2. **One wave, in Hz or in note values.** Each has `rate` (Hz) and `rate-note`
   (a `TempoSync`; `off` means Hz). A note value is one turn of the wave per
   note value of the tempo (1/4 at 120 quarter notes a minute is 2 Hz). Their
   kinds follow the tempo (`followsTempo()`), which the chain supplies on its
   256-frame grid, as for the delay. Only the *rate* follows the song: the
   wave's place is counted from the last reset (the chain resets an effect
   whose input has been silent for longer than its tail), as the delay's
   wobble is (ADR-0412), so that a render and playback agree.
3. **Chorus and flanger share one delay line**: a line per side read between
   its samples with a cubic through four, delayed by `delay` swung by `depth`
   (a share of it: 60 % at most for the chorus, 90 % for the flanger). The
   flanger feeds the line's output back (`feedback`, -95 to 95 %); the
   chorus has none. The two sides' waves are `width` x a quarter turn apart.
   Both mix `dry * (1 - mix) + wet * mix`, so that mix 0 is the dry sound
   exactly and mix 100 the wet alone.
4. **Phaser**: 4, 6 or 8 first-order allpass stages swept by the wave, the
   corner `600 Hz * 2^(2 * depth * wave)` (two octaves each way at 100 %),
   their coefficients worked out every 8 frames. `feedback` (-95 to 95 %)
   takes the last stage's output back to the input. `vibe` switches to four
   stages at uneven corners (0.5, 1, 2.2 and 4.8 times the sweep's) with no
   feedback, as the rotary-speaker pedals' are.
5. **Tremolo**: the level swung between 1 and `1 - depth` by a sine, a
   triangle or a soft square (a tanh of a steep sine). `width` puts the right
   side up to half a turn after the left (an auto-pan at 100 %).
6. **Widths in a rig** (`kindWidth()`). The chorus and the flanger are
   `TwoSides`: they make two sides out of one. The phaser and the tremolo are
   `Either`: classic pedals are mono, but a stereo input stays stereo and its
   sides are swung out of step by `width` (0 for the tremolo by default), so
   that a knob never changes the rig's shape. Mono (no right side) runs the
   left side's wave alone.
7. **Everything advances a frame at a time**, so that the samples never depend
   on how the frames were split. Mix, depth, delay, feedback and width glide
   over the chain's 256-frame grid; states below 1e-20 are flushed. Latency 0;
   the tail is the longest delay for the chorus and, for the flanger and the
   phaser, the time their feedback takes to fall 100 dB (5 s at most; 0.25 s
   at least for the phaser); the tremolo has none.
8. **Memory.** Nothing is allocated on the audio thread: a delay line (two
   with stereo) holds 70 ms at the sample rate rounded up to a power of two; a
   phaser holds 16 floats of state.

## Consequences

- Reading Guitar Pro's chorus, phaser and tremolo (task 21) is not done here.
- A tempo-synced rate is a new place that a song's tempo changes move: the
  wave's speed changes, never its place.
- Tests measure the delay, notch and level moving at the set rate (in Hz and in
  note values at four tempi), the chorus's delay exact to the sample, silence in
  giving silence out, the same samples however the frames are split, mono
  equal to the left side, and the most feedback staying finite
  (`tests/audio/test_modulation.cpp`; `tests/cli/cases/modulation.toml`).
