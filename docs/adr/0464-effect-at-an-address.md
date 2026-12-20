# 0464. One effect at an address

- Status: Accepted
- Date: 2026-12-20

## Context

An effect of a chain (ADR-0340) and a block of a rig (ADR-0410) are the same
model: a kind, its values, its bypass, its macros (ADR-0417) and its presets
(ADR-0430). Core still had two sets of verbs for them, one taking a chain
place and an index, the other a track, a rig and a block, each with its own
copy of the same recipe: find the effect, check the parameter, decide
whether anything changes, copy what holds it, write, check, name the step.

The copies had drifted. Several values set at once on a chain effect
(`setEffectParameters`, what a knob, a macro and a preset use) were held to
their parameters' ranges; the same on a block (`setRigBlockParameters`) were
refused. The rig's verbs copied all the track's rigs before finding out that
nothing changed. The app already reaches both through one seam
(`EffectEditor`, ADR-0415); core and the edit steps did not.

## Decision

1. **An address.** `EffectAddress` (`effect_address.hpp`) is either a
   `ChainEffectAddress` (a chain place and an effect id, ADR-0415) or a
   `RigBlockAddress` (a track, a rig id and a block id). `effectAt()` and
   `findEffect()` read the effect there; `chainEffectAddress()` turns a
   place in a chain into one.
2. **One set of verbs.** `setEffectParameter`, `setEffectParameters`,
   `setEffectMacro`, `setEffectPreset`, `resetEffect` and `bypassEffect`
   take an address. Each finds the effect once, decides on the song as it is
   whether anything changes (null when not), and only then copies what holds
   the effect: the chain for a `SetEffects`, the track's rigs for a
   `SetRigs`. The step is named for what holds it ("Change effect" or
   "Change block", "Reset effect" or "Reset block"...).
3. **One range rule.** A single value, as it is typed
   (`setEffectParameter`), is refused when its parameter does not allow it,
   naming the range. Several values at once (`setEffectParameters`, a macro,
   a preset) are held to their ranges, as a knob holds them. This now holds
   for a block as for a chain effect; `block-values` holds its values
   instead of refusing them.
4. **The old verbs stay as doors.** The verbs taking a chain place and an
   index, or a track, a rig and a block, are one line each into the address
   verbs, until their callers (the edit steps, the rig's editor in the app)
   read an address themselves.

## Consequences

- One place decides what an edit of an effect does, wherever it sits; a
  rule changed there changes for both.
- An edit that changes nothing copies nothing, for blocks as for chain
  effects.
- Left to each side, because what they do differs: changing a block's kind
  (it clears the rig's macros, snapshots and lanes that named the old
  parameters; a chain effect has no kind change), a rig's snapshots, and an
  equaliser's bands (core has them for a chain only; the rig's editor builds
  a block's band itself).
