# 0382. Pitch-preserving recording time-stretching with Signalsmith Stretch

- Status: Accepted
- Date: 2026-12-09

## Context

Ghostnote's Milestone 6 ("Playing along with the song's recording") slows down or speeds up a song's reference recording in lockstep with the score without changing its pitch, and applies optional fine-tuning transposition (in semitones) for recordings that are not tuned to A4 = 440 Hz.

As established in [ADR-0380](0380-recording-stream-and-peaks.md), recording playback runs inside the real-time audio callback, which must never allocate, deallocate, lock mutexes, log, throw, or issue syscalls under `RealtimeSanitizer` (`rtsan`) and `ThreadSanitizer` (`tsan`). At the same time, Ghostnote is distributed under `AGPL-3.0-or-later`, so any third-party stretching library must be licence-compatible, clean to pin and verify by SHA-256 across Windows, macOS, and Linux, and isolated from Ghostnote's public headers and strict `-Werror` / `/WX` compilation flags.

## Decision

### 1. Library comparison: Signalsmith Stretch vs Rubber Band

| Criterion | Signalsmith Stretch (`1.4.0`) + Linear (`0.6.4`) | Rubber Band (`GPL-2.0-or-later`) |
|---|---|---|
| Licence | `MIT` | `GPL-2.0-or-later` (or commercial licence) |
| AGPL-3.0 compatibility | Unconditionally compatible with no additional copyleft obligations | Compatible only under GPL/AGPL terms with full library build and distribution |
| Integration | Header-only C++ (`signalsmith-stretch.h` + `signalsmith-linear/stft.h`); pinned tarballs with SHA-256 | Compiled static/shared library with external FFT/resampler dependencies (`KissFFT`, `libsamplerate`, `Sleef`, etc.) |
| Latency (`48 kHz`) | `2880` input + `2880` output frames (`60 ms + 60 ms` via `presetDefault`) | Comparable STFT latency depending on `OptionEngineFaster` / `OptionEngineFiner` (`R2` / `R3`) |
| Real-time safety | `process()`, `setTransposeSemitones()`, `reset()`, and `seek()` perform zero heap allocations or locks once `configure()` / `presetDefault()` finishes | Real-time mode requires preallocated buffers and care around `setTimeRatio()` / `setPitchScale()` parameter changes |

We adopt **Signalsmith Stretch `1.4.0`** paired with **Signalsmith Linear `0.6.4`** (both `MIT`), pinned in `cmake/GhostnoteDependencies.cmake` via `FetchContent_Declare` with `URL_HASH SHA256=...` and `SOURCE_SUBDIR _ghostnote_header_only` so upstream's unpinned `GIT_REPOSITORY` fetch for `signalsmith-linear` is bypassed and portable built-in FFTs are used consistently across all platforms.

### 2. PIMPL isolation and warning boundaries

- `src/audio/include/ghostnote/audio/recording_stretch.hpp` stays pure C++23 with an opaque `struct Impl` behind `std::unique_ptr<Impl>`. No Signalsmith symbol or header appears in any public Ghostnote header.
- `src/audio/src/recording_stretch.cpp` is the sole translation unit including `<signalsmith-stretch/signalsmith-stretch.h>`.
- `src/audio/CMakeLists.txt` attaches `${GHOSTNOTE_SIGNALSMITH_STRETCH_INCLUDE_DIRS}` with `SYSTEM PRIVATE` on `ghostnote_audio`, suppressing warnings inside third-party headers on GCC, Clang, and MSVC without exporting transitive target dependencies.

### 3. Preallocated RTSan-safe processing (`RecordingStretcher`)

- Construction and `configure(RecordingStretcherConfig)` run on the control thread:
  - Validates and clamps `sampleRate` (`1000..384000 Hz`), `channels` (`1..2`), `maxOutputFrames` (`1..65536`), and `maxInputFrames` (`1..65536`).
  - Seeds `SignalsmithStretch<float>` deterministically (`1L`, avoiding `std::random_device` syscalls) and calls `presetDefault(channels, static_cast<float>(sampleRate), false)` so all STFT windows, FFT twiddles, `tmpProcessBuffer`, `peaks`, and band histories are allocated upfront.
  - Preallocates planar float scratch buffers `inChannels_[0..1]` (`maxInputFrames`) and `outChannels_[0..1]` (`maxOutputFrames`).
- Audio-thread methods (`process()`, `seek()`, `reset()`, `setSemitones()`, `inputLatencyFrames()`, `outputLatencyFrames()`, `seekHistoryFrames()`, `maxInputFrames()`, `maxOutputFrames()`, `maxBlockFrames()`) are `noexcept` and allocation-free:
  - `process()` clamps requested `inputFrames` / `outputFrames` to preallocated limits and caller span lengths, copies input frames into `inChannels_`, executes `stretch.process(...)`, copies output frames into `outLeft` / `outRight`, and zero-fills any excess requested tail within span bounds.
  - `setSemitones(double semitones)` clamps to `[-12.0, 12.0]` (falling back to `0.0` for non-finite values), caches the last applied value, and calls `stretch.setTransposeSemitones(...)` only when changed.
  - `reset()` clears internal STFT/phase-vocoder history in place (`std::vector::assign` within existing capacity).

### 4. Fractional input-frame accumulator (`RecordingStretchDriver`)

Because Signalsmith Stretch takes integer `inputFrames` and `outputFrames` per `process()` call, arbitrary playback speeds (`0.125x` to `4.0x`, e.g., `0.73x` or `0.75x`) would drift if rounded independently on every block. `RecordingStretchDriver` maintains a double-precision `phase_` accumulator:

```cpp
phase_ += static_cast<double>(outputFrames) * safeSpeedRatio;
const auto needed = static_cast<std::size_t>(std::floor(phase_));
phase_ -= static_cast<double>(needed);
return std::min(needed, maxInputFrames);
```

This guarantees exact long-term frame ratio tracking across thousands of fixed-size audio callbacks without dynamic allocations.

### 5. Latency reporting

`inputLatencyFrames()` and `outputLatencyFrames()` expose `SignalsmithStretch::inputLatency()` and `SignalsmithStretch::outputLatency()` (`2880` + `2880` frames at `48 kHz`), allowing downstream playback integration to offset recording read positions and pre-roll via `seek()` cleanly.

### 6. Measured cost (recorded in `docs/performance.md`)

Measured on the reference machine (`AMD Ryzen 9 5900X`, `32 GB RAM`, Windows, MSVC 19.44, `release` preset, 3 rounds of 60 samples at 48 kHz in 512-frame stereo blocks):

- CPU (`1 s` of stereo audio): `12.52 ms` median (`12.35 ms` lowest) at `0.75x`, `10.42 ms` (`10.38 ms`) at `1.0x`, `12.39 ms` (`12.35 ms`) at `1.5x`, and `11.63 ms` (`11.61 ms`) at `1.0x` with `+2` semitones (~`1.0–1.25 %` of one core).
- Construction (`configure()` / buffer allocation): `354 µs` median (`316 µs` lowest).
- Preallocated footprint: `1,080,664 B` (`1,055.3 KiB`) at `48 kHz` (`1,052,116 B` / `1,027.5 KiB` at `44.1 kHz`).

## Consequences

- `ghostnote_audio` gains pitch-preserving recording time-stretching and semitone transposition with no GPL/LGPL build dependencies and no third-party types in public headers.
- Every stereo `RecordingStretcher` instance reserves roughly `1.0 MiB` of preallocated STFT and scratch buffers at `48 kHz`, enabling allocation-free, lock-free real-time execution.
- Downstream Milestone 6 player integration can feed variable-length blocks from `RecordingStream` via `RecordingStretchDriver` without drifting against score timestamps.
