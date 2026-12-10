# 0409. The recording's seeks served by its stream

- Status: Accepted; amends [ADR-0384](0384-recording-playback.md) §1 and the seek of [ADR-0380](0380-recording-stream-and-peaks.md)
- Date: 2026-12-09

## Context

[ADR-0384](0384-recording-playback.md) §1 kept `RecordingStream::seek()` off
the audio thread, because it took two locks and signalled a condition
variable. When `RecordingPlayback::renderLiveBlock()` met a jump or a loop
wrap, it published the frame it wanted in two atomics, and a control thread
had to call `servicePendingSeek()` (through `Player::serviceRecordingSeek()`)
to dispatch it. Every caller of the player kept that rule: the app on its
16 ms transport timer, the command line in its play and trainer loops, and
six test loops. Until a poller ran, the recording stayed silent after each
wrap or jump, longer while the interface thread was busy, and for good where
a caller forgot the poll.

The stream's worker already woke every millisecond while its ring had room,
and took seeks through a target and a generation held in atomics: only the
lock and the signal made `seek()` unsafe on the audio thread.

`Player` also kept its own copy of the recording's volume, mute and A4
reference, with a generation for the A4, and copied them into the playback at
every block, though the playback's setters were already lock-free.

## Decision

- `RecordingStream::seek()` posts a request: it clamps the frame, stores the
  target and increments the requested generation, without a lock, a wait or a
  signal. Any thread may call it, the audio thread included. Requests posted
  before the worker serves one coalesce: the worker serves the latest.
- The worker looks for requests every millisecond in every state, at the end
  of the recording too, where it used to sleep until signalled. It drops a
  slot it is filling when a newer request arrives and hands over only the
  slot of the latest one ([ADR-0403](0403-one-slot-handover-to-the-audio-thread.md)).
- `RecordingPlayback::renderLiveBlock()` posts its seeks to the stream it
  renders from. `pendingSeekFrame()`, `servicePendingSeek()`, `seekStream()`
  (which had no caller) and `Player::serviceRecordingSeek()` are gone, and the
  pollers with them.
- `Player::setRecordingVolume()`, `setRecordingMuted()` and
  `setRecordingReferenceA4Hz()` call the setters of the playback attached
  last. They read the control thread's pointer to it, so they are control
  thread calls now, made where the recording is attached; they still never
  lock or wait. The copies, the A4 generation and their clamps are gone: the
  playback clamps.

## Consequences

- A jump or a loop wrap reaches the stream within about a millisecond plus
  the decoding of its first chunks, for every caller, whatever the interface
  thread is doing.
- `ready()` turns false as soon as the audio thread posts a seek, so a caller
  that renders faster than real time (the command line's trainer, tests)
  waits on the stream alone.
- A stream at the end of its recording now wakes every millisecond, as one
  with a full ring always did. The player's block does three atomic loads
  and up to two stores fewer.
- Seeks posted from several threads at once settle on one of them; production
  posts only from the audio thread.
- Tests post seeks from the audio thread under RealtimeSanitizer, and hold the
  worker inside a seek or a read to drive coalescing, a request that arrives
  while a slot fills and a read of the slot handed over before it, without
  depending on timing.
