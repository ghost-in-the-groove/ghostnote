# 0437. Rigs that come with Ghostnote

- Status: Accepted
- Date: 2026-12-12

## Context

Task 20, part 2, of the guitar rig's plan (ADR-0410, section 14): a player
should find rigs to start from, built on Ghostnote's own amp and the designed
cabinets (ADR-0436), each with the four knobs a player reaches for.

## Decisions

1. **Six rigs**, `clean`, `crunch`, `lead`, `metal`, `bass` and `acoustic`,
   made by code in `ghostnote_core` (`core::builtinRigs()`), not read from
   files: they are a table of blocks, presets and macro ranges, checked by
   `checkRig` and by the tests as any rig is, with nothing to find at run time
   and nothing that can drift from the model. The presets of ADR-0436 are the
   blocks' starting values, so a rig reads as "the amp's `roar` voicing in a
   2x12 closed". Their blocks: a clean amp and a plate; the crunch amp and a
   room; an overdrive, the lead amp, a delay and a hall; a gate, a tight
   distortion, the modern amp and a short ambience; a compressor, a clean amp
   on the bass cabinet and a room; a compressor, a clean amp on a 1x12 open and
   an equaliser's presence shape, and a hall.
2. **Four macros in the same slots** in every rig: 0 Gain, 1 Tone, 2 Ambience,
   3 Level. Gain moves the amp's gain; Tone moves its treble and presence up and
   its bass down together; Ambience moves the mix and the length of the
   reverb, and the delay's mix where the rig has one; Level moves the cabinet's
   level by 12 dB. Each macro starts at 0.5 and the blocks hold the value that
   puts them at, so the rig plays as designed until a macro is moved.
3. **One or two snapshots** each, where they mean something to play: Bright
   and Warm for the clean; Edge of breakup and Rhythm for the crunch; a lead
   boost and a rhythm sound that leaves the overdrive and the delay out for the
   lead; Chug and Solo for the metal; Fingers and Grit for the bass; Strummed
   and Fingerpicked for the acoustic.
4. **A common level** (since ADR-0506 the loudness of the track without the
   rig, and for crunch, lead and metal of a distortion guitar). Each rig's Level macro is centred on a number of
   decibels found by rendering the same guitar parts through it, so that they
   come out near it (the figures are in `docs/performance.md`, and the test
   allows 3 dB either way).
   The input level the track's sound is brought to (ADR-0410, section 12) does
   the rest; a rig's names change nothing in it.
5. **Naming.** A rig is added to a track by name: `rig-load <track>
   builtin:<name>` copies it in as a rig of the track, with the next identifier
   and its own copy of macros and snapshots. Its cabinets are the program's
   (ADR-0436), so a song that holds one names them and carries no file. `effects`
   lists them with their blocks and macros.
6. **Names are English in the file and the model**, as the other presets'
   are; the window translates the titles, macro and snapshot names
   (`formatBuiltinRigText`).

## Not here

The window's list of these rigs and its "copy with a click", and saving a copy
by name, wait for the rig's interface (ADR-0413).

## Consequences

The rigs cost what their blocks cost (`docs/performance.md`); the heaviest part
of each is its cabinet's convolution and its reverb. A later change to a
built-in rig does not change the songs that already hold a copy.
