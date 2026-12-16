# 0450. The multiband's own view

- Status: Accepted
- Date: 2026-12-16
- Adds to: [ADR-0413](0413-the-effects-in-the-window.md) (section 8, pull request 10),
  [ADR-0389](0389-multiband-dynamics.md), [ADR-0442](0442-the-compressor-s-own-view.md)
  and [ADR-0449](0449-the-limiters-the-transient-shapers-and-the-utilitys-own-views.md)

## Context

ADR-0413 plans the tenth pull request as "its crossovers dragged on the spectrum,
each band's reduction". The equaliser's view (ADR-0424) gave the frequency axis and
the spectrum before and after an effect; ADR-0449 gave the handles one gesture
(`HandleEditor`) and the rule that a view reads its points from its editor. What a
multiband needs that neither has: handles on two axes at once (a crossover across,
a gain up and down), a display whose picture is the sound split in parts, and
knobs for each part.

## Decision

1. **The display is the equaliser's frequency axis with a gain axis of its own.**
   The spectrum of the point before and of the point after the multiband are the
   equaliser's `EqSpectrum`, behind everything, on the same axis (20 Hz to 20 kHz,
   logarithmic). Over them the bands are columns between the crossovers, the
   crossovers vertical lines, and each band's gain a line across its column. The
   gain axis is -30 to +30 dB (`kBandGainRange`): the parameter's range, -24 to 24,
   with room above and below to grab a handle at its end. The spectrum is the level
   scale of every display and is not labelled; the labels on the left are the
   gains, as in the equaliser's view.
2. **The reduction is the processor's, drawn where the gain is.** Each band's gain
   reduction is `MeterReading::bandReduction`, read by the hub from the point after
   the chain (or the rig, section 5): the display derives from `ReductionMeterItem`
   and works out nothing. It hangs from the band's gain line down by that many dB,
   60 dB filling the display, and falls back as meters do. The view shows no
   threshold or ratio curve of its own, so there is no second formula in the app:
   what a band's compressor does is shown by what it takes off.
3. **Handles.** Five, in `MultibandEditor` (a `HandleEditor`): the low and the
   high crossover, dragged across (three significant figures, as a frequency is
   typed), and the three bands' gains, dragged up and down (a tenth of a dB). The
   order and the least distance of the crossovers are the parameters' own ranges
   (40 to 1000 Hz and 1000 to 12000 Hz): they can meet at 1 kHz, where the middle
   band has no width, and never cross; the view clamps nothing of its own. A
   notch of the wheel or an arrow is a semitone for a crossover and a decibel for
   a gain, a tenth of it with Shift. With two bands the high crossover and the high
   band are not heard (ADR-0389, section 4) and are no handles; the second band
   runs to the right edge.
4. **A band is picked** by a click in its column, by its chip, or by the focus
   reaching its gain handle. Its threshold, ratio and gain show as knobs beside the
   display, with the depth, the one control for the common case. They are the knobs
   of the sections below the view (the same parameters, the same preview and step),
   so nothing is kept twice. Which band is picked is the view's own, kept while the
   effect is open and never in the song.
5. **In a rig's block.** `RigEditor` answers `meterPoint()` and `reductionPoint()`
   with the block's points (`track:N:rig:R:before:B`, `:after:B` and `track:N:rig:R:out`,
   ADR-0448), as ADR-0449 said it would; until now it answered with the chain's, so
   no view read its block's sound in the Rig tab. The Rig tab's `RigStrip` passes
   the window's meters to the view it opens. The same tests run through the real
   `RigEditor`.
6. **Headless.** What the view draws is the multiband's parameters (`effect-set`,
   `effect-list`) and the reduction per band that `ghostnote-cli meters` already
   reads (`bandReduction`), so it adds no command. A test holds the reduction the
   display draws to the one the hub read.

## Consequences

- A multiband's view costs a scene-graph item of six small nodes and two spectra
  while it is open; nothing runs while it is closed. A band's gain or a crossover
  changed rewrites a few rectangles, no more.
- Checked in a real 1200 px window: the whole display, its axis and the four knobs show at once; the three chips and the knobs use the compact knob so the column stays 160 px wide.
- Left for later: the thresholds as handles on a level axis, a band heard alone,
  and the track cards' small meter (pull request 11).
