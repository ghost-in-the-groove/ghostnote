# 0403. One slot handover to the audio thread

- Status: Accepted
- Date: 2026-12-09

## Context

Two handovers in the audio module wrote the same lock-free protocol.
`RecordingStream` hands the audio thread the ring slot its worker filled after
a seek ([ADR-0380](0380-recording-stream-and-peaks.md)), and
`RecordingPlayback` hands it a new `RecordingSyncMap`
([ADR-0384](0384-recording-playback.md), "mirroring `RecordingStream`"). Each
kept three preallocated slots, a published word and a pin: the writer fills a
slot that is neither published nor pinned and publishes it; the reader pins
the published slot and confirms, with a second sequentially consistent load,
that it is still the published one.

The copies failed differently. When the writer published between every pin
and its confirmation, the stream gave up after four attempts and read
nothing. The sync map returned the slot it had seen last, which it had never
pinned: its pin still named the previous attempt's slot. Two more publishes
during the same query could then choose that slot and move-assign a map's
vectors while the audio thread read them. `RecordingPlayback::seekStream()`,
a control-thread call, also pinned through the audio thread's pin, so it
could let go of a slot the audio thread was reading.

## Decision

- `detail::SlotHandover<Payload>` (`ghostnote/audio/slot_handover.hpp`) is
  the protocol, in one place: three slots; `freeSlot()`, `slot()` and
  `publish(index, generation)` for the writer; `pin()` for the reader, the pin
  let go when it goes out of scope; `generation()` for any thread. The
  published word carries a generation with the slot index, as the stream's
  did.
- A reader that cannot confirm a slot in four attempts holds nothing, the
  stream's way. `RecordingStream::readStereo()` then reads silence for the
  block; `RecordingPlayback` takes an inactive position, so the recording is
  silent for that query.
- One writer at a time and one reader at a time. `seekStream()` reads the map
  as the writer, under the writer's lock (`latest()`), not through the
  reader's pin.
- The header sits with the public ones because `RecordingStream` and
  `RecordingPlayback` hold the handover by value in theirs; the `detail`
  namespace marks it as the audio module's own.
- A seam, a type parameter that production code leaves at `NoHandoverSeam`,
  runs the writer between the reader's pin and its confirmation, so tests
  drive the interleavings that fail without depending on timing.
- `Player`'s two handovers (the song's and the recording's pending, retired
  and tidied pointers) stay as they are: they pass ownership of an object
  made on the control thread and wait for that thread to free the one let go
  of. There is no slot to reuse and no pin; the shape differs.

Every new handover of a preallocated payload to the audio thread goes through
`SlotHandover`.

## Consequences

- The fault cannot come back in one user only. A test drives four failed
  confirmations and checks that the reader holds nothing the writer may
  refill (it fails against the sync map's old way); another publishes from
  one thread while a second pins and reads, under ThreadSanitizer and
  RealtimeSanitizer in CI.
- The audio side does the loads and stores it did before; the handover takes
  the memory the two copies took.
