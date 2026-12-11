# 0428. The rotary speaker

- Status: Accepted
- Date: 2026-12-11

## Context

Task 13 of the guitar rig's plan (ADR-0410, section 15) ends with the rotary
speaker for organ parts, after the other modulation effects (ADR-0426).

## Decision

1. **A kind of its own**, `EffectKind::Rotary`, at the end of the enum:
   `speed` (`slow` or `fast`), `slow` and `fast` (the horn's turns a second,
   0.1 to 2 and 3 to 10 Hz), `ramp` (the horn's time to move between them,
   0.1 to 6 s), `crossover` (200 to 1500 Hz), `depth` (%), `balance` (the horn
   over the drum, dB), `width` (how far apart the two mics stand, %) and `mix`.
   In a rig it makes two sides of one (`KindWidth::TwoSides`).
2. **Horn and drum apart.** The sound (a stereo input summed to mono) is split
   by a fourth-order Linkwitz-Riley pair (two Butterworth stages each), so
   that the two bands add up to an allpass. The horn plays what is above, the
   drum what is below.
3. **Each rotor is a turn counter whose rate is eased to the speed.** The
   horn turns at the set rate, the drum at nine tenths of it. The rate
   approaches a new speed exponentially, reaching 95 % in `ramp` for the horn
   and in three times that for the drum, which is heavier. The rate is eased a
   frame at a time, so that a change of speed never clicks and the samples
   never depend on how frames were split. A reset starts the rotors at their
   speed, at the start of a turn.
4. **Doppler and swell from the turning.** A mic stands a fixed distance from
   each rotor; as the rotor turns, its source moves towards and away from the
   mic, which is a delay line read at `base + swing * depth * sine(turn)`
   between its samples (the cubic read of ADR-0426): 0.5 ms either way for
   the horn, 0.9 ms for the drum. The source also points at the mic or away,
   a level of `1 - swell * depth * (1 + sine) / 2` (60 % at most for the horn,
   which is directional, 30 % for the drum). The level is at its fullest while
   the source is nearest.
5. **Two mics.** The left mic stands at the rotors' start; the right a turn's
   quarter times `width` later, so that the two sides differ in the same way
   at once. With `width` 0 both sides are alike. A mono sound (no right side)
   has the left mic only.
6. **No latency**, a tail of 50 ms (the crossover's and the delays'), `mix`
   0 the dry sound exactly. Nothing is allocated on the audio thread: two
   delay lines of 4 ms.

## Consequences

- The speed is a choice that moves between slow and fast on the chain's
  grid like any value (the effect's changes during the song, ADR-0342); the
  ramp makes the move audible as a rotary's acceleration, not a jump. A
  brake (stop) is not offered.
- A rotor's phase is counted from the last reset and never locked to the
  song's position, as the other modulation effects' (ADR-0426).
- Tests measure the swell's rate at both speeds in both bands, the Doppler's
  swing and mean pitch, the speed moving as the ramp lets it, silence in
  giving silence out, the same samples however the frames are split, mono as
  the left mic, and `width` 0 (`tests/audio/test_rotary.cpp`,
  `tests/cli/cases/rotary.toml`).
