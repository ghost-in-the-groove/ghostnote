# 0233. Every command of the app reached by a step, or named as the window's

- Status: Accepted
- Date: 2026-12-02

## Context

The chat edits through the steps of `ghostnote-cli edit` and plays, shows and
opens files through tools of the window (`docs/chat-study.md`, section 5). A
command the app has and no step does is one the chat cannot do, and nothing
said which those were: the menus name 83 commands by id (ADR-0202), the
command palette names more of its own (the entry tools, the note effects, the
places to go), and some menu items have no id at all.

## Decision

1. **A table in `ghostnote_cli_steps`** (`app_commands.cpp`) lists every
   command of the app: the menus' ids in their order, the menu items without
   one as `menu: ` and where they are, then the palette's own ids, a family
   that the palette builds from a prefix and a name as `entry.value.*`, and the
   forms of a symbol as `symbol.slide.*` (ADR-0477). Each is
   done by steps, named by their forms (`paste <m> [track <t>] insert`;
   `time <m> <N/D>, key <m> <key>, ...` for the measure's dialog), or needs
   the window, for one of five reasons: `playing`, `view`, `files`,
   `settings`, `help`. Where a `ghostnote-cli` command does the same outside
   the window (`export`, `play --metronome`, `find --issues`), it says which.
2. **`ghostnote-cli app-commands`** prints the table, one command a line,
   and how many are done by steps and how many need the window; with
   `--json`, `{"commands": [{"id", "steps" | "window", "command"}],
   "bySteps", "window"}`.
3. **Held by tests**: a Catch2 test that each command is listed once, by
   steps whose verbs are steps there are or by a reason there is; and the
   case `cli.app_commands_match_the_window`, whose script reads the window's
   `Main.qml` and `CommandPalette.qml` and fails when a command id there is
   not in the table, when the table has one the window has not, when the
   number of menu items without an id differs from the table's, or when a
   `ghostnote-cli` command named is not one.

## Consequences

- On 2026-12-02: 157 commands, 97 done by steps and 60 needing the window
  (the transport and the sounds, the view and its panels, files, settings
  such as the keys and the second digit's wait, help). Every command that
  changes the song is done by steps.
- A panel's new command fails the case until it is in the table: with its
  steps, which may mean writing the step first, or with the reason it needs
  the window.
- The table names forms, not the words a command fills in: the app's
  commands act at the caret or the selection, the steps name their
  measures and tracks.
- Controls of the panels that are not commands (a fader, a field of the
  song's tracks) are not in the table; the song's settings they change all
  have steps (`mix`, `rename-track`, `tuning`, `program`, `credit`).
