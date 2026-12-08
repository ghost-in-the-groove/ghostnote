# 0377. Fretboard and keyboard view model and geometry

- Status: Accepted
- Date: 2026-12-08

## Context

Ghostnote's roadmap (Milestone 6, "The fretboard and the keyboard") calls for showing the caret track's sounding notes on an interactive instrument fretboard (for fretted tracks) or keyboard (for pitched tracks without strings) inside the lower panel alongside the piano roll. The view must:

- stay as light as the piano roll ([ADR-0265](0265-the-lower-panel.md), [ADR-0300](0300-the-piano-roll-notes-lane.md)), reading directly from `core::Song` when stopped and from the `audio::Sequence` that playback already holds during playback, without copying musical state into UI objects;
- repaint only when the sounding notes, track metadata, or display options actually change, never on every animation frame while playback advances across held notes or rests;
- support fretted tunings (including mid-song tuning changes, [ADR-0201](0201-tuning-changes-mid-song.md)), capo positions, left-handed orientation, scale/chord overlays, note-name and scale-degree labels, upcoming-note preview, and ghost notes from other tracks, with persisted `"Show"` options;
- map pointer clicks back to exact `(string, fret, midi)` positions or piano MIDI pitches for click-to-edit score entry and auditioning.

## Decision

1. **Pure C++ headless model and geometry in `ghostnote_app_view` (`src/app/src/instrument_view.{hpp,cpp}`)**:
   - Keep all snapshot extraction, overlay/label calculation, fretboard and keyboard layout math, and hit-testing free of `Qt6::Quick` and QML so unit tests exercise every path without creating a window (`tests/app/test_instrument_view.cpp`).
   - Resolve `InstrumentViewKind` from the caret track: `None` for out-of-range or percussion tracks/staves, `Fretboard` when the track has a fretted staff (using `Staff::tuningAt()` at the active measure and `Staff::capo()`, keeping `openStringMidis` un-capoed so `capo` is never double-counted), and `Keyboard` for all other pitched tracks.

2. **Single-snapshot value equality for change-tracked repaints**:
   - Represent the entire visible state of the instrument view at a point in time as one value type, `InstrumentSnapshot`, with defaulted `operator==`.
   - `CaretPlace` intentionally omits `core::Caret::string` so moving the caret between strings on the same beat does not produce spurious snapshot diffs unless the displayed state changes.
   - The QML item can hold the previous `InstrumentSnapshot` and trigger `update()` only when the newly extracted snapshot differs (`next != current_`), preventing redundant repaints on animation frames where the sounding notes and options have not changed.

3. **O(log N) playback lookup and bounded stopped lookup**:
   - When `playSeconds` is present and `sequence` is non-null with notes, binary-search `audio::Sequence::notes()` (`std::ranges::upper_bound` on `PlayedNote::start <= t`) and scan only a bounded lookback window (or the sequence's cached `maxNoteDuration` when supplied) to collect sounding notes `[start, end)` without scanning the full song. Resolve `fret`, `finger` (`core::Finger`), and `dead` flags back to the written note via `core::repeatSource()`, falling back to computed capo-relative frets when a written `FretPosition` is absent.
   - For `showNextNotes` during playback, use the same `upper_bound` cursor to find the earliest `PlayedNote::start > t` on `caret.track` and collect all notes sharing that onset (`< 1e-6` s).
   - When stopped (`!playSeconds`), read the caret beat directly (including tied notes sounding on that beat), scan forward in the voice across measure boundaries if needed for `showNextNotes`, and inspect only the active measure across other non-percussion tracks at the caret beat's onset for `showOtherTracks`.

4. **Logarithmic fretboard geometry, capo/left-handed support, and keyboard hit-testing**:
   - Place physical fret wires `0..fretCount` across the neck using normalized 12-TET spacing $1 - 2^{-f/12}$, preceded by an open-string nut zone and evenly spaced string lines `1..stringCount` (top-to-bottom). Mark standard inlay frets (`3, 5, 7, 9, 12` double, `15, 17, 19, 21, 24`) and the `capo` slot when `capo > 0`.
   - Support `leftHanded` by mirroring all horizontal coordinates (`boardRect`, `nutRect`, `capoRect`, `fretX`, `fretSlots`, `inlays`) across `width`.
   - Map hits in `hitFretboard()` to capo-relative frets (`0` at the open nut zone or the `capo` slot itself, `std::nullopt` behind a capo `1 <= f < capo`, `f - capo` beyond it) matching `Staff::frettedNoteAt()`, clamped to `[0, core::Tuning::kMaxFret]` and MIDI `0..127`.
   - Lay out white and black keys across `C2..C6` (`36..84`) by default, expanding by octave to cover active, upcoming, or other-track notes within the 88-key piano range `A0..C8` (`21..108`), and check black keys before white keys in `hitKeyboard()`.

5. **Scale/chord overlays, labels, and persisted options**:
   - Compute `Scale` highlights from the active measure's `core::KeySignature` (`Major` / `Minor` intervals from tonic) and `Chord` highlights from the latest `Beat::chord` on or before the current position using `core::splitChordName()` (supporting common triads, sevenths, extensions, alterations, suspensions, power chords, and slash bass notes).
   - Spell pitch-class labels without octaves via `KeySignature::spell()` (`NoteNames`) or chromatic scale degrees relative to the key tonic (`ScaleDegrees`, adapting `♯4`/`♭5` to the key signature's accidental direction).
   - Persist `"Show"` toggles (`showNextNotes`, `showOtherTracks`, `labelMode`, `overlayMode`, `leftHanded`) via `InstrumentViewOptions::encode()` / `decode()` in a compact semicolon-separated `key=value` format matching `LowerLanes::state()`, safely ignoring unknown or malformed tokens.

## Consequences

- `ghostnote_app_view` gains a self-contained, testable C++ model and geometry layer for both instruments with zero `Qt6::Quick` or window dependencies.
- Follow-up UI integration in `LowerPanel.qml` and `WindowState` can bind a single `QQuickPaintedItem` to `InstrumentSnapshot` equality and `InstrumentViewOptions` persistence without duplicating musical rules in QML.
