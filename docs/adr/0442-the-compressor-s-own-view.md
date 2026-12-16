# 0442. The compressor's own view

- Status: Accepted
- Date: 2026-12-15

## Context

ADR-0413 plans the effects in the window in twelve pull requests; the sixth is
the compressor's own view: "input, output and gain reduction scrolling under
the controls, the transfer curve with the live level on it". The roadmap
adds "one scale for both and the meters". ADR-0413 already settles how it is
painted (scene-graph geometry, section 5), that curves which do not depend on
the sound are worked out by core when a value changes (section 4), that a
drag is heard through `previewEffect()` and is one undo step when let go, and
ADR-0424 how a point inside a chain is metered. This record settles what was
left open: where the curve is worked out and how the processor is held to it,
what the history reads, and which values a handle on the curve moves.

## Decision

1. **The curve in core** (`core/compressor_curve.hpp`): `GainCurve` (the
   gain computer with its soft knee, Giannoulis, Massberg and Reiss) moves
   from `ghostnote_audio` to core, and `audio::detail::Curve` becomes an alias
   of it, so that the multiband's bands and the compressor's detector run the
   very function the window draws. The knee a character gives (`compressorKnee()`:
   glue 6 dB wider, punch half as wide, opto 12 dB wider) moves with it, out of
   the processor's character table; `compressorMakeup()` adds the auto makeup's
   estimate (half of what the curve takes off a full-scale level);
   `compressorOutput()` is the level a steady input comes out as, with the mix
   blended on amplitudes as the processor does. `CompressorCurve` keeps the output
   and the reduction at 121 levels from -60 dB to 0 dB, half a decibel apart,
   and works them out again only when one of the eight values they depend on
   changes: dragging the threshold works out 121 points, once a move; a value
   the curve does not depend on (the attack, the release) costs a comparison.
   A test runs the processor on steady levels for every character, ratio, knee,
   mix, auto makeup and range and holds its settled gain to the curve's within
   0.05 dB.
2. **The levels from the points that already exist**: the level in and out are
   the peaks of `MeterPoint::before(place, id)` and `after(place, id)` (ADR-0424),
   asked while the view shows (`MeterAsk`), and the gain reduction is the
   compressor's own in the reading of the chain's point after it
   (`MeterLevels::reductionOf(id)`), which the card's meter asks for already.
   Nothing new runs on the audio thread: the taps are the equaliser's. One
   reading is pushed each hub tick (30 Hz) into a ring of 240 (eight seconds,
   allocated once); nothing is read while the hub reads nothing (paused and
   silent, the history stays).
3. **Painted as scene-graph nodes**: the history is a grid, the level in and out
   as triangle strips, the reduction hanging from the top as another and the
   level out's line (`appendStrip()`, the equaliser's strip made generic); the
   transfer display a grid and the diagonal where nothing is taken off, the
   curve as a strip built only when core's curve changes, and a dot with two
   guides to the axes written each tick. The grid and the curve have nodes of
   their own, built again only when the size, the palette, the output's top or
   the curve changes. A level is on the one decibel scale (`DecibelScale`), the
   reduction over the history's top half up to 24 dB, the transfer display's
   axes at -60 to 0 dB across and -60 dB to 0, 6, 12, 24 or 36 dB up, the least
   top that holds the curve and the makeup, grown while a handle is dragged and
   shrunk only once it rests.
4. **Two handles on the curve** (`CompressorEditor`): the threshold stands on
   the curve at its level and moves across, one tenth of a dB at a time; the
   ratio stands on the curve's right end (a full-scale input) and moves up
   and down, `compressorRatioFor()` solving the ratio that puts the end where
   the pointer is (a ratio beyond 30 is a limiter's, below 1.05 none), the
   handle hidden while the end is within the knee or the mix is dry, where no
   ratio moves it. Each is heard at once through `previewEffect()` and is one
   "Change effect" when let go, as a knob is (ADR-0413, section 3); the wheel
   (an eighth of an octave of ratio, a dB of threshold) and the arrows settle
   after 400 ms into one step. The knee, the range and the rest stay on the
   knobs beneath the view, which the view's drag leaves as they are.
5. **Headless**: `compressor-curve FILE AT ID [--points 13]` prints what the
   view draws (the level out and what is taken off at each level, the knee the
   character gives and the makeup), in `--json` too.

## Consequences

- What the view draws and what is heard are the same function; a test
  holds the processor to the curve for every character.
- The saturation's and the limiter's views reuse `MeterAsk` for their points
  inside the chain, `appendStrip()` and `appendDisc()` for curves and dots, and
  `LevelHistory` for a level scrolling past; the saturation's transfer curve
  follows `CompressorCurve`'s shape (fixed levels, worked out when a value moves).
- The view costs a meter on the chain's point beyond the card's own only when
  the card does not show it, and two points inside the chain while it is shown;
  hidden, it asks for nothing.
- Left for later: dragging the knee, the range and the side chain's high-pass on
  the curve, the level's spectrum, and a character's own timing drawn.
