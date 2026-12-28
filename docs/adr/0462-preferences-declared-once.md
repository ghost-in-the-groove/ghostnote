# 0462. Preferences, declared once

- Status: Accepted
- Date: 2026-12-20

## Context

A preference the window keeps (the second digit's time, the interface scale,
the engraving style, the theme choices and the rest of `WindowState`) was
written down in five to seven places that nothing compared: the member's
default in `window_state.hpp`, the check that read it back in `window_state.cpp`
(its own list of times, scales or names), the setter, the dialog's list of
choices, the dialog's "is it the default" test, its reset button, and the menus
of `Main.qml`. The literal 700 of the second digit stood in the header, the
source, three times in the dialog and twice in the main window. Nothing failed
when one of them said 900.

## Decision

**A table declares each preference once** (`src/app/src/preferences.hpp`,
`preferences::kAll`): its key, its kind, its default and the range or the
choices it accepts. (Until 2026-12-28 also the section of Settings it belongs
to, which nothing read since the catalogue of ADR-0490 says it.)

- The key is the settings key and the name of the `Q_PROPERTY` of
  `WindowState` that holds it. The kinds are `Flag`, `Range` (a whole number,
  clamped), `Numbers` and `Names` (one of a list) and `Text` (any text; whoever
  owns the value validates it).
- `WindowState` takes its defaults, what its setters accept (a number clamped
  into its range, a choice outside the list refused) and what it reads back
  from the table, and writes every row to the settings in one loop. A key
  read back that the table refuses is the default.
- The face and stroke names come from `notation::kScoreFaces` and
  `kStaffStrokes`, so the engraving styles are declared once for the table and
  the notation module alike.
- QML asks for a row through `WindowState.preference(key)`, or for all of them
  through `preferences()`: a map with `key`, `kind`, `default`,
  `min` and `max` of a range and `choices`. Settings and the menus can show a
  default or a range from it instead of repeating one.
- `tests/app/test_preferences_table.cpp` walks the table: each row is well
  formed, is a property of `WindowState` of the right type, starts at its
  default, round-trips through the settings, clamps and refuses. A property of
  `WindowState` that is neither a row nor one of the window's own
  (panels, geometry, lanes, zoom) fails it, so a preference added without a row
  is caught.

Adding a preference is now a row in the table, a property with that key on
`WindowState` and its row in Settings.

There is no migration: the keys `darkPage` and `tracksCompact`, read once to
carry old settings over, are no longer read (nobody has them to keep).

## Consequences

- The settings the table covers cannot drift between the window and its
  defaults; the next step is for `PreferencesDialog.qml` and `Main.qml` to read
  their defaults, ranges and choices from `WindowState.preference()` and
  drop their literals, which is left to a later change because those files are
  under work.
- The other settings classes (the audio controller, the key map, updates, the
  pedal) keep their own keys; they can join the table when their rows are
  needed in the dialog.
- Reading the settings goes through `QObject::setProperty` for each row, once
  as the window opens: a name lookup per row, not a cost per frame.
