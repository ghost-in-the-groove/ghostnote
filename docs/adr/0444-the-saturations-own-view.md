# 0444. The saturation's own view

- Status: Accepted
- Date: 2026-12-16

## Context

ADR-0413 plans the effects in the window in twelve pull requests; the seventh
is the saturation's own view: "the curve with the live input on it, and the
harmonics it adds, the curve dragged for the amount". ADR-0413 already settles
how it is painted (scene-graph geometry, section 5), that curves which do not
depend on the sound are worked out by core when a value changes (section 4),
that a drag is heard through `previewEffect()` and is one undo step when let go,
and ADR-0442 how the compressor's view did all that. ADR-0425 gave the
saturation three more styles, cuts, a dynamics control and up to three bands,
so that "the curve" is no longer one curve: this record settles which curve
the view draws, where it is worked out, how the processor is held to it, how
the harmonics are got, and what a handle on the curve moves.

## Decision

1. **The curve in core** (`core/saturation_curve.hpp`): the shaper's curves
   (`ShaperCurve`, which `audio::detail::Curve` becomes an alias of), each
   style's voicing (curve, push, bias, emphasis, loss, bump), the crush's bits,
   the fuzz pedal's push and bias, the level match's makeup (`matchedMakeup()`,
   `makeupFor()` with the rules of a crush, a fuzz and the dynamics) and
   `SaturationShape`, the curve, drive, bias, makeup, mix and output of one band
   whose `at(x)` is the static transfer (`saturationTransfer()`): the drive, bias
   and makeup bend `x`, the mix blends the dry in, the output scales it.
   `saturationSettings()` in `ghostnote_audio` now takes the curve, drive, bias,
   makeup, mix and output of its core's settings from `saturationShape()`, and
   `SaturationCore::curve()` is `saturationTransfer()`, so that the numbers the
   window draws and the numbers the processor is set to are one source.
   The processor's samples still run in single precision, antialiased by the
   curve's antiderivative, oversampled and filtered (ADR-0344): that is the
   sound, and it is untouched, bit for bit (the audio tests of the saturation
   pass unchanged, and `1 s of a saturation` costs what it did). What is the same
   function is the curve's shape and its levels; a test holds the settings to the
   shape for every style, drive and match (equal), and another holds the harmonics
   of a sine through the processor to those the window shows within 1 dB for the
   tube, the clip and the fold at 4x.
2. **Which curve is of what.** The curve is the shaper's alone, of one band: with
   one band, the whole sound; with two or three, the band the chips above it pick
   (lows, mids, highs; with two, the lows and the rest), starting at the middle,
   which is the saturation's own `drive` and `style` (ADR-0425, section 3). The view
   says which in words above the curve ("Curve of the lows band, clip") and says
   under it when the sound is shaped by more than the curve (`saturationFiltered()`:
   the emphasis of the tape and the warm, the fuzz's cut and roll-off, `clean`, the
   tone, the cuts and the dynamics) or when the band is not heard (muted, or left
   out by a solo): the tone, the cuts, the dynamics and the filters are not drawn,
   which is said, not hidden. The dynamics' moving drive is not drawn either: the
   curve is at the drive set.
3. **The axes.** The sample going in across, from -1 to 1, the sample coming out up,
   from -top to top, top 1, 2, 4, 8 or 16, the least that holds the curve (grown while
   the handle is dragged, shrunk once it rests, as the compressor's), both linear:
   a saturation's character is its shape, which a decibel axis would bend (the
   bias's lopsidedness, the fold folding back, the crush's steps). The curve is
   kept at 513 inputs and worked out again by `SaturationCurve::take()` only when
   one of the values it depends on changes (the band's drive and style, the match,
   the mix, the output); a tone moved costs a comparison. The live level, the peak
   of the point before the effect (ADR-0424's tap) falling as meters do, is a dot at
   that level and at its opposite on the curve, with a line from each to the axes.
4. **The harmonics** are those of a sine through the curve, worked out from the
   curve and not measured: `SaturationHarmonics` takes 256 points of one period,
   runs the shape over them and keeps the first eight harmonics (the fundamental
   first) as the size of their Fourier terms, in dB full scale, as bars named first
   to eighth on a scale from -72 to 0 dB. The sine's level is the live level
   rounded to half a dB, or -12 dB (the level match's reference) when nothing is
   heard, said in the caption ("Harmonics of a sine at -12 dB", "the level now");
   they are worked out again only when the shape or the level moves, a few
   microseconds. A measured spectrum of the point after the effect would add what
   the music is made of and what the rest of the chain does; this is what the curve
   adds to a clean tone at that level, which is what its bars are for (a tube's
   second above its third, a clip's odd ones, a fold's reaching up), and it costs
   the audio thread nothing and the hub no point.
5. **One handle on the curve, its knee.** The knee is the input at which the gain
   into the curve is 1 (`saturationKnee()`: minus the drive in dB, the style's own
   push included, so that a tape's is a few dB nearer the middle than a tube's at the
   same drive) and the handle stands on the curve there, a few pixels from the middle at least so that a
   hard drive does not bury it. It sets the band's drive (`drive`, `low-drive` or
   `high-drive`). The drag is relative to where it was pressed, 30 dB for half the
   display's width, to the right being less drive, a tenth of a dB at a time and
   within 0 to 48 dB: the knee runs from 1 to 0.004 along the axis as the drive
   rises, too fast and too small to follow the pointer in a linear display, so the
   handle follows the knee and the pointer moves the drive. The wheel, and the arrows
   (up and right raise it, as a slider's do), move it a dB (a tenth with Shift) and
   settle after 400 ms into one step; Escape gives a drag back. It is heard at once
   through `previewEffect()` and is one "Change effect" when let go, as a knob is;
   `saturationDriveForKnee()` is the inverse core keeps for it. Tab reaches the chips
   and the handle, which is a slider to screen readers named with its value, and the
   harmonics are a chart whose description lists the eight levels.
6. **Headless**: `saturation-curve FILE AT ID [--band low|mid|high] [--points 13]
   [--level -12]` prints what the view draws: the band's style, drive, knee, makeup
   and mix, whether it is heard and whether more than the curve shapes the sound,
   the output at each input from -1 to 1 and the harmonics of a sine at the level,
   in `--json` too.

## Consequences

- What the view draws and what the processor is set to are the same numbers, held
  by a test; the harmonics are the window's own working-out and agree with what the
  processor makes.
- The view costs a meter on the point before the effect only while it shows, and
  nothing on the audio thread: it reads what the equaliser's and the compressor's
  views already read.
- The reverb's and the delay's views (ADR-0413, PR 8) reuse `appendDisc()`,
  `appendStrip()`, `MeterAsk` and the editor's drag and settle pattern as this does.
- Left for later: the bands' splits dragged on a spectrum (they are on the knobs
  beneath the view), the curves of two bands drawn together, the dynamics' moving
  drive drawn, and the measured spectrum before and after.
