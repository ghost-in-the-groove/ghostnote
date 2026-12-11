# 0430. The volume pedal and the compressor pedal preset

- Status: Accepted
- Date: 2026-12-11

## Context

Task 15 of the guitar rig's plan (ADR-0410, section 15) is a volume pedal
moved during the song, and a compressor pedal among the compressor's settings.

## Decision

1. **The volume pedal is a kind of its own**, `EffectKind::Volume`, at the end
   of the enum, with `position` (%, 0 heel down to 100 toe down, default 100)
   and `taper` (`audio` or `linear`). The utility's gain would have been a
   smaller change, but a pedal on a board has a position, not a decibel
   figure, and the taper is the pedal's own. Like the amp, drives and
   modulation, it sits in a chain of mixing effects as well as in a rig
   (`KindWidth::Either`: mono or stereo as it comes).
2. **The taper** (`core::volumeGain()`): `linear` is the position; `audio` is
   a log pot over 60 dB, `(10^(3 (p - 1)) - 0.001) / 0.999`: every tenth of
   travel from the toe is 6 dB, 0 is silence, 1 is unity. Both are exact at
   the ends, so a pedal toe down leaves the sound untouched (`changesSound()`
   is false at 100).
3. **No zipper.** The position glides over the chain's 256-frame grid like
   any value and the gain is worked out from it every frame, so that the
   largest step per frame is a 256th of the travel at the taper's steepest
   (3 ln 10 / 256, under 0.03 for the audio taper).
4. **Moved during the song** by the ADR-0342 lanes (an effect change of
   `position`, written by `effect-change` and played alike in a render and
   in playback), and in a rig by `RigBlock::follows` a score lane
   (ADR-0427): `position` is a percent, a parameter that glides, so it may
   follow one with no further code. Its macro, `position`, is the knob a card
   shows.
5. **Presets** (`EffectPreset`, `effectPresets(kind)`, `findPreset()`,
   `setEffectPreset()`): a named set of values for some parameters of one
   kind, applied as one undo step named "Apply preset"; the parameters it does
   not name stay. `ghostnote-cli effects` lists them (`preset <name>: ...`,
   and `"presets"` in JSON for a kind that has some) and `effect-preset
   <chain> <n> <preset>` applies one. The window names them through
   `formatEffectPresetName()` ("Compressor pedal", with its Spanish
   translation); a card to choose them is a later slice.
6. **The compressor's `pedal`**: threshold -24 dB, ratio 10, attack 5 ms,
   release 400 ms, knee 12 dB, makeup +6 dB with the automatic one off,
   character clean and mix 100 %: a high ratio and a soft knee that hold the
   note, a slow release that lets it bloom, as a sustainer's, with the level
   made up by hand.

## Consequences

- Guitar Pro's volume pedal (task 21) is not read here.
- The kind's cost is a pow per frame (the taper) and a multiply per side; see
  `docs/performance.md`.
