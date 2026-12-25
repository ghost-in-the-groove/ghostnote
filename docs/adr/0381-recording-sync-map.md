# 0381. Recording sync map, speed/tuning rate solver, and hash-based relocation

- Status: Accepted; amended by [ADR-0392](0392-recording-sync-map-asked-one-way.md) and on 2026-12-25 (recordings that follow the play order, below)
- Date: 2026-12-09

## Context

Ghostnote's Milestone 6 ("Playing along with the song's recording") plays an external audio recording alongside the score. [ADR-0380](0380-recording-stream-and-peaks.md) provides chunked disk decoding, a lock-free playback ring (`RecordingStream`), a SHA-256 content hash (`recordingFileSha256()`), compact waveform peaks, and a streaming onset detector (`detectRecordingAttacks()`).

Connecting that stream to score playback requires:

1. A deterministic solver mapping written-measure anchor points `[(measure, recordingSeconds)]` onto any played `Sequence` — automatically handling repeats, alternate endings, D.C./D.S./Coda jumps, gradual tempo changes, fermatas, and Speed Trainer speed scaling without duplicating sequencer logic.
2. `noexcept`, zero-allocation `O(log N)` lookup of recording position, stretch rate, and fine tuning shift at any score playback time, plus inverse score-time lookup for waveform seeking.
3. Non-throwing relocation of moved or renamed recording files using the stored SHA-256 content digest without copying audio bytes into `.ghost` files.
4. Non-binding beat/attack snap suggestions near user-placed sync points.

## Decision

1. **Written-measure timeline `W[0..measureCount]` at 100 % speed**:
   - `RecordingSyncMap` takes the written cumulative boundary times `W[0..measureCount]` from `core::TempoMap::measureStarts()` (ADR-0388), the walk `Sequence` makes, in one linear pass at `100 %` speed from `Song::startTempo()`, `MeasureHeader::tempoChanges` (including gradual accelerando/ritardando ramps integrated with `core::rampSeconds`), `MeasureHeader::timeSignature`, and `Song::fermataHolds()`, matching `Sequence` at `speed = 1.0` with zero dependency on the active practice speed.

2. **Piecewise anchor solver `R[0..measureCount]`**:
   - `RecordingSyncPoint` pairs a 0-based written measure boundary (`0 <= measure <= song.measureCount()`) with a non-negative `recordingSeconds` timestamp.
   - `RecordingSettings::normalizeSyncPoints()` keeps finite non-negative timestamps, sorts stably by `measure` while keeping the latest entry on duplicate measures, and drops any entries whose timestamps are not strictly increasing.
   - `RecordingSyncMap` filters normalized anchors to `measure <= song.measureCount()` and solves piecewise recording boundary times `R[0..measureCount]` and per-measure scales `scaleOfMeasure[0..measureCount - 1]`:
     - **0 anchors**: `R[m] = W[m]`, `localScale = 1.0`.
     - **1 anchor `(m0, t0)`**: `R[m] = t0 + (W[m] - W[m0])`, `localScale = 1.0`, aligning the anchored downbeat and letting the written tempo map control the rest of the song.
     - **2+ anchors**: linear interpolation of `R(W)` between consecutive anchor boundaries `(m_k, t_k)` and `(m_{k+1}, t_{k+1})` (`localScale = (t_{k+1} - t_k) / (W[m_{k+1}] - W[m_k])`), preserving written tempo ratios within multi-measure spans and extrapolating linearly at `scale = 1.0` before the first anchor and after the last anchor.

3. **Projection onto `Sequence::measures()`**:
   - Each `PlayedMeasure { measure, start, end }` in `sequence.measures()` projects to a segment with:
     - `seqStart = start`, `seqEnd = end`, `seqDuration = end - start`
     - `recStart = R[measure]`
     - `recDuration = (W[measure + 1] - W[measure]) * scaleOfMeasure[measure]`
     - `baseRate = (seqDuration > 0.0) ? (recDuration / seqDuration) : 1.0`
   - Because `Sequence` already embeds repeats, jumps, endings, gradual tempo ramps, fermatas, and Speed Trainer speed into `PlayedMeasure` bounds, every navigation and practice feature aligns automatically.

4. **Real-time `at()` and inverse `sequenceSecondsFor()`**:
   - `at(sequenceSeconds, playbackSpeed, recordingDurationSeconds)` is `noexcept` and allocation-free. For `sequenceSeconds < segments_.front().seqStart`, it extrapolates backwards from segment 0 using segment 0's `baseRate`; for `sequenceSeconds >= segments_.back().seqEnd`, it returns `active = false`; otherwise it locates the active segment via `std::upper_bound` in `O(log N)`.
   - `stretchRate` is computed as `baseRate * playbackSpeed` and clamped to `[0.125, 4.0]`.
   - `active` is `true` only when `sequenceSeconds < segments_.back().seqEnd`, `recordingSeconds >= 0.0`, and (`recordingDurationSeconds <= 0.0 || recordingSeconds < recordingDurationSeconds`).
   - `sequenceSecondsFor(recordingSeconds)` searches played segments in play order and returns the first matching `seqStart + ((recordingSeconds - recStart) / recDuration) * seqDuration`.

5. **Fine tuning (`referenceA4Hz -> semitones`)**:
   - `RecordingSettings::referenceA4Hz` is clamped to `[415.0, 466.0]` Hz (`kMinReferenceA4Hz..kMaxReferenceA4Hz`, spanning roughly one semitone below and above `440.0` Hz) and converted via `12.0 * std::log2(clampedReferenceA4Hz() / 440.0)`, reported in `RecordingSettings::tuningSemitones()` and `RecordingPosition::pitchSemitones`.

6. **Moved-file relocation and attack snap suggestions**:
   - `findRecordingFile(savedPath, expectedSha256, searchDirs, hashFn)` checks (1) `savedPath` directly, (2) `dir / savedPath.filename()` across `searchDirs`, and (3) a shallow scan (bounded to `1024` entries per directory) of `.wav`, `.flac`, `.mp3`, `.ogg`, and `.opus` files in `searchDirs` matching a non-zero `expectedSha256`. All filesystem operations use `std::error_code` and never throw.
   - `suggestSyncPointNear(attacks, recordingSeconds, maxDistanceSeconds)` binary-searches sorted onset timestamps in `O(log N)` for the closest attack within `maxDistanceSeconds` (default `0.15` s) as an optional, non-binding snap candidate.

7. **Recordings that follow the play order (amended 2026-12-25)**:
   - A backing track goes on through the repeats, and a Guitar Pro file pins each time a bar is played on its own, and places inside it. An anchor therefore says all of it: `core::RecordingSyncAnchor` is `(measure, occurrence, position, recordingSeconds)`, kept in the order of `core::anchoredBefore()` (measure, occurrence, position), and `audio::RecordingSyncPoint` is that same type.
   - `followsPlayOrder` in the attachment says how they are read. Off, the default and what points 1 to 3 describe: pinned by written measure, every time a measure is played plays the same piece of the recording, and an occurrence is not allowed. On, which the Guitar Pro import sets: the anchors are put on the song's play order and the recording runs on from one to the next, at its own speed before the first and after the last (from the start with none).
   - A pin on a time that is never played, or whose timestamp does not go on from the pin played before it, does nothing in the map but stays in the song: an edit of the repeats cannot make an attachment invalid, and undoing it gives the pin its place back. Measures that come and go move or drop a measure's pins together, whatever their occurrence and position.
   - A `.ghost` file writes `followsPlayOrder`, `occurrence` and `position` only when they are not the default, so a file from before opens as it was: first time, start of the measure, by written measure.
   - Pins given to the CLI (`--sync-point`) name written measures. In the recording lane a pin is set, moved and removed for the time of the measure clicked; removing one takes the pins inside that measure too.

## Consequences

- `RecordingSyncMap` decouples sync math from disk I/O, libsndfile, and time-stretch DSP so playback integration and UI sync lanes share one tested solver.
- Audio-thread or control-thread queries remain lock-free, `noexcept`, and free of heap allocations after `RecordingSyncMap` construction.
- Renamed or moved recordings relocate safely via SHA-256 content matching within bounded directory scans without blocking on huge folders.
