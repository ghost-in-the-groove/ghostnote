# 0457. Preset files: Ghostnote's and the player's

- Status: Accepted
- Date: 2026-12-19

## Context

ADR-0413 (sections 6 and 7) asks for presets in every effect's header:
Ghostnote's own, read-only, for an effect or a whole chain, and the player's
own, saved with tags, both opened into every setting and heard before they are
chosen; and for A/B beside them. Ghostnote already has presets of another
kind: a table in the code naming a few values of an effect (ADR-0430,
ADR-0436), used by `effect-preset` and the rig's blocks. Rig files
(ADR-0410) already show how a library of files in the settings folder is
read and saved. The command line must list, apply and save presets too
(ADR-0003), and the rig's A/B (ADR-0441, slice 23) will build on the same
store.

## Decision

1. **One file a preset**, `.ghostpreset`, JSON written by the native format's
   writer: `format` `ghostnote-preset`, the format's version, the generator,
   `name`, `tags`, and either `effect` (one effect) or `chain` (effects in
   order). Each effect is written as a song's chain writes it: its kind, a
   chain's bypass switch, and only the values away from their defaults, by
   name. A preset is a setting, not a place in a song: no effect id, no
   changes during the song; a preset of one effect has no switch.
2. **Read leniently where it can be**: a chain's effect of a kind this
   Ghostnote does not know is left out with a warning, as in a song; a preset
   of one effect of such a kind does not open. Tags are kept lower-case,
   without repeats, at most eight of 32 characters; names at most 80.
3. **A file opens into every setting**: a value it does not name goes back to
   its default, so a preset sounds the same whatever was there before. The
   code's table (ADR-0430) keeps setting only what it names. Both are one
   "Apply preset" step. A chain preset replaces the chain as one "Apply chain
   preset" step; its effects get new ids above the ones they replace, so a
   change during the song or a meter still pointing at an old effect finds
   nothing rather than the wrong one.
4. **Ghostnote's files are built into the io library** (`src/io/assets/presets`,
   embedded by CMake as the cabinets are into core), not into the app's
   resources as ADR-0413 says: the command line lists and applies the same
   ones. They are read once, the first time they are asked for, and kept.
   Each has an id (`compressor.gentle-glue` → `gentle-glue`) used by the
   command line, and a name the window translates.
5. **The player's are files of `presets` in the settings folder**, no index:
   the folder is read when its list is first wanted and kept in memory until
   a save or a deletion reads it again. A file that cannot be read is listed
   with its problem and can be deleted. A new file's name comes from the
   preset's name, numbered when taken; "Save" writes over the file it came
   from.
6. **Heard before chosen**: moving through an effect's list hands the player
   the values that differ from what plays (`Player::previewEffect()`, as a
   dragged knob), and gives back what the one before changed; leaving the
   list gives the song's values back. A chain preset is heard before it is
   chosen only when its effects are of the chain's kinds in the same order;
   otherwise, and for its switches, it is heard once chosen.
7. **A/B belongs to the editor**, keyed by the chain's place and the effect's
   id, never in the song: the first switch keeps the values as both settings,
   each switch after that is one "Change effect", "Copy A to B" makes them
   equal. Another song, or another document, forgets it; undo does not move
   it.
8. **`EffectPresetStore`** (the app) is plain C++ over io's library, shared
   by every editor; the rig's editor does not offer presets yet
   (`presetsOffered()`), slice 23 of ADR-0441 turns it on.

## Consequences

- A preset written by a later Ghostnote opens with what this one knows; one
  written now opens later because unnamed values are defaults.
- Every preset file of Ghostnote's is a few hundred bytes compiled into the
  program; the player's folder costs a read of each file the first time a
  list opens, which is the figure to watch if folders grow to thousands.
- Two kinds of preset exist, the table's partial ones and the files: the
  window lists both, the table's first; folding the table into files is left
  for when the rig's blocks use files.
