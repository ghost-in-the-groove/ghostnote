# 0451. The track card: a track's effects at a glance, each a door

- Status: Accepted
- Date: 2026-12-16
- Adds to: [ADR-0413](0413-the-effects-in-the-window.md) (section 8, pull request 11),
  [ADR-0424](0424-the-equaliser-s-own-view.md) and [ADR-0386](0386-the-utilitys-swap-lows-in-mono-and-the-meters.md)

## Context

ADR-0413 plans the eleventh pull request as "each track's card in the song panel
with a small EQ curve, a gain-reduction meter and its sends, read through the same
hub". The window has two places that show a track: the lower panel's Tracks tab, a
row for every track with fixed heights and a timeline beside it, and the song
panel's Track tab, the track under the caret in sections one under another. The
track's sends had no control in the window at all.

## Decision

- **The card is in the song panel's Track tab**, in its Effects section above the
  button to the effects. That panel shows one track and follows the caret, so a
  song of 20 tracks has one card, reused as the caret moves: no delegate for each
  track, and the Tracks tab's rows keep the room they have. The card is the
  Track panel Milestone 9B separates out.
- **A track with none of an equaliser that is on, a dynamics effect that is on or
  a send shows nothing and takes no room** (it is not visible, so its column adds
  no spacing).
- **The curve is core's response** (`core::EqCurve`, the sections the audio
  thread runs), one for each equaliser that is on, 48 points from 20 Hz to
  20 kHz, added up (`TrackCard`, QML `TrackCardReader`). A curve works out again
  only the bands whose values changed; a bypassed equaliser is skipped and not
  worked out; an edit that touches no equaliser works nothing out. A knob held
  (`ScoreDocument::effectPreviewed()`) moves the curve before the song does. A
  card that is not in sight (`active` false: panel closed, other tab) reads
  nothing and catches up when it shows. The curve's door opens the first
  equaliser that is on.
- **The reduction is the chain's together**: `ChainReduction` is a `MeterItem`
  that asks the hub for the track's point while it shows and sums what each effect
  of the chain takes off (the compressor, limiter, multiband and gate that are
  on). Its door opens the effect that reduces most, which keeps its place until
  another reduces half a decibel more, and the first dynamics effect while none
  has. A track with no dynamics effect gives it no point, so nothing is asked.
- **A send is a door to the bus's chain**, where the track's send is now set: the
  strip of the reverb or the delay bus has a row at its top with a fader for the
  caret's track's send ("Change sends", one undo step on release), the first control
  for a send in the window. It is in the strip, not the panel's tool row, which has
  no room in a panel as narrow as the song panel leaves it (the lower panel is
  about 570 px beside the song panel and the note palette in a 1200 px window).
  A send of 0 shows no door on the card.
- **The doors** are `Main.qml`'s `effectChain.showEffect(track, id)` and
  `showSend(track, bus)`: they move the caret to the track, open the effect (the
  window's `view`, "track:<id>") or the bus's chain, and show the Effects panel.
- **Not in the mixer's strip**: the mixer's strip (`MixerDialog.qml`) has no room
  for a curve and a meter at its width; leaving it out costs nothing.

## Consequences

- The card costs the hub one more asker of a point the Effects strip already
  asks for, and core one curve of 48 points for each equaliser while a knob is
  held; figures are in `docs/performance.md`.
- PR 12 (presets and A/B) and ADR-0441's slice 15 (the rig's name and menu on the
  same cards) add to this card; the curve's door and the sends are where they go.
