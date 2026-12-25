# 0384. Synchronized live and offline recording playback engine

- Status: Accepted; the slot handover amended by [ADR-0403](0403-one-slot-handover-to-the-audio-thread.md); the seek handover of §1 amended by [ADR-0409](0409-the-recordings-seeks-served-by-its-stream.md)
- Date: 2026-12-09

## Context

Ghostnote's Milestone 6 ("Playing along with the song's recording") combines three lower-level audio primitives:

- [ADR-0380](0380-recording-stream-and-peaks.md): `RecordingReader` (chunked seekable file decoding) and `RecordingStream` (dedicated background decode worker + lock-free 3-slot stereo ring buffer).
- [ADR-0381](0381-recording-sync-map.md): `RecordingSyncMap` (`noexcept`, zero-allocation mapping from score playback time and speed to recording time, stretch rate, and fine-tuning semitones).
- [ADR-0382](0382-recording-stretcher.md): `RecordingStretcher` and `RecordingStretchDriver` (Signalsmith Stretch wrapped behind a PIMPL with preallocated STFT/scratch buffers and drift-free fractional phase tracking).

Playing an external recording in lockstep with score playback and offline rendering requires one cohesive coordinator (`RecordingPlayback`) that:

1. Drives both **live audio callbacks** (`RecordingStream`) and **deterministic offline renders** (`RecordingReader`) through the exact same sync, stretch, discontinuity, and gain pipeline so exports match real-time playback cleanly.
2. Strictly obeys Ghostnote's real-time audio contract on `renderLiveBlock()`, `reset()`, `setVolume()`, `setMuted()`, `setReferenceA4Hz()`, and queries—no heap allocations, mutex locks, condition-variable calls, exceptions, or I/O (`[[clang::nonblocking]]` / `RealtimeSanitizer` clean).
3. Adapts recordings at differing sample rates (for example `44100 Hz` recordings rendered at `48000 Hz` output) without duration drift or unintended pitch shifts, while applying A4 fine tuning (`[415, 466]` Hz) and Speed Trainer speed changes.
4. Smoothly handles pre-downbeat count-in silence, EOF tails, mute/volume transitions, and discontinuous seeks or A-B loop wraps without audible clicks or step discontinuities.

## Decision

### 1. Threading contract and lock-free seek handover

- **Control thread**: construction, destruction, `configure()`, `setSyncMap()`, `servicePendingSeek()`, and `seekStream()`.
- **Audio thread (`noexcept`, `[[clang::nonblocking]]` safe)**: `renderLiveBlock()`, `reset()`, `setVolume()`, `setMuted()`, `setReferenceA4Hz()`, `pendingSeekFrame()`, and read-only state queries.
- Because `RecordingStream::seek()` (ADR-0380) acquires `controlMutex_` and `wakeMutex_` and signals `wakeCv_`, calling it directly from `renderLiveBlock()` would violate RealtimeSanitizer. Instead, whenever `renderLiveBlock()` detects a backward jump or a forward jump exceeding buffered frames, it:
  1. Resets the stretcher and fractional driver, engages click-free fade-out/crossfade smoothing, and outputs silence while awaiting the new position.
  2. Publishes the target source frame through lock-free atomics (`pendingSeekFrame_` / `pendingSeekPending_`), which `servicePendingSeek(RecordingStream&)` claims and dispatches on the control thread.
- Short forward jumps that fall within frames already buffered in `RecordingStream` (up to `maxInputFrames`) are skipped lock-free via `readStereo()` without requesting a worker seek.
- **Sync map updates (`setSyncMap()`)** use a preallocated 3-slot handover (`publishedSlot_` + `audioSlot_` with `seq_cst` pin confirmation, mirroring `RecordingStream`) so the control thread can swap in an updated `RecordingSyncMap` while audio is running without locks or audio-thread deallocation.

### 2. Multi-rate adaptation and fine tuning

- `RecordingStretcher` is configured at `outputSampleRate` in stereo.
- When `sourceSampleRate / outputSampleRate` lies within `[0.55, 1.8]` (covering `44100 <-> 48000`, `32000 <-> 48000`, and equal sample rates), `RecordingPlayback` drives `RecordingStretchDriver` at:

  ```text
  inputRatio = clamp(pos.stretchRate * (sourceSampleRate / outputSampleRate),
                     kMinStretchSpeedRatio, kMaxStretchSpeedRatio)
  ```

  Because Signalsmith Stretch preserves discrete-time normalized frequency (`cycles / sample`), rendering `sourceSampleRate` samples into `outputSampleRate` output would otherwise shift pitch by `12 * log2(sourceSampleRate / outputSampleRate)` semitones. Adding that compensation term to the active A4 fine-tuning shift keeps `44100 Hz` recordings rendered at `48000 Hz` exact in both duration and fundamental pitch.
- For extreme sample-rate ratios outside `[0.55, 1.8]` (where rate compensation plus tuning could exceed `RecordingStretcher`'s `[-12, 12]` semitone clamp), a preallocated linear pre-resampler converts source chunks to `outputSampleRate` before `RecordingStretcher`, preserving exact pitch and stretch bounds across the full `1000..384000 Hz` range without audio-thread allocations.
- Mono offline sources (`channels == 1`) expand equally to left and right; stereo (`channels == 2`) maps directly; multi-channel (`channels >= 3`) downmixes using the same normalization rule as `RecordingStream` (`recording_stream.cpp`) so live and offline mixes agree.

### 3. Latency compensation and priming convention

- `RecordingPlaybackConfig::compensateLatency` defaults to `true` so recording playback stays aligned with zero-latency synthesized score tracks.
- Starting from target source frame `F_sync` (`round(pos.recordingSeconds * sourceSampleRate)`):
  1. **Analysis history (`inputLatencyFrames()`)**: read `L_in` frames forward from `F_sync` (accumulated across blocks if a live ring holds fewer buffered frames, zero-padded past EOF) and feed them into `RecordingStretcher::seek()`. This places the STFT analysis center at `F_sync` without requiring source frames prior to `F_sync`.
  2. **Synthesis pre-roll (`outputLatencyFrames()`)**: advance `RecordingStretcher::process()` for `L_out` discarded output frames, consuming the corresponding fractional input frames via `RecordingStretchDriver` (zero-padded past EOF).
  3. **Steady playback and EOF draining**: once primed, `logicalSyncFrame_` tracks the output-aligned source position so continuous playback drains buffered STFT windows smoothly past source EOF until `pos.recordingSeconds >= recordingDurationSeconds`.
- Setting `compensateLatency = false` skips the `L_in` / `L_out` pre-roll for callers that prefer raw uncompensated stretcher latency.

### 4. Continuity, de-clicking, and gain smoothing

- `setVolume()` clamps to `[0.0, 2.0]` (NaN -> `0.0`), `setMuted()` toggles target gain between `0.0` and `volume`, and `setReferenceA4Hz()` clamps to `[kMinReferenceA4Hz, kMaxReferenceA4Hz]`. All three store relaxed atomics and are safe from any thread.
- Gain changes ramp linearly sample-by-sample over `rampSeconds` (default `5 ms`, `240` frames at `48 kHz`).
- (Amended 2026-12-25) Where the song stops playing (a pause, a stop, the song's end, the end of an exported range) `RecordingPlayback::stop()` brings the last output to silence over the same `5 ms`; the player and the offline renderer had cut it in one sample. The player goes on rendering until that fade is out, late by the master chain's latency, and a jump no longer empties the line that holds what goes past the master. An export fades in its tail, or, when the tail is shorter than the fade, before the file's end, whose length does not change.
- Discontinuities beyond `discontinuityToleranceFrames` (default `256` frames) or backward jumps reset the stretcher and fractional driver, engage a `5 ms` fade-in from `0.0`, and crossfade any previous non-zero output tail over `5 ms` so seek, A-B loop, repeat/jump, count-in, and EOF boundaries produce zero step clicks.
- Outside active bounds (`!pos.active`, `pos.recordingSeconds < 0`, or `pos.recordingSeconds >= recordingDurationSeconds`), `RecordingPlayback` emits silence (ramping down any prior output tail without issuing seeks during count-in/pre-roll). Sub-block entry across `0.0 s` and sub-block fade-out into `recordingDurationSeconds` keep start and end boundaries sample-accurate regardless of callback block size.
- **Amended 2026-12-25.** A chunk also ends where the sync map's next piece starts (`RecordingSyncMap::nextPiece()`: a played measure, or a part of one between pins), so a repeat, a jump or a change of rate inside a block is heard on its own frame instead of at the next chunk, up to 43 ms late and past the hit on the downbeat. At the recording's own rate a render gives the same samples whatever the size of its blocks; stretched, the stretcher still answers slightly differently to blocks of other sizes. Live, a jump back still waits, silent, for the stream's worker to serve the seek (ADR-0409).

## Consequences

- `Player` and `OfflineRenderer` integration can share a single `RecordingPlayback` implementation across real-time callbacks and headless renders/exports with identical pitch, timing, and sync semantics.
- Audio-thread execution remains strictly `noexcept`, lock-free, and allocation-free (`RealtimeSanitizer` and `ThreadSanitizer` clean), while `RecordingStream` retains its existing control-thread `seek()` contract.
- A `RecordingPlayback` instance reserves roughly `1.35 MiB` at `48 kHz` (`~1.05 MiB` in `RecordingStretcher` plus planar scratch buffers), allocated once in construction/`configure()`.
