# 0406. The window's remembered state is held once

- Status: Accepted
- Date: 2026-12-09

Amends ADR-0137.

## Context

ADR-0137 had the window "restore the panels, the zoom, the page and the view at
start, then bind `WindowState` to them". That was a short list of values. It has
grown to seventeen (the lower panel, its height, tab and lanes, the themes and
their pages, the layout marks, the second digit, the dimmed voices...), so each
new remembered value was written in about five places: a property in QML, the
copy in at start, the binding back, `WindowState` and its test. The dimmed
voices were held in six places. Every value was stored twice, once in the
window's holder and once in `WindowState`, and a binding that was forgotten
lost the value silently.

## Decision

- `WindowState` holds the live value of what only the window's interface used
  to hold: the song panel, the lower panel (open, height, tab), the
  continuous view, the layout marks, the second digit and the dimmed voices.
  Each is a property with its own setter and its own `...Changed` signal.
- QML binds to it directly: `showSongPane`, `continuous`, `layoutMarks`,
  `secondDigit` and the lower panel's `open`, `height` and `tab` are aliases of
  `windowState`'s properties, and the dimmed voices are read from it. The window
  has the same signals as before, so QML's mask of the window's signals
  (ADR-0265) is unchanged. `viewPrefs` and the copy in and out of these values
  are gone; a new one of this kind is a property and its test in
  `WindowState`, and the places that show it.
- The values hold their own signals so that the zoom, which changes with each
  frame of its motion, wakes none of them. `stateChanged` is left for the values
  below.
- What a command-line option opened (`--song-pane`, `--lower-panel`) stays open
  when the state is read: reading ORs the saved panel with what was set before,
  as the restore did. The tuner is not kept, and with it asked for the song
  panel stays as the command line has it.
- Values that another module owns and decides keep their owner: the themes
  (`Themes`), the lanes (`LowerLanes`), the zoom and what it follows
  (`ScoreView`, whose zoom moves by animation) and the effects palette (opens and
  closes itself). `restoreWindowState()` remains for these alone, and copies
  them in and binds them back, as ADR-0137 did.
- The settings keys and their reading are unchanged, so a saved state is
  read as before. It is still written as the app quits.

## Consequences

- Eight values are held once, and a test of `WindowState` through its
  interface covers each.
- The window may read the state before `Component.onCompleted`; a value set by
  the command line is in `WindowState` from the start.
- The rest of the copy (themes, lanes, zoom, palette) is a known leftover: moving
  them needs their owners to take the state as their store, which is a change for
  `Themes` and `ScoreView` of its own.
