# 0413. The effects in the window: the chain, one frame, displays only while shown

- Status: Accepted
- Date: 2026-12-10

## Context

Milestone 8's effects work headless: a chain per track, a reverb bus, a
delay bus and a master chain (ADR-0340), the equaliser, the compressor, the
saturation, the reverb, the delay, the limiter, the transient shaper, the
utility and the multiband dynamics (ADR-0341 to ADR-0349, ADR-0389), every
parameter changing during the song (ADR-0342) and meters of any point read
while playing (ADR-0386). Only `ghostnote-cli` adds and edits them. The
window shows each parameter as a lane of the lower panel (ADR-0375), but a
player cannot add an effect, turn one off or open one. And an edit made in
the window would not be heard: the transport hands the player the new mix of
an edit that keeps the sequence (ADR-0039), never the chains
(`Player::updateEffects()`), and a chain edited leaves the sequence equal, so
the song is not loaded again either.

What the roadmap still asks of the interface (`docs/roadmap.md`, Milestone 8):
the caret's track's chain in the lower panel, left to right, effects added,
removed, reordered and bypassed there; one look across every effect (one
header with bypass, preset, A/B and reset; one decibel scale shared by the
displays and the meters; one set of knobs); the display as the interface;
each effect on its face (a preset and up to four macros) with its full view
one named door away (`docs/depth-study.md`, 8 and 9); each effect's own
display (the EQ's curve and spectra, the compressor's levels and transfer
curve, the saturation's curve, the reverb's decay per frequency); the meters
in the lower panel; each track's card in the song panel with a small EQ
curve, a gain-reduction meter and its sends; presets of Ghostnote's and of
the player's, whole chains too. FabFilter's names, style names and look are
not used.

And the limits every task keeps (Milestone 8, "As light as they can be"):
displays only while shown, read from a ring the audio thread fills, analysed
and drawn away from it, stopped when hidden; nothing on the audio thread
allocated or locked; costs measured and written in `docs/performance.md`.

This ADR settles once what every one of those pull requests needs: where the
effects live in the window, how an edit reaches playback, the frame they all
share, how the displays get their data and how they are painted, A/B and
presets, and the order of the work. Its first slice, the chain in the lower
panel, lands with it.

## Decision

### 1. Where the effects live

- **The lower panel's Effects tab**, a fourth tab beside Tracks, Piano roll
  and the instrument (ADR-0265). Its tool row picks the chain it shows: the
  caret's track's, by default and following the caret, the reverb bus's, the
  delay bus's or the master's.
- **The strip**: one card per effect, left to right in the order the sound
  goes through them, joined by a line, and a card at the end that adds one
  (its menu lists every kind). A chain with none says what the strip is for.
  A card has its switch (on, or off: the sound goes past it), its name and a
  menu (Turn off or on, Move earlier, Move later, Remove); it is dragged to
  another place, a mark showing where it lands. The card chosen last is the
  current one, which the menus act on.
- **Every gesture is one undo step** of core's edits (`addEffect`,
  `removeEffect`, `moveEffect`, `bypassEffect`, `setEffectParameter`,
  ADR-0340) run by the document (`ScoreDocument::executeEdit()`), named in
  the Edit menu as the CLI names them. An edit the song refuses (a chain of
  16) says why through `editFailed`.
- **`EffectChainEditor`** is the chain as the window reads and edits it: a
  list model whose rows change one at a time (an effect added inserts its row,
  the others' cards stay), kept with the window so that Sound ▸ Effects works
  with the panel closed. The strip is made only while its tab shows.
- **The commands** are in Sound ▸ Effects (Add effect ▸ each kind, Turn the
  current effect off or on, Move it earlier or later, Remove it, and which
  chain to show) and View ▸ Effects, with ids `effects.*` and `view.effects`,
  in the command palette as every menu item is (ADR-0135). No default keys:
  the player gives them keys (ADR-0202). `ghostnote-cli app-commands` names
  the steps that do the same (`effect-add`, `effect-remove`, `effect-move`,
  `effect-bypass`; ADR-0233).
- **A full view opens in the same tab**, under the strip, which folds to a
  row of small cards while it is open (section 3). No effect opens a window
  of its own in this milestone: the panel grows with the window and is made
  taller by its edge, and the displays fill the room they are given.

### 2. Playback hears every edit

- On every edit that keeps the sequence, the transport hands
  `Player::updateEffects()` the edited song when its chains' numbers changed
  (each chain's length, each effect's kind, switch and values, the sends):
  a vector of them, compared with the one handed last, so that an edit of
  the notes or of the mix does not touch the audio thread for the chains.
  The player takes the values at its next block, gliding as a lane does.
- When `updateEffects()` refuses (an effect added, removed or moved: the
  chain's processors are made with the song), the song loads again, keeping
  its sounds and its place (ADR-0112), once the sequence follows the edited
  song. The rebuilt sequence of such an edit equals the old one, so the
  document says so with `sequenceSongChanged()`: the song the sequence was
  made from moved on while `sequence()` stayed.
- A player published after preparing, or made for a device's new rate, is
  handed the chains too, and loads again when they changed shape meanwhile.

### 3. One frame for every effect

Every effect's view is made of the same parts, in the app's theme and the
track's hue:

- **The header**: the switch, the effect's name, its preset (section 7), A/B
  (section 6) and a reset to the defaults, each one undo step.
- **One knob** (`Knob.qml`): dragged up and down, the wheel, a double click
  to type a value (as the units are written: "-6 dB", "2k", "A4" for a
  frequency, "1/8." for a time), Shift for the fine step; its value written
  by the lanes' formatting (ADR-0375), named for what is heard. A knob dragged
  is heard at once without an undo step, as a fader is (ADR-0039): the player
  is handed the one value (`Player::previewEffect()`, an atomic store, no
  song copied); letting go is one "Change effect".
- **One decibel scale** (`DecibelScale`), the same ticks and range in every
  display and meter, so a level reads the same everywhere.
- **The face and the full view** (`docs/depth-study.md`, 8): the face is the
  card, grown while the chain has room, with up to four macros; the full view
  ("Open", on the card, never only in a menu) is the display where everything
  is edited, the knobs floating over it or pinned beside it, the expert
  sections folded with a mark and a reset when they are not at their
  defaults. The panel remembers, from one run to the next, whether a full
  view was open and which.
- **Macros are real parameters**: a table in core gives each kind its four
  (the EQ: low, middle, high, air; the compressor: amount, speed, output, mix;
  the saturation: drive, tone, output, mix; the reverb: space, decay,
  brightness, mix; the delay: time, feedback, tone, mix; the limiter: ceiling,
  gain, release; the transient shaper: attack, sustain, output, mix; the
  utility: gain, width, lows in mono; the multiband: depth and a gain a band),
  each a list of parameters with ranges. A macro moved sets them as one step;
  it keeps no value of its own, so the face and the full view never disagree.
  Hovering over one lights what it moves.

### 4. How the displays get their data

Spectra and levels come from the ring the audio thread fills, are analysed
and drawn away from it, and stop when hidden. Nothing runs for a view that is
not shown.

- **One `MeterHub`** in the window holds every `audio::Meter` it reads
  (ADR-0386), one per point however many displays show it. A display asks for
  its point while it is visible (its tab shown, the panel open, the window not
  minimised) and lets it go when hidden; the hub lets the meter go when no one
  asks, and the audio thread stops copying for it.
- **It reads on one timer of 30 Hz**, running only while a point is asked for
  and the song plays or a tail still sounds (the readings above -100 dBFS);
  paused and silent, there is no timer.
- **The analysis runs on the interface thread**, in `Meter::read()`: by
  ADR-0386's measures a point costs 0.7 ms a second and a spectrum 72 µs a
  reading, so four points with spectra at 30 Hz take about 12 ms a second,
  1.2 % of the thread. It moves to a worker if a tick ever takes more than
  2 ms (measured in the meters' pull request).
- **Points inside a chain**: the EQ's spectrum before and after it needs a
  point before an effect of a chain (`MeterPoint` before effect `n`), added
  with the EQ's view; the gain reduction on the cards comes from the readings
  of the chain's point (`gainReduction[]`).
- **Curves that do not depend on the sound** (the EQ's response, the
  compressor's transfer curve, the saturation's curve, the reverb's decay per
  frequency, `reverbDecay()`) are worked out from the values when a value
  changes, by core, and kept until the next change.

### 5. How the displays are painted

Measured on this machine (`docs/performance.md`, "The effects' strip and
displays"; the `dev` build, Debug, which slows both ways alike): a display of
960 by 240 pixels holding a grid, a spectrum filled, an EQ curve of 481
points stroked two pixels wide and the area under it, made every frame.

| Painted by                      | Each frame (mean) | Sent to the GPU each frame |
| ------------------------------- | ----------------- | -------------------------- |
| QPainter into an image, 1x      | 3.0 ms            | 900 KiB of texture         |
| QPainter into an image, 1.5x    | 5.0 ms            | 2 MiB of texture           |
| QPainter into an image, 2x      | 6.0 ms            | 3.5 MiB of texture         |
| Scene-graph geometry, any scale | 38 µs             | 51 KiB of vertices         |

- **Displays that move are scene-graph items** (`QQuickItem::updatePaintNode()`
  with `QSGGeometryNode`s, as the lanes' grid is, ADR-0265): the curve an
  antialiased strip (a core and a pixel of feather each side, coloured
  vertices), areas and spectra triangle strips, their vertex arrays kept and
  rewritten in place. A frame costs the geometry, eighty times less than the
  image and the same on any screen; a QPainter image costs milliseconds and a
  texture upload a frame, twice as much on a dense screen. The lanes stay
  `QQuickPaintedItem`s: they change when the song does, not every frame.
- **What does not move** (the grid, the scale's ticks) is its own node, built
  on a resize; the labels are QML text over the item.
- **No QML `Shape` for displays**: each costs about a millisecond to make
  (`docs/interface.md`) and its curve renderer triangulates again on every
  change. Icons stay `Shape`s.
- **The strip itself is plain QML** (rectangles, labels and two icons a card).

### 6. A/B

A/B compares two settings of the effect shown. The editor keeps the other
setting for as long as the song is open, never in the song or its file:
switching swaps the effect's values with it, one "Change effect" step; "Copy
A to B" makes them equal. Closing the song forgets it. In a rig, a
setting of a block has the macros that move it too, since its knobs turn them,
and another rig in its place starts with settings of its own.

### 7. Presets

- **Ghostnote's own** are read-only files of the native format (an effect, or
  a whole chain), carried in the app's resources; **the player's own** are
  files with tags in the settings folder, saved from the header ("Save",
  "Save as") and opened into every setting.
- **Heard before chosen**: moving through the list hands the player the
  preset's values as a dragged knob does (section 3), without an undo step;
  choosing one is one step, a chain preset replacing the chain as one step
  too.
- Names are Ghostnote's own; FabFilter's names, style names and look are not
  used.

### 8. The order of the pull requests

1. **The chain in the lower panel** (this ADR's pull request): the Effects
   tab and its strip, Sound ▸ Effects and View ▸ Effects, playback hearing
   every edit (section 2).
2. **The frame**: `Knob.qml`, the header, `DecibelScale`, the value typed,
   `Player::previewEffect()`, and a full view of any effect made of its
   parameters as knobs in groups, the door "Open" on each card.
3. **The faces**: the macro table in core, four macros on each card, the
   lights on what a macro moves.
4. **The meters**: `MeterHub`, the meters of the chain's point and the master
   at the strip's end (loudness, peak and true peak, correlation), the gain
   reduction on the cards; the cost of a tick measured.
5. **The EQ's view**: the curve and its nodes, a band added by a click with
   its preview, drag and wheel, the spectrum before and after (the points
   inside a chain), a piano along the frequency axis, a band heard alone.
6. **The compressor's view**: input, output and gain reduction scrolling
   under the controls, the transfer curve with the live level on it.
7. **The saturation's view**: the curve with the live input on it and the
   harmonics it adds, the curve dragged for the amount.
8. **The reverb's and the delay's views**: the decay drawn per frequency; the
   delay's repeats on the song's grid.
9. **The limiter's, the transient shaper's and the utility's views**: the gain
   reduction and the loudness while playing; the shaper's two followers; the
   utility's width and lows.
10. **The multiband's view**: its crossovers dragged on the spectrum, each
    band's reduction.
11. **The track cards**: each track's card in the song panel with a small EQ
    curve, a gain-reduction meter and its sends, read through the same hub.
12. **Presets**: Ghostnote's own for each kind and a few chains, the player's
    own with tags, heard before chosen, A/B in the header.

Each keeps to the same rules: the theme's colours and the track's hue, every
string through `qsTr` with its Spanish, accessible names and Tab focus, keys
only in the key map, no animation longer than `calm`, `app.smoke` with no QML
warning, the document's behaviour tested in `tests/app` (ADR-0181), and what
it costs in time and memory measured in its pull request.

## Consequences

- The chain is edited in the window and heard as it is edited. A note or mix
  edit compares one vector of the chains' numbers (a few hundred doubles in a
  song of many effects) and touches nothing else; an effect added, removed or
  moved loads the song again once, keeping its sounds.
- The strip costs nothing while its tab is hidden; the editor kept with the
  window reads the shown chain on each edit (`docs/performance.md`, "The
  effects' strip and displays").
- `ScoreDocument` gains `sequenceSongChanged()` and `executeEdit()`; the
  transport listens to the first.
- The effect lanes name an effect by its place (ADR-0375): an effect moved
  leaves a lane shown on whichever effect then stands at that place. Lanes
  that follow the effect need a stable effect id, a task of its own.
- The meters' timer and analysis stay on the interface thread until measured
  otherwise; the scene-graph items need a test of their geometry (their
  vertices for known values) as the lanes' grid has.
- The full view in the lower panel needs a taller panel than the lanes do;
  its least height is decided with the frame's pull request.
