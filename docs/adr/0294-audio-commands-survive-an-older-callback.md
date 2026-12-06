# 0294. Audio commands survive an older callback

- Status: Accepted
- Date: 2026-12-06

## Context

The transport and test tone use commands sent to the audio callback
(ADR-0019, ADR-0024). A pause and a new Play can both arrive during one
callback. An earlier callback can finish a song or tone while the next
request is already in flight. A trainer handover also changes both the
live loop and the song that owns the faders (ADR-0195).

## Decision

- Each accepted Play advances the transport generation. The callback
  initializes its count-in once for that generation. An end of song or
  count-in only clears the flags of the generation that reached it.
- The test tone publishes each request as a new generation. When the
  callback finishes rendering a tone it can clear only that generation.
- The trainer installs its new loop only if the loop still matches the
  one used to reach the boundary. A concurrent clear or changed loop value
  survives the handover.
- The control thread takes the retired song from its slot, settles any
  trainer handover, then destroys the retired song. Fader updates can
  follow `tidy()` directly. `atLoop()` still reports the handover once.

## Consequences

- Playback and tone completion use lock-free atomic state. At a loop
  handover, the callback performs a single compare-exchange. Song
  reclamation stays on the control thread.
- `Player::isCountingIn()` reads the published count-in flag, so it is
  true from the accepted Play, before the first callback, until the
  callback has played the count-in or a pause ends it. The app's count-in
  indicator therefore lights at once rather than one callback later.
- Headless tests exercise the handover, the start between callbacks and
  the tone completion interleave.
