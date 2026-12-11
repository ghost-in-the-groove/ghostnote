# Simple view study

Date: 2026-12-10. The owner asked for two views of the same score: a simple
view for players who only want to put down a tablature without fuss, extremely
simple to use and doing as much as it can by itself, and the advanced view,
which is the window as it is today. A two-way selector in the band under the
command bar picks one, and switching from one to the other loses nothing. It is
planned for after 1.0, beside the lessons in the app
(`docs/tutorial-study.md`), whose first levels are taught in it.

## 1. Method and limits

A desk study: the depth study of 2026-12-01 (`docs/depth-study.md`, whose
sources were not read again), `docs/interface.md`, and the model, the commands
and the window as they are. Nothing was tried with players.

## 2. A change to an earlier decision

The depth study concluded "no global beginner switch" (its §2, point 2), and
interface principle 6 and `docs/SCOPE.md` carry it. It rested on Logic Pro's
Show Advanced Tools, off on a fresh install, which left the menus out of step
with the tutorials until Logic made every feature always available; and on
research where a minimal layer helped people find features but taught them
less of the advanced ones, and moving up to the full layer hurt the tasks
already learnt (Findlater and McGrenere, 2007; Leung and others, 2010).

The owner's request replaces that clause for the window as a whole; the rest
of principle 6 (a face and a full view per panel, two levels at most, hidden
never silent) holds inside each view. The design keeps away from why the
switch failed elsewhere:

1. **The menus and the command palette are the same in both views.** The
   simple view simplifies the window's bands and panels, not the menus, so
   every command is reached in both, the documentation and the lessons match,
   and no feature lives in only one view (NN/g on modes, quoted in the depth
   study).
2. **One song, one undo history.** The view is a setting of the window, not of
   the song; switching is not an edit.
3. **Hidden is never silent.** What the simple view does not edit is still
   drawn where tablature can draw it, and marked; the status bar says what the
   song holds beyond the simple view, with a door to the advanced view.
4. **An edit in the simple view changes only what it shows**: a new fret keeps
   the note's velocity, played timing and every effect the view does not show.
5. **Named doors lead on**: "More techniques…", "Standard notation…" open the
   advanced view at the same place, and the lessons walk the same path, so a
   player who starts simple is not kept there.

## 3. What the simple view holds

For a player who wants to write down a riff or a song's tablature, play it
back and share it.

**Shown**
- One track at a time, its tablature only, with the rhythm drawn under it
  (stems and beams on the tablature staff); no standard staff; the continuous
  view, no pages.
- The command bar: new, open, save, play and stop, tempo, the loop, the
  metronome, and the selector.
- The tool row: the five durations and the dot, the rest, triplets, about eight
  techniques (hammer-on and pull-off, slide, bend in fixed amounts, vibrato,
  palm mute, dead note, let ring, harmonic), undo and redo.
- The song's tracks, to switch between them, and the tuner.

**Done by itself**
- A new song is one card: the instrument and its tuning from a short list, and
  the tempo.
- A measure is added when the player writes past the last one; a measure's end
  is filled with rests; a note longer than what is left of its measure is
  carried into the next one, tied. Typing leaves that carry out on purpose
  (ADR-0021) and the advanced view keeps it so; in the simple view it is on,
  one undo away.
- The next note keeps the last duration; the layout, the sound and the
  fingering of the instrument's preset need no choice.

**Kept for the advanced view, drawn or marked in the simple one**: voices 2 to
4 (drawn faint, not edited), the standard staff, dynamics, velocities and
played timing, other tuplets, grace notes, repeats and endings (drawn), lyrics,
chord diagrams (their names shown), texts, layout settings, effects chains, the
rig, parameters during the song, the piano roll and the lower panel.

What the simple view edits is one closed list, written once in code without Qt
and tested; widening it is a product decision.

## 4. The selector

A two-segment control, Simple and Advanced (`SegmentedControl.qml`), at the
left of the tool row, the band under the command bar; also View ▸ Simple view
and View ▸ Advanced view (`view.simple`, `view.advanced`) with keys and in the
palette. It is kept from one run to the next (ADR-0137) and is the same for
every song. At the first start the welcome pane asks once, with two cards
("Just write tabs", "Everything"); until it is answered the window is the
advanced one, as today.

Switching keeps the song, the selection, the measure in sight, the undo history
and the playback. A caret on something the simple view does not edit (voice 2,
a mark of the standard staff) moves to the nearest place on the tablature in
voice 1. Each view keeps its own layout, as a view shown before comes back with
its pages (ADR-0175), so going back and forth lays nothing out again.

## 5. Nothing lost: how it is held

- **Switching changes nothing**: the song saved before and after a switch is
  the same file, byte for byte (test).
- **A simple edit touches only what the simple view shows**: over the corpus,
  every step of the simple view at many places leaves every attribute outside
  its list as it was (test).
- **`ghostnote-cli find FILE --beyond-simple`** lists what a song holds that the
  simple view does not edit: the source of the marks, tested headless.
- **`ghostnote-cli edit --view simple`** refuses steps outside the simple view,
  so its commands are a tested list, and the lessons taught in it are checked
  against it.
- **App tests** switch back and forth on the corpus's songs: the song
  unchanged, the caret moved as said, the marks shown.

## 6. Cost

The simple view draws less: one staff, no pages, the hidden panels' `Loader`s
not made. Switching reuses each view's layout. The switch on a large song is
measured with `ghostnote.py bench`, and the window in each view with
`ghostnote.py usage`.

## 7. Risks

- **Two windows to test and document**: `app.smoke` runs both; documentation
  pictures say which view they show.
- **Every new feature has to choose**: it goes in the advanced view unless the
  owner adds it to the simple view's list.
- **Players kept in the simple view**: the doors and the lessons lead on.
- **Imported files are richer than the simple view**: a Guitar Pro song opens
  with marks and a line in the status bar. Marks per measure rather than per
  note may read better on a dense song; the ADR settles it.
- **Notes carried over the bar line** change a rhythm a writer may not want:
  only in the simple view, shown, and undone in one step.

## 8. Pull requests

Milestone 12 in `docs/roadmap.md`, after 1.0.

1. ADR, amending interface principle 6; the simple view's list in the model;
   `find --beyond-simple` and `edit --view simple`; the tests of §5. Opus,
   high: invariants of the model.
2. In the app: the selector and its menu items, kept from run to run, the
   window's bands and panels per view, the tablature-only continuous view with
   its rhythm, the caret moved on a switch, a layout per view. Sonnet, high.
3. The marks, the status line, and the doors to the advanced view at the same
   place. Sonnet, high.
4. What the simple view does by itself: measures added and filled, notes
   carried tied, the new-song card. Sonnet, high.
5. The first-start question on the welcome pane, and the lessons' Levels 0 and
   1 in the simple view. Sonnet, medium.
6. The switch and the simple window measured (`bench`, `usage`), and both views
   with a screen reader. By hand where needed.
