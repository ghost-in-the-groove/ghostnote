# The interface

How Ghostnote's window is laid out and what its parts are made of. Read this before
adding a control, a panel or a colour; the decisions behind it are in
ADR-0108.

## What it is for

A player sits with the instrument on their lap, often in the evening, reading
from arm's length with busy hands. A writer types a song from the keyboard for
a long stretch. So:

1. The score is the product. Nothing covers the music but what the caret asked
   for, and the page is the brightest thing in the window.
2. What a player needs while holding the instrument is one glance and one key
   away: where the song is, how fast, the loop, the metronome.
3. Tools are found by looking, learnt by their keys, and then stay out of the
   way. Every command has a name in a menu and shows its keys.
4. Familiar where people have habits from other notation programs; calmer
   where those are cluttered.
5. Nothing costs frames, memory or battery for decoration.
6. Simple first, deep on demand. Every feature opens on a face a player can use
   without reading anything, with defaults taken from the song, and keeps its
   full control one visible, named door away: a preset opens into everything
   it is made of and saves back. Both are views of the same data, never two
   states; there is no third level; a folded part that changes the result
   shows a mark. The study behind it is `docs/depth-study.md`. The one global
   switch is the simple view planned for after 1.0, itself a view of the same
   song with the same menus (`docs/simple-view-study.md`); there is no other.

## The window

```
+--------------------------------------------------------------------------+
| File Edit View | Note Measure Track | Layout Sound | Help  Insert  [Find] |  menus
| song title open save undo redo + |< (play) [m|t|tempo]  loop metro 100%  |  command bar
|=====[12]=======o==========================o==============================|  song string
| note values . 3 V1 | rest delete effects chord text lyrics measure       |
|                                                     [all tracks] [track] |  tool row
| [Riff]  [• Ballad  x]  [Etude]                                           |  song tabs
+-----------+----------------------------------------------+---------------+
| note      |                                              | song and      |
| effects,  |                  the page                    | tracks,       |
| in groups |                on the desk                   | or the tuner  |
|           |----------------------------------------------|               |
|           | lower panel: ruler, lanes (View > Piano roll)|               |
+-----------+----------------------------------------------+---------------+
| Measure 12 . Beat 2 . String 3      5 notices   Page 1 of 4    view  zoom |  status bar
+--------------------------------------------------------------------------+
```

| Part | File | What it holds |
|---|---|---|
| Command bar | `CommandBar.qml` | Menus, Insert or Replace, command search and Settings above the transport. With little room the search field becomes an icon and can move beside the practice controls. The song title and save status appear beside the file tools when space permits; after undo and redo a button opens the Add track window. Back to start, play and the labelled measure, time and tempo readings sit together in the centre. Select the measure or time to look up a measure number or section name in the command palette. The tempo opens the tempo map. The loop, metronome, count-in and speed controls sit at the right; the count-in's says how many clicks the measure playback starts in takes. |
| Song timeline | `SongString.qml` | Right-click to choose Waveform, Dynamics, Sections or Measures. The compact waveform is the default. Section names, numbering and the played highlight are optional. Click a name to go to its section, drag to seek, or use the A–B handles to change the loop. The waveform represents note intensity. |
| Tempo map | `TempoMapPopover.qml` | Click Tempo to open the resizable map. Click the graph to insert a point, drag a point to edit it, or use the ruler below to seek. Scroll to zoom, drag the background or the overview to pan, and double-click the ruler to fit the song. The list exposes exact BPM, beat unit and transition. The main Play button and Space still control playback. |
| Tool row | `Main.qml`, `EntryBar.qml` | The menu at the end of the entry tools lets you compact, hide, restore and reorder groups. Drag tools within a group. The dynamic selector shows the current voice’s level and offers ppp through fff in one row. At the right, the track being worked on, as a chip in its colour: its arrows and the wheel go to the one beside it, its name opens the list, and a right click changes its icon (ADR-0500). |
| Song tabs | `SongTabs.qml` | A tab for each song open, while there are two or more (ADR-0160): its title, a dot while it has unsaved changes, a cross that closes it (Ctrl+W, or a middle click). Ctrl+Tab and Ctrl+Shift+Tab show the next and the previous. |
| Note effects | `EffectsPalette.qml`, `Palette*.qml`, `CurveEditor.qml`, `SpreadEditor.qml` | Every symbol the caret's note, beat or measure can take on its instrument (F2, ADR-0477). A field (`/`) finds one by name, sign or what it does. Under it, what the note has, each with a cross; then an index of the groups. Three views: cards drawn as the score writes them, a list, and all at a glance. A symbol is lit while the note has it and dimmed when it cannot go there; resting the pointer on it says what it does, why it cannot or what it would replace. Its forms unfold under its card, or beside it with a right click. A bend and the whammy bar are drawn as a curve, and a strum or an arpeggio as the chord opened in time (ADR-0478). Those pinned and used lately are at the top, and alone in the strip it closes down to. |
| Score | `ScoreView.qml` | The pages on the desk, the caret, the playback cursor, the shaded measure and its number over its barline, the A-B loop's band over its measures (ADR-0172), the measure playback goes to after a repeat or a sign outlined while the one before it plays (ADR-0198), the popups the caret opens. With playback stopped the caret marks where it starts and the cursor hides once the score is touched; while it plays the view follows its system (ADR-0170). The measure, the caret, the selection and playback have a colour each, chosen in Settings (ADR-0491). The caret's cell is a frame round the fret number or the note, never over it unless its string is chosen filled in, and what is drawn over the page takes the page's colours, its accent lighter on a dark page (ADR-0173, ADR-0289). |
| Lyric sheet | `LyricSheetPane.qml` | In the place of the score while the lyrics are written (Note ▸ Lyrics, Ctrl+Shift+L; ADR-0480). A row per phrase in the order it is sung: its notes, as a melody, tablature or chords, over its words. Write as in any text field: Enter ends a line, Backspace at its start joins it to the one before, Alt+Left and Alt+Right move a syllable. Drag a syllable to its note. Mark by ear plays the song and puts a syllable on the note that sounds at each Space or click. The foot says what is left to place; Esc or Done goes back to the score. |
| Song and track | `SongPane.qml` | Independent rail and View commands. Song keeps Ctrl+I and any custom shortcut. Track starts beside Song and can move or detach separately. Song (`SongDetails.qml`, ADR-0499): its title and artist on a card; its credits, folded to one line that reads them; its initial tempo, time signature and key on three tiles as music writes them, each opening the card that changes it (`SongStart.qml`); its structure, a row for each section with its measures and what changes there, where a click goes, a double click or F2 renames and the menu loops (`SongOutline.qml`), and its length in measures; and its notes. Track: the track under the caret alone, which follows a click in the notation or the tablature and the command bar's track picker, in sections one under another: its names; its sound, with a button to hear it and, for a sampled instrument, a switch that varies repeated notes; how it is played, the hand and its way of sharing the strokes out, and an eye that shows them faint in the score (ADR-0495), a switch that plays it as a person does (ADR-0513) and, where there are any to choose, another for the articulations the score leaves open (ADR-0514); its strings, each tuned with the arrows beside it, and its capo; a lane for each of its volume and pan that changes during the song with a dot at each change (ADR-0193), its effects at a glance (a small curve of its equalisers that are on, the gain its dynamics take off together as a meter, and its sends to the reverb and the delay, each a door: the curve opens that equaliser in the lower panel's Effects tab, the meter the effect that reduces most, a send the bus's chain, whose strip then has a fader for that send in a row at its top; a track with none shows nothing and takes no room; ADR-0413), and a button to its effects in the lower panel. The three dots at the top have what a row of the track can do, removing it among them. Which tracks the score shows and how each is read is in Tracks in view; the mix of all of them, in the lower panel's Tracks tab. |
| Lower panel | `LowerPanel.qml` | Under the score, between the note effects and the right dock (View ▸ Piano roll, F3; ADR-0265), or wherever its tabs are docked (ADR-0421): made once for each edge and each window of its own that holds one of its tabs, it shows only those, under one header (ADR-0488): the tabs, the track shown, which its arrows change, the tab's tools with View always last, and the buttons that fold the panel and open its menu. Closed, it stays as its tabs (ADR-0500). In a narrow panel the tools lose their words first, then the tabs and the track their names, and last the tools take a second row; nothing is cut. The piano roll has a ruler of the measures as they play and the sections, and lanes stacked under it (notes, dynamics, volume, pan), each named, shown or hidden and resized from its lower edge. Its tabs show instead the tracks, the instrument at the caret, or the Effects (View ▸ Effects; ADR-0413, ADR-0484): a console with every channel, its effects, its sends and its fader in a column, or one track with the mixer at its left and its effects as tiles, the chosen one open. Both keep the buses and the master in sight, show less of each thing as the panel gets lower and end as a line of 48 px. An effect's full view opens over the panel. A reverb's full view draws its decay by frequency, with handles for the decay, the lows' and highs' share and the two crossovers, and its tail over time; a delay's draws its repeats on the song's grid, the first repeat's handle moving the time and the second's height the feedback (ADR-0446). A limiter's draws its level and gain reduction scrolling with the ceiling as a draggable line and the loudness and true peak beside them; a transient shaper's its two followers with where the attack and the sustain act, and a response with the attack and the sustain as handles; a utility's its stereo image with the width as a handle, the correlation before and after, and the lows' limit on a logarithmic axis (ADR-0449). A multiband's draws the spectrum before and after it split by its crossovers, dragged across it as lines, each band's gain a handle on its column with the gain reduction it takes off hanging from it, and the picked band's threshold, ratio and gain as knobs beside the display with the depth (ADR-0450). For a fretted track the piano roll has a pick button that shows strings and frets on the notes, the position of the hand and the technique in its ruler, and a choice of rows, by keys or by strings (ADR-0487); under it a map of the whole song and a line that says what the mouse and the keys do on what is under the pointer, with a guide a step at a time. Every lane, the keys and the ruler fold with the arrow beside their name, and the edge under the score has a button at each end: Score folds the page to a line of tablature, each number over its note, and Piano roll folds the lanes to the map. Its own zoom and scroll; it follows playback by turning a page and never moves by itself otherwise. The score keeps `scoreRoom` over it: in a short window the panel gives way and comes back as the window grows. Folded, the panel is its tabs under the score, and a click on one opens it there. Its button, a double click on its edge or header, a click on the open tab, a drag under 96 px and View ▸ Lower panel ▸ Fold the lower panel fold it. The edge and the free part of the header change its height. Its menu (`···`, or a right click on a tab) has what no drag does: a window of its own, the whole width, the full height and its settings (ADR-0501); at full height the score folds to its line. View ▸ Lower panel ▸ Lower panel width switches between score width and full window width (default), where the palette, the right dock and the rails end at its top. A tab dragged along the tabs changes their order, onto an edge of the window docks the panel there, and elsewhere opens it in a window. The style of the tabs (line, the default, folder or pill) and of the fold button (panel, grip, round or none) are chosen in Settings. The choices are kept with the window's state. |
| Instrument | `InstrumentPane.qml`, `InstrumentShow.qml` | The lower panel's tab for the caret's track, named after what it shows: Fretboard, Keyboard, Bars, Fingering, Valves, Range or Percussion (ADR-0497). The instrument is drawn as it is, with what sounds in violet and what comes next in green. A press plays the note as the track does; with Edit on it also writes it at the caret, or takes it away. View opens over the instrument: how it looks (view, style, wood, frets or keys, labels), kept for each instrument, and what it marks (names of the notes, chord or scale, other tracks, the hand's place, the next step), of all. The line under it tells the chord, the notes and what the instrument is, with the pedals of a piano; in a low panel it goes before the instrument gets smaller. |
| Panel sizing | `Main.qml` | Drag a side panel's inner edge to resize it. Double-click to restore the default. Each panel keeps its preferred width when moved or reopened. Narrow windows limit the displayed width to leave room for the score. |
| Instrument tools | `LowerPanel.qml` | The eye menu controls labels and overlays. With Chord tones selected, the header shows the latest chord symbol at the caret or playback position. The instrument highlights its pitch classes separately from sounding notes. |
| Percussion | `PercussionPane.qml`, `PercussionInspector.qml` | On a drum staff, the instrument tab opens a kit or pads. The tab row selects the view, articulation layout and Edit mode. Headphones always preview. In the kit, the illustration and its playable regions scale together. The inspector moves below the kit in narrow panels. The pattern shows the four measures around when they fit, follows the current voice and highlights the playing beat. A line under it says what the colours are and how many pieces sound. |
| Score view | `StatusBar.qml`, `ScoreOrientationMenu.qml` | The button shows the view chosen and opens the four there are, drawn: pages or one strip, down or across (ADR-0500). Under them, the paper's shape and the way to its settings. |
| Free rig | `RigWorkspace.qml`, `RigSurface.qml`, `RigHardware.qml`, `RigLibrary.qml` | Choose Free view in the Rig tab to work with the controls on each block. Right-click or double-click the ground to add a block, or click a cable to insert there. Drag a case to move it. Dropping on a highlighted cable changes the signal path. Hold Alt to ignore the grid and cables. Drag the ground to pan and turn the wheel to zoom around the pointer. Arrange keeps the zoom. Restore fits the initial layout and turns the grid back on. Double-click a case for the full editor, and double-click a knob to reset it. A linked knob turns its rig macro. DI temporarily plays the track's instrument through an empty rig. The catalog offers five amp presets under Ghostnote Circuits, the captures that come with the program under Ghostnote Captures (then faceplates for the player's own NAM files), the available pedals and the built-in cabinet responses. |
| Rig | `RigPane.qml`, `RigRoute.qml`, `RigInspector.qml`, `RigStrip.qml`, `RigBoard.qml` | Quick view and Pedalboard share a dotted canvas and an inspector for the selected block. Quick view uses icons and short names along the signal path. Block offers the five insertion sections (Input, Pedals, Amp, Cabinet, After the amp). Drag a card to move it to a section in one undo step. Parallel paths have selectable junctions. Pedalboard shows the same devices as miniature enclosures, with zoom and fit controls. Select a block to see its knobs, compare A and B, reset the block, switch to sliders or fold the inspector. Use the ellipsis or double-click a block for the full editor, including file controls. Click Input or the knob icon to reach the input trim and macros. Output opens the track's effects. A track with no rig says it plays without an amp and offers four amps to start from, which open in Free view, and "All the rigs…". That button, the rig's menu in its toolbar ("Browse rigs…"), Track ▸ Rig ▸ Choose a rig… and the palette open the browser, `RigBrowserView.qml`, over the strip (not a dialog: the score stays in view and playback goes on); Escape closes it and gives the song's rig back, as do another tab, track, song and an undo of the rig. It has a search field (in focus on opening; Up and Down move in the list from it, Enter chooses), chips for style, gain, cost (light under 2 % of a core, medium to 5 %, heavy above, from this machine's timings; "Cost not timed yet" for a rig with a block not timed, never guessed), Favourites and Recent, and the list: Ghostnote's six, then the player's own, a row with its name, tags, cost and a star; a rig that cannot be read is dimmed with its reason. Moving hears the rig on the track after a pause of 120 ms; double click or Enter chooses it (one step, "Change rig"); with the song stopped Listen plays the caret's measure and the three after it, dimmed with the reason when the track plays no note there. A row's menu (right click, the menu key or its "more" button): choose, add as another rig, favourite, rename, style, gain and remove (asks first: the file goes). Save to my rigs… (name, style, gain) and Open rig… are in its header, also in Track ▸ Rig; a `.ghostrig` dropped on the tab is chosen. A row is read as "Crunch, crunch, medium gain, light". After a choice a line says how many automation lanes went with the old rig. The model that lists and hears is made when the browser opens and goes when it closes. The view buttons switch between Quick view, Pedalboard and Free view. The preset, snapshot and DI controls stay in the header. The board keeps a block's position, shows the selected enclosure in amber and marks a bypassed block with a crossed-out name. The cables, one line for a mono signal and two for a stereo one, with a small bar where two become one, are drawn as one scene-graph item behind the cards. A board wider than its room scrolls to the chosen block. Zoom changes the size and spacing of its enclosures and keeps the cables attached. It is one stop of Tab: Left and Right follow the cables, Up and Down change path, Enter opens the block, Space turns it off and on, Delete takes it out, and Move earlier and later of Track ▸ Rig act on it; Track ▸ Rig ▸ "Lay out the board again" forgets the cells blocks were put in. A screen reader hears a list in running order, "Overdrive, on, 2 of 6, from Gate, to Crunch amp"; the cables are not read. Dragging, dropping and the bar of blocks are the board's pointer (ADR-0441, section 6): Block or a right-click opens `BlockBar.qml` at the bottom of the board (a tab for favourites and one per category, a search field, the chips of the blocks; three stops of Tab beside its fold button: the tabs, the search field and the list, Enter adds after the chosen card, F stars; the fold and the tab are kept by `BlockBarState.qml`), and `RigBoardDrag`, which owns a drag. A press on a card takes it, on a cable's entry takes the cable by its end, on an output draws a new cable; a chip dragged in carries a new block. While one lasts the rig does not change: only the card in the hand and the cables' vertices move, the nearest cable lights with a mark where a block would take its place, the cell a card would keep is outlined, and the pin a cable would enter is ringed. What dropping here does, or why the song would refuse it (a fifth path, a loop, a cell taken, a block left with no way in or out), is written by the pointer, in the danger colour when it is a refusal, and the drop then does nothing; the song's own check has the last word and is asked once for each target the pointer reaches, never for each frame. A card over the bar says "Drop to remove". Escape, an undo or a change of rig gives a drag up with nothing changed. Several blocks are chosen together with Shift+click or Shift+arrows (a tinted outline, the range running in the rig's order from where the choice began to the cursor) and Track ▸ Rig ▸ "Add a path beside the blocks chosen" wraps them all; the cable into the rig's output is taken by its end like the others, but goes nowhere, since every block feeds the last, and the pointer says why. The reasons a drop is refused come from core as a code (`RigRefusal`) and are worded in the app, so they read in the player's language. A drag that comes within 36 px of the board's edge scrolls it, at most 16 px every 33 ms, and only while it is near; a drag that starts on bare ground moves the view as dragging a page does. The block bar starts collapsed. Opening it temporarily folds the inspector to leave room for the board. A light on a card shows clipping until the player clicks it or uses Track ▸ Rig ▸ Clear the clip lights. A drop is one undo step and the same edit as the command of the same name; Track ▸ Rig has "Add a block after the selected one", "Connect the block to…" and "Add a path beside the block", so nothing needs a drag. A capture's or a cabinet's view (`CaptureView.qml`, `CabinetView.qml`, over the knobs) holds a card per file (`FileCard.qml`: its name, "Missing: name" with "Find..." when its bytes are not here, what the worker read of it, and Name, Author and Licence fields the player edits, one step each; the licence reads "Licence not stated" until stated), the size a capture plays now and why, and for a response its frequency response (`ResponseCurve.qml`, in dB at sixth-octave steps, from the cabinet's own numbers) and the mix of two. A file is chosen with a dialog or dropped on the view (a missing file's place first, then a second response, then the second replaced), the strip's "+" in the Amp and Cabinet sections has "Capture from a file..." and "Cabinet from a response file...", and a file dropped elsewhere on the tab offers a new block (`FilesNotice.qml`, which also says why a file was refused and names a file that is not the one found). Cards say "Missing: name" on the strip and the board. A door, "Rig: Crunch", ends the Effects tab's chain of the track, and the strip's output jack opens the Effects. A knob is heard as it turns and let go when the drag ends or Escape is pressed. `RigSnapshots.qml` sits in the shared toolbar with a chip "Rig" and one per snapshot (the one shown is on, a dot marks the one the song plays at the caret) and "+", which stores the rig as it stands in the first free slot and is greyed with the reason when they are full; a snapshot's menu (right click or the menu key) renames, stores the rig over it and clears it. A snapshot picked that the song does not play at the caret is heard in its place and a line says so, "Heard instead of Rhythm", with "Use it from here" (writes the change at the caret, one step) and "Back". `RigMacros.qml` shows a numbered knob for each macro in the input popup. With a snapshot shown a knob is written into it and takes a filled dot; the knob's menu has "Back to the rig's value" and "Give it to the whole rig", also in Track ▸ Rig and the command palette. What a snapshot cannot hold says "for the whole rig" beside the control. The marks beside a knob, also in its accessible name: the macro that drives it (its number and the range it moves it over as a thin inner arc, the knob locked: turn the macro), a lane that changes it during the song, and the notes, wah or whammy bar it follows. |
| Tracks in view | `SightPane.qml` | Which tracks the score shows and how each is read, one under another at the left (View ▸ Tracks in view, or the eye on the rail; ADR-0492). An eye shows and hides its track; drawn down, it goes on over the others; with Alt it leaves that one alone and, again, brings back those before. The eye at the top shows every track and goes back; the button of the staves changes between every track with its eye open and only the chosen one. Notation and Tablature are each on or off, one always on. Volume, pan, mute and solo are at hand: a click on them chooses the track, only a drag moves them and the wheel scrolls. When the rows do not fit in two lines they take one; the button at the top forces either. Narrowed, names go short and then the panel is a strip of eyes, icons and short names. A right click or the menu key has the rest: rename (also F2), only this one, the rhythm on a tablature alone, and the lanes of what changes. |
| Tracks | `TracksPane.qml`, `TracksMaster.qml`, `TrackTimeline.qml`, `TracksTable.qml` | The mix of every track beside the shape of the song (ADR-0492). The rows share the panel's height out until an edge is dragged; a double click on it shares it out again. Drag the divider to size the mix, double-click to restore its width, or focus it and use arrows, Home and End. As the mix narrows its numbers go first, then the volume shrinks, then the names go short, then goes the pan, and last it is a strip of icons that glow with their level; a row tall enough has its mix on a second line and loses nothing. Double-click a name or press F2 on the row to edit the one that shows. Right-click an instrument for its colour and icon, and anywhere else on the row for its menu. Drag volume to preview, click or press Return to type 0–100 percent, and press Return to apply or Escape to cancel. Click the volume or pan value to type it, or use the wheel to step by one (Shift by five). Drag the dial horizontally or vertically, hold Shift for fine adjustment and double-click to centre. Right-click a meter or pan control for its own appearance settings. Mono shows the louder channel without changing playback. Each track shows its level under its volume. In the timeline a click or a drag seeks, Ctrl+wheel or the header's buttons zoom, Shift+wheel scrolls and a double click on the ruler fits the song. A block is a stretch in which the track plays, its notes as strong as they are written, with a line over them for a volume that changes. Zoomed in, a map of the whole song appears under the tracks: drag its frame to move and its ends to zoom. The master is in the corner beside the ruler; A right click on it, or Settings ("Tracks settings…" in View), puts it below or above the tracks, in the header or behind a button. While tracks are muted or in solo it says how many, and a click takes them all back. Click a peak indicator to clear that display's held sample peak. Table, in the header, writes out sound, tuning and capo, and effects, to compare them and change them with a click. |
| Rails | `PanelRail.qml` | A strip at each side of the window (ADR-0421): a button for each panel docked at that edge, at the right one's foot those docked under the score only while their tabs cannot be on screen (ADR-0500), lit while its panel shows, with a dot while it is in a window of its own. A click shows and hides the panel, or puts it back from its window; the button's menu (right click, the menu key, Shift+F10), the lower panel's tabs' and View ▸ Panels dock it at another edge, take it into a window of its own and put it back, and put every panel back; a button dragged to a rail docks its panel there, and dropped anywhere else opens it in a window there. |
| Panel windows | `PanelWindow.qml` | A panel in a window of its own, above the main window and going with it, titled with the panel's name, with Back in the main window in its header; the main window's commands run with their keys in it. Closed, the panel goes back to its edge, hidden. It opens where it was last. |
| Tuner | `TunerPane.qml` | Open with Ctrl+Shift+T. Read the note, frequency and signed cents on an arc, scale, ring or segmented display. A steady pitch gives a direction or a green check. Play the reference tone at top left and adjust A4 at top right by wheel or stepper. The strings follow the shown track until a tuning is picked. Select a string to lock it or turn Auto back on. Right-click a note to edit the local tuning, or the indicator, vibrating string or headstock for its options. The gear gives keyboard access to the same settings. The tuner grows from 320 to 440 px docked and places instrument and meter side by side in wide detached windows (ADR-0290). It listens only while open. Its header shows the level, and the device name, silence hint and input retry controls appear as applicable. |
| Status bar | `StatusBar.qml` | The caret and insert mode at the left. One notice count opens a menu of import changes, measures that do not add up and layout issues. Only categories with notices appear. At the right, export progress takes the place of page and measure totals beside the view and zoom controls. Reading direction arranges the existing pages or continuous strips vertically or horizontally. The window remembers it. Paper orientation in Layout settings changes the printed page and is undoable. |
| Command palette | `CommandPalette.qml`, `CommandRow.qml` | Every command by name, with its keys (Ctrl+E, ADR-0135): the menus' items, the entry tools, the symbols, the places to go and the tracks. It floats at the top of the window only while asked for, like a popup of the caret. Its button on the command bar is a field with its keys, lit while it shows; the row Enter runs wears a bar of the accent, and its foot shows the keys that work there and how many commands were found (ADR-0420). |
| Add track | `AddTrackDialog.qml` and `AddTrack*.qml` | One window to pick, set up, see and hear a track before it is in the song (ADR-0485). The search has the keyboard from the start and keeps it: up and down go over the cards, Enter adds, Ctrl+Enter adds and goes on, Escape empties it and then closes. Under it the families, each with a drawing; the usual ones first (favourites, the last added, the most common) and every General MIDI sound last. A card is a name and a drawing; the chosen one wears the colour the track will have. Below, at the left, only what that instrument has to choose; at the right a measure of it on the page's own colours, whose string letters turn with a click, the wheel or the arrows. At the foot, the tracks of the song: those just added go with a click. It gets smaller in a low or narrow window rather than scroll as a whole. |
| Settings | `PreferencesDialog.qml`, `Preference*.qml`, `Preview*.qml` | The gear of the command bar, Edit ▸ Settings… or Ctrl+, (ADR-0490). The categories at the left, with "Changed" at the end for the options that are not as they were at first; their options in the middle; at the right the option pointed at, drawn with the value it has or the one pointed at, and explained, with what it applies to, its value at first, its keys and where else it is. Pointing never changes anything. The search (Ctrl+F or `/`) finds by what an option is for, in either language and mistyped, and offers the value named. An arrow beside a name puts the option back. The rows are roomy or tight, by two buttons beside the search. In a narrow window the drawing and the words go under the list. |
| Keyboard guide | `KeyboardGuide.qml` | How a song is moved through, typed and played from the keys (Help ▸ Keyboard guide…, F1; ADR-0205): the score's own keys with what they do, the note effects with theirs, and the commands used most while typing with the keys the player gave them. |

View ▸ Appearance ▸ Interface size adjusts shared text, icons and controls from 90% to 120%.
The window remembers it separately from the zoom of the score. The command
palette explains unavailable menu actions in its footer. The voice and piano
roll menus show the current shortcuts beside the actions.

The playback line has a teal diamond at its head. Selected measures carry a
tinted outline. The edit frame gains a leading edge in Insert mode.

The menus are File, Edit and View; Note, Measure and Track; Layout and Sound;
Help (ADR-0502). Beside its list a menu draws the row pointed at: the song's own
measures as the command would leave them, or a small drawing, with what it does
now and why it cannot run when it cannot. A submenu opens over that drawing and
has its own under its rows. A choice by its look, a value that goes up and down
and a switch are changed in place, with the menu open. Layout holds the
layout adjustments at the caret (ADR-0152), each one undo step in the measure
layouts of the staves shown, with no mode to enter: more or less room before
the caret's column (Alt+Right, Alt+Left; none, Alt+0), a looser or tighter
measure, the caret's or the selected ones (Ctrl+Alt+Right, Ctrl+Alt+Left; as
the others, Ctrl+Alt+Home), a system or a page started at the caret's measure or
the measure kept with the one before (Ctrl+Return, Ctrl+Shift+Return,
Alt+Return; pressed again, the break falls where the layout puts it), the
system breaks locked as the pages show them or unlocked, and Clear layout
adjustments…, a dialog that says how many it clears in the selection or every
measure. Show layout adjustments, a switch the window remembers, marks each
over the pages, a sign in the accent above its system that differs in shape
by kind: arrows from or to the beat for room, from or to the barlines for a
looser or tighter measure, a return arrow for a system break, a cut page for
a page break and a tie over the barline for a measure kept with the one
before; the marks are never printed or exported. With the marks shown, the
caret's measure has grips above its system: one over each column, which
drags its room, and one over the closing barline, which drags the measure
looser or tighter. The pointer over a grip lights the staves it moves; a
drag shows each step on the pages, a quarter staff space or 10 %, and makes
one undo step when let go; Escape before letting go leaves the measure as it
was, and a double click opens a card to step or type the number. Breaks have
no grip: they are not lengths to drag. Last comes the song's layout settings
(ADR-0153): a dialog with the paper, the staff space, the margins, the
width of the measures, the least distances between staves and between systems
and the last system's fill, changed as one undo step on OK. The width of the
measures is the one chosen in Settings until the song has its own (ADR-0505).

Sound ▸ Saved loops lists the song's named loops (ADR-0197): choosing one
loops its measures at once, from the first time they play. Save the A-B loop…
(with no loop playing, Save the selected measures as a loop…) asks a name,
offering the section the loop starts in; Remove a saved loop takes one away.
They are kept in the song, so a teacher's loops come with the file.

Track ▸ Track sound chooses the General MIDI program of the track shown
(ADR-0206): sixteen submenus by family, the track's own marked, one undo step
each. The button with a speaker on a track's row in the song panel opens the
same menu for that track; a drum track has none, as it plays the kit.
Track ▸ Sound from here changes the sound from the caret's beat on
(ADR-0208), the program playing there marked; the score names the new sound
above the staff. Choosing the sound playing before the beat takes the beat's
change away, as Track ▸ Remove the sound change here does.

Sound ▸ MIDI pedal… takes a foot pedal (ADR-0199): the MIDI input it is
plugged into, then for play or pause, next page and previous page, Learn and a
press of the pedal. Page Down and Page Up turn the pages too, for the pedals
that type keys. Below, a list of the macros of the rig in force at the caret's
track (ADR-0441): each shows its name, the controller, pitch bend or pressure
learned from one movement of the pedal, Learn, Clear, the macro's value in
percent at the pedal's heel and at its toe (Invert swaps them) and a bar with
its value now. The macro is heard as the pedal moves and never written; it
stays where the pedal left it until the caret goes to another rig or track,
another song opens, an audition starts, the input or the assignment goes, or
the macro is turned by hand. With no rig, no macro in the slot or an audition
on, the dialog says why a movement does nothing.

The transport and its measure, time and tempo readings share the centre.
The command search label uses spare room on the right. Below 840 px the readings leave the totals to their tooltips.
When space is tight the practice menu groups the metronome and count-in,
lighting up if either is active. Save, undo and redo stay beside Open.
Under 1040 px the score keeps a
panel at one side only: opening the palette closes the panel at the right, and
opening that one closes the palette. The page keeps fitting the room between
the panels until its zoom is chosen by hand.

The window opens as it was last closed (ADR-0137): its place and size, or
maximized, on the screen it was on while that screen is still there; the
panels where they were docked or in their windows, and which ones showed
(ADR-0421); the zoom, the theme, the page and the continuous view; the lower
panel's height and its lanes. The tuner always starts closed, at its edge,
with the reference A4 it had.

Several songs can be open at once, a tab each (ADR-0160). A new song or a
file opened goes into a tab of its own, beside the others, and is shown; a
file already open is only shown. The menus, the tools, the transport and the
panels act on the song shown; each song keeps its own caret, history, view
and place in the score, while the zoom and the continuous view are the
window's. Measures copied in one song paste into another. Closing a song
asks whether to save its changes; quitting asks so for each unsaved song in
turn, showing it. A song opened from the desktop while Ghostnote runs opens in
its window, in a tab (ADR-0519).

Sounds that take more than 0.3 s to read are told in the status bar, with a bar
of how much is read (ADR-0512). The song can be written, and played through the
sounds it had, meanwhile.

Nothing floats over the music but what the caret opened, and the command
palette while it is asked for. A panel docks and the score makes room, or
shows in a window of its own (ADR-0421); an
error slides up over the foot of the score and goes; what an import changed
stays in the status bar for as long as the song is open, and what the layout
could not keep (ADR-0150) for as long as the pages have it, and the
measures whose voices do not add up for as long as the song has them: a
choice of category lists them, and choosing a line takes the caret there, after the last
beat of a short voice. A hatched wash marks the remaining time in the
caret's voice. Only a staff with multiple nonempty voices in that measure
also shows numbered bars above the staff for voices 1 and 3 and below for
2 and 4, with inactive voices outlined. These marks never print. Show all voices (the four dots after the voices, or the voice
menu) paints every voice in full, voices 2 to 4 in their colours (or all in the
ink of the notes, with A colour for each voice off: ADR-0518), and every
gap as strong as the caret's. Measure ▸ Fill with rests (Ctrl+Shift+R) fills
the short voices of the selected measures, or of the caret's. Edit ▸ Insert
mode (Ctrl+Shift+I) makes a fret or a note name typed on a beat go on a new
beat before it, pushing the rest of the measure on; the status bar says
Insert while it is on. R or Insert writes a rest at the caret. Settings ▸ Second digit of a fret gives whoever types
slowly 1.5 s for the second digit of a fret, or no time limit at all. Edit ▸
Choose strings and frets (Ctrl+Shift+F) puts the notes of the selected
measures, or of the caret's, where the hand jumps least, and says how many
moved. One writes where one presses (ADR-0491): on tablature a click places
the caret on its string, and on a staff of notation it marks the note written
there, drawn as a notehead to come with the ledger lines it needs, or a ring
round the one the beat has. Enter writes it (and a second click, with Write
notes with the mouse on in Settings: ADR-0522), a letter from A
to G writes the nearest of its name, Shift adds to the beat's chord, and the
arrows move the mark by steps; Up from the first string goes to the notation,
Escape back to the tablature. The caret goes on to the next beat by itself.

Before a note is written on the staff, its number stands in outline on the
tablature, on the string nearest the hand (ADR-0503). Another string is picked
with its number, with a click on it or with Ctrl and Up or Down; 0 goes back to
the one proposed. A note no string can play is refused beside the caret, in a
few words; one that is awkward is written and says why. The status bar has the
keys that do something then. The room between the staff and its tablature is the
staff's while the caret is on it. Settings ▸ Editor ▸ Help while writing sets how
much of it shows and asks: Guided, Discreet or Free, and each part below.

Nothing moves by accident: a drag moves notes already chosen and selects from
any other, a barline's drag only changes a width, and what a drag, a deletion of
several notes or a letter over a chord did is told by the note with an Undo. A
measure short of beats with one voice has only its shade, and says what is
missing to the pointer.

A drag shows every step it gets done (ADR-0504). A barline stays under the pointer
and holds a little at 100 % and at the width of the measure before it, which its
label says; the lines round it wait until it is let go. A selection moves once a
frame and the panels follow it at its end.

A drag selects by where it starts: inside a staff, or between it and its
tablature, the beats it goes over, as text is, and whole measures once it has every beat of them; anywhere else, or
with Shift, the notes in a box. A double click selects a measure, Shift and a
click extends it, Ctrl and a click add or take a note. What a click would take
lights up under the pointer: a note, or its whole chord on the stem. In a chord,
a drag up or down chooses some of its notes, Shift and an arrow the next one, and
one drawn small offers its notes in a list. The ends of a selection can be
dragged. Delete takes
out what is selected: the notes, or every note of the measures.

Play loops what is selected from its start, a beat alone aside, with no A-B loop
made: the selection is what shows it. Playback put somewhere else, or an A-B loop,
goes before it, and with the selection gone playback goes on. Loop (Ctrl+L, or its
button) makes the selection the A-B loop, which stays once it is let go of, and
pressed again ends it; with nothing selected it marks A and then B (ADR-0522). A
click on a section in the Song panel selects its measures.

## Colours

All in `Theme.qml`; a QML file never writes a colour of its own. `Theme.qml`
reads them from the theme in use (`Themes`, ADR-0288): each theme is light or
dark and gives every colour below but the states, washes and shadows, which
`Theme.qml` works out from them the same way for every theme. View ▸ Appearance
makes the window light or dark as the system is, or either whatever it is,
and keeps a theme for each kind: Ghost Daylight or Sepia when light,
Ghost Midnight or High contrast when dark. `Theme.dark` says whether the theme in use is dark.
The page is the theme's own, or one chosen for every theme of a kind under
View ▸ Appearance ▸ Page in light themes and Page in dark themes: White, Cream,
Dark or Black (ADR-0289). `Theme.pageDark` says whether it is dark.

| Name | For |
|---|---|
| `night`, `pearl`, `pearlSoft`, `lilac` | The command bar, dark in every theme: its ground, what is written on it, what is quieter on it, and the string and what is lit on it. `nightHover`, `nightPressed`, `nightLine` and `nightWell` are its states, hairlines and the readings' well. Named after the first theme's colours. |
| `desk` | What the pages lie on. |
| `page`, `pageInk`, `pageStaff` | The page of the score in the window, the ink on it (ADR-0114) and the lines of its staves (ADR-0174), softer than the ink on White and Dark: the page shown's, whatever the theme (ADR-0289). A light page in a dark theme lies under `pageVeil` (`pageVeiled`; `veiledPage` where the veil cannot lie over it), and a dark page on a dark desk has a hairline. `pageShadow` is the shadow under a page. What leaves the program stays black on white. |
| `marks` | The marks over the score, `measure`, `caret`, `selection` and `playback`, each with its `wash`, its `edge` (a line or a word), its `colour` as a solid fill and the `text` on it, as the reader chose them for the kind of page shown (ADR-0491). |
| `pageAccent`, `pageAccentInk`, `pageAccentText`, `pageWarning` | What is drawn over the page and never in it, in the page's colours so that it reads on any page in any theme: the accent as a line or a word (the barline taken hold of, the A-B loop, the measure playback goes to next), what is written on its fill, and the gaps of the short voices. |
| `bar` | The tool row, the panels and the status bar. |
| `surface` | Fields, cards and what floats: a step under the paper, which is the brightest surface of the window in every theme. |
| `line` | Hairlines between and around surfaces. |
| `ink`, `inkSoft`, `faint` | Text and icons; text that explains or counts; ticks and outlines that only hint. |
| `gauge` | The scale of a reading that has to be seen, at least three to one against the panels: the tuner's arc, its ticks and the outlines of its strings. |
| `hover`, `pressed` | A control under the pointer, and pressed. |
| `accent`, `accentInk`, `accentWash`, `accentText` | The accent as a fill, as text or an icon, as a wash behind what is chosen, and what is written on the fill. |
| `danger…`, `success…`, `warning`, `solo` | States, each only where it means that. `dangerInk` and `successInk` are their text, which reads four and a half to one; `tintText` is what is written on a state's or a track's fill: a mute or a solo turned on. |
| `shadow`, `scrim` | The shadow under what floats, and the dimming behind a dialog. |
| `trackHue(index)` | The track's colour, the same wherever the track shows: its card and its faders in the song panel, the dot before its name in the track picker. The song keeps it (ADR-0419); `Themes` brings it to what reads in the theme, 3 to 1 on the surface and under `tintText`, moving only its lightness. A click on the instrument tile at the head of a track's row, in the song panel or the lower panel's Tracks tab, opens `TrackColourPopup`: palettes, the song's other colours and a `#rrggbb` field. |

A theme is an entry in `src/app/src/themes.cpp`. `tests/app/test_themes.cpp`
holds each to every colour and to the contrast its uses ask for (text at 7 to
1 against what it lies on, what explains or is written on a fill at 4.5, hues
and the tuner's `gauge` at 3), and `app.smoke_theme_*` paint a song in each. A
page is an entry there too, held to the contrast of what is on it: the ink at
7 to 1, the staves' lines at 4, the lines and words over it at 4.5, the gaps
at 3.

The accent says one of three things: this plays, this is chosen, or this is
the main action. It never decorates. Only Play and the main button of a dialog
are filled with it; whatever is chosen (a tile, a note value, a choice of a
switch, a chip) wears `accentWash` with `accentInk` on it and a hairline of
the same. Secondary text uses `inkSoft`, not a lowered opacity; disabled
controls drop to 38 %, never further, so that they stay readable.

### Measured contrast (WCAG 2.1)

Measured in `tests/app/test_themes.cpp` across every theme, palette and page
(every track hue in the palettes also meets 3.00 against `surface` and
`tintText`):

| Theme / palette | `ink` (`surface`/`bar`) | `inkSoft` (`surface`/`bar`) | `pearl` / `pearlSoft` (`night`) | `accentText` (`accent`) | `accentInk` (`surface`/`bar`/`accentWash`) | `dangerInk` (`surface`/`bar`/`dangerSurface`) | `successInk` (`surface`) | `warning` (`surface`) | `tintText` (`danger`/`solo`) | `gauge` min | `line` min | Disabled (38 %) min |
|---|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| Ghost Daylight (`ghostnote-light`) | 15.53 / 14.10 | 6.44 / 5.85 | 14.45 / 6.29 | 5.26 | 6.26 / 5.68 / 4.69 | 7.21 / 6.55 / 6.54 | 6.11 | 5.81 | 4.68 / 8.97 | 3.09 | 1.40 | 2.26 |
| — Ocean (`ocean`) | 14.36 / 13.20 | 6.08 / 5.59 | 13.23 / 5.94 | 5.43 | 6.08 / 5.58 / 4.64 | — | — | — | — | 3.01 | 1.39 | 2.21 |
| — Jade (`jade`) | 12.68 / 11.45 | 6.30 / 5.68 | 12.45 / 5.70 | 5.49 | 6.77 / 6.11 / 5.04 | — | — | — | — | 3.05 | 1.37 | 2.12 |
| — Coral (`coral`) | 13.81 / 12.79 | 6.32 / 5.85 | 12.69 / 5.76 | 5.44 | 6.26 / 5.79 / 4.73 | — | — | — | — | 3.10 | 1.43 | 2.19 |
| Sepia (`sepia`) | 13.92 / 12.73 | 6.13 / 5.61 | 13.82 / 6.15 | 6.74 | 6.78 / 6.20 / 5.13 | 7.19 / 6.58 / 6.40 | 6.43 | 5.50 | 4.59 / 7.49 | 3.03 | 1.37 | 2.21 |
| — Clay (`clay`) | 12.80 / 11.30 | 6.40 / 5.65 | 13.29 / 5.97 | 5.69 | 6.64 / 5.86 / 4.84 | — | — | — | — | 3.05 | 1.40 | 2.13 |
| — Olive (`olive`) | 12.63 / 11.41 | 6.26 / 5.65 | 12.42 / 5.74 | 5.36 | 6.39 / 5.77 / 4.82 | — | — | — | — | 3.03 | 1.45 | 2.11 |
| — Burgundy (`burgundy`) | 13.37 / 11.48 | 6.57 / 5.64 | 14.05 / 6.13 | 8.08 | 9.32 / 8.00 / 6.41 | — | — | — | — | 3.05 | 1.43 | 2.15 |
| Ghost Midnight (`ghostnote-dark`) | 11.97 / 14.30 | 5.94 / 7.10 | 15.36 / 6.53 | 5.57 | 7.30 / 8.73 / 4.54 | 8.38 / 10.01 / 8.57 | 8.25 | 8.02 | 4.68 / 8.97 | 3.70 | 1.37 | 3.04 |
| — Glacier (`glacier`) | 11.87 / 14.79 | 6.93 / 8.64 | 15.82 / 6.63 | 9.06 | 8.05 / 10.03 / 4.77 | — | — | — | — | 4.23 | 1.64 | 3.06 |
| — Aurora (`aurora`) | 12.33 / 15.15 | 7.01 / 8.62 | 15.78 / 6.62 | 11.14 | 9.24 / 11.36 / 5.23 | — | — | — | — | 4.26 | 1.59 | 3.13 |
| — Neon (`neon`) | 12.84 / 15.01 | 6.76 / 7.90 | 15.86 / 6.63 | 8.22 | 7.33 / 8.57 / 4.56 | — | — | — | — | 4.11 | 1.39 | 3.15 |
| High contrast (`high-contrast`) | 18.42 / 19.68 | 13.05 / 13.94 | 21.00 / 7.85 | 14.88 | 13.05 / 13.94 / 7.49 | 9.67 / 10.33 / 8.43 | 10.57 | 10.07 | 7.09 / 10.23 | 6.87 | 5.70 | 3.52 |
| — Cyan (`cyan`) | 17.33 / 19.25 | 15.97 / 17.74 | 21.00 / 7.85 | 14.67 | 12.11 / 13.45 / 6.85 | — | — | — | — | 8.32 | 7.41 | 3.53 |
| — Lime (`lime`) | 17.36 / 19.24 | 16.15 / 17.90 | 21.00 / 7.85 | 17.27 | 14.28 / 15.82 / 7.58 | — | — | — | — | 8.41 | 7.80 | 3.55 |
| — Pink (`pink`) | 18.92 / 19.83 | 16.62 / 17.43 | 21.00 / 7.85 | 9.33 | 8.41 / 8.81 / 5.60 | — | — | — | — | 8.39 | 7.61 | 3.48 |

| Page | `ink` (`paper`) | `staff` (`paper`) | `accentInk` (`paper`) | `accentText` (`accent`) | `warning` (`paper`) | `playbackInk` (`paper`) | Veiled (`ink`/`staff`/`accentInk`/`warning`/`playbackInk`) |
|---|---:|---:|---:|---:|---:|---:|---|
| White (`white`) | 21.00 | 5.38 | 6.47 | 5.26 | 6.01 | 5.75 | 14.83 / 3.80 / 4.57 / 4.24 / 4.06 |
| Cream (`cream`) | 14.64 | 5.06 | 7.13 | 6.74 | 5.79 | 5.33 | 10.37 / 3.58 / 5.05 / 4.10 / 3.78 |
| Dark (`dark`) | 10.54 | 4.53 | 5.53 | 5.57 | 7.46 | 7.96 | — |
| Black (`black`) | 17.40 | 9.98 | 12.33 | 14.88 | 9.52 | 10.53 | — |

## Sizes and timings

| Name | Value | For |
|---|---|---|
| `tool` | 32 | A square tool button. |
| `toolSmall` | 28 | A tool button in a sheet, a popup or a row of a list, where it sits beside a field. |
| `icon` | 20 | The icon in it. |
| `control` | 30 | The height of a field, a picker or a switch. |
| `radiusSmall`, `radiusCard`, `radiusSheet` | 6, 8, 10 | Controls; cards and menus; sheets that float. |
| `fontCaption`, `fontSmall`, `fontBody`, `fontTitle` | 11, 12, 13, 15 | The interface's type, in the system's font. |
| `quick`, `calm` | 120, 180 ms | A state under the pointer; what slides or opens. |
| `panelRow`, `ruler`, `laneHeader` | 40, 34, 112 | The lower panel's header, its ruler and the column of the lanes' names. |
| `scoreRoom` | 200 | The least height the score keeps over the lower panel. |
| `tunerWord` | 24 | The most the tuner's direction takes; its note, octave and cents scale to fit the chosen meter, and ♭ and ♯ with its ticks. The direction arrow sits beside the tuning advice. |

Figures that change (time, measure, tempo, zoom, cents) use tabular numerals
and sit in a cell as wide as their widest value (`Readout.qml`), so that a
change never moves what is beside them.

## Previewing an edit

- A right-click on the song timeline opens four views and the settings for
  labels, height and played colour. Hover or move the keyboard focus to try a
  view on the actual timeline. Activate a control to keep its setting.
- The menus of the bar draw the row pointed at (ADR-0502): a command added to
  one gets its drawing in `MenuPreviews.qml`, by its `command`.
- Another menu can show the affected item, a proposed value or a colour sample in
  a fixed strip below its commands. The strip stays outside the scrolling list.
  Informational notices and navigation need no extra confirmation.
- Double-click a score note to see its pitch, duration and velocity. The small
  roll compares the original note with the proposed change. Moving focus or
  closing the sheet leaves the selection and undo history alone.
- Show a draft in the same window as its controls. Use the actual selection,
  measures, tracks or export range when available. Label an illustrative
  timing pattern as an example. Keep the system's native file and folder dialogs.
- Size a choice by the value it displays and allow the list to open wider.
  Keep both ends of a number control still while typing. Reserve wide fields
  for free text, search terms and paths.

## Tool tips

See [window command names](command-labels.md) for action names, scope and
their Spanish equivalents.

One look and one timing for every tip of the window, set in `ToolTipStyle.qml`
(placed once in `Main.qml`); a control writes `ToolTip.visible`,
`ToolTip.text` and `ToolTip.delay: Theme.tipDelay`. A tip shows its text as
plain characters, as it may name a file or a song.

A name that is cut is never left unreadable: a `PlainLabel` writes its own tip.
In a control with a tip of its own the label says `tells: false` where that tip
holds the text; a `Picker` with one hides it while `nameCut`.

- The surface of a floating thing: `Theme.surface`, a 1 px `Theme.line`
  border, `Theme.radiusSmall`, the soft shadow of `Elevation`, padding 10 by 6,
  `Theme.fontSmall` in `Theme.ink`, at most 280 px wide before the text wraps,
  a fade of 120 ms.
- Keys are a keycap at the right of the name, not words in brackets: write the
  tip with `KeyMap.tip(name, keys)` (`IconButton` does it for its `tip` and
  `keys`). The keycap is `Theme.bar` with `Theme.inkSoft` text.
- It shows 500 ms after the pointer rests, under the control, or above it where
  the window has no room below, so that it never covers what the pointer is
  on. While the pointer moves along a row of controls the next tip shows at
  once; after 600 ms without a tip the delay applies again (Qt keeps the delay per
control, so `Theme.tipDelay` is that one value). A tip that must show at
once, as the value under a pressed slider, sets its delay to 0.
- A tip is for what a control is called and its keys, or for text that does not
  fit; it never carries what the control needs to be used. Give a control a
  tip only while it is not covered by the popup it belongs to.

## Parts

| Part | Use it for |
|---|---|
| `Icon` with a path from `Icons` | Every icon: one family of line drawings on a 24 grid, round ends, one width. Add a new one to `Icons.qml`; never write a path where it is used. A sign the page prints from the music font (note values, dynamics, articulations, ornaments, fermatas, the pedal, the ottavas, the pick strokes) is that glyph, through `MusicSymbol`, so that a tool looks like what it writes. |
| Measure popup (`MeasurePopup.qml`) | Everything a measure sets, in parts ordered by how often they are used: time, key, tempo and section; repeats and endings; signs and jumps; clef and tuning; swing and barline. A fixed header names the measure (and says, with several measures selected, that only this one changes here); the parts scroll between it and the insert and delete buttons, in a room kept clear of the scroll bar. Every field sits in one two-column grid with one label width. A folded part says in a line what it sets; the first two start open and the folds are kept while the app runs. |
| `IconButton` | A tool with an icon and a tooltip. `keys: KeyMap.labels["file.open"]` names the keys of its command after the tip, the platform's way; `nightBar` on the command bar. The Tab key reaches it; a click leaves the keyboard where it was. It is made in numbers, so it is one `AbstractButton` whose `IconSurface` draws it and whose tooltip is made on the first hover: do not add children or bindings that every one pays for. |
| `SegmentedControl` | A few choices of which one is always chosen. |
| `HeadTools`, `HeadTool`, `HeadChoice`, `HeadSplit` | The lower panel's header: a tab's tools, which lose their words as the room goes. A button, a choice, and a button with its options beside it. |
| `MenuTiles` | A choice by look in a menu, each one drawn, that keeps the menu open. In two columns of names (`cells`) for a long list of a kind; `MenuGroups` shares the items of a menu out in them. |
| `MenuAct`, `MenuStepper`, `MenuPlace` | Rows of a menu that stay open when used: a switch or an action, a value between two buttons, and where a panel goes. |
| `Picker` | One choice from a list; `swatches` puts a dot of colour before each; `takesFocus: false` for one of the score, which Tab reaches but a click leaves the keyboard with the score. While its list is open the keyboard is the list's; closed, it goes back to what had it. A new list keeps the index chosen, so `currentIndex` can be a plain binding; `keepsChoice: false` for a list of suggestions, which starts again at its first. |
| `Field`, `Stepper`, `Fader` | A line of text, a number, a slider (`centred` for a pan, `tint` for a track's hue). A field that writes as it is left gives up what was typed with Escape: `Stepper` does, and `StoredField` for a text the song keeps. |
| `Chip` | A mark that is on or off, or one of a few words to pick. |
| `KeyCap` | The keys of a command drawn as a key cap beside its name, where keys are a hint and not a control: the command palette's rows, its foot and its button (`night` on the command bar). |
| `PlainLabel` | A label with `textFormat: Text.PlainText`, used wherever text comes from a file, the network or the player, and wherever a text may be cut (`elide`, which the guard refuses on a bare `Label`): a cut one tells itself whole in a tip, and holds nothing for it otherwise. |
| `TextButton` | A button with words: `kind: "main"` once per dialog or pane, `"danger"` for what takes something away. |
| `Sheet`, `AppDialog` | What floats over the score for the caret; a dialog that asks or tells. |
| `AppMenuBar`, `AppMenu`, `AppMenuItem`, `AppMenuSeparator` | Menus. `command: "file.save"` names the item's command: the window runs it from the keys the key map gives it, and the item shows them the platform's way (ADR-0202); `chosen` marks the current choice or a switch that is on; `turns` draws the switch. `listed: false` leaves an item to its keys and the palette, for a row that stands for several. Rows that come from a model go in a `MenuRows`, which keeps their order. A panel's menus and popups go in a `LaterMenu`, which makes each the first time it opens (ADR-0496). |
| `Readout` | A reading on the command bar. |
| `PaletteCard`, `PaletteSign`, `PalettePicture` | A symbol the caret's note can take: its card or row, its sign alone, and two or three notes that wear it, drawn as the score draws them. Lit while the note has it, dimmed when it cannot go there. |
| `PaletteLit` | What is under a small button of that panel: washed and outlined in the accent while it is on. |
| `Elevation` | The shadow under what floats. |
| `Scroll` | The scroll bar of a list or a panel that can be cut by its edge: it shows whenever there is more, as a thin line that grows with its track as the pointer comes near (ADR-0491). It also scrolls to what takes the keyboard, though never to what is pressed, so every view that Tab goes into has one; `follows: false` for a list with a cursor of its own. |
| `HeldDrag` | In every control dragged by hand: while it is held, Escape gives the drag back and an undo lets go of it first. |

The controls that hold a value are built on Qt Quick's templates
(`QtQuick.Templates`), not restyled from the Material style: that keeps them
30 px high and lets the theme colour every part of them. Use these parts in
new panels; a stock `TextField`, `SpinBox`, `ComboBox`, `Slider`, `Button` or
`Dialog` in a new file is a mistake.

Rules that keep the parts one family:

- A label keeps its weight when it becomes the chosen one.
- Every tool has a tooltip that names it and its keys, written the platform's way
  as the menus write them (the Command sign on macOS). A command's keys come
  from the key map, which the player changes in Edit ▸ Keys… (`KeyMap.labels`,
  `KeyMap.tip()`, ADR-0202); only the keys that type in the score are written
  as they are (`KeyNames.native`).
- A tool of the score is reached by the Tab key but a click never takes the
  keyboard from the score (`focusPolicy: Qt.TabFocus`); the focus ring shows
  only for the keyboard.
- A popup says nothing about the keyboard as it closes: the window gives it
  back (`WindowKeyboard`, ADR-0482).
- A field whose text goes into the song as it is left says so
  (`writesOnLeaving: true`): the window then has it write before anything else is
  pressed, as a click leaves the keyboard in it.
- Every control has an accessible name (its words, or `Accessible.name` in
  `qsTr()`), a role (Qt's own controls have one; anything else clickable
  declares `Accessible.role`) and is reached by the Tab key; Space or Enter
  does what a click does. An item that only helps the pointer, its work done
  from the keyboard elsewhere, says so with `Accessible.ignored: true` and a
  comment that says where. The Tab key goes round the window as it is read,
  which is the order the items are declared in. `app.smoke` holds every
  control the window shows to this, and the main window's tab order
  (ADR-0235).
- A state under the pointer changes at once or within `quick`; nothing moves
  while the window is at rest, and no animation of a control or a panel runs
  for longer than `calm`. The score's own scrolling, to the caret and after
  the playback cursor, has its timings in `ScoreView.qml`.
- A new command goes into a menu first, then, if it is used all the time,
  onto a bar. Its menu item names it (`command`), which gives it keys the
  player can change; keys by default go into `KeyMap`'s table, never into a
  `Shortcut` or a key handler of their own. A menu's commands are in the command palette by themselves; a
  symbol is there from the catalogue (ADR-0477), and a command that lives on a
  tool gets a line in `CommandPalette.qml` (ADR-0135). Hide a menu item with
  `shown`, not `visible`.
- A key the score reads itself (`ScoreView.qml`) gets a line in the keyboard
  guide (`keyboard_guide.cpp`) and a place among `KeyMap`'s keys of the
  score, so that no command can take it; the tests hold the guide to them
  (ADR-0205).
- The command palette is how a command is found by name: its rows show the
  keys, dim what cannot run and say at their foot what it waits for.
- A field has its name before it, not inside it: a placeholder only shows an
  example of what to type.
- An empty list says what it is for, in a sentence: the recent scores before
  any was opened.
- Nothing plays an entrance: the window opens into its task. The home shows at
  once, and a panel slides only when someone opens it.
- What the caret opens stays inside the view: a popup taller than the window
  scrolls (the smoke test checks that it does not leave it).
- An icon is a shape, and a shape costs about a millisecond to make. What
  shows many of them only now and then makes them when it shows: the check
  marks and arrows of the menus, the tiles of the palette. Measure the start
  (`--screenshot` timed against `main`) after adding a panel.

## Errors and recovery

A failed save identifies the song and keeps the original diagnostic under
Details. Save as targets that song even if playback or editing moved to
another tab. The import summary offers Review changes. The status bar keeps
the full list after the summary closes. Reading options are available for
text tablature. An audio fault keeps the driver message available alongside
Audio settings. The tuner can retry an input after a device is connected.

## Checking a change

The app runs without a screen (`CONTRIBUTING.md`). For the interface:

```
python scripts/ghostnote.py test -R app.smoke     # the window loads with no QML warnings,
                                              # no group of a bar overlaps another
python scripts/ghostnote.py app -- song.gp --screenshot shot.png [--size 760x480]
                                              # the window as an image, at a size
```

`--tuner`, `--song-pane`, `--measure`, `--lyrics`, `--mix`, `--effects`, `--commands`, `--tuning` and `--layout-settings`
open a panel at start, and `--menu view` a menu, for screenshots of each.
`--theme ghostnote-dark` (or `sepia`, `high-contrast`, `ghostnote-light`)
shows a theme; look at a light one and a dark one at least.
