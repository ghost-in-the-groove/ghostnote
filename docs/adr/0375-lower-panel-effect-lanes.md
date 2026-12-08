# 0375. Effect parameter automation lanes in the lower panel

- Status: Accepted

## Context

The lower panel already exposes `notes`, `dynamics`, `volume`, and `pan` lanes (`MixLaneView` + `LowerLanes`), while `core::Effect` carries per-parameter automation breakpoints (`core::EffectChange` sorted by measure, offset, and parameter index) edited through `core::changeEffect` and `core::SetEffects`.

Step 3 and Milestone 8 require every parameter of a track's chain and rig (`EffectKind`, including multi-band repeated parameters such as the five-band equalizer) to open directly as an automation lane beside `volume` and `pan` with no prior "enable automation" toggle, and require folded lanes that already hold automation points to be surfaced clearly in the panel header and menu so hidden automation is never invisible.

## Decision

1. **Dynamic effect lane identities in `LowerLanes`**:
   - Keep the four built-in lanes (`notes`, `dynamics`, `volume`, `pan`) fixed at rows `0..3` so existing panel indices, shortcuts (`panel.lane*`), and state strings remain compatible.
   - Represent effect parameter lanes with id `fx:<effectIndex>:<paramName>` (`kind = "effect"`, `removable = true`), synced against the caret track's `core::Effect` list via `LowerLanes::syncWithSong` / `LowerLanes::syncWithDocument`.
   - Any `(effectIndex, paramName)` on the caret track that holds `EffectChange` points automatically receives a lane entry (defaulting to folded, `shown = false`) if not already present, ensuring automated parameters appear immediately as folded lanes with points.
   - Persist valid `fx:<effectIndex>:<paramName> <shown> <height>` tokens in `LowerLanes::state()` after the built-ins, ignoring invalid non-effect tokens as before.
   - Expose `hasPoints`, `effectIndex`, `effectParam`, and `removable` roles on `LowerLanes`, plus `hasHiddenLanes`, `hasHiddenWithPoints`, and `foldedLanesWithPoints` properties.

2. **Parameter scaling, formatting, and shared polyline construction (`mix_lane.{hpp,cpp}`)**:
   - Share a single polyline/visibility builder between `mixLaneGeometry` and `effectLaneGeometry`.
   - Map `ParameterUnit::Hertz` and `ParameterUnit::Quality` logarithmically (falling back to linear when `min <= 0`), `ParameterUnit::Ratio` asymptotically when `max` is infinite (`min..+inf`), `Switch`/`Choice` on rounded integer steps, and `Decibels`/`Percent`/other linear parameters linearly.
   - Clamp gradual interpolation to false when `!spec.glides()`. Before the first point on a parameter, hold its static `effect.values[paramIndex]`.
   - Derive effect titles, parameter labels, and value readouts directly from `EnumNames<EffectKind>`, `effectParameters(kind)`, and `repeatedParameters(kind)` so any Milestone 8 or Milestone 9 effect works without per-effect lane boilerplate.

3. **Document commands and QML presentation**:
   - Add `ScoreDocument::setEffectPoint`, `ScoreDocument::removeEffectPoint`, `ScoreDocument::moveEffectPoint` (using `core::changeEffect` and a single `core::SetEffects` `"Change effect changes"` command on cross-position moves), and `ScoreDocument::trackEffectParameters(track)` (marking active bands vs `"More bands"` for repeated parameters while keeping every band reachable with one click).
   - Extend `MixLaneView` with `effectIndex`, `canGlide`, `minLabel`, and `maxLabel`, reusing its mouse drag, stepped/keyboard nudge, zero-line guide, and context menu flows.
   - Mark folded lanes containing automation points on the lower-panel Lanes button badge/tooltip, in the Lanes menu (`marked` dot), and in a compact chip strip that opens or focuses any folded automated lane in one click.

## Consequences

- Every parameter of any effect in a track's chain can be automated directly in the lower panel and restored across sessions without an enable-automation step.
- Automated lanes that the user folds stay visibly marked on the strip and in the Lanes menu until unfolded or emptied.
- `ghostnote_app_view` retains zero dependency on `Qt6::Qml` or `ScoreDocument`: `syncWithSong` lives in `lower_panel.cpp` and only the thin `LowerLanes::syncWithDocument` wrapper sits in `score_document.cpp`.
