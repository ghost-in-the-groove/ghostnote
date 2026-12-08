# 0301. Velocity from the score in the dynamics lane

- Status: Accepted
- Date: 2026-12-07

## Context

[ADR-0265](0265-the-lower-panel.md) established the lower panel's shared time ruler,
measure grid, and four lanes (`notes`, `dynamics`, `volume`, `pan`), and
[ADR-0298](0298-volume-and-pan-lanes-in-the-lower-panel.md) and
[ADR-0300](0300-the-piano-roll-notes-lane.md) filled in the mix and piano roll
notes lanes. The `"dynamics"` lane still had no view.

Note velocities in Ghostnote are derived directly from the score: written
dynamics (`core::Dynamic`, `ppp`..`fff`, [ADR-0045](0045-played-midi-velocities.md),
[ADR-0047](0047-dynamics-at-the-caret.md)), accents and ghost notes
([ADR-0022](0022-articulations-in-playback.md)), and hairpin wedges
(`BeatEffects::hairpin`, [ADR-0078](0078-hairpins.md)). Rather than storing a
separate lane-only automation curve, the dynamics lane should show each played
note's resulting velocity under the written dynamic marks and hairpins that
produce it, and write any dynamic or hairpin edit directly back into the score.

## Decision

1. **Pure C++ dynamics lane geometry and math (`src/app/src/dynamics_lane.hpp`)**:
   Keep dynamic snapping (`nearestDynamic()`, snapping MIDI velocities `1..127`
   to `core::Dynamic::PPP`..`FFF` using the exact midpoints of `{16, 32, 48, 64,
   80, 96, 112, 127}`), coordinate mapping (`dynamicsVelocityY()`,
   `dynamicsVelocityAtY()`), visible geometry (`dynamicsLaneGeometry()`), and
   hit-testing (`hitVelocityStalk()`, `hitHairpinWedge()`) independent of Qt Quick.
   - **Velocity stalks**: Binary-search `sequence.notes()` in $O(\log N + \text{visible})$
     for attacks of `caretTrack` in `window`, recording `played.velocity`,
     written `dynamic`, `accent`, `ghostNote`, `atCaret`, and `selected`,
     resolving repeated measures via `core::repeatSource()` and handling grace
     notes cleanly.
   - **Dynamic marks and hairpin wedges**: Binary-search `sequence.measures()` for
     visible played measures `[first, last)`. Scan backwards before `first` for
     the dynamic in force so transitions match [ADR-0045](0045-played-midi-velocities.md)
     and [ADR-0047](0047-dynamics-at-the-caret.md), emitting a `DynamicMark` at
     each played beat where the loudest written dynamic changes (or at the track's
     first struck note). Merge consecutive beats of each voice and staff with the
     same non-`None` `BeatEffects::hairpin` into one `HairpinWedge` across
     barlines and measure repeats ([ADR-0078](0078-hairpins.md)), extending
     contiguous runs across viewport boundaries when needed.
2. **Score-writing edits on `ScoreDocument` (`src/app/src/score_document.hpp`)**:
   - `setDynamicAt(track, staff, measure, voice, beat, dynamic)` constructs a
     `core::Caret` at that position and executes `core::setDynamic()` as one
     undo step (`"Change dynamic"`), leaving history untouched when unchanged.
   - `setHairpinRange(track, staff, voice, firstMeasure, firstBeat, lastMeasure,
     lastBeat, hairpin)` updates `beat.effects.hairpin` across the inclusive
     beat range, collecting `core::ReplaceMeasure` commands only for changed
     measures and executing them as one undo step (`"Change beat effects"`).
   Both edits update notation and playback directly through the score.
3. **Painted lane item (`DynamicsLaneView`, `src/app/src/dynamics_lane_item.hpp`)**:
   Paint the top `kDynamicsMarkBand` (`18` px) notation strip with dynamic
   marks (`ppp`..`fff`) and crescendo/diminuendo wedges separated cleanly from
   marks, and paint horizontal level guides (`p`, `mf`, `f`), selection shading,
   velocity stalks (hollow heads for ghost notes, `>` / `^` chevrons above
   accented/marcato stalks, caret/selection/hover emphasis), and a live snapped
   preview line and badge during vertical drags. Repaint only on view, song,
   track, caret, selection, hover, drag, focus, size, or colour changes — never
   on playback cursor ticks.
   - Vertical drag on a stalk previews snapped dynamics without recording undo
     steps and commits one `setDynamicAt()` edit on release (`Escape` cancels).
   - Clicking a stalk without dragging places the score caret via
     `ScoreDocument::caretToNote()` and focuses the lane so `Up`/`Down` step the
     caret beat's dynamic by one `core::Dynamic` step.
   - Right-click or `Menu` opens a shared `AppMenu` in `LowerPanel.qml` offering
     checkable `Dynamic` (`ppp`..`fff`) and `Hairpin` (`Crescendo`, `Diminuendo`,
     `No hairpin`) actions that apply to the clicked wedge, the enclosing measure
     selection, or the clicked beat.

## Consequences

- Velocity, dynamics marks, and hairpins stay strictly synchronized between the
  score, playback, and the dynamics lane with no separate lane-only automation
  model.
- Future per-note velocity offsets (`docs/roadmap.md`, "A velocity of its own
  per note") can layer cleanly onto `VelocityStalk` and `DynamicsLaneView` without
  changing how dynamic marks and hairpins write into the score.
