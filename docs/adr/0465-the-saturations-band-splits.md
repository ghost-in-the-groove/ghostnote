# 0465. The saturation's band splits, dragged on the spectrum

- Status: Accepted
- Date: 2026-12-20
- Adds to: [ADR-0413](0413-the-effects-in-the-window.md) (section 8, the saturation's
  view), [ADR-0425](0425-the-saturations-extra-styles-cuts-dynamics-and-bands.md), [ADR-0444](0444-the-saturations-own-view.md)
  and [ADR-0450](0450-the-multibands-own-view.md)

## Context

A saturation can split the sound into two or three bands, each bent in its own
style (ADR-0425), at a low split (40 Hz to 1 kHz) and a high one (1 kHz to
12 kHz). Until now the splits were two knobs. The saturation's own view
(ADR-0444) shows the curve of one band and the harmonics it adds, and nothing of
where the bands are. The multiband's view (ADR-0450) already has what is wanted:
crossovers as vertical lines dragged across the equaliser's frequency axis, over
the spectrum before and after, one gesture shared by every view's handles
(`HandleEditor`, ADR-0449).

## Decision

1. **The same gesture, not a second drag.** A saturation's splits are handles of
   a `HandleEditor` of their own kind, `SaturationSplitEditor`: heard while
   dragged through `Player::previewEffect()` as a knob is, one "Change effect"
   when let go, the wheel and the arrows nudging and settling into one step,
   Escape giving a drag back. A split is a semitone a notch (a tenth with Shift),
   three significant figures when dragged, as a crossover is. The order and
   the least distance of the splits are the parameters' own ranges, so the view
   clamps nothing of its own.
2. **One handle in QML for both views.** The crossover handle of the multiband's
   view became `CrossoverHandle.qml`, which the multiband's crossovers and the
   saturation's splits are made of; the multiband's behaves as before.
3. **The value typed.** A double click on the handle, or Return on it, opens a
   field over it: "250", "2k" or "A4", as a frequency is written. Enter puts it in
   the song as one step (`HandleEditor::typeValue()`, which reads the text as
   the knobs do and keeps it within the parameter's range); text that is no
   frequency changes nothing and leaves the field open; Escape closes it. The
   multiband's crossovers have the same.
4. **What it shows.** Only while the sound is split in two or three, the view
   takes a strip under its curve and harmonics: the spectrum of the sound
   before and after the saturation (the equaliser's `EqSpectrum`, on the
   points inside the chain or the rig's block), the bands as columns between
   the splits over the frequency grid, the one whose curve is shown marked, and
   each band's name at its foot. A click in a column picks that band, as its
   chip does, and with the keyboard on the display the left and right arrows pick one. With two bands the low split is the only handle and the second band
   runs to the right edge. With one band nothing is drawn and nothing asks the
   meters for a spectrum. The view above the strip keeps its size: the effect's
   view is taller by the strip's room while the sound is split.
5. **Keys.** The handle's keys (arrows, wheel, Return, Escape) act only while it
   has focus, as the multiband's do; Tab reaches the display, then the handles, after the band
   chips. No shortcut of the application's is added, so the key map is as it was.
6. **Headless.** What the strip draws is the saturation's parameters
   (`effect-set`, `effect-list`) and the spectrum the meters already read; it
   adds no command and no step.

## Consequences

- A split saturation's view costs a scene-graph item of four small nodes and
  two spectra while it is open and split; nothing runs while it is closed or the
  sound is not split. A split moved rewrites a few rectangles.
- The same text field and the same parser serve every handle that has a
  frequency; a view that wants one calls `typeValue()`.
- Not seen in a real window: the layout of the strip under the harmonics at
  small sizes was checked only by the smoke test, which opens it with no
  warning.
- Left for later: a band heard alone from the strip (solo and mute are knobs),
  and the drives as handles on the columns.
