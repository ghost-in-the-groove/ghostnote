# 0411. The drive pedals as voicings of the saturation core

- Status: Accepted
- Date: 2026-12-10

## Context

Task 6 of the guitar rig's plan (ADR-0410, section 15) asks for three drive
pedals: an overdrive, a distortion and a fuzz. The amp of task 7 and the
neighbouring-block oversampling of task 8 build on them, so what constrains
them is recorded here.

## Decision

1. Each pedal is an `EffectKind` (`overdrive`, `distortion`, `fuzz`), added at
   the end of the enum, with a short list of parameters named for what is heard:
   `drive` (dB, 0 to 48), `tone` (%, -100 to 100) and `level` (dB, -24 to 24);
   the fuzz also has `starve` (%, 0 to 100). A pedal always bends the sound it
   is given, so `changesSound()` is true.
2. A pedal is not a new processor: `drivePedalSettings()`
   (`src/audio/src/drive_pedals.cpp`) turns its values into the settings of
   `detail::SaturationCore` (ADR-0344) and the saturation's processor runs
   them: values by atomics, 256-frame glides, silence kept silent, tail and
   latency reported, 2x in playback and 4x in an export. The level is matched
   (as the saturation's `match`), up to 16 times, and `level` is then relative
   to it.
3. The voicings, which the amp may reuse:
   - **Overdrive**: soft curve, bias 0.25 (even harmonics), lows cut at 150 Hz
     before the curve, a bell of +4.6 dB at 900 Hz after it, the top rolled
     off at 7 kHz.
   - **Distortion**: hard curve, 6 dB more push, bias 0.08, lows cut at 250 Hz,
     a bell of +2.9 dB at 1.2 kHz, two poles at 5.5 kHz.
   - **Fuzz**: hard curve, 12 dB more push, lows cut at 80 Hz, top at 7 kHz.
     Its bias is a share of the drive (5 % plus up to 20 % with `starve`), so
     that it makes the clipped wave lopsided however hard it is pushed; starved,
     sounds below that share of full scale never leave the clipped end of the
     curve and are gated out, and a note that dies away sputters.
4. Each pedal runs its own oversampled section. Task 8 will run neighbouring
   saturating blocks in one; because a voicing is plain settings of the core,
   that needs no change here.

## Consequences

- No new processor code to keep real-time safe; the pedals are as tested as the
  saturation, and `tests/audio/test_drive_pedals.cpp` adds what tells them apart.
- A pedal's cost is the saturation's, with a low cut and a bell added
  (`docs/performance.md`).
