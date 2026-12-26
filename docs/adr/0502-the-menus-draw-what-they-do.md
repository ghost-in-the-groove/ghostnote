# 0502. The menus draw what they do

- Status: Accepted
- Date: 2026-12-26
- Changes ADR-0152 (Layout's rows), ADR-0206 (where the sound of a track is
  chosen), ADR-0413 and ADR-0441 (the menus of the effects and of the rig) and
  ADR-0501 (View ▸ Panels)

## Context

The bar had six menus. Edit held 55 commands of the note, the measure, the piano
roll and the program; Sound held playback, the sound of a track, its effects, its
rig and the devices, four levels deep. View repeated each choice of a look as a
submenu of names. A name alone did not say what "Lock the system breaks" or
"Scale velocities up" does to the song, and a row that could not run said why only
in a tooltip.

## Decision

**Nine menus, by what a command changes:** File, Edit and View; Note, Measure and
Track; Layout and Sound; Help. A thin line on the bar parts the groups. The effects
and the rig are of the track, the piano roll's edits of the note, the chat's
actions of Help.

**The row pointed at is drawn beside the list**, with what it would do now in a
title and a line, and why it cannot run when it cannot. What writes music shows
the song's own measures as the command would leave them: `MeasurePeek` runs the
edit steps of `ghostnote-cli edit` on a copy that shares every measure they leave
alone (ADR-0051), and lays out one or two measures. The rest are small drawings in
the colours of the theme (`MenuArt`), from the song's data: its tracks, its loop,
its chain of effects, its panels where they are.

**A submenu opens over the drawing of its row**, from the top, so nothing covers
the list it came from; its own drawing goes in a strip under its rows. A window
with no room beside the list, or under the rows, has menus without drawings.

**What is chosen by its look is one row of drawings** (`MenuTiles`): notation or
tablature, the pages, light or dark, where a system starts. What goes up and down
is one row with a value between two buttons (`MenuStepper`), and the place of the
panels a table (`MenuPlace`). These rows and the switches **keep their menu open**:
the change is seen in the drawing and in the window.

**Every command stays an `AppMenuItem` with its name**, its keys and its row in the
command palette, even where the menu draws several as one row (`listed: false`).
So the keys, the palette and the Keys dialog did not change.

## Consequences

- The drawings and the copy of the song are made for the row pointed at, only
  while a menu is open. `MenuPreviews` and the rows of a menu are made as the
  pointer rests on its name, or as it opens. The figures are in the pull request.
- A command added to a menu needs a drawing in `MenuPreviews.qml`, by its
  `command`; a test points at every row and asks for it.
- A preview shows what the edit steps do. A command whose work is not one of them
  (the tracks, the effects, the rig) is drawn, not tried.
