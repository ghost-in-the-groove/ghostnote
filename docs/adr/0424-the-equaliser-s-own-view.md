# 0424. The equaliser's own view

- Status: Accepted
- Date: 2026-12-10

## Context

ADR-0413 plans the effects in the window in twelve pull requests; the fifth is
the equaliser's own view: "the curve and its nodes, a band added by a click
with its preview, drag and wheel, the spectrum before and after (the points
inside a chain), a piano along the frequency axis, a band heard alone". The
roadmap adds an output gain and "an auto gain called an estimate". ADR-0413
already settles how it is painted (scene-graph geometry, section 5), that
curves which do not depend on the sound are worked out by core when a value
changes (section 4), that a drag is heard through `previewEffect()` and is one
undo step when let go, and that effects are named by their identifier
(ADR-0415). This record settles what was left open: where the response is
worked out, how a point inside a chain is found, what a band heard alone is,
what the auto gain is, and which band a new one takes.

## Decision

1. **The response in core** (`core/eq_response.hpp`): `eqBandResponse()`
   evaluates a band's sections, as `designBand()` designs them for the
   processor (moved from `audio` to `core/eq_design.hpp` for it), at any
   frequencies: |H| of m0 + (m1 s + m2) / (s² + k s + 1) at s = j tan(w/2)/g,
   the response of the very filter heard, not of its analog prototype.
   `EqCurve` keeps every band's response on fixed frequencies (481, log-spaced
   from 20 Hz to 20 kHz, for the view) and their sum, and works out again only
   the bands whose values moved: a drag recomputes one band, 481 points.
2. **A point inside a chain** (`MeterPoint::before(place, id)`,
   `MeterPoint::after(place, id)`): a tap the chain copies frames into
   before or after effect `id` (`EffectTap`, a list the chain runs while
   it processes, no allocation, no lock). The audio thread finds the effect's
   place by its identifier in the chain it plays at the start of each block
   (at most 16 identifiers), not the control thread: a song loaded again
   moves effects, and the point follows its effect without being asked again.
   The identifier travels in an atomic of its own beside the tap's key, which
   has no room for it. A point inside a chain is metered as any other (its
   loudness, peaks, spectrum); the hub counts who asks for a spectrum
   (`MeterHub::ask(point, spectrum)`) and works one out only for a point a
   spectrum display asks for, only while it shows and the song plays or a
   tail sounds.
3. **A band heard alone is a preview, never a parameter**
   (`Player::soloEffect(place, id, part)`, `EffectProcessor::solo()`): the
   equaliser plays a band-pass at the band's frequency and width (a
   state-variable section, its band output, Q from 0.3 to 40) of its own
   input, crossfaded over 256 frames, in place of its output. It is not in the
   song, so `render-audio` and the export never hear it and stay equal to
   playback; letting the node go, or giving the gesture up, ends it.
4. **The auto gain is a parameter** (`auto-gain`, a switch after the
   warmth): the processor adds to its output the opposite of an estimate of
   how much louder or softer its bands make pink noise, the mean power of
   their summed response on 61 frequencies, six an octave
   (`eqAutoGain()`, at most 24 dB either way). It is worked out by the
   processor when the values change, from the same function the view and
   `eq-curve` use, so render and playback hear what the view shows. It is
   called an estimate because music is not pink noise.
5. **New bands take bands 4 to 23 first** (`firstFreeEqBand()`), then the
   four the macros set up (ADR-0417), so that a band added does not take the
   place a macro would fill. `addEqBand()` and the CLI's `eq-band-add` take
   the same band.
6. **The view** (`EqView.qml`, `EqEditor`, `EqDisplay`, `EqSpectrum`,
   `EqPiano`): a press on the curve's empty room draws and plays a band of
   the shape its place calls for (a cut below 30 Hz or above 15 kHz, a bell
   elsewhere; a cut dragged away from its end becomes a shelf) and puts it in
   the song when let go, one "Add band"; a node dragged sets frequency and
   gain, the wheel its width, an eighth of an octave of Q a notch, each one
   "Change band" once it rests; Delete or a double click, "Remove band".
   Held with Alt, or the right button, its band is heard alone. Tab goes from
   node to node; the arrows move one by a semitone and half a decibel, + and
   - set its width, Enter types its frequency as "2k" or "A4". The gain range
   shown is 12, 24 or 30 dB either side, grown while a node is dragged near
   its edge and shrunk only once no gesture runs. The spectra before and after
   the equaliser fill behind the curve; a piano's black keys run under it.
7. **Headless**: `meters --at <chain>:before:<id>` and `:after:<id>` meter
   inside a chain; `eq-curve FILE AT ID` prints the response the view draws,
   output and auto gain included, and the auto gain's estimate.

## Consequences

- The response the view draws and the one heard are the same function; a
  test checks the processor's measured response against it within 0.1 dB.
- Every later view that shows a point inside a chain (the compressor's input
  against its output, PR 6 of ADR-0413) reuses `MeterPoint::before/after`
  and the spectrum asks; every later curve worked out from values follows
  `EqCurve`'s shape (fixed frequencies, recompute what moved).
- The tap costs the audio thread a copy of a block per point asked for, and
  nothing when none is; the solo costs a band-pass while held.
- A song saved now has the `auto-gain` parameter; older files load with it
  off (no compatibility layer is kept, as none is needed while nobody uses
  them).
- Left for later: proportional Q, bands on one side or mid/side, dynamic
  bands, other tracks' spectra.
