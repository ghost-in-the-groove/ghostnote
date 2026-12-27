# 0153. Layout settings

- Status: Accepted; the density of a song that sets none, and what 100 % is, by ADR-0505
- Date: 2026-11-27

## Context

The page layout (ADR-0013, ADR-0014) reads a few numbers that a writer may
want otherwise for a whole song: the paper, the size of the staff, the margins,
how loose the music is set, how close staves and systems may come, and when a
short last system is stretched. They were constants of the engine and options
of `ghostnote-cli render`; the app always used A4 at 1.75 mm. A writer who wants
a looser score, or letter paper, would otherwise have to adjust every measure
or every system, which ADR-0152 does not allow for distances (nothing vertical
per system) and should not need for spacing. What would be adjusted in many
places is a setting of the song.

## Decision

- `LayoutSettings` in `ghostnote_core`, one per song, held by value in `Song`:
  paper width and height in millimetres (50 to 1000), staff space in
  millimetres (0.5 to 5), margin in millimetres (0 to a third of the shorter
  side), density in percent of every ideal space (70 to 150), the least
  distance between the lines of neighbouring staves and between their ink,
  the same for systems (0 to 20 staff spaces each), and the share of the width
  a last system must fill to be stretched (0 to 1).
- **The defaults are the constants they replace**: A4, 1.75 mm, 15 mm, 100 %,
  4 and 1 between staves (ADR-0013), 6 and 2 between systems and 0.6
  (ADR-0014). A song without settings lays out exactly as before, which the
  existing snapshots and a test of `pageOptions()` state.
- `checkLayoutSettings()` names the setting out of range, NaN included;
  `Song::setLayoutSettings()` checks before it changes anything.
- `changeLayoutSettings()` is one undo step, "Change layout settings", that
  changes what is drawn and never what sounds (ADR-0111); null when nothing
  changes.
- `notation::pageOptions(const core::LayoutSettings&)` turns them into
  `PageLayoutOptions`, which gains the density and the four distances.
  Density multiplies the ideal length of every spring before the ink is
  considered, so the tightest density still never puts ink under ink; the line
  breaker reads the widths it gives. The options are compared whole by
  `PageLayoutCache` (ADR-0052): a change of settings lays out again from the
  start, which is what a setting changed rarely may cost.
- `.ghost` writes `"layoutSettings"` on the song with only the values that
  differ from the defaults, and nothing when none does, so a song without
  settings is written byte for byte as before. Values are checked as they are
  read; a margin too wide for its paper is reported at `layoutSettings`.
  `formatVersion` stays 1.
- `ghostnote-cli edit` has the step `layout-settings <key> <value>`; `render` lays
  out with the song's settings, and `--paper`, `--staff-space` and `--margin`
  win over the one they name.

## Consequences

- The app and its PDF export lay out with the settings too: `paperFit()` gives
  their paper, staff space and margin to `layoutFitted()` and `ViewLayout`,
  which fit the staff space to the staves shown as before, and the rest go
  through `pageOptions()`. A dialog (Layout ▸ Layout settings…) changes them
  all as one undo step on OK and lays nothing out while it is edited.
- Held by value, the settings add 80 bytes to every copy of a song and nothing
  to the history but what one change holds.
- Settings that should be per part (staff size of a solo part) are out of
  scope: parts are outside 1.0.
