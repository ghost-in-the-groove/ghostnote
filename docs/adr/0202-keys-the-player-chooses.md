# 0202. Keys the player chooses

- Status: Accepted
- Date: 2026-11-29

## Context

Every command had its keys written twice in the window: once as a `Shortcut`
and once as the text its menu item shows, and some (Ctrl+K, Ctrl+M, Ctrl+C,
Ctrl+V...) a third time in the score view's key handler. Players coming from
other tablature editors keep the keys their hands know, and keyboards that
are not American put some keys out of reach. Keys the player chooses are
among the features players of other editors ask for most.

The score view also types with the keyboard: letters, digits and signs put
notes, effects and durations; the arrows, Delete and Insert move and edit;
with Ctrl or Alt, the arrows and digits move by measure, change the string,
the voice or the pitch, or pick a tuplet (ADR-0032, ADR-0050). A key given to
a command takes it from the score.

## Decision

- `KeyMap` (ghostnote_app_view, the QML singleton `KeyMap`) holds each command's
  keys. A command is named by an id that stays from one start and one
  language to the next (`file.open`, `edit.chord`, `layout.looser`); the
  menus' items carry it as `command`. Its keys by default are the window's
  keys before they could be chosen, the one its menu item showed first (so the
  menus read as before on every platform), then the platform's standard keys
  where Qt has some (Ctrl+F4 to close and Alt+Backspace to undo on Windows,
  Ctrl+Shift+Z to redo...).
- A key runs one command: given to another, it leaves the one that had it.
  Keys that type or move in the score cannot be given: a letter, digit or
  sign without Ctrl or Alt, the arrows, Delete, Backspace, Insert, Return,
  Tab, Escape and the page keys without them, and the score view's own keys
  with them (Ctrl and an arrow, Alt and a digit...). Space and Home stay
  commands, as before. Nor can Alt and the letter that opens a menu in the
  language shown (Alt+F for File): the menu bar would take it.
- The window makes one `Shortcut` per menu item that names a command, with
  the keys the map gives it, running the item while it is enabled and shown.
  It is the only one with those keys: it is matched too while a panel's own
  window (ADR-0421) has the keyboard, and a second one there would make every
  key ambiguous, which Qt answers by running neither.
  The menu items, the buttons' tooltips and the command palette show the
  first key from the map. The score view's handler keeps only the keys that
  type or move; its copies of the commands' keys are gone.
- Edit ▸ Keys… lists the menus' commands with their keys. A key is taken away
  with its cross; Add keys listens for the next keys pressed: a refused key
  says why, a key another command has names that command and moves only on
  Give it here, any other key is given at once. Restore gives a command its
  keys by default again, Restore all every command's.
- Only the commands whose keys are not the defaults are kept, in the settings'
  `keys` group, read and written while the window remembers its settings
  (not during checks). A new version's new default keys reach every command
  the player left alone.

## Consequences

- `tests/app/test_key_map.cpp` checks the defaults (no key twice, none
  refused), the refusals, moving and restoring keys and what is kept; the
  smoke test runs a command from its keys, from keys given to it and not
  from keys taken from it, and drives the dialog with the keys pressed.
- A command added to a menu gets keys by naming its `command`; one with
  default keys also gets a row in `KeyMap`'s table.
- The keys that type in the score are fixed, and so are the keys inside the
  popups and the palette. Keyboards that are not American: ADR-0204.
