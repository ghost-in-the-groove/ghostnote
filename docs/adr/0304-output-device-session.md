# 0304. Output device session behind AudioController

- Status: Accepted
- Date: 2026-12-07

## Context

`AudioController` (`src/app/src/audio_controller.hpp`) owns the transport,
practice controls, sound banks and audio export properties, and also kept
14 fields and ~220 lines of `OutputDevice` lifecycle logic: lazy device
creation, serialized open and enumeration worker jobs (`QFuture`, flags
for pending open/list work), disconnect detection, sample-rate readiness, and
queued test-tone intent.

Every recent change to device error settling, hotplug disconnect recovery, and
block timing touched those flags directly inside `AudioController`, where the
only tests (`tests/app/test_audio_controller.cpp`) exercised them through a
full `ScoreDocument` and event-loop timers.

## Decision

- Extract `OutputDeviceSession` (`src/app/src/output_device_session.hpp`,
  in `ghostnote_app_view`) as a deep module owning the `OutputDevice` seam
  (ADR-0126).
- `OutputDeviceSession` creates the `OutputDevice` lazily on the owning thread,
  serializes open and enumeration jobs on worker threads with `whenDone()`
  settling (ADR-0122, ADR-0292, ADR-0295), tracks device choice and pending
  test-tone intent, detects disconnects via `checkDisconnected()`, and
  detaches any `AudioSource` before waiting for in-flight worker jobs in
  `shutdown()`.
- `AudioController` delegates device opening, listing, disconnect checks,
  test-tone dispatch, and `blockTiming()` to `OutputDeviceSession`, keeping
  settings persistence (`QSettings`), transport playback (`Player`), and
  UI-facing properties.

## Consequences

- Device serialization, choice superseding, exception settling, and disconnect
  recovery are tested directly against a fake `OutputDevice` without
  `ScoreDocument` or `QTimer` (`tests/app/test_output_device_session.cpp`).
- `~AudioController()` still calls `device_.shutdown()` explicitly so the
  audio thread releases `Player` before `player_` and `next_` are destroyed.
