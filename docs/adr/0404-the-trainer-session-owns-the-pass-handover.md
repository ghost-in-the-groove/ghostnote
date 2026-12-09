# 0404. The trainer session owns the pass handover

- Status: Accepted
- Date: 2026-12-09

## Context

ADR-0195 says "the CLI hands passes over as the app does". It was kept by
copy: the app's transport (`AudioController::followTrainer`, `prepareNextPass`,
`takeNextPass`) and `ghostnote-cli trainer` (`runTrainer`'s hand-over) each
held the schedule (which speed the next pass has, skipping a pass that plays
on in the same song), the carrying of the loop's A and B to the same place in
the music, the handing of the song to the player and the taking of it. The
CLI's cases checked the CLI's copy, not the app's logic.

## Decision

- `audio::TrainerSession` drives one `Player`: from the pass the player's loop
  count says is under way it decides the speed of the next pass, when its song
  is asked for (once per speed, never while another sequence is on its way to
  the player), carries the loop with `carriedPosition()`, hands the song over
  with `Player::publishAtLoop()` and tells its driver which pass the player
  took (`takeHandedOver()`, or `drop()` when the player took it first). A song
  that is late is taken at the next pass, as ADR-0195 says.
- Its driver supplies two things: what plays now (`Source`: the sequence
  loaded, the song to sequence the next pass from, the loop) and how a pass
  is made. A request carries `make()`, which sequences and prepares the song;
  the driver runs it where it likes. The app runs it on its job lane and
  answers on the interface thread; the CLI runs it inline.
- The handover to the audio thread is unchanged: a lock-free
  `publishAtLoop()` from the control thread. The session adds nothing to the
  audio thread.

## Consequences

- One implementation of the schedule and the handover; the CLI's trainer cases
  and the app's tests exercise the same code.
- `AudioController` keeps what is the app's: the transport, the loop and the
  document following a pass the player took, and the worker lane.
- A driver must answer only the newest request (a job lane does), as before.
- Amends ADR-0195: "as the app does" now holds by construction.
