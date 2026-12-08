# 0298. Volume and pan lanes in the lower panel

- Status: Accepted
- Date: 2026-12-07

## Context

[ADR-0265](0265-the-lower-panel.md) introduced the lower panel with a time
ruler, shared measure grid, and four lanes (`notes`, `dynamics`, `volume`,
`pan`), leaving the lanes' bodies empty. Volume and pan automation could be
edited only at the caret's beat via the mix popup ([ADR-0193](0193-volume-and-pan-changing-during-the-song.md)),
and clicking a change dot on the song panel's overview strip opened that
popup rather than opening an interactive automation lane.

At the same time, lane names and command identifiers were listed separately in
`LowerLanes`, `Main.qml`'s Lower panel submenu, and `src/cli/src/app_commands.cpp`,
with `LowerLanes::first()` and `smallest()` special-casing index `0`.

## Decision

1. **Pure geometry and placement (`src/app/src/mix_lane.hpp`)**: Compute the
   clipped polyline, visible change points, hit testing, and zoom-aware grid
   snapping (`mixLanePlaceAt()`, snapping from `pulseLength()` down to `1/16`
   while steps remain at least 24 px wide) over the played sequence in the
   visible `TimeWindow`. Geometry visits only the binary-searched visible
   played measures plus at most one incoming change before and one outgoing
   change after the viewport, using `core::changesIn` and `core::startValue`
   ([ADR-0297](0297-a-tracks-mix-changes-asked-and-settled-in-core.md)) with
   zero full-song copies. Repeated passes of the same written measure share the
   underlying change and reflect live `MixLaneDrag` previews across passes.
2. **Atomic edits on `ScoreDocument` (`src/app/src/score_document.hpp`)**: Add
   `setMixPoint()`, `moveMixPoint()` (using `withMovedMix()`),
   `removeMixPoint()`, and `setCaretTrack()`. Each committed edit executes one
   undoable command (or no-ops when unchanged) and resequences playback on the
   live player without relayout or interrupting playback.
3. **Painted lane item (`MixLaneView`, `src/app/src/mix_lane_item.hpp`)**: Draw
   each visible `"mix"` lane in C++ (`QQuickPaintedItem`) using the caret
   track's hue (`Theme.trackHue`), solid dots for sudden changes and ringed
   hollow dots for gradual ramps, and a value pill while hovering or dragging.
   Clicks add points, drags preview at 60 fps and commit one undo step on
   release, `Escape` cancels a drag, `Delete`/`Backspace`/`G`/`Left`/`Right`
   edit or step selection, and right-click or `Menu` opens a shared context
   menu in `LowerPanel.qml`. `MixLaneView` repaints only when the time window,
   song, caret track, hover, selection, drag, size, or theme changes, never
   on playback cursor ticks.
4. **Song panel integration (`SongPane.qml`, `Main.qml`)**: Clicking a dot or
   the small lane strip in `SongPane.qml` emits `mixLaneRequested(track,
   parameter, measure)`, switching the caret track, revealing and opening the
   matching lower panel lane, and scrolling the time axis to the point's
   measure when a dot was chosen. The song panel keeps its track faders, and
   the caret popup stays reachable from the Edit menu.
5. **Single declaration of lane kinds (`LowerLanes`)**: Replace the parallel
   lane lists with one `LaneSpec` table (`kLanes`) in `lower_panel.cpp`
   exposing `CommandSuffixRole` (`"commandSuffix"`) and `KindRole` (`"kind"`),
   instantiating `lowerPanelMenu` dynamically in `Main.qml` via `Instantiator`,
   matching `panel.lane*` in `src/cli/src/app_commands.cpp`, and removing
   index-0 special-casing from `LowerLanes::first()` and `smallest()`.

## Consequences

- Volume and pan automation can be drawn, dragged, toggled between sudden and
  gradual, and removed directly along the played timeline as one undo step
  each and heard immediately during playback.
- Adding another lower-panel lane kind only requires extending the `kLanes`
  table in `lower_panel.cpp` and handling its `"kind"` in `LowerPanel.qml`.
