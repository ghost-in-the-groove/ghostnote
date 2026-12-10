# 0380. Streaming recording playback ring, waveform peaks, and attack detection

- Status: Accepted; the slot handover amended by [ADR-0403](0403-one-slot-handover-to-the-audio-thread.md); `seek()` amended by [ADR-0409](0409-the-recordings-seeks-served-by-its-stream.md)
- Date: 2026-12-09

## Context

Ghostnote's Milestone 6 ("Playing along with the song's recording") plays an external audio recording (WAV, FLAC, MP3, or Ogg Vorbis) alongside the score. `readRecording()` in `ghostnote_audio_sndfile` ([ADR-0251](0251-audio-files-encoded-and-decoded-through-libsndfile.md)) decodes a whole file into RAM, which does not scale to full-length songs or real-time audio callbacks.

The audio subsystem therefore needs:

1. Chunked disk decoding on a background worker feeding a preallocated lock-free ring buffer that the audio thread reads without allocations, mutexes, condition variables, or syscalls (`rtsan` and `tsan` clean).
2. A compact waveform peak summary cached beside or keyed to the recording, paired with a SHA-256 content hash so relocated audio files can be matched by content without copying audio into `.ghost` files.
3. A streaming onset/attack detector that suggests candidate beat/sync timestamps without loading whole files into memory.
4. A clear licence choice for pitch-preserving time stretching in the subsequent playback integration slice.

## Decision

1. **Chunked `RecordingReader` and libsndfile streaming backend**:
   - Define `RecordingInfo` and the abstract `RecordingReader` interface (`info()`, `seek(frame)`, `readFrames(dstInterleaved, maxFrames)`) in `ghostnote_audio` (`src/audio/include/ghostnote/audio/recording_stream.hpp`), keeping libsndfile out of `ghostnote_audio`.
   - Implement `openRecordingStream(path)` in `ghostnote_audio_sndfile` using `sf_seek()` and `sf_readf_float()`, validating sample rates (`1000..384000 Hz`), channel counts (`1..32`), non-negative frame counts, and finite decoded samples.
   - `readRecording()` shares the same sample-rate, channel-count, finite-sample, and 64M-sample decoding limits.

2. **Lock-free 3-slot SPSC ring and seek generation protocol (`RecordingStream`)**:
   - `RecordingStream` allocates three stereo ring slots (`capacity_` rounded up to a power of two, default `65536` frames, clamped to `[4096, 4M]`) and the worker's decode scratch buffer once in the constructor before launching the worker thread. Mono sources expand equally (`L = R`) and multi-channel sources downmix cleanly to stereo on the worker thread.
   - A packed 64-bit atomic `published_` (`(generation << 2) | slotIdx`) and `audioSlot_` (`0..2` or `kNoSlot`) coordinate lock-free slot handovers on seek without blocking either thread:
     - `seek(frame)` (control thread) clamps `frame`, updates `seekTarget_`, increments `requestedGen_`, and wakes the worker via `wakeCv_`.
     - The worker prepares any new seek in a slot that is neither the currently published slot nor `audioSlot_` (pinned by the audio thread via `seq_cst` double-check). Because three slots exist for at most two pinned references, a free slot is always available without waiting for the audio thread.
     - After pre-filling up to `prefillFrames_` (or hitting EOF/error), the worker checks that no newer `requestedGen_` superseded it and publishes `(reqGen, nextSlot)` with `seq_cst`.
     - On steady refills, the worker tops up `slots_[activeSlot]` whenever `capacity_ - (writePos - readPos) >= chunkFrames_`, sleeping on `wakeCv_` with a short `1 ms` timeout while space is below a chunk and indefinitely once EOF is reached.
   - Audio-thread methods (`readStereo()`, `framePosition()`, `endOfStream()`, `ready()`, `available()`, `underruns()`, `hasError()`) are `noexcept` and touch only lock-free atomics and preallocated buffers—never allocating, locking, notifying condition variables, or calling OS I/O—keeping them clean under both RealtimeSanitizer and ThreadSanitizer. `readStereo()` loads `slot.eof` before `slot.writePos` so any observed EOF sees the final frame count.

3. **Compact peak sidecar (`GNPK0001`), SHA-256 hash, and streaming attack detection**:
   - `recordingFileSha256(path)` computes the standard 256-bit SHA-256 digest using a self-contained implementation streaming in `64 KiB` chunks so `ghostnote_audio` remains free of third-party crypto dependencies.
   - `computeRecordingPeaks(reader, sha256, framesPerBucket)` streams `reader` from frame `0` in `4096`-frame chunks, folding channels into min/max floats clamped to `[-1, 1]` and quantized symmetrically to `std::int8_t` (`[-127, 127]`), yielding `2 bytes` per bucket (`PeakPair`).
   - `writeRecordingPeaks()` and `readRecordingPeaks()` persist a little-endian `GNPK0001` binary file atomically via temporary file + `rename` with a `68`-byte header (`magic`, `version`, `sampleRate`, `framesPerBucket`, `totalFrames`, `sha256`, `bucketCount`). `readRecordingPeaks()` validates bounds (`kMaxPeakBuckets = 16,777,216`) and checks exact file length (`68 + 2 * bucketCount`) before allocating `buckets`.
   - `detectRecordingAttacks(reader, options)` streams `reader` in ~`10 ms` hops over a small sliding window (`17` hops), combining broadband RMS and pre-emphasized transient energy via log-compressed flux (`log1p(20 * rms)`) against an adaptive local mean threshold and `minGapSeconds` refractory spacing, returning sorted onset timestamps in seconds.

4. **Time-stretch library choice (recorded for follow-up playback integration)**:
   - Ghostnote is licensed under `AGPL-3.0-or-later`.
   - Comparing the two candidate C++ pitch-preserving time-stretch libraries named on the roadmap:
     - **Rubber Band** (`GPL-2.0-or-later` / commercial): licence-compatible with `AGPL-3.0-or-later` only when distributed under GPL/AGPL terms as a full build dependency with external build/packaging setup.
     - **Signalsmith Stretch** (`MIT`): permissive licence with no copyleft constraints, header-only C++ integration, and straightforward embedding without third-party build-system complications.
   - Follow-up pitch-preserving playback PRs will integrate **Signalsmith Stretch** (`MIT`) and benchmark its CPU and memory cost in `docs/performance.md`.

## Consequences

- Multi-minute WAV, FLAC, MP3, and Ogg Vorbis recordings stream in roughly `1.5 MiB` of preallocated ring memory regardless of file duration.
- Peak sidecars stay compact (`2 bytes` per `256`-frame bucket, ~`225 KiB` for 10 minutes at 48 kHz) and resist truncated or oversized headers.
- Audio-thread consumers (`readStereo()`, transport status queries) avoid locks, allocations, and condition-variable calls, satisfying RealtimeSanitizer and ThreadSanitizer checks cleanly.
- `RecordingStream` and `RecordingReader` decouple disk streaming from future time-stretch and sync-point player integration.
