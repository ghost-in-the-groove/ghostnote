# 0449. The limiter's, the transient shaper's and the utility's own views

- Status: Accepted
- Date: 2026-12-16
- Adds to: [ADR-0413](0413-the-effects-in-the-window.md) (section 8, pull request 9),
  [ADR-0442](0442-the-compressor-s-own-view.md) and [ADR-0448](0448-points-and-clips-inside-a-rig.md)

## Context

ADR-0413 plans the ninth pull request as "the gain reduction and the loudness
while playing; the shaper's two followers; the utility's width and lows". The
compressor's, the saturation's, the reverb's and the delay's views (ADR-0442,
ADR-0444, ADR-0446) settled how a view is made: a scene-graph item for what
moves, a core function for what does not depend on the sound, handles that are
dragged as knobs are, a meter on a point only while the view shows. This record
settles what is different for these three: the followers a transient shaper
listens to, which no meter gave; where a view finds its points when the effect is
a block of a rig; and the one gesture three editors now share.

## Decision

1. **The limiter's view** is the compressor's history (the level before it, the
   level out, the gain reduction hanging from the top, eight seconds), with the
   ceiling as the line across it, and numbers beside it: the momentary and
   integrated loudness, the true peak held and the reduction. All of them are the
   meters' own readings of the point after the limiter (`MeterReading`, ADR-0386);
   the app works nothing out. The ceiling is a handle on the line, dragged up and
   down on the one decibel scale (a tenth of a dB, within -24 to 0), and the true
   peak is shown in the warning colour when it is over the ceiling. The gain into
   the limiter, the release and the switches stay knobs: a gain has no place on a
   display of levels that would not mislead, and the ceiling is the one value a
   player reads off the picture.
2. **The shaper's followers are core's, run over the point before it.**
   `core/transient_curve.hpp` holds what the processor listens to and does: the
   followers' steps by speed (`TransientSteps`), a sample's move of the two
   followers (`advanceFollowers()`), their difference in dB, and the gain that
   difference asks for (`transientGainDb()`, with the dead zone and the ranges of
   the attack and the sustain). `audio`'s processor calls these functions on every
   sample, bit for bit as before (its tests pass unchanged); a test holds the gain
   it gives each sample of a pluck to core's, and another the meters' followers to
   core's run over the same frames. Nothing is published by the audio thread for
   it, nothing is added to the audio thread: `MeterAnalysis::follow()` runs the
   same detector on the interface thread over the frames the point already copies,
   only while a display has set it (`MeterHub::listen()`, `Meter::follow()`), with
   the shaper's own speed, link, attack and sustain, and a reading carries the
   highest each follower reached in the tick and the gain asked for at its most
   (`MeterReading::followers`). Frames that reach the shaper are the frames of
   the point before it, so it works in a rig's block as in a chain's. What is not
   the same as the processor: the detector starts from silence when a meter is
   made, and a lows crossover or the clip, which act after the followers, are not
   drawn.
3. **The shaper's view** draws the level in a faint area, the two followers as
   lines, the stretches where the attack and where the sustain act marked between
   them (the fast over the slow by more than the dead zone, and the slow over the
   fast), and the gain it asked for under them. Beside it, the response: the gain
   for how far the fast follower stands over the slow, from -10 to +10 dB across and
   +-24 dB up, `transientGainDb()` itself, the dead zone shaded and a dot where the
   followers are. The attack's handle stands on the response where the attack is all
   the way in, the sustain's where the sustain is; each is dragged up and down for
   its value.
4. **The utility's view** is small: the stereo image as a band whose edge is the
   width (a handle dragged across; 100 % is half the room each way from the centre),
   a strip with where the correlation of the sides stands before and after the
   utility (the meters' `correlation`, from -1 to +1), the lows' limit as a handle on a
   logarithmic axis from 20 to 500 Hz (the start of the axis is none), and gain,
   swap, phase and mono as chips that light when they act. The utility has no pan,
   so none is shown.
5. **One gesture.** `HandleEditor` (a base of the three editors) holds what the views
   have in common with ADR-0442's editor: a handle grabbed, a value dragged and
   heard through `previewEffect()`, one "Change effect" when let go, nothing when
   it is where it began, a gesture given up (Escape, a press cancelled) heard and
   drawn as the song has it, the wheel and the arrows nudging and settling after
   400 ms into one step. A view's editor says which parameter each handle moves
   and which value a position or a notch means. The earlier editors keep their own
   copies; they move onto it when one of them next changes.
6. **Where a view finds its points.** `EffectEditor::meterPoint(chain, side)` names
   the point before or after the open effect and `reductionPoint(chain)` the point
   whose reading carries the gain it takes off; the chain's editor answers with
   `<chain>:<side>:<id>` and the chain's own point, as before. A rig's editor answers
   with `track:N:rig:R:<side>:B` and `track:N:rig:R:out` (ADR-0448), and the views
   read them from the editor instead of building the text, so that an effect opened
   in the Rig tab reads the right points with no other change. The equaliser's, the
   compressor's, the saturation's and these three views use it.
7. **Headless**: `transient-curve FILE AT ID [--points 41]` prints what the shaper's
   response draws: the attack, the sustain, the dead zone's edge, and the gain at
   each difference, in `--json` too. What the limiter and the utility draw is what
   `ghostnote-cli meters` reads (the loudness, the peaks, the correlation, the gain
   reduction) and what `effect-set` writes, so they have no command of their own.

## Consequences

- The shaper's followers cost the audio thread nothing; they cost the interface
  thread two logarithm-free steps a frame while a view asks for them (a few
  percent of a millisecond a tick, measured in `docs/performance.md`), and a
  `log10` only where the followers have left the dead zone.
- A rig's editor needs only to answer the two questions in section 6 for its
  blocks' views to work.
- Left for later: the limiter's gain dragged against a loudness target, the
  utility's image drawn from a measured mid and side, the shaper's followers of
  the point after it, and the earlier editors moved onto `HandleEditor`.
