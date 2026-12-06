# 0292. Worker job failures settle their lane

- Status: Accepted
- Date: 2026-12-06

## Context

ADR-0110 gives each job lane one running job and one waiting request. An
exception from the running job skips a Qt continuation that takes only a
result. If that continuation is also where the lane settles, the waiting
request never starts. The lane also tells observers when it becomes idle.
A direct signal receiver can ask for another job before that notification
returns.

## Decision

- A job lane carries either the job's value or its exception to one
  completion on the context's event loop (ADR-0054). The lane settles
  in both cases. If a request is waiting, it starts and the previous
  outcome is discarded.
- Requests advance the lane's generation, as does dropping the lane's
  work. After notifying observers that it is idle, the lane checks the
  completed job's generation again. Only the newest request can deliver
  its result or call its failure handler.
- Callers handle failures on the context's thread. Score work reports
  errors through the document. Audio preparation reports errors through
  the transport. If a caller omits its failure handler, the lane still
  settles.
- Play can retry a failed song preparation or device-rate replacement.
  The transport keeps the old player if its replacement fails. A failed
  trainer pass turns the trainer off so a persistent failure does not
  start a job on every transport tick.
- The device controller reserves the device before notifying observers
  that it is opening. A receiver can request a listing during the
  notification and the listing waits for the open (ADR-0122).

## Consequences

- A job that throws leaves the lane available for later work.
- Direct signal receivers can request work when the lane becomes idle.
  Their requests supersede the outcome that triggered the notification.
- The lane keeps the same bound on running and waiting jobs. Exception
  handling and device reservation take place outside the audio callback.
