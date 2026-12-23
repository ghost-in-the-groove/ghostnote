# 0203. A drive for overdriven guitars on a clean library

- Status: Accepted
- Date: 2026-11-29

## Context

An SFZ instrument plays the guitars through Ghostnote's sampler (ADR-0066), and
the one the packages carry is a clean electric guitar (ADR-0072). Guitar Pro
files mark rock and metal parts with General MIDI's overdriven guitar
(program 29, counting from 0) or distortion guitar (30). A SoundFont has
presets of its own for them and the built-in synthesizer drives its strings
(`Timbre::Overdrive`), but on a clean library those tracks lost their drive
and played clean: the part a player came to practise sounded like another
song.

A guitar sound with drive is mostly the amplifier: the clean string, high-
passed, clipped by a stage driven hard, then filtered by the cabinet. Libraries
with drive sampled in are hundreds of megabytes each, one per amplifier.

## Decision

**A track whose instrument is an overdriven or distortion guitar plays an SFZ
instrument through a drive stage of Ghostnote's own, after the sampler.**

- `Drive` (`ghostnote_audio`): a one-pole high-pass before the clipper (120 Hz
  for overdrive, 160 Hz for distortion) so the low strings stay tight, gain
  into a `tanh` clipper, asymmetric for overdrive (gain 8, bias 0.25: the even
  harmonics of a valve) and almost symmetric for distortion (gain 40), a DC
  blocker, and two one-pole low-passes as a cabinet (5 kHz, 4 kHz). The clipper
  and the filters after it run at twice the rate, the cabinet filtering most
  of what the clipper would fold back below 24 kHz before the pairs are
  averaged. The level (0.4) keeps the output under full scale for any input
  and about as loud as the clean library: a riff on the included guitar
  renders at an RMS of 0.098 driven against 0.101 clean.
- `driveFor()` picks the drive from the track's instrument: program 29 is
  overdrive, 30 distortion, nothing for any other program or for percussion.
  `SfzBank::make()` wraps the sampler's sound in `drivenSound()` for those
  tracks; `SoundChoice::drive` says which drive a track gets, and the sound's
  title says it too ("FreePats Clean Guitar + distortion"), in `render-audio`
  and the app.
- A library whose name says it is driven already ("Crunch", "Hi-Gain",
  "Distortion", "Overdrive", "Fuzz", "Dirty") is not driven again
  (`namesADrive()`).
- Real-time safe: the driven sound renders the sampler into a block of 256
  frames of its own, drives it in place and adds it, so nothing is allocated
  after the sound is made; the output depends only on the calls and the
  frames, not on how render() splits them. States below 1e-20 are flushed to
  zero, so a long silence leaves no denormal numbers.
- A track the library leaves to another bank (a bass library's guitars) keeps
  that bank's sound, its own drive included. The player already makes a new
  sound when a track's program changes (ADR-0120), so changing a guitar from
  clean to distortion changes its drive.

Since ADR-0344 the drive runs on the saturation core: the same voicings
(the low cut, gain and bias, the cabinet, the level) on the algebraic curve
with antiderivative antialiasing and the polyphase half-band oversampling,
instead of `tanh` at twice the rate with linear interpolation, and it sleeps
on silence. Its tests pass unchanged; the figures below are the first
version's.

## Consequences

- Rock and metal songs sound driven on any guitar library, the included one
  first, with no download.
- One drive per kind, not an amplifier the player chooses: tone, gain and
  cabinet are fixed. A choice per track (or an impulse-response cabinet) can
  come later with the effects chain of the DAW milestone.
- A driven library named without those words is driven twice; it can be
  played as a SoundFont or renamed. A switch per instrument can come if
  players ask.
- `tests/audio/test_drive.cpp` checks the harmonics, the bounds, the silence
  and that splitting changes nothing; `test_sfz_bank.cpp` the sound and its
  name; `cli.render_audio_sfz_driven` a distortion guitar rendered on the test
  library.
- The drive costs a track 1.2 ms per second of audio, 0.12 % of one core: a
  chord of six sampled voices renders a second in 3.07 ms driven against
  1.87 ms clean (`bench -- "[sfz]"`, release build). It holds 1 KB per track
  and allocates nothing while it plays.
