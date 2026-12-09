# 0379. Keyboard shortcut presets from Guitar Pro, MuseScore, and Dorico

- Status: Accepted
- Date: 2026-12-09

## Context

`KeyMap` (ADR-0202) lets the player rebind individual menu commands, starting
from Ghostnote's own defaults. Players arriving from Guitar Pro, MuseScore, or
Dorico often already know the non-typing shortcuts those programs use for
shared commands (measures, lyrics, text, redo, loops, and tool panels). Changing
them one command at a time is tedious, while hardcoding another program's
typing-key shortcuts (such as plain letters or `Ctrl+Del` / `Ctrl+9`) would
clash with score entry (ADR-0032, ADR-0050) or Windows AltGr characters
(ADR-0204).

## Decision

- `KeyMap` offers four built-in key sets identified by stable ids:
  - `"ghostnote"` (`tr("Ghostnote")`): Ghostnote's defaults (`kDefaults`).
  - `"guitar-pro"` (`tr("Guitar Pro")`): Guitar Pro 8 defaults for shared
    non-typing commands (`edit.measure` on `Ctrl+T` with `edit.text` moved to
    `Alt+T`, `view.songAndTracks` on `F3` with `view.pianoRoll` moved to `F7`,
    and `sound.loop` on `F9`).
  - `"musescore"` (`tr("MuseScore")`): MuseScore 4 defaults for shared
    non-typing commands (`edit.redo` on `Ctrl+Shift+Z`, `edit.lyrics` on
    `Ctrl+L` with `sound.loop` moved to `Ctrl+Shift+L`, `view.noteEffects` on
    `F9`, `view.songAndTracks` on `F10`, and `layout.pageBreak` /
    `layout.systemBreak` swapped between `Ctrl+Return` and `Ctrl+Shift+Return`).
  - `"dorico"` (`tr("Dorico")`): Steinberg Dorico defaults for shared
    non-typing commands (`edit.redo` on `Ctrl+Shift+Z`, `view.songAndTracks` on
    `Ctrl+1`, `view.pianoRoll` on `Ctrl+8`, `sound.loop` on `Ctrl+Shift+L`,
    and nearest non-typing modifier chords for popovers: `edit.chord` on
    `Alt+Shift+Q`, `edit.text` on `Alt+Shift+X`, and `edit.lyrics` on
    `Alt+Shift+L`).
- Every key in every preset is checked by tests to satisfy
  `KeyMap::refusal(key).isEmpty()` and to have zero collisions across commands
  within the same preset. Commands not overridden by a preset inherit
  Ghostnote's default keys.
- Player-chosen bindings (`chosen_`) always take precedence over the active
  preset:
  - Switching `preset` leaves every entry in `chosen_` intact and does not mark
    unchosen preset commands as customized (`isDefault(command)` remains
    `!chosen_.contains(command)`).
  - When a command in `chosen_` holds a key that another unchosen command's
    preset default would also claim, `keys()` strips that key from the unchosen
    command and `owner()` returns the player-chosen command so no two commands
    ever hold the same key.
  - `restore(command)` restores a command to `defaultKeys(command, preset_)`,
    taking its preset keys back from any command in `chosen_`; `restoreAll()`
    clears `chosen_` back to the active preset's defaults.
- When `remember` is on, `KeyMap` stores the active preset under the top-level
  `"keyPreset"` settings key only when it differs from `"ghostnote"`, reads
  `"keyPreset"` before reading the `"keys"` group (falling back to `"ghostnote"`
  for unknown ids), and compares stored per-command lists against
  `defaultKeys(command, preset_)`.
- Edit ▸ Keys… (`KeysDialog.qml`) adds a `Default set` `Picker`
  (`keysPresetPicker`) bound to `KeyMap.preset`, stopping active key capture
  before switching sets.

## Consequences

- `tests/app/test_key_map.cpp` verifies every preset's keys against `refusal()`
  and per-preset uniqueness, preset switching with player-chosen overrides
  (including key-collision precedence), `isDefault()` / `restore()` /
  `restoreAll()`, and `QSettings` round-tripping.
- Adding a new preset or changing a preset override requires keeping all keys
  within that preset collision-free and accepted by `KeyMap::refusal()`.
