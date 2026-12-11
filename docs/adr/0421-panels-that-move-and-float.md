# 0421. Panels that move between the edges and float in windows of their own

- Status: Accepted
- Date: 2026-12-10

## Context

The window's panels had fixed places. The note effects showed at the left of
the score (ADR-0109); the song panel and the tuner shared the right, one at a
time (ADR-0290); the lower panel held the tracks, the piano roll, the
instrument and the effects as tabs under the score (ADR-0265, ADR-0378,
ADR-0413). A rail at each edge held a button per side panel and one for the
whole lower panel. Where each showed, and whether it did, was spread over the
window's properties and the window state (`effects`, `songPane`,
`lowerPanel`, `lowerTab`).

Players asked for the panels to go where they work: the piano roll beside the
score rather than under it, the tuner at the left, the effects on a second
screen. A panel taken out must come back: closed, it goes back to where it
docks, hidden, and the rails show and hide each panel wherever it is.

## Decision

One model, `PanelLayout` (`src/app/src/panel_layout.hpp`, in
`ghostnote_app_view` and tested there), holds where every panel is. It knows
the seven panels and the edge each starts at: the note effects at the left;
the song panel and the tuner at the right; the tracks, the piano roll, the
instrument and the effects at the bottom.

- **Edges.** Each edge (`PanelPlace`: left, right, bottom) holds its panels
  in an order, shows one of them or none, and remembers the one it shows next
  (`chosen`, the old `lowerTab`). An edge left with no panel closes. In a
  window too narrow for both sides (`roomy`), opening the left closes the
  right and the other way round, as before.
- **Panels.** Each panel (`PanelEntry`) docks at one edge, shows or not, and
  may be in a window of its own (`detached`). Its edge keeps it in its list
  while it is away: that is where it goes back to. Hidden, by its own close
  button, its window's or its rail button, a panel in a window goes back to
  its edge, hidden; Back in the main window puts it back there, shown. Moved
  while in a window, it stays in it and goes back to the new edge.
- **Rails.** Each rail is drawn from the layout: the left one holds the left
  edge's panels, the right one the right edge's at its top and the bottom
  edge's at its bottom (where the lower panel's single button was). A button
  shows and hides its panel, is lit while it shows and has a dot while the
  panel is in a window; clicked then, it puts the panel back at its edge,
  shown. Its menu (right click, the menu key or Shift+F10)
  shows or hides the panel, docks it at another edge, takes it into a window
  of its own or puts it back, and puts every panel back. Dragged, a button
  docks its panel where it is dropped on a rail, in that order; dropped
  anywhere else, the panel goes into a window of its own there.
- **The lower panel's tabs are panels.** The lower panel is made once for each
  edge and each window that holds one of its tabs, and shows only those
  (`LowerPanel.tabs`): under the score it is what it was; at a side it is as
  wide as the player drags its edge (kept per panel); in a window it is the
  one tab. Only under the score does it span the window or take its height
  from its top edge. A tab's right click opens the same menu, and a button in
  its tool row takes the tab into a window. The note effects, the song panel
  and the tuner are made once and move: their items are given to the edge or
  the window that shows them.
- **Windows.** `PanelWindow` is a window that belongs to the main one (it
  stays above it and goes with it, and the app still quits when the main
  window closes), titled with the panel's name, with Back in the main window
  in a slim header. It opens where it was last (kept per panel, brought onto
  the screens as the main window is) and runs the main window's commands with
  their keys while it has the keyboard.
- **Kept.** `PanelLayout.state` is the whole layout as one JSON text, kept in
  the window state as `panels` in place of `effects`, `songPane`,
  `lowerPanel` and `lowerTab` (the project keeps no older settings yet). Read
  back, a panel it does not name docks where it starts and a name it does not
  know is left out. The tuner still starts closed, at its edge.
- **One way in.** The window's `showSongPane` and `showTuner`, the palette's
  `opened` and `lowerPanelState` follow the layout and set it, so the command
  line, the menus and the checks keep their names. View ▸ Panels has each
  panel's menu and Put every panel back; View ▸ Instrument shows the
  instrument tab.

## Consequences

- A panel never floats over the score inside the main window: it docks, and
  the score makes room, or it has a window of its own (`docs/interface.md`).
- Each edge and each window that holds lower-panel tabs makes a lower panel of
  its own, with its own zoom and scroll, the first time one of its tabs shows.
  With the panels where they start there is one, as before; spreading the tabs
  costs one lower panel per place they are spread to.
- What follows the piano roll (the lanes' menu, the zoom of View ▸ Piano roll
  lanes, the notes lane's edits) asks the layout which lower panel shows it.
- A panel's item moving between the main window and its own keeps its state;
  popups open in the window that shows the panel.
- The song panel, the tuner and the note effects at the bottom take the lower
  panel's height and the window's width; they were drawn for a side, and look
  it.
