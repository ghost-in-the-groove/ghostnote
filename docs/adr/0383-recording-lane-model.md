# 0383. Lower-panel recording waveform lane geometry and sync-point interaction

- Status: Accepted
- Date: 2026-12-09

## Context

Ghostnote's Milestone 6 ("Playing along with the song's recording") displays an attached external recording's waveform inside the lower panel alongside the piano roll and mix/effect lanes ([ADR-0265](0265-the-lower-panel.md)). [ADR-0380](0380-recording-stream-and-peaks.md) builds compact quantized peak buckets (`RecordingPeaks`) and sorted onset timestamps (`detectRecordingAttacks()`), while [ADR-0381](0381-recording-sync-map.md) provides `RecordingSyncMap` and `suggestSyncPointNear()`.

Rendering and interacting with that waveform in the lower panel needs a pure C++ model in `ghostnote_app_view` (free of `Qt6::Quick`, matching [ADR-0298](0298-volume-and-pan-lanes-in-the-lower-panel.md)) that:

1. Resamples `RecordingPeaks` onto the panel's `TimeWindow` in `O(visible pixels)` bounded time regardless of recording length, automatically honoring Speed Trainer practice speeds, repeats, jumps, and tempo ramps through `RecordingSyncMap`.
2. Projects both explicit sync anchors and unpinned played measure boundaries (`RecordingSyncMarker`), as well as visible detected attack ticks (`RecordingAttackTick`), without copying `core::Song` or `RecordingPeaks`.
3. Previews live sync-point drags (`RecordingLaneDrag`) by adjusting a small scratch sync-point vector, offering optional non-binding attack-snap suggestions (`snapRecordingTargetSeconds()`) and intuitive peak-to-downbeat alignment math (`computeDraggedSyncSeconds()`).

## Decision

1. **Pure C++ headless model in `ghostnote_app_view` (`src/app/src/recording_lane.{hpp,cpp}`)**:
   - Keep `RecordingWaveColumn`, `RecordingSyncMarker`, `RecordingAttackTick`, `RecordingLaneDrag`, `RecordingLaneGeometry`, and all geometry/hit-test functions independent of `Qt6::Quick` and QML so unit tests verify every path without creating a window.
2. **O(visible pixels) waveform resampling (`recordingLaneGeometry()`)**:
   - Walk visible horizontal pixel columns across `[0, window.width)` at a `1 px` step (widening the step proportionally when `window.width > 4096` to bound column count).
   - Convert `window.seconds(px) / sequence.speed()` to `Sequence` seconds so Speed Trainer speeds keep the panel's written-tempo axis aligned with the recording's timeline, query `RecordingSyncMap::at()`, and skip inactive columns before recording frame `0` or past the recording/song end.
   - Guard repeat and jump boundaries using `Sequence::playedMeasureAt()` and `Sequence::jumpAfter()` so a single pixel crossing a repeat or coda jump never folds skipped measures' peaks.
   - Aggregate `[b0, b1]` over `RecordingPeaks::buckets` using `std::clamp`, normalize `[-127, 127]` to `[-1.0, +1.0]`, and map `+1.0` to `kRecordingLanePad`, `0.0` to `height * 0.5`, and `-1.0` to `height - kRecordingLanePad` with `bottomY >= topY`.
3. **Sync markers and attack ticks**:
   - Binary-search `Sequence::measures()` for the visible `[window.start, window.end()]` range and emit a `RecordingSyncMarker` for each visible played measure downbeat (plus a pinned marker at the song end when `song.measureCount()` is anchored and visible), distinguishing explicit sync anchors (`pinned = true`) from inferred measure boundaries (`pinned = false`).
   - Binary-search sorted `attackSeconds` across each visible played segment's recording interval (preventing duplicates at seamless measure boundaries), project matched timestamps back to `TimeWindow` pixel coordinates, and flag `suggested = true` on ticks matching `drag->snappedAttackSeconds`.
4. **Zero-copy drag preview, non-binding snap, and hit-testing**:
   - When `drag != nullptr`, update `drag->measure`'s anchor in a small local scratch vector of `RecordingSyncPoint`s (normalized identically to `RecordingSettings::normalizeSyncPoints()`) and construct `RecordingSyncMap` on that scratch vector without copying `core::Song` or `audio::RecordingPeaks`.
   - `computeDraggedSyncSeconds()` shifts the anchor by `std::max(0.0, anchorOriginalRecSeconds + (pointerSeqSeconds - anchorOriginalSeqSeconds) * localStretchRate)` so dragging a measure handle onto a visible waveform peak pulls that exact peak onto the measure's downbeat.
   - `snapRecordingTargetSeconds()` converts `snapRadiusPx` into recording seconds at the local rate (`(snapRadiusPx / window.pixelsPerSecond) * localRate`) and delegates to `audio::suggestSyncPointNear()` so attack snapping remains optional and never forced.
   - `hitRecordingSyncMarker()` returns the index of the closest marker horizontally within `radiusPx`, breaking exact distance ties in favor of pinned anchors.

## Consequences

- Waveform geometry, marker placement, attack projections, and drag previews execute in `O(visible pixels + log M + log A)` time with zero copies of `Song` or `RecordingPeaks`.
- Follow-up UI items and document undo commands can integrate `RecordingLaneGeometry` and `RecordingLaneDrag` directly without duplicating `RecordingSyncMap` math in QML.
