# 0441. The guitar rig in the window: a tab of its own, two faces over one editor

- Status: Accepted
- Date: 2026-12-15

## Context

The guitar rig works headless (ADR-0410 and the ADRs of its tasks): a track
holds up to 8 rigs of up to 24 blocks joined by cables, with macros,
snapshots, rig changes at places of the song, captures, cabinets, an amp and
pedals, six rigs that come with Ghostnote, predicted and measured costs.
`ghostnote-cli` is the only way to make or change one. ADR-0410 says only
that the interface "follows the headless work, in the lower panel's order".

What the roadmap asks of it (`docs/roadmap.md`, Milestone 9) is a rig with
two faces (`docs/depth-study.md`, section 8): a quick view where a rig is
chosen by name and heard before it is chosen, its blocks a strip in a fixed
order with two or three knobs each; and a board of pedals and cables. Both
edit the same rig. Around them: macros and snapshots on screen, one assign
dialog, the commands at the caret, files loaded from disk with their author
and licence shown, and what each block costs.

Much of the ground is laid. ADR-0413 settled the frame every effect of the
mix shares (a strip of cards, one knob, one header, the display as the
interface, meters read by one hub only while shown) and how an edit of a
chain reaches playback. Its pull requests 1 to 5 have merged, the sixth is
in progress and 7 to 12 are to come. ADR-0421 made every tab of the lower
panel a panel that docks at any edge or goes into a window of its own.

Reading the code for this plan showed two things it has to deal with first:

- **An edit of a rig made in the window would not be heard.** The transport
  decides whether to hand the player an edited song by comparing the numbers
  of the chains and the sends (`effectValues()`,
  `src/app/src/audio_controller.cpp:44`). A rig is not among them, and a
  rig's edit leaves the sequence equal, so nothing is handed over.
- **The frame is written for the mixing chain.** `Knob`, `MacroKnobs`,
  `EffectView`, `EffectHeader`, `EqView` and `EqEditor` name
  `EffectChainEditor` as the type of their editor. A rig's block is the same
  `core::Effect`, but it is found in another place, its values may come from
  a macro or a snapshot, and its edits are other commands.

This ADR settles, once for every pull request of the rig's interface, where
it lives, what the two faces share, what each one is, what has to be made
headless first, what it may cost and the order of the work. No code lands
with it.

## Decision

### 1. Where the rig lives

- **A tab of its own in the lower panel, Rig**, between the instrument and
  Effects: Tracks, Piano roll, Instrument, Rig, Effects. It is the order of
  the sound: the instrument plays, the rig makes its sound, the chain mixes
  it. It is the eighth panel of `PanelLayout` (`rig`, at the bottom to start
  with), so it docks at any edge and goes into a window of its own as they
  do: that is how a board gets a whole screen.
- **Beside the mixing chain, not inside it.** One strip holding both was
  rejected: a chain is a list and a rig is a graph, a chain belongs to a bus
  or the master too and a rig never does, and a rig of 24 blocks before a
  chain of 16 is a strip nobody reads. Each tab shows the other at the edge
  where the sound crosses: the Effects strip of a track with a rig starts
  with a small card, "Rig: Crunch", that opens the Rig tab; the rig's strip
  and board end at a small card, "Effects", that opens the other.
- **It shows the rig in force at the caret**, of the caret's track. Every rig
  of the track is a chip in the tool row, in the track's order, with the
  measure it first plays from; a click shows that one instead, until the
  caret moves to another rig's stretch or another track. A rig no change
  names says "not used yet".
- **A track without a rig** shows the browser (section 4) with one line above
  it: the track plays its instrument alone. Choosing a rig is the first
  gesture, not "add a rig" and then "choose".
- **It remembers its face.** From one run to the next: the quick view or the
  board, and whether a block was open, as the Effects tab remembers its view
  (`WindowState`).
- **The commands** are in Sound ▸ Rig and View ▸ Rig, with ids `rig.*` and
  `view.rig`, so the palette has them (ADR-0135) and the player can give them
  keys (ADR-0202). None has a key to start with. `ghostnote-cli
  app-commands` names the step that does the same (ADR-0233).

### 2. One rig, one editor, two faces

- **`RigEditor`** is the rig as the window reads and edits it, as
  `EffectChainEditor` is for a chain: a list model with one row a block,
  whose rows change one at a time, plus the rig's name, trim, macros,
  snapshots and changes. It is kept with the window, so Sound ▸ Rig works
  with the panel closed. The quick view and the board are two sets of
  delegates over this one model: neither holds a value of its own, a block
  selected in one is selected in the other, and switching face is not an
  edit.
- **One base for both editors.** `EffectEditor`, an abstract list model,
  takes what the frame uses today from `EffectChainEditor`: the open view
  (its kind, sections, values, macros, switch, whether it is at its
  defaults), writing and reading a value as text, a knob's preview and
  commit, a macro's preview, commit and lights, a part heard alone, and the
  two meter points around the open effect. `EffectChainEditor` and
  `RigEditor` derive from it and answer with their own place and commands.
  In QML the change is the type of one property in each file.
- **Reused as it is after that**: `Knob` and `KnobField`, `MacroKnobs`,
  `EffectHeader`, `EffectView` with its folded sections, every display of
  ADR-0413 (a rig's equaliser and compressor open in the same views as the
  mix's), `MeterHub`, `DecibelScale`, presets and A/B in the header.
- **The card becomes a file of its own** (`EffectCard.qml`), taken out of
  `EffectChain.qml`: the switch, the name, the menu, the main knobs and the
  lights are the same in both strips. The rig's adds its share of the
  processor and a clip light.
- **A knob says who moves it.** Four marks, all drawn by `Knob` from what the
  editor answers, each with its words for a screen reader and the pointer:

  | Mark | Means | Turning it |
  |---|---|---|
  | the macro's number, an arc over its range | a macro drives it | turns nothing; says which macro and offers to take it off |
  | a dot filled | it differs in the snapshot shown | changes the snapshot (section 5) |
  | a small wave | it changes during the song (a lane) | changes the value it starts from |
  | a note or a wah mark | it follows the notes or the wah marks | changes the value where nothing is followed |

- **Every gesture is one undo step** of core's edits, named in the Edit menu
  as the command line names it, run by `ScoreDocument::executeEdit()`. A
  refusal says why through `editFailed`.

### 3. The quick view

It is what the tab opens with, and all a player needs for a chain in a row.

- **The header**: the rig's name, which opens the browser; Save; A/B; its
  share of the processor; and "Edit rig", which opens the board.
- **The strip, in a fixed order**: Input, Pedals, Amp, Cabinet, After the
  amp. A pure function of the app's view library, `rigStrip()`, puts each
  block in a section from where it stands, never from its kind: the amp is
  the rig's first amp block or, without one, its last capture before the
  cabinet; what comes before is a pedal, what comes after the cabinet is
  after the amp. So any rig in a row shows here in its real order, whatever
  its owner did with it on the board.
  - *Input* always shows: the trim, the level that arrives and its clip, and
    the blocks that stand at the rig's input (octaver, whammy, a gate placed
    first).
  - *Amp* and *Cabinet* show an empty place with what it is for when the rig
    has none; a click picks one.
  - Each section ends with "+", whose menu lists only the kinds that belong
    there, those that will not fit greyed with the reason (section 8).
- **A card** is the shared card with two or three main knobs: the kind's main
  knobs where core has a table of them (ADR-0417), extended to the kinds that
  only sit in a rig. Dragged, it moves within its section or to another, a
  mark showing where it lands. "Open" shows the block's full view in the same
  tab under the strip, which folds to small cards as the Effects strip does.
- **Parallel paths are shown, not hidden.** The stretch between where the
  sound divides and where it meets again is one wider card, "2 paths", with
  each path's blocks as small cards that can be switched and opened. Adding
  or moving across paths is the board's work; the card has its door.
- **Macros at the right**: the slots in use, in slot order, each the same
  knob; pointing at one lights the knobs it moves. A rig without macros
  gives them no room.
- **The snapshots' row** under the header: "Rig" and the slots in use, the
  one shown lit (section 5).
- **A/B** is ADR-0413's section 6 for a whole rig: the editor keeps the other
  rig while the song is open, never in the song or its file; switching swaps
  them in one step; "Copy A to B" makes them equal.

### 4. Choosing a rig: the browser

- It opens inside the tab, over the strip, not as a dialog: the score stays
  in view and playback goes on. The rig's name, or the command "Choose a
  rig", opens it; Escape closes it.
- **The list** has the six of Ghostnote first, then the player's. A search
  field, and chips over it: style (clean, crunch, lead, metal, bass,
  acoustic), gain (low, medium, high), cost (light, medium, heavy),
  favourites and recent. Style and gain are tags, written in the table of
  Ghostnote's rigs and by the player when saving. **Cost is never typed**: it
  is worked out from this machine's timings (`predictedCost()`): under 2 % of
  a core is light, to 5 % medium, above heavy; with a block not timed yet it
  says so.
- **Heard before it is chosen.** Moving through the list while the song plays
  puts that rig on the track as soon as it is prepared, with the song
  unchanged and nothing to undo. Enter chooses it, Escape gives the song's
  rig back. With the song stopped, Listen plays the caret's measure and the
  three after it in the mix and stops, also when an A-B loop is set, which
  waits for it (2026-12-25); on a track with no note there, it is
  dimmed and says why. A request waits 120 ms after the last move, and a
  newer one replaces one that waits, so running down the list prepares one
  rig, not thirty.
- **How it is heard** (an *audition*): a pure function of core,
  `songWithRig(song, track, rig, snapshot)`, gives the song in which the
  track plays that rig throughout. While an audition is on, the transport
  passes every song it hands over through it, so an edit made meanwhile is
  heard in the audition too and the document knows nothing of it. The song is
  sequenced and prepared on the worker that loads songs, keeping its sounds
  and its place (ADR-0112). Its figures to beat: eight guitars with rigs
  sequence in 5.7 ms and load in 1.8 to 3.1 ms (`docs/performance.md`, "Rig
  changes").
- **Choosing replaces the rig shown in place**, one step, "Change rig": the
  rig keeps its identifier, so the changes of the song that name it stay. A
  macro's lane stays with its slot where the new rig has one (Ghostnote's
  rigs use the same four slots for gain, tone, ambience and level); other
  lanes of the old blocks go, and a notice says how many. "Add as another
  rig" is in the row's menu, for a song that changes between them.
- **The player's own rigs** are rig files (`.ghostrig`, ADR-0414) in the
  settings folder, beside an index (names, tags, favourites, recents, each
  file's size and date) so that listing them opens none. Saving writes the
  rig with the files it carries; a rig of Ghostnote's is saved as a copy. A
  `.ghostrig` dropped on the tab is chosen; one sent by someone else is
  opened by Open rig… and added to the list by Save.
  *Settled by its pull request (8):*
  - The folder is `rigs` in the app's data folder; the index is `index.json`
    in it, read through `listRigLibrary()`. A file whose size and date are as
    the index has them is not opened; one that is new or changed is read for its
    name and tags only (its `rig.json`, not its files). A missing or damaged
    index is built again, losing favourites and recents; a file that cannot be
    read stays in the list with its reason. Rigs of one name are both kept,
    each in a file of its own (`Name.ghostrig`, `Name 2.ghostrig`) and shown as
    `Name`, `Name (2)`.
  - **The tags are in the rig file**, as `"tags": {"style", "gain"}` beside
    `"rig"` in `rig.json`, so that a rig sent to someone arrives tagged; the
    index only caches them. Favourites and recents are the player's, not the
    rig's, and live only in the index. The format changed outright, with no
    migration: a file without `"tags"` has none.
  - A rig's name may hold what a file name cannot: those characters become `_`,
    a name Windows keeps for a device (`CON`, `NUL`, `COM1`...) gets a `_` after
    it, and a long name is cut at a character. The rig keeps the name it was
    given; the file's name is only where it lies. Renaming and tagging write the
    file again with the files it carries, and are refused for a rig that opens
    with warnings, since writing it would lose what they say.

### 5. Macros, snapshots and assigning

- **What is shown is what is edited and heard.** The row says Rig or one
  snapshot. The caret chooses which, by the change in force there. Another
  one picked in the row is heard in its place, through the same audition as
  the browser, and a line says so ("Heard instead of Verse") with two doors:
  "Use it from here", which writes the change at the caret, and "Back".
- **A knob turned with a snapshot shown is written into that snapshot**, one
  undo step, and takes the filled dot. Its menu and the palette have "Back to
  the rig's value" and "Give it to the whole rig". The roadmap asked for a
  changed knob to be marked until saved into the snapshot or reverted; a
  value neither saved nor undone would be a second place where a rig's sound
  lives, lost on a click elsewhere and absent from the render. Written at
  once, the mark says the same, and Undo and the two commands do the rest. A
  macro turned goes into the snapshot the same way. Dragged while the song
  plays another snapshot, a knob is heard for as long as it is held.
- **What a snapshot cannot hold** (a file, a cable, a capture's quality:
  `rigParameterMoves()`, `rigBlockSwitches()`) changes the rig and says
  "for the whole rig" beside the control.
- **Storing one**: "+" in the row stores the rig as it stands in the first
  free slot and shows it; its menu renames, stores over and clears it.
- **One assign dialog** (`AssignDialog.qml`), from a right click, the menu
  key or "Assign" in the block's full view. It is a small popup on the knob
  with one list: *a macro* (a slot, or a new one, with the range's two ends
  as knobs of the same parameter and an invert switch); *snapshots* (the
  value in each, side by side); *a lane* (shows the parameter's lane in the
  Piano roll tab); *the score* (the notes or the wah marks, for a parameter
  that can follow them); *a MIDI pedal*. The macros' targets are listed and
  removed in the same popup, opened from the macro.
- **A pedal moves macros, not knobs.** Assigning a knob to a pedal makes or
  picks a macro for it: one rule for what moves what (ADR-0410, section 2).
  The pedal's controller number, range and macro slot are settings of the
  player's machine, not of the song, and act on the rig shown at the caret.
  Its movement is heard at once as a macro being dragged is, and is not
  written: drawing the lane is what keeps a movement.
- **Lanes**: the Piano roll tab's lanes gain the rig's parameters and macros,
  named `rig:<rig>:<block>:<parameter>` and `rig:<rig>:macro:<slot>` by
  identifiers, so that a block moved keeps its lane.

### 6. The board

"Edit rig" opens it in the same tab, in the strip's place: the header, the
macros and the snapshots stay where they are.

- **Blocks** are small cards: the colour and icon of their category, the
  name, the switch, the share of the processor and the clip light. They carry
  no knobs: the board is for what goes where, and the block selected has its
  full view under the board, as under the strip. The rig's input and output
  are fixed ends.
- **Cables** are drawn one line for a mono signal and two for a stereo one,
  with a mark where a stereo signal is summed to one (`rigWidths()`), so that
  a pedal that narrows the sound is seen. Audio cables only: what moves a
  knob is a mark, a lane or a macro.
- **Laid out by itself, left to right.** `rigBoardLayout()`, a pure function
  of the app's view library, gives each block a cell: its column is the
  longest way to it from the input, its row its path, the first path kept
  straight. A block the player moved keeps the cell the rig holds for it
  (`RigBlock::at`), and the others make room. "Lay out again" forgets the
  moved cells, one step. The cells never change the sound: the list's order
  and the cables do.
- **A block always goes into a cable.** The model has no loose blocks (every
  block reaches the output), so the board never shows one: while a block is
  dragged in, the nearest cable lights and shows the place it would take, and
  that is where it lands. Dropped on a block's card, it goes after it.
- **The bar of blocks** at the bottom has a tab per category (drive,
  dynamics, filter and wah, pitch, modulation, delay, reverb, amp, cabinet,
  utility), a search field and favourites. A block is dragged from it, or
  added after the selected block with Enter. It folds away.
- **Taken out**: dragged onto the bar, which says "Drop to remove", or
  Delete. Its neighbours are joined.
- **Parallel paths**: dragging from a block's output to a later block's input
  adds a cable. "Add a path beside it" puts a split and a mix around the
  blocks selected, one step. A fifth path is refused before the drop, with
  the reason.
- **Cables are taken by their end**: dropped on another input, one step moves
  them; dropped on nothing, they go, unless that would leave a block with no
  way in or out, which is refused with what to do instead. A cable that would
  run to a block earlier in the list reorders the list when the graph allows
  it, and is refused as a loop when not.
- **From the keyboard.** The board is one stop of Tab. Left and Right follow
  the cables, Up and Down change path, Enter opens the block, Space switches
  it, Delete removes it. Adding, moving earlier or later, joining ("Connect
  to…", a list of the blocks it may feed), a path beside it and laying out
  again are commands of Sound ▸ Rig. Nothing needs a drag.
- **For a screen reader** the board is a list in running order, each block
  named with its state, place and neighbours: "Overdrive, on, 2 of 6, from
  Gate, to Crunch amp". The cables are ignored, as they are said there.
  `app.smoke`'s walker (ADR-0235) covers it.
- **How it is drawn**: the cards are QML items, made once and moved, not made
  again; all the cables are one scene-graph item of one geometry node, drawn
  as the curves of ADR-0413's section 5 are (a core and a feather, coloured
  vertices). During a drag only that node's vertices change. No `Shape`, no
  `Canvas`, no shadow or blur a block. A board too wide for its room scrolls;
  it has no free zoom.

### 7. Captures, cabinets and the caret

- **Loading** goes through one worker: the file is read, its SHA-256 taken,
  checked to be what it says (a capture Ghostnote can play, a WAV of a
  response within 8 MiB) and described; the interface thread only receives a
  ready `core::Asset` and makes the edit. A file dropped on a block goes into
  it; dropped elsewhere on the tab it offers a new block at the right place.
  A second file replaces a waiting one.
- **What is shown of it**: the name, its author, its licence, and for a
  capture the gear it was made of, its tone type and what it can play (Light
  only, or Light and Full), with the Quality control and the size playing now
  and why (`CaptureChoice`). The name and the author come from the file where
  it says them. No `.nam` file states a licence, so the player states it, and
  until then it reads "Licence not stated", also when a rig that carries the
  file is saved to share. A designed cabinet says it is designed.
- **A missing file is a block in a state, not a block that lost it.** The
  song keeps the file's name, hash, author and licence when its bytes cannot
  be read. The card says "Missing: name" and the sound goes past it. "Find…"
  takes a file: the same hash goes in by itself, into every block that misses
  it; another one is named as different before it is used.
- **At the caret**: Sound ▸ Rig from here is a menu made as "Sound from here"
  is (ADR-0208): the track's rigs, each with its snapshots, the one in force
  ticked; a change of rig and a change of snapshot look different, as in the
  score. "Remove the rig change here" is beside it. The chip of the rig that
  sounds is lit as the playback cursor passes a change, on the cursor's own
  tick, only while the tab shows. Wah marks are already set at the caret
  (ADR-0429); the wah's view says when it follows them and whether the track
  has any.
- **The track's name for its sound** is its rig's: "Crunch", with the
  instrument under it, in the song panel and the Tracks tab, with a door to
  the Rig tab. Today it names the sound a track plays without its rig.

### 8. Costs, clips and the level, in view

- **Per block**, on its card: the share of one core, measured while the song
  plays (`Player::measureRig()`, turned on for the rig shown and off when the
  tab hides), predicted while it is stopped, the two told apart by "about".
  Read 4 times a second. Under 0.1 % reads "light", so that a strip is not a
  row of zeros. Switched off reads nothing: it costs nothing.
- **Per rig**, in the header; **per track**, beside the rig's name in the
  Tracks tab, predicted.
- **In the status bar**, only while the song has a rig: the song's share of
  the time of a block and the dropouts since it was opened
  (`BlockTiming::overruns`), as one control that opens the list of rigs by
  cost. It turns to the warning colour when dropouts grow.
- **What will not fit**: in the "+" menus, the bar of blocks and the
  browser, what would take the song past `kRigBudget` is greyed with the
  figure and what would make room ("a capture at Light would fit"). It can be
  chosen anyway from its menu: the timing is a prediction.
- **The app times the heavy kinds once**, on a worker, with the song stopped
  and no input for 30 s, one block at a time (about three quarters of a
  second each), giving up the moment playback starts, and keeps the timings
  with its settings. Until then automatic captures play Light, as now.
- **Clips** (`Player::rigClips()`) light the block that clips and the input,
  and stay lit until clicked, as the meters' peaks do. **The level**: the
  input section shows the gain the probe set and the player's trim; where the
  probe reached its limit of 30 dB or found a silent sound, it says the
  instrument does not reach the level the amp was made for.

### 9. What it may cost

Budgets are for the `release` build on the reference machine, at 1280 pixels
wide; the `dev` build's figure is written beside each. A pull request that
passes one says why in its text or is changed.

| State | Interface thread | Memory | Audio thread |
|---|---|---|---|
| A song without a rig | nothing made | the editor, under 32 KiB | nothing |
| Tab closed, playing | no item, timer or node of the rig's | the editor's rows, under 64 KiB | one relaxed load a block, as now |
| An edit elsewhere in the song, tab closed | under 10 µs more to compare eight rigs | none | nothing |
| Quick view opened, 6 blocks and 4 macros | 16 ms to its first frame | 3 MiB | |
| Board opened, 8 blocks | 12 ms | 2 MiB | |
| Board opened, 24 blocks | 30 ms | 4 MiB | |
| Laying out 24 blocks and routing their cables | 50 µs | | |
| A frame of a drag on the board, 24 blocks | 2 ms, no item made | none kept | |
| A knob turned, to its frame | as ADR-0413's | | one atomic store |
| Playing with the tab shown | 3 ms a second (meters at 30 Hz, costs at 4 Hz) | | under 1 % of the rig's own time |
| A rig in the browser, from the key to the sound | 120 ms of waiting and 100 ms on the worker; 1 ms on the interface thread | one rig prepared, freed after | no lock, no gap |
| The browser opened, 200 rigs of the player's | 16 ms, no rig file opened | 2 MiB | |

How each is measured, always in the same run as `main` and recorded in
`docs/performance.md`:

- **Opening and dragging**: offscreen, as ADR-0413's figures: the median of
  15 runs after three to warm up, to a frame drawn. Memory: private bytes of
  ten kept, divided by ten.
- **Layout, routes, the cables' vertices, the comparison of values**: Catch2
  benchmarks (`ghostnote.py bench -- "[rigview]"`), as they need no window.
- **Closed means nothing**: a test in `tests/app` counts, with the tab hidden
  and the song playing, the items made, the timers running, the points asked
  of `MeterHub` and the rigs measured, and expects none; with the board shown
  and playing, that the cables' node is not made again.
- **The audio thread**: the benchmarks of ADR-0410's tasks, and the real-time
  tests under RealtimeSanitizer for the new previews and points.
- **The whole**: `ghostnote.py usage` gains a song of eight rigs with the tab
  closed and shown.

The figures rest on what is already measured (`docs/performance.md`, "The
effects' strip and displays"): a knob 0.17 ms and 40 KiB in release, a strip
of four cards with their faces 6.8 ms and 1.5 MiB, a full view of knobs 4 to
10 ms, a tick of two meter points 48 µs. The board's cards have no knobs
because 24 blocks of three would be 12 ms and 3 MiB by themselves.

### 10. What is missing headless, and comes first

Each is a pull request of its own in section 11.

1. **A rig's edit does not reach playback** (Context). The comparison takes
   in the rigs' values, switches, trims, macros and snapshots; a change of
   shape or of a file loads again on the worker.
2. **No preview.** `Player::previewEffect()` finds effects of chains only. A
   rig's block, trim and macro need the same; and a value held by the hand
   has to win over its lane until it is let go, which a chain's preview does
   not do (a lane keeps its parameter), since a snapshot in the song makes
   lanes of everything it holds. *Settled by its pull request (5):*
   - `Player::previewRig()` holds a `RigKnob` and `endRigPreview()` lets it
     go. The hold is an atomic of its own for each parameter, not a number
     while no hand is there, so one read tells both whether and where; the
     song's value and the lane go on underneath, untouched. Two parameters
     held together (a macro's) may be heard one block apart.
   - Let go, the parameter glides to what the song has: at the next block, or
     for one with a lane at the next step of its grid of 256 frames.
   - The edit a drag ends in is handed over first and the knob let go after.
     When that edit loads the song again (a snapshot's value is a lane), the
     player waits until the audio thread runs the new song, so the value
     never falls back to the old one in between.
   - A song loaded while a knob is held is held in the same place from its
     first frame. A block taken out takes its hold off the sound, and has it
     back if it returns before the hand lets go. Paused or stopped, the tail
     still ringing is heard through it, and playing again starts with it.
     Another song opened lets every knob go.
   - Not heard until let go: what a rig is made of rather than set to (a
     cabinet's blend, a capture's quality, a wah's mode, an octaver's
     intervals, a whammy's two ends, a level of theirs to or from 0). A value
     that changes how late a block is (a lookahead) is heard, its paths out
     of step by that much until its edit loads.
   - A rig's trim was handed to playback only by a load; an edit of it is
     now taken live as the values are.
3. **Edits the board needs**: a block put into one given cable (today it
   takes every cable of the block before which it goes); a cable's end moved;
   a split and a mix put around a stretch; a cable to an earlier block with
   the list reordered; a block's cell on the board, which the model and the
   format hold but no command sets.
4. **Edits the cards need**: several values of a block as one step, its
   preset, its main knobs, its reset, its kind changed in place (an amp for a
   capture); a snapshot's value given to the whole rig.
5. **Main knobs** for the gate, the cabinet, the capture, the octaver, the
   whammy, the split and the mix, which `effectMacros()` answers with none.
6. **A rig replaced in place** keeping its identifier (`loadRig()` only adds
   one), the track's rigs reordered, since the first is the sound from the
   start, and style and gain tags in the table of Ghostnote's rigs.
7. **An audition**: `songWithRig()`, and the transport playing through it.
8. **Meter points and clips inside a rig**: its input and output, before and
   after a block; clips by block, not only by track; what the probe measured
   and set, told by the player.
9. **A missing file leaves no trace**: the reader drops it, switches its
   block off and warns. And a capture's own description can only be had by
   preparing it to play.
10. **No library of the player's rigs.**
11. **The app keeps no timings**, so its automatic captures always play Light.
12. **The pedal knows presses only** (ADR-0199): play, next page, previous
    page. A macro needs a controller's values.

### 11. The order of the pull requests

Headless first. Each is one session's work, keeps to ADR-0413's closing rules
(theme and hue, `qsTr` with its Spanish, accessible names and Tab focus, no
animation longer than `calm`, `app.smoke` without a warning) and writes what
it costs in its text.

| # | Pull request | Proved by | After |
|---|---|---|---|
| 1 | **A rig's edits heard** (10.1) | `tests/app`: each kind of rig edit hands over or loads once; a note's edit does not | - |
| 2 | **Cables and cells edited** (10.3) | core tests; a CLI case per step; the same graph by steps and by hand renders the same | - |
| 3 | **Values, presets and main knobs of a block** (10.4, 10.5) | core tests; CLI cases | 2 |
| 4 | **A rig replaced and reordered, tags** (10.6) | core tests: changes and macro lanes kept; CLI cases | 3 |
| 5 | **Rig previews** (10.2) | audio tests: heard within a block, over a lane, given back when let go; RealtimeSanitizer | 1 |
| 6 | **Points and clips inside a rig** (10.8) | audio tests; `rigs --clips` by block; the figures with no point asked | 5 |
| 7 | **Missing files kept, files described** (10.9) | native format round trips of a song with an entry damaged; `rigs --json` | - |
| 8 | **The library of rigs** (10.10) | `io` tests: index rebuilt, a file that cannot be read, two with a name; `rigs --library` | 4 |
| 9 | **The audition** (10.7) | a render of `songWithRig()` equals the render of the song edited so; `tests/app`: no step, no mark of change | 1, 4 |
| 10 | **Timings kept by the app** (10.11) | `tests/app` with a clock and a probe given: waits, gives up, reads back | 9 |
| 11 | **A pedal's values** (10.12) | audio tests of the map; `tests/app`: the macro previewed, nothing written | 5 |
| 12 | **The frame over any editor** (section 2): `EffectEditor`, the card's own file | the tests and smoke run of the Effects tab unchanged, its figures no worse | ADR-0413's 6 |
| 13 | **The tab and the strip**: the panel, `RigEditor`, `rigStrip()`, the cards switched, moved, opened, their knobs heard | `tests/app` on the editor and on `rigStrip()` for every built-in rig and one with paths; smoke | 1, 3, 5, 12 |
| 14 | **Macros and snapshots on screen** (section 5 but for assigning), the marks, the chip of the rig that sounds | `tests/app`: what each mark says; a knob with a snapshot shown | 9, 13 |
| 15 | **At the caret**: Rig from here, its removal, the track's name for its sound | `tests/app`; `app-commands` | - |
| 16 | **The browser** | `tests/app`: filters, moving hears, Escape gives back, choosing is one step | 8, 9, 13 |
| 17 | **Captures and cabinets**: loading, author, licence, quality, Find… | `tests/app` with files good, damaged, missing and replaced | 7, 13 |
| 18 | **Costs, clips and level** (section 8), the status bar | `tests/app`: measured only while shown; latched clips; greyed reasons | 6, 10, 13 |
| 19 | **The board's layout and cables** | unit tests of cells, routes, hits and vertices; `bench`; no window | - |
| 20 | **The board shown**: drawn, selected, reached by keys and read aloud, a block's view under it | `tests/app`; smoke's walker; the figures of section 9 | 13, 19 |
| 21 | **The board edited**: the bar, drags, drops on cables, paths, cables' ends | `tests/app`: each gesture one step, through the same calls as its command | 2, 20 |
| 22 | **The assign dialog and the rig's lanes** | `tests/app`: each destination; a lane kept by a block moved | 11, 14 |
| 23 | **A/B for a rig, presets and own defaults for a block** | `tests/app` | 3, 13; ADR-0413's 12 |

**Against ADR-0413's remaining pull requests.** Only 12 waits for its sixth
(the compressor's view, which changes `EffectView.qml`), and should land
before its 7 to 10, so that those views are written once over the base. Only
23 waits for its twelfth, which owns the presets' store and the A/B of the
header. Number 15's name and 18's figure on a track's card and its eleventh
touch `SongPane.qml`: whichever comes second rebases. Nothing else waits.

**At the same time.** These touch no file in common but the lists every
change adds to (the CMake lists, the translations, the changelog):

- 1, 2, 7, 15 and 19 can all start at once; 2, 3 and 4 follow one another
  (the same files of core and of the steps), as do 5 and 6 (the player and
  the rig's engine), and 1, 5, 9 and 10 (the transport).
- With 2 to 4 in hand: 5 and then 6 or 11, and 12 as soon as its wait ends.
- After 13: 17 with 14; 20 with 16 or 18. Those that add to `Main.qml` and
  `LowerPanel.qml` (13, 15, 16, 22) go one at a time.
- The shortest way to a rig chosen and heard in the window is 1, 2, 3, 4, 5,
  12, 13, 9, 8, 16. The board needs 19, 20 and 21 more.

## Consequences

- A player who never opens the board is missing nothing but paths, and is
  told when a rig has them. Whoever does finds the same rig there.
- The mixing effects' views gain a second use without a second copy, at the
  price of a base class that has to land between two of ADR-0413's pull
  requests. Until it does, no view of a rig's block can start.
- Values go into a snapshot as they are turned. There is no unsaved state of
  a rig anywhere: what is heard is in the song, or is an audition and says
  so.
- An audition sequences the whole song again for one track's rig. That is
  some milliseconds on a worker for the songs measured; if a long song takes
  more than the 100 ms of the budget, only that track's rig lanes are made
  again (pull request 9 measures it).
- A pedal's movement is heard but not written. Recording it into a lane is
  left for when it is asked for.
- The board has no loose blocks and no free zoom. Both follow from the model
  and from what a board of at most 24 blocks needs; neither closes a door.
- The lanes of a chain's effects are named by the effect's identifier
  (ADR-0415) and the rig's by the rig's and the block's, so both outlive a
  reorder.
- A song keeps the name and hash of a file it could not read, so saving it
  again no longer forgets what was missing.
- Not verified here: the board's figures (they are worked out from knobs and
  cards already measured, not from a board), and how scrolling with two fingers
  and dragging on the board live together on a touch pad. Each is measured or
  tried in its pull request, which amends this ADR if the answer changes a
  decision.
