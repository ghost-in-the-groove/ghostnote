# 0417. An effect's macros

- Status: Accepted
- Date: 2026-12-10

## Context

ADR-0413 gives every effect a face on its card, "up to four macros", and says
a macro "moves several parameters as one step" and "keeps no value of its
own, so the face and the full view never disagree". It leaves the table, the
way a position is read and moved, and what a macro does to an effect that is
not in the state its author assumed, to this pull request. (A rig's macros,
ADR-0410, are another thing: values a rig keeps and moves its blocks with.)

## Decision

1. **A table in core** (`core/effect_macros.hpp`): each kind lists its macros,
   each a name (as `ghostnote-cli` writes it) and its **moves**: pairs of a
   parameter and the values it has at the macro's 0 and at its 1 (`from` may
   be above `to`). The kinds and their names follow ADR-0413: the EQ low,
   middle, high and air; the compressor amount, speed, output and mix; the
   saturation drive, tone, output and mix; the reverb space, decay,
   brightness and mix; the delay time, feedback, tone and mix; the limiter
   ceiling, gain and release; the transient shaper attack, sustain, output
   and mix; the utility gain, width and lows in mono; the multiband depth
   and a gain a band. The drive pedals, which ADR-0413 did not know, get drive,
   tone and level, and the fuzz its starve too.
2. **The scale of a lane.** Between its two values a parameter moves along its
   own travel (`parameterShare()` and `parameterValueAt()`, moved from the
   lanes' code in `app` into `core/parameter_scale.hpp`, which the lanes and
   the knobs now call): a frequency by octaves, a ratio as its knob moves,
   the others straight. A macro and a knob agree on what a position means.
3. **A position is read, not kept.** It is the lead's, the first move's: where
   the lead parameter's value stands between that move's `from` and `to`
   along its travel, held to 0 and 1 outside them. The other parameters are
   not read. When they disagree (one edited in the full view), the lead says
   where the macro is, and the next move puts them all where the position says.
   Letting go of a macro where its lead already stands changes nothing.
4. **One step.** `setEffectParameters()` sets several parameters of one
   effect as one `SetEffects` ("Change effect"), each held to what its
   parameter allows; `setEffectMacro()` is that with a macro's values. While
   a macro is dragged, each parameter it moves is previewed (the cheap store
   of `Player::previewEffect()`, ADR-0413), by the effect's identifier;
   letting go commits one step, and giving up puts back the song's values.
5. **A macro that does not apply is not shown.** Some macros assume a state,
   and are shown only while it holds (`Macro::need`):
   - the multiband's high-band gain while there are three bands;
   - the delay's time is the note it is set to while it has one (its
     `time-note` is not off) and its milliseconds while it has none: two
     entries named "time", of which one applies at a time;
   - the EQ's macros each take one of its first four bands. A band nobody has
     used (its shape is none) is the macro's: the first move also sets its
     shape and frequency (`Macro::setup`). A band the user made another shape
     is not, and the macro leaves the card; so the EQ's four macros never
     rewrite a band that is in use.
6. **The command line** (ADR-0003): `effect-macro <chain> <n> <macro>
   <position>` (0 to 1, or a percent), `effects` listing each kind's macros
   and what they move, and `effects FILE --json` saying where each macro of
   each effect stands.
7. **The window.**
   - A card shows its macros as compact `Knob`s while the strip is tall
     enough and every card fits along it: they grow into their faces, and
     with many effects stay small. A macro knob shows its name, and its lead's
     value while turned or pointed at; it is not typed into, having no unit.
   - While a full view is open the cards fold (ADR-0413), so the view shows
     the same macros as its first section, and pointing at one, or focusing
     it, lights the knobs it moves.

## Consequences

- Eight kinds' faces follow their parameters whatever edits them: the full
  view, the command line, undo, a lane, an import.
- A macro's ranges are a choice of sound, not of the file: they are in the
  table, not saved, so they can be tuned without touching a song.
- `Effect` and the native format are unchanged.
- Presets (ADR-0413, section 7) reuse `setEffectParameters()` to set a
  preset as one step.
- A parameter a macro moves and the full view's knob for it are two controls
  on one value: a macro dragged does not move the view's knobs until it is
  let go, as the song is only changed then.
