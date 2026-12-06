# 0295. Every worker job settles its caller

- Status: Accepted
- Date: 2026-12-06

## Context

The app hands worker results to the interface thread with `whenDone()`
(ADR-0054), a `QFuture::then` continuation that took only the result. Qt
skips such a continuation when the job throws, and a job cancelled before
it gave a result never reaches it either. ADR-0292 fixed this for job lanes
by catching inside the lane's own job. Every other caller of `whenDone()`
still waited for ever on a job that threw:

- the output device stayed reserved, so no device could be opened or listed;
- a SoundFont or SFZ instrument kept the loading indicator on;
- a save kept `saving` set and never sent `saveFinished`;
- an audio export kept its slot, so no other could start;
- a recovery copy kept `recoveryWriting_`, so no copy was written again;
- a page kept counting as painting and was never painted again.

Most of those jobs catch `std::exception` themselves, but not other types,
and an allocation can fail outside their `try`. Catching in each job, as the
lane does, depends on every new caller remembering to.

## Decision

- `whenDone(job, context, done, failed)` takes a failure handler as well as
  the result's. Exactly one of them runs, once, on `context`'s event loop,
  never inside the call that started the job, and neither once `context` is
  gone. A call without a failure handler does not compile.
- `failed` gets the job's own exception. `QtConcurrent::run` wraps it in
  `QUnhandledException`; `whenDone()` unwraps it, so that `workerError()`
  reports the job's own message. A job cancelled with no result fails with
  `JobCancelled`, which `workerError()` reports as a failed job.
- Qt treats a job that threw as cancelled too. `whenDone()` marks the job
  settled in the continuation so the cancellation handler runs only for a
  job with neither a result nor an exception.
- `JobLane` uses `whenDone()` with both handlers instead of its own
  `try`/`catch` and `std::expected` (ADR-0292 is otherwise unchanged).
- Each caller settles on failure as it does on an error result. The device
  is freed and the failure reported. A sound reports that it did not open.
  A save or export reports that it failed and sends its finished signal.
  The audio export frees its slot. A recovery copy counts as a failed write
  and is tried again. A page forgets the page it was asked to show, so the
  next request paints it again.

## Consequences

- No worker job of the app can leave its caller waiting.
- Each job allocates one shared block for its two handlers; nothing changes
  on the worker or for a job that succeeds.
- The handlers are covered through `whenDone()` and `JobLane` tests (a job
  that throws a standard or another type, one cancelled, one whose context is
  gone). The callers' failure paths are not driven by tests: a test cannot
  make `saveNative` or the painter throw a non-standard exception.
