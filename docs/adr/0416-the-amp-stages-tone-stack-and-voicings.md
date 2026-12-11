# 0416. The amp: stages, tone stack and voicings

- Status: Accepted
- Date: 2026-12-11

## Context

Task 7 of the guitar rig's plan (ADR-0410, sections 4 and 11) is Ghostnote's
own amp. It builds on the saturation core's shaper (ADR-0344) and its
oversampler, and its voicings are what the rig's amp block will play.

## Decision

1. **A kind of its own.** `EffectKind::Amp`, with `gain`, `bass`, `middle`,
   `treble`, `presence` (all %, 0 to 100), `master` (dB, -24 to +24) and
   `voicing` (`clean`, `crunch`, `lead`). It needs only the sound, so it may
   also sit in a chain of mixing effects. In a rig it runs in mono
   (`KindWidth::Mono`).
2. **One oversampled section, stages as data.** `detail::AmpCore`
   (`src/audio/src/amp_core.hpp`) runs two or three stages (`AmpStage`: a
   curve, a bias and a gain) inside one oversampler, a coupling high-pass and a
   roll-off low-pass after each stage. A section of more than one stage runs
   at 4x in playback and 8x in an export (ADR-0410, section 4). The stages are
   plain settings over the saturation core's `Shaper`, so that the rig's engine
   can later run them in a section shared with neighbouring drives.
3. **Voicings** (the gain knob moves each stage between its two gains, in dB):
   - **clean**: two soft stages with a little bias, 3 to 21 dB then 0 to
     6 dB; coupling at 40 Hz, roll-off at 9 kHz.
   - **crunch**: two soft stages pushed into each other, 12 to 36 dB then 6 to
     18 dB; 90 Hz and 7 kHz.
   - **lead**: three stages, the last hard, 18 to 42, 12 to 24 and 6 to 12 dB;
     150 Hz before the section, 120 Hz and 6 kHz between the stages.
4. **The tone stack** is the passive network of Yeh and Smith ("Discretization
   of the '59 Fender Bassman tone stack", DAFx 2006), its third-order
   transfer function written from the published equations and its component
   values (250 k, 1 M, 25 k, 56 k; 250 pF, 20 nF, 20 nF), turned digital by
   the bilinear transform at the base rate, after the section. The treble and
   the middle are linear pots, the bass logarithmic. Its coefficients are worked
   out when a knob moves, on a grid of 32 frames counted from the glide's
   start, never per sample, so that the knobs lean on each other as on an amp
   and the output does not depend on how the frames are split.
5. **Presence** is a high shelf of up to 9 dB after the stack (2.5 to 3.5 kHz by
   voicing); the master follows, with a fixed make-up for what the stack and
   the stages leave. The level into the amp is the rig's input gain (ADR-0410,
   section 12); until then an amp expects a guitar's level.
6. A new voicing or factor starts the section from a reset state, so a voicing
   change is heard at once.

## Consequences

- The tone stack's coefficients were checked term by term against the paper
  (a first version had one term wrong in `b3` and `a3`); the test keeps the
  paper's expressions as its reference, tests the digital filter against them
  and checks what the knobs do. The circuit itself (SPICE) is the paper's
  verification, not repeated here.
- Cost: `docs/performance.md`, "The amp".
