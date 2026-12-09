# 0378. Interactive fretboard and keyboard view in the lower panel

- Status: Accepted
- Date: 2026-12-09

## Context

[ADR-0377](0377-fretboard-keyboard-view.md) introduced the headless model, change-tracked snapshot (`InstrumentSnapshot`), layout geometry, and hit-testing for the fretboard and keyboard visualizations in `ghostnote_app_view`. Milestone 6 requires presenting this visualization inside the lower panel alongside the `Tracks` and `Piano roll` tabs, supporting click-to-toggle note editing, audio auditioning, persisted `"Show"` options, and zero redundant repaints during playback and caret navigation.

## Decision

1. **Painted Qt Quick item (`InstrumentView` in `src/app/src/instrument_view_item.{hpp,cpp}`)**:
   - Expose `InstrumentView` (`QML_NAMED_ELEMENT(InstrumentView)`) as a `QQuickPaintedItem` registered on the Qt Quick application target (`ghostnote`).
   - Read `core::Song` directly from `ScoreDocument::song()` (for immediate stopped edit feedback) and `audio::Sequence` directly from `TimeAxis::sequence()` (sharing `std::shared_ptr<const audio::Sequence>` without copying musical data, caching `maxNoteDuration()` once per sequence).
   - Compare the newly built `InstrumentSnapshot` against the previous snapshot (`next == snapshot_`) on every signal (`songChanged`, `songReplaced`, `caretChanged`, `axis->timeChanged`, `playSeconds`, `playing`, `optionsState`). Skip `update()` completely when the visible snapshot and geometry-affecting layout flags (`leftHanded`) are unchanged.
   - Paint fretboard surfaces, graduated strings, inlay dots, fret numbers, capo bar, open-string pitch labels, scale/chord overlays, other-track markers, upcoming-note outlines, active-note badges (including dead-note crosses and fingerings/labels), and keyboard white/black keys using `Theme` colours so light, sepia, dark, and high-contrast themes stay crisp.

2. **Single-undo-step note toggling (`CaretEditor::toggleInstrumentNote`)**:
   - Add `CaretEditor::toggleInstrumentNote(int string, int fret, int midi)` operating through `runEntry()` and `core::ReplaceMeasure` so clicking a fretboard position or keyboard key adds, replaces (one note per string on fretted beats, or adds to a chord on unfretted beats), or removes the matching note as a single undoable step while preserving measure duration, key-signature pitch spelling, dynamic inheritance (`core::dynamicAt`), note sorting, and tie invariants.
   - Treat percussion tracks and repeated measures safely as no-ops.

3. **Non-intrusive audio audition (`AudioController::auditionMidi`)**:
   - Add `AudioController::auditionMidi(int midiKey)` to sound a short (`0.18` s) preview tone at the 12-TET frequency of `midiKey` through `OutputDeviceSession::playTone()` without altering the transport's test-tone `playing` state or timer, and ignoring requests while the score is playing.

4. **Lower panel tab, deep-on-demand `"Show"` menu, and persistence**:
   - Add the `"Fretboard"` / `"Keyboard"` tab (`"instrument"`, labelled dynamically from `CaretEditor::caretFretted`) to `LowerPanel.qml` inside a lazy `Loader`, keeping the tool row compact enough to fit Ghostnote's narrowest 760 px window alongside `Tracks`, `Piano roll`, `"Show"`, and `Close`.
   - Expose `"Show"` (`Next notes`, `Other tracks`, `Left-handed neck`, `Labels`, `Overlay`) via an `AppMenu` bound to `LowerLanes::instrumentOptions`, encoded into `LowerLanes::state()` under `;inst=<encoded>` only when non-default, and allow `"instrument"` in `WindowState::lowerTab`.

## Consequences

- Opening the lower panel incurs no `InstrumentView` construction or repaint cost until the user switches to the `Fretboard` / `Keyboard` tab.
- Playback across held notes or rests, and moving the caret across strings on the same beat, trigger zero redundant `InstrumentView::paint()` calls.
- Click-to-toggle note editing and `"Show"` display preferences work seamlessly across undo/redo, track switching, and session restart.
