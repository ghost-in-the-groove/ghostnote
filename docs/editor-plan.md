# Writing and arranging before 1.0

A player should be able to start a song, write a passage, loop it, change
the instrumentation and try chords without losing their place on the score.
This is the delivery plan for the [1.0 scope](SCOPE.md). It describes planned
behaviour. [The interface](interface.md) describes the current window.

| Milestone | What a player can do when it ships |
| --- | --- |
| [9A Performance and stability](#9a-performance-and-stability) | Edit the title without losing the staves and open tools without a long pause. |
| [9B Interface and usability](#9b-interface-and-usability) | Find a setting, change the selected track and mix several tracks on a small screen. |
| [9C Intuitive score editing](#9c-intuitive-score-editing) | Write, select, loop and reshape a passage directly on the score. |
| [9D Instruments and templates](#9d-instruments-and-templates) | Set up an ensemble, tune it and reuse it in a new song. |
| [9E Chord explorer and harmony](#9e-chord-explorer-and-harmony) | Go from a chord name to a playable shape or from notes to possible names. |

## How to use this plan

The [roadmap](roadmap.md#order-of-work) owns the checkboxes. Take one ID per
pull request, follow the order within each milestone and tick it with its
proof. A dependency names the earlier work a task relies on. Where an
existing feature already passes a case, keep it and test the missing path.
The examples at the end of each milestone also form a release walkthrough.

Start with PS-01 and PS-02. Resolve the disappearing staves before adding
another metadata editor. Keep the current menu and keyboard path available
as each direct gesture arrives. Use the same selected track for the mixer,
tuning editor and chord explorer. Finish the new commands and strings before
the last translation, keyboard, accessibility and performance passes.

### Where to start

| Work | First task | Depends on |
| --- | --- | --- |
| Missing staves and latency | [PS-01](#ps-01-keep-staves-visible-when-metadata-changes) and [PS-02](#ps-02-establish-timing-and-memory-baselines) | Start both immediately |
| Window, track rows and mixer | [UX-01](#ux-01-reclaim-the-left-end-of-the-command-bar) | Retest PS-05 and PS-06 after docking changes |
| Search, settings and language | [UX-11](#ux-11-distinguish-the-active-theme-in-search) | Existing themes and command search |
| Note entry and selection | [SE-01](#se-01-show-select-and-write-as-distinct-tools) | Pointer feedback from UX-10 |
| Loops, spacing and editing on the page | [SE-09](#se-09-play-and-adjust-a-loop-from-the-selection) | SE-07 for ranges, PS-01 for metadata |
| Writing past the last measure | [SE-13](#se-13-extend-a-song-when-writing-reaches-the-end) | UX-14 and SE-01 |
| Musical tools and tablature | [SE-18](#se-18-group-writing-tools-on-the-left) | Track display in UX-02 |
| Tempo map | [SE-22](#se-22-open-the-written-tempo-map-from-bpm) | Existing written tempo changes and playback map |
| Track creation and tuning | [IT-01](#it-01-group-the-instrument-catalogue-by-family) | Shared controls in UX-03 |
| Song templates | [IT-10](#it-10-define-what-a-song-template-carries) | Track setup and appearance in IT-01 through IT-09 |
| Chord names and positions | [CH-01](#ch-01-describe-a-chord-independently-of-a-fingering) | IT-05 through IT-08 for the instrument constraints |
| Recognition and insertion | [CH-09](#ch-09-identify-chords-in-selected-notes) | CH-01 for recognition, CH-08 for the chosen shape |

### Rules for every task

- **Prove the behaviour.** Start with a failing case. Test musical operations
  in core and through `ghostnote-cli --json`, document state in `tests/app`
  and window interactions in `app.smoke` with no QML warnings. Use a
  reproducible trace for a timing problem. Follow [Contributing](../CONTRIBUTING.md)
  and run `python scripts/ghostnote.py check`.
- **Keep an edit atomic.** Preview without dirtying the song. Commit a
  gesture as one undo step. Escape, a rejected edit, a closed window or a
  change of document cancels the preview. Verify undo, redo, save and reopen
  for lasting changes. Keep the caret, selection and playback position
  wherever the edit allows.
- **Use one song.** Reuse the musical model and existing commands across
  notation, tablature, piano roll and timeline. Keep display preferences
  separate from song data. Record format, threading or dependency decisions
  in an ADR when made. Check older files and settings before migration.
- **Make it findable.** Name commands in menus and search, preserve custom
  keys, expose focus and accessible names, and use the shared theme and icon
  set. Check English and Spanish, narrow and wide windows, scaled controls,
  light and dark paper, high contrast, mouse and keyboard. Record hands-on
  checks separately from automated evidence.
- **Measure work that can grow.** Compare release builds on the same fixtures.
  Use `ghostnote.py usage`, `bench` and `bench -- "[memory]"` as applicable.
  Record time and peak and retained memory in the PR. Keep edits incremental
  (ADR-0052), bound preview caches and stop hidden views. Keep allocation,
  locks, logging and I/O off the audio thread.

## 9A Performance and stability

Treat the symptoms below as reports to reproduce. Capture the build,
platform, display scale, window layout, project size and steps before
assigning a cause. Repeat with a fresh profile and a restored session.

| Interaction | Measure until | Provisional target on the reference machine |
| --- | --- | ---: |
| Launch | A visible score or welcome screen accepts the first command | < 1.5 s |
| Open a side panel | First useful visual response | < 100 ms |
| First tuner opening | Controls accept input | < 200 ms |
| Detach a panel | Independent window accepts input | < 300 ms |
| Enter a note | Changed note visible at the caret | < 50 ms |
| Scroll or zoom | Frame times during a recorded gesture | 60 fps on a 60 Hz display |

These are provisional goals. Record cold and warm runs
separately. Report sample counts, median, 95th percentile and worst frame.
Where a target is missed, retain the trace and agree on a measured budget
before closing the item. Avoid machine-dependent timeouts in unit tests.

### PS-01 Keep staves visible when metadata changes

First reproduce with a title, artist and multiline credits in a song with
several staves. Type quickly, clear a field, change tabs and undo during
layout. Compare the musical content, visible track set, page count and last
painted page across revisions. Distinguish lost data, hidden tracks, a page
moving and an empty frame. Preserve the last valid score while a new layout
is pending and discard stale results.

**Verify** the title can wrap onto a second line in page and continuous
views. Only the intended field changes after save and reopen. A title edit
does not rebuild playback or blank the music, even for one frame.

### PS-02 Establish timing and memory baselines

Extend the start-up and load measurements in Milestone 7. Use a blank song,
a typical multitrack score and the large fixture from [Performance](performance.md).
Timestamp request, first paint and first usable frame. Include resources,
layout, QML creation and audio readiness as separate spans where relevant.

**Verify** a repeatable script or trace covers every row above. After 20
open, detach, dock and close cycles, compare retained objects and memory
after idle with the warmed baseline. Explain any growth.

### PS-03 Reduce time to the first usable window

Use PS-02 to identify the largest blocking span. Defer only work that the
first command can do without. Compare launch with and without a recent file,
restored panels and an unavailable audio device.

**Verify** the first open, edit and play requests still work. Report what
moved to the first use of each tool, including its memory cost.

### PS-04 Make the tuner responsive on first use

Time the first opening of the side panel separately from microphone readiness.
Compare first and subsequent openings. Show the pending state immediately
and keep the tuning and reference pitch usable while the input opens.

**Verify** opening the tuner leaves playback and count-in unchanged. Changes
made during initialisation survive readiness. Closing stops listening, and
a failed input can be retried.

### PS-05 Shorten the wait for a detached panel

Trace the “Open in its own window” path for Tracks, piano roll and Effects.
Separate window creation, content creation, data binding and drawing. Reuse
the existing document and retain selection, zoom, focus and scroll position.

**Verify** rapid detach, close and redock with playback running. A single
view owns each active interaction. The old window stops drawing and the
PS-02 cycle shows no accumulating windows or subscriptions.

### PS-06 Stop transient scrollbars in Tracks

Reproduce at widths just above and below the overflow threshold while a
side panel opens, closes or changes sides. Check both table and timeline.
Handle intermediate sizes without hiding genuine overflow.

**Verify** a fitting layout never flashes a scrollbar. An overflowing layout
remains scrollable at the end and keeps the selected track in view.

### PS-07 Keep long menus and submenus reachable

Exercise Edit and View at the bottom of their scroll ranges, near either
screen edge and on a short scaled display. Position the submenu on the side
with room and keep its parent item visible. Group long lists where useful.

**Verify** the first and last actions work with mouse and keyboard in both
languages. Escape steps back one level and focus returns to the opener.

### PS-08 Keep note entry and navigation responsive

Profile typing, zooming and scrolling while playback follows a dense score.
Use PS-02 to fix the largest avoidable cost. Check work done per edit and
per visible system, frame times and memory held by recent layouts.

**Verify** an isolated note change avoids whole-song work where possible.
Record missed frames alongside latency. Run the same trace after 9B–9E.

**9A walkthrough.** Launch, edit the title, type four notes, open the
tuner, detach Tracks, open a side panel, use the last Edit submenu and
dock Tracks again. Compare the trace with the starting build and reopen
the song to check its content.

## 9B Interface and usability

Keep transport and frequent entry tools above the score, writing tools to
the left, inspectors to the right, and tracks, instruments, effects and
piano roll below. These are defaults. Preserve movable and detached panels
(ADR-0421) and the existing interface size setting.

### UX-01 Reclaim the left end of the command bar

Remove the Ghostnote mark and product name from the editor toolbar. Keep
the document title, unsaved indicator and identity in the appropriate
window, welcome and About surfaces. Give file actions room without shifting
the transport as readings change.

**Verify** long filenames, several tabs and the smallest supported window
leave play, save and undo reachable in logical tab order.

### UX-02 Separate Song and Track

Give Song and Track distinct rail icons, menu commands, accessible names,
tooltips and search results. Song owns credits and song-wide values. Track
follows the caret and owns name, instrument, visibility, notation, tuning,
mix and effects. Open one at a time by default in the right dock. Preserve
custom docking and migrate the old combined panel and Ctrl+I binding.

**Verify** opening either takes one action. Switch tracks, documents and
docks without losing an unfinished field or applying it to a different
track. A restored session has each panel once.

### UX-03 Unify the controls for a selected track

After UX-02, share mute, solo, volume, pan, level, visibility, appearance
and access to effects between Track and the Tracks list. Check the timeline,
table and detached mixer. Leave the EQ curve, gain reduction and sends to
Milestone 8. Reuse its data and the current mixer style.

**Verify** a change on either surface updates the other immediately. A
single gesture produces one command, including with automation present.
Changing track keeps the right strip, label and meter together.

### UX-04 Make track rows compact and resizable

Replace the compact toggle with a compact default and a draggable row
boundary. Adjust the common row height continuously in the timeline and
table. Scale icons to a minimum, preserve usable hit areas, then fold
secondary details. Keep the existing horizontal mixer divider independent.

**Verify** keyboard resize, double-click reset, saved height, migration of
both old toggle values and alignment with the timeline at every size.
A long track list only draws visible rows.

### UX-05 Give the master a fixed place

Pin a labelled master strip below the track controls, matching their width.
Keep stereo level, peak and volume readable while tracks scroll. Keep the
rest of that row available for timeline navigation. Define a compact master
when the controls fold and keep it reachable on a short panel.

**Verify** resizing the divider, folding, scrolling and detaching preserve
alignment and access to both channels. The master cannot be mistaken for a
selectable instrument track.

### UX-06 Test a meter behind the volume slider

Build a small comparison using the existing level data. Show live signal
behind a stationary value thumb, held peak and a distinct clip indicator.
Compare with the current separate bar at the minimum UX-04 height, at
silence, with a quiet signal at high gain and with a loud signal at low gain.

**Verify** a player can read both the chosen value and the changing level
without relying on colour. Record results for contrast, pointer precision,
screen reader output and frame cost. Keep a separate thin bar if it wins.

### UX-07 Apply the chosen volume control

Use the UX-06 result on both UX-03 surfaces. Keep drag preview, keyboard
steps and exact numeric entry. Distinguish single-click entry, double-click
reset to the documented default and clicking the peak to clear it. Preserve
both channels where stereo is shown.

**Verify** the moving fill never writes a value or fires an edit. Return
commits, Escape restores and muted or hidden tracks do no extra drawing.
Compare many active tracks with PS-02.

### UX-08 Make the lower panel easy to open and size

Make the existing corner chevron easy to find at the centre of the seam
above the status bar. Point it up when closed and down when open. Restore
the last tab and height, keep rail commands and the existing double-click
fold. Handle a tab that has moved to another window.

**Verify** a clean profile uses score width and shows that choice explicitly
as selected. Full window width is the other choice. Honour the stored width
on upgrade, preserve room for the score and repeat PS-06.

### UX-09 Put score orientation beside view and zoom

Add a labelled icon menu with miniature page arrangements. Offer vertical
and horizontal reading directions, with the current direction marked.
Distinguish scrolling direction, page versus continuous view, and portrait
or landscape paper. Provide a direct route to paper settings.

**Verify** changing reading direction keeps the caret in view and leaves
printed page dimensions and PDF unchanged. Paper changes use the layout
command. Check playback follow, fit, manual zoom and navigation at both ends.

### UX-10 Match the pointer to the action

Audit shared buttons, icons, menus, fields, sliders, splitters and score
targets. Use a hand for enabled click actions, an I-beam for text, resize
arrows for grips, a pencil for entry and a grab cursor for panning. Pair
each with a hover or focus cue and a useful description.

**Verify** nested icons and overlays inherit the right cursor. It resets
after leaving, disabling, dragging or cancelling. Keyboard users can discover
the same actions and learn why a disabled command is unavailable.

### UX-11 Distinguish the active theme in search

Keep the separate light and dark preferences (ADR-0288). Mark only the
effective theme as active in search. Label the other saved choice by its
role, for example “Preferred light theme”. Make the effect of changing a
preference distinct from applying a theme now.

**Verify** with Ghost Midnight active and Ghost Daylight saved for light
mode, only Midnight receives the active check. Change system appearance,
override it and restart. Search, settings and the View menu must agree.

### UX-12 Open preferences from a single command

Add a Settings entry in the menu and command palette. Start with a
keyboard-navigable category list, current value, one-sentence help, scope
and a reset for the individual value. Reuse existing settings and apply
semantics. Direct song and track questions to their inspectors.

**Verify** changing a preference from a menu updates the open page and vice
versa. Reset one option, restart and confirm unrelated values and the
song's modified flag are unchanged.

### UX-13 Make preferences searchable

Index labels, descriptions, synonyms, translated terms and category paths
from UX-12. Show the path and current value beside matches. Enter opens
and focuses the exact control. Let command search open the same result.
Return to the previous category when the query clears.

**Verify** searches for “theme”, “tema”, “click”, “metrónomo” and an
unaccented spelling, empty and unmatched queries, keyboard traversal and a
preference inside a folded section. Avoid building hidden pages to search.

### UX-14 Organise appearance and editing preferences

Populate General (language, startup and windows), Appearance (theme, paper,
scale and motion), Editor (entry, selection, rests and measure extension)
and Score (view defaults, rhythm, guides and zoom). Add controls alongside
the behaviour they govern. Use the existing keys dialog for shortcuts and
list mouse gestures with their scope and conflicts.

**Verify** each implemented preference can be found by its effect, changed
and restored. Only offer supported choices. Distinguish default appearance
from changing the current song or track.

### UX-15 Organise playback and file preferences

Cover Playback (click, count-in, loop and follow), Audio (devices, rate,
buffer and sound sources), Files (autosave, recovery and backups) and
Advanced (performance and diagnostics). Use existing selectors, explain
device-dependent values and flag any restart requirement.

**Verify** changing an audio choice can recover from a missing device.
An unavailable option explains why. Opening or resetting preferences never
deletes a recovery file or silently changes a song's mix.

### UX-16 Make the tuner readable at playing distance

Give priority to note and octave, flat or sharp direction, cents and an
unambiguous in-tune state. Scale the gauge within the available width and
height. Keep the string selector, input level, device and retry action clear
of the reading. Retain the current input lifecycle.

**Verify** simulated sharp, flat, centred, unstable, silent and missing inputs
in narrow, wide and detached panels. Check the reading from a metre away
with an instrument in hand. Closing the tuner stops listening.

### UX-17 Clarify labels and help throughout the window

Inventory menu, panel, toolbar, search and tooltip strings by action. Use
the [glossary](glossary.md) for a single term in each language. Start with
ambiguous verbs, editing versus playback, settings scope, loop boundaries
and active versus saved choices. Include shortcuts and a concrete effect
where the name alone falls short.

**Verify** a new player can find each action under the same name in the
menu, search, guide and control. Audit truncation, plural forms and
accessible labels in English and Spanish as each area changes.

### UX-18 Make messages actionable

Review notices, empty states, errors and confirmations for file operations,
recovery, editing, import, tuning and audio. Say what happened, what was
preserved, and an available next action. Keep diagnostic detail accessible
and use action names on buttons. Preserve stable machine-readable errors.

**Verify** a rejected edit, missing input, failed save and partial import
in both languages. A user can tell whether work was saved and what to do
next. Include the new 9C–9E messages in the final CH-15 review.

**9B walkthrough.** On a small screen start from a clean profile, open
Track, adjust one channel from both places, shrink the rows, find the master,
open and close the lower panel, change reading direction and find the
active theme through search. Repeat after restoring a customised layout.

## 9C Intuitive score editing

Use the staff for written notes, the measure numbers for ranges and the
barlines for spacing. A player should know what will change before releasing
the pointer. Keep playback navigation available while editing.

### SE-01 Show Select and Write as distinct tools

Expose the existing Notes by click action (Ctrl+Shift+N, ADR-0200) as a
visible Select / Write choice. Start in Select. Write shows the preview
pitch, ledger lines, duration, current voice and string when relevant. A
staff click writes a note, Shift+click adds to its chord. On tablature
preserve string placement and fret-number entry.

**Verify** the same click in Select only places the caret or selects the
note. Changing tools preserves the selection. Escape cancels a preview
first and leaves Write when no gesture is in progress.

### SE-02 Explain Replace and Insert at the point of entry

Provide a separate two-part control with text and distinct icons. Show a
before and after example for a beat between two others. Replace edits the
current position. Insert adds a beat before it and shifts following beats
within that measure. Explain duration overflow before committing.

**Verify** mouse and keyboard entry use the same setting as Edit and the
status bar. Changing the setting alone leaves the song untouched. Switching
Select / Write does not silently change Insert / Replace.

### SE-03 Add R as a shortcut for a rest

Check bare R against score rules, menu commands, preset key sets and user
bindings. Offer it alongside Insert. Honour existing explicit bindings,
explain conflicts and keep the guide and search labels accurate. Reserve
Ctrl+Shift+R for filling with rests.

**Verify** R and Insert put the same rest in the active voice at the input
duration. Text fields, lyrics, search and shortcut capture accept the letter
normally. Test shifted keys and supported layouts.

### SE-04 Select notes and open their properties

In Select, highlight one note on click and open its editable properties
on double-click or a named command. Resolve the specific note in a chord
and the right staff, string and voice. Use the existing note and effect
commands for duration, dynamics and techniques.

**Verify** clicking the upper note of a chord leaves its neighbours intact.
Selection is visible in the other views. Double-clicking in Write cannot
insert two accidental notes.

### SE-05 Preview and change pitch by vertical drag

After SE-04, start dragging only beyond the platform threshold. Preview
the written pitch and accidental on the staff, showing an audition when
enabled. On fretted tracks resolve a valid string and fret. Reject an
unplayable result with a reason. Keep percussion on its own lane rules.

**Verify** a transposing staff, a tied note, a chord with an occupied
string and a retuned track. The preview and committed sound agree.
Preserve articulation, velocity and played offsets or reject the whole edit.

### SE-06 Move a note in time by horizontal drag

Lock a clear drag direction after the threshold. Snap to legal written
positions in the chosen voice and show the destination, duration and any
collision before release. Reuse piano roll move rules where applicable.
Refuse ambiguous replacement, invalid tuplets or partial ties.

**Verify** moving across a beat and a measure boundary preserves written
and played timing relationships. The two axes cannot change together by
accident. A rejected move leaves the source and destination intact.

### SE-07 Select a range from the measure numbers

Drag from one measure number to another, or Shift+click a number to extend
from the anchor. Allow reverse drags and controlled scrolling across
systems and pages. Reflect the range on all shown staves and the timeline.
Keep Shift+click on a note in Write available for chords.

**Verify** the same range as Shift+arrows (ADR-0036) works for copy,
transpose and delete. Select a single measure, the last one and a range
across a page turn. Scrolling stops on release or cancellation.

### SE-08 Duplicate by dragging a copy

Combine SE-06 and SE-07 with Ctrl+drag or the platform equivalent for a
note or selected range. Show a copy cursor, count and destination. Use the
existing copy and insert semantics and warn before replacing occupied music.

**Verify** the source remains unchanged. Copy a chord and a multi-measure
range containing effects, lyrics and multiple voices. A conflict or Escape
leaves no partial copy or stray clipboard change.

### SE-09 Play and adjust a loop from the selection

Offer Loop selection on the toolbar and selection menu. Drag A and B on
the existing loop band, snapping to inclusive whole measures. Show both
endpoints, prevent crossing and use the existing rule for repeated passages.
Keep the active playback loop separate from Save named loop (ADR-0197).

**Verify** select measures 4–7, loop, shorten to 5–6 and save. Test a
one-measure loop, repeats, alternate endings, tempo changes and playback
speed. Resizing an active loop leaves saved loops unchanged until requested.

### SE-10 Drag a barline to change measure width

Bring the existing layout grips (ADR-0152) into view on hover or focus at
the closing barline. Preview the affected system. Drag changes visual
spacing, leaving duration and time signature intact. Double-click restores
automatic width. Retain a named route to the current numeric adjustment.

**Verify** step by keyboard, drag, cancel, reset and undo at several zoom
levels. A reset removes just that spacing override. System breaks, note
spacing, timing and selection survive reflow.

### SE-11 Pan and zoom around the pointer

Support middle-button drag and Ctrl+wheel zoom with the score position
under the pointer as anchor. Respect trackpad gestures, fit modes and
the existing hold on playback following after manual scrolling.

**Verify** a note stays under the pointer across zoom steps except at
clamped boundaries. Test both UX-09 directions. A pan cannot enter a note,
drag a grip or select music.

### SE-12 Edit metadata where it is printed

After PS-01, double-click the title, artist or credit to edit it in place.
Use the Song inspector's validation and commands. Provide a discoverable
way to add an empty field. Define commit and cancel for multiline credits
and restore keyboard focus to the score.

**Verify** accents, long and empty titles, line breaks, undo, redo, switching
documents and PDF output. Repeat the PS-01 rapid-edit case from both entry
points. The inspector and printed heading agree.

### SE-13 Extend a song when writing reaches the end

Add a preference in UX-14 for advancing past a completed final measure
with Right while writing. Show a provisional “Add measure” target at the
end, also available on click. Inherit effective time, key, tempo and track
setup without copying repeats or section labels.

**Verify** with the preference enabled, the first advance adds exactly one
measure across tracks.
Holding the key, navigating in Select, reaching an empty measure, playing
or dismissing the target cannot grow the song. Undo removes the addition.
This works in the standard editor before the later simple view.

### SE-14 Show how much time a voice has left

Replace the voice-coloured wash with a subtle warm neutral pattern. Keep a
numbered voice badge and thin voice-coloured edge. Compare with pale yellow
on light and dark paper, especially against voice 3, selection, loop and
playback colours. Show the remaining fraction in a tip and accessible text.

**Verify** three quarter notes in 4/4 leave 1/4. Simultaneous gaps in
several voices remain distinguishable without colour. Distinguish an
overfull measure, keep the guide optional and exclude it from export.

### SE-15 Complete a gap with rests

Offer an explicit fill action on the SE-14 marker, separate from the note
entry target. Limit it to the indicated voice. Keep the existing range
command. Add opt-in filling on deliberate advance in Write, with a preview
of what will happen in an incomplete final measure.

**Verify** the rests add up exactly in simple, dotted and tuplet passages.
Never fill a different voice or overwrite following music. If combined with
SE-13, fill and append in one undo step. Plain navigation stays read-only.

### SE-16 Insert or duplicate several measures

Expose a count and before or after choice on the existing insert command.
Offer Duplicate last measure at the song end and Repeat selection with a
positive bounded count. Show the resulting measure count before applying.
Use the shared insertion rules for track data and shifted references.

**Verify** reject overflow before allocating. Check all tracks, tempo
changes, tuning changes, named loop positions and undo after multiple
copies. Distinguish physical copies from a written repeat sign.

### SE-17 Turn a selected passage into a section

Offer Name section from the SE-07 selection and the section editor. Use
the first selected measure as the boundary. Show where the section ends
under the current section model and explain existing boundaries in the
range. Ask before replacing a name.

**Verify** section navigation, song overview and timeline show the same
boundary. Cancelling leaves the previous section names and range intact.

### SE-18 Group writing tools on the left

Keep note values, rests, dots, tuplets, voices and chords in the toolbar
above the score. Start the left palette with **Expression**, including
ties, semitone changes, bends, slides, vibrato, hammer-ons, palm mute,
harmonics, dynamics and articulations. **Measure and structure** opens
the controls in SE-19. Both groups fold independently and summarise
their active settings when folded.

**Verify** a player can reach every group by keyboard and find its commands
by name. Preserve custom shortcuts, active state and a usable narrow view.

### SE-19 Expose measure and structure commands

Group measure repeats (simile), repeat signs, alternate endings, sections
and jumps separately from time, key, clef, tuning, tempo, swing and barline
style. Use musical icons with names. Reuse the measure popup and keep the
context menu. A click on a printed signature, clef, tempo or section opens
the same editor and shows the affected measure or range.

**Verify** write a repeated measure and a passage with first and second
endings. Change clef and tuning mid-song. The correct track or global scope,
starting measure, notation and playback are clear from every path.

### SE-20 Give each tuplet a musical icon

Use a bracket and numeral on the button and each menu item. Include a
visible dropdown alongside the triplet toggle. Keep names and exact ratios
in help and accessible text. Cover 2:3, 3:2, 4:3, 5:4, 6:4, 7:4 and 9:8
(ADR-0050) and show the current choice.

**Verify** a duplet and quadruplet in compound time, a triplet in simple
time, toggling off, keyboard shortcuts and an imported custom ratio without
silently rewriting it.

### SE-21 Control rhythm on tablature per track

Show a rhythm switch in Track display only for tablature alone. Rhythm is
on by default, using the first voice with notes. Keep the choice per track
while the song is open (ADR-0418). With notation above tablature, only
notation carries the rhythm. Printing and PDF export follow the view.

**Verify** stems, beams, dots, rests and tuplets in tab alone and combined
view on two tracks. Check collision-free spacing and document the intended
print behaviour. Reordering tracks preserves their display choices.

### SE-22 Open the written tempo map from BPM

Make the transport BPM reading open a popover with a graph and accessible
table covering the whole song. Show measure, beat unit, written BPM and
transition to next point. Mark the current position. Jump from a row to
its measure. Show practice speed and effective playback BPM separately.

**Verify** a song written at 120 BPM and practised at 75% shows 120 in
the editor and 90 as the effective rate. The view and existing tempo cards
read the same changes, including imported values and repeated measures.

### SE-23 Edit tempo points precisely

After SE-22, add, remove and numerically edit points in the table. Preserve
the initial tempo. Respect existing model limits and valid positions. Give
a clear choice when a position is occupied. Keep the graph, printed marks
and measure popup in sync.

**Verify** change the beat unit, edit the first point, remove an interior
point and reject invalid input without losing the previous map. Confirm
save, reopen, undo and CLI tempo readings at each boundary.

### SE-24 Draw and hear gradual tempo changes

Double-click to add a point. Drag horizontally between valid positions
and vertically in BPM. Offer Hold or Gradual to next using ADR-0082.
Label rising and falling transitions accelerando and ritardando. A final
point holds until another point exists. Preview and audition the passage.

**Verify** compare graph, table, CLI timing and playback for 80 to 120 to
90 BPM with equal beat units. Compare a step with a ramp, a repeat and an
edited endpoint. One completed drag makes one change. A preview avoids
rebuilding the full song on every pointer event.

**9C walkthrough.** Write a melody and a chord, add a rest with R, advance
to a new measure, duplicate it and name the passage. Loop the last two
measures, widen one and draw a ritardando. Undo back to the original and
replay the edits. Check the same written music from the keyboard.

## 9D Instruments and templates

The instrument supplies sensible defaults for staff type, string count,
tuning and sound. Keep the actual setup editable. A template opens an
independent song and leaves the source untouched.

### IT-01 Group the instrument catalogue by family

Use the [instrument presets](instruments.md) as the source for guitars,
basses, keyboards, percussion, strings, winds, brass, voices and other
instruments. Keep stable preset IDs, localised names, useful aliases and
the real staff, string and sound defaults. Separate favourites and recent
choices from the catalogue itself.

**Verify** every supported preset is reachable exactly once in its family.
A bass, a seven-string guitar, a piano and a kit resolve to the right setup.
An imported custom instrument keeps its values.

### IT-02 Open Add track from the track list

Replace the existing lower-panel Add track menu with a searchable dialog.
Use the same command from the main menu, search and an empty track list.
Remove creation from the right inspector once those paths work. Show
families, favourites, recent choices and a result list with keyboard focus.

**Verify** open from a folded list, a detached window and a closed panel.
Search by alias in both languages, show a useful empty result, clear and
cancel without creating a track. A double-click adds only once.

### IT-03 Preview and configure a new instrument

Before Add, offer audition, name, sound, initial view, icon, colour and
compatible tuning for the selected preset. Reuse IT-01 defaults. Stop the
previous preview on a new selection or close. Explain missing sounds
without blocking creation of notation.

**Verify** add a guitar in tab and notation, a bass, a piano and a kit.
One undo removes the entire new track and setup. Redo restores order and
settings. Opening or previewing leaves the song and playback position alone.

### IT-04 Personalise a track in either panel

Extend the existing colour picker (ADR-0419) with an icon library, reset to
instrument default and a labelled appearance action in Track and Tracks.
Retain click-to-focus when folded and provide a separate way to open the
picker there. Treat the icon as visual identity independent of sound.

**Verify** both panels, timeline and a detached view agree immediately.
Round-trip the choice in the native file, handle an older file or unknown
icon with a sensible default, and check undo, reorder and high contrast.

### IT-05 Filter tuning presets by instrument

Share the family and string-count filter across Add track, Track and the
measure tuning editor. Show compatible presets first, open pitches and
octaves, an explicit custom choice and a way to inspect other tunings.
Keep the actual tuning selected even when it has no preset name.

**Verify** six-string guitar and six-string bass have different lists.
Test four- and five-string bass, seven-string guitar, re-entrant ukulele,
unrecognised tunings and instruments without strings.

### IT-06 Edit open strings individually

Replace free typing as the primary control with numbered rows for each
string. Offer note, accidental, octave, semitone steps, keyboard navigation
and an audition button. Stage changes until Apply. Keep validated paste
and text entry as an advanced path with an explicit string order.

**Verify** edit the lowest E to D and compare the result with pasted drop D.
Reject a partial or malformed paste without altering any row. Respect
physical string order even when pitches cross. Cancel restores the original.

### IT-07 Handle string count and tuning scope

Allow adding or removing strings for eligible whole-track changes within
the core limits. Explain the effect on existing notes and later tunings.
For a change from a measure, keep the string count and capo fixed and show
the next boundary (ADR-0201). A whole-track string-count change can remove
later tunings. List the affected measures before committing and require an
explicit choice to proceed or cancel. Use a standard collapse arrow for
Tuning and capo, with a folded summary of active tuning and capo.

**Verify** seven to six strings with a note on the removed string, a
change at measure 9 followed by another at 17, and a collapsed nonzero capo.
Refusal or cancellation preserves every note and local tuning. Undo after
an accepted replacement restores both changes.

### IT-08 Explain and preview the two retuning choices

Replace “Keep” with a question about what should stay the same. Offer
“Keep sounding pitches” (move frets) and “Keep fret positions” (change
pitches), each with an example and affected note count. Use the same
retuning command for preview and commit (ADR-0046). Show the first
unplayable note and how to revise the choice.

**Verify** for an open low E changed to drop D, the first choice plays E
at fret 2 and the second plays D open. Test capo changes, ties, harmonics,
a fully occupied chord and undo. A preview never partially retunes a track.

### IT-09 Save personal tunings

Save a named tuning with family, string order and count. Support duplicate,
rename, replace with confirmation and remove. Keep built-ins read-only
and make a user copy editable. Distinguish the saved open strings from
the track's capo.

**Verify** find the tuning after restart and in Add track. Renaming or
deleting a preset leaves existing songs unchanged. Reject duplicate names
or offer a clear replacement choice.

### IT-10 Define what a song template carries

Separate reusable setup from document identity. Specify a versioned
template using the existing song representation where possible. Record
format decisions in an ADR. Make these choices explicit when saving.

| Group | Proposed default | Contents |
| --- | --- | --- |
| Ensemble | Include | Track order, instruments, names, strings, capo, colours and icons |
| Score setup | Include | Key, time, initial tempo, paper, spacing and starting view hints |
| Structure | Include | Empty measures, section boundaries, meter and tempo changes |
| Sound | Selectable | Mix, routing, effects and portable preset values |
| Music | Off | Notes, rests, lyrics, diagrams, symbols and attached performance data |
| Document identity | Exclude | Source path, title and credits, undo history, recovery state and linked recordings |

**Verify** each inclusion combination produces a valid independent song.
Resolve dangling references when omitting measures or music. A setup-only
template carries no stale automation targets, file links or private paths.
Keep view hints in the template separate from saved score content.

### IT-11 Create songs from built-in templates

Add a template chooser to New and the welcome pane with ensemble preview,
track count, key, time, tempo and sections. Keep a direct blank-song path.
Ship a blank score, solo guitar, classical guitar, guitar and voice, bass,
piano, guitar duo, rock band, metal band, jazz trio and string quartet.
Use editable, original structures. For example, give the rock band an
intro, verse, chorus and bridge with visible measure counts.

**Verify** instantiate every preset through the CLI and the chooser. Check
the number and types of staves, tunings, playable range, structure and first
caret. A new song has no source path and saving it cannot replace a preset.

### IT-12 Save and manage personal templates

Offer Save as template on an open song. Show the IT-10 choices, a preview
and name. List personal templates beside built-ins, with duplicate, rename,
replace and remove. Confirm destructive changes. Save atomically and flag
unsupported versions, damaged data and missing optional sounds.

**Verify** a failed write preserves the previous template and the current
document. Start two songs from one template, change one and reopen the
other. Neither the second song nor the template changes.

**9D walkthrough.** Add a bass to a guitar duo, switch the guitar to drop D,
preview both retuning choices and change a track icon in Tracks. Save the
ensemble, colours, effects and sections without music. Restart, create a
new song from it and check the original file is untouched.

## 9E Chord explorer and harmony

Keep three results distinct. A symbol names the harmony, a diagram shows
a fingering, and notes sound. Build on the existing beat symbol and diagram
(ADR-0080), pitch and string rules, and hand movement costs (ADR-0196).
A symbol alone remains silent.

### CH-01 Describe a chord independently of a fingering

Represent root and spelling, quality, intervals, extensions, alterations,
omissions, inversion and optional slash bass. Distinguish required and
optional tones, doubled notes and an explicitly requested bass outside
the chord. Define the supported vocabulary with examples and expose its
intervals and spellings through the CLI.

**Verify** major, minor, diminished, augmented, suspended, power, seventh,
added-tone, extended and altered examples. C/E has E in the bass. Cadd9
does not require a seventh. A written name outside the vocabulary survives
loading and saving verbatim.

### CH-02 Find and build a chord by name

Open the explorer from the chord tool, the selected beat or search.
Support direct names, aliases, accidentals and a builder with root,
quality, extensions, alterations and bass. Show constituent notes and
intervals while editing. Keep the existing free-text symbol editor.

**Verify** entering a name and choosing equivalent controls yield the same
tones. Handle alternate spellings, partial input and unsupported suffixes
explicitly. An unresolved query never overwrites the original symbol.

### CH-03 Resolve the instrument at the target measure

Use IT-05 to IT-08 and the effective tuning at the target measure, string
order, capo and available frets. Build a bounded list of valid positions
per string using core pitch conversion. Display frets relative to the
capo and name both the physical position and sounding pitch where useful.

**Verify** switch from standard to drop D mid-song, move the capo, select a
bass and then a re-entrant tuning. The lowest pitch is computed from what
sounds. For piano offer names, notes and keyboard positions. Hide fretting
controls for unfretted instruments and explain percussion limitations.

### CH-04 Define the filters for playable shapes

Make a simple starting set with deeper controls. Validate combinations
before searching. Show which active filters restrict results, including
when the controls are folded.

| Filter | Behaviour to test |
| --- | --- |
| Fret window | Inclusive minimum and maximum, clipped to the actual neck above the capo |
| Hand span | Limit the highest minus lowest stopped fret, excluding open strings |
| Fingers and barres | Limit independent fingers and allow, require or forbid barres |
| Open chords | Allow, require at least one open string or exclude open strings |
| Muted strings | Allow, forbid, or force selected strings to stay silent |
| String set | Require specific strings and a minimum or maximum number sounding |
| Harmony | Require bass, inversion and essential tones, list allowed omissions |
| Difficulty | Presets expand into visible, editable constraints |
| Results | Limit the number shown and offer another bounded page |

**Verify** reset to instrument defaults. Reject contradictory open-string,
fret, bass or finger requirements with a useful message. Share filter
semantics between the CLI and the window.

### CH-05 Reject impossible fingerings

Assign at most one sounding pitch per string, reserve strings held by ties
and other voices, and prove a consistent assignment of fingers to stopped
notes. A barre can share a finger only across a feasible fret and span.
Account for higher stopped notes and any open string a barre would block.
Reject out-of-range frets and missing required notes before ranking.

**Verify** a known open C, a full F barre, a partial barre, an impossible
stretch, too many independent fingers and an obstructed open string.
Recompute the sounding pitches of every returned shape. State the assumed
hand limits so players can adjust them to their own reach.

### CH-06 Bound the search and remove duplicates

Build on CH-03 to CH-05. Prune a branch when remaining strings cannot
supply the missing tones, required bass or permitted span. Bound work,
retained candidates, result pages and cache memory, even with no matches.
Deduplicate by ordered string and fret positions including muted strings.
Choose a consistent fingering for identical shapes.

**Verify** compare against exhaustive enumeration on tiny necks. Stress the
largest supported string count, broad ranges, impossible requests and
repeated paging. Record candidate and memory limits and measurements.
Distinguish “no valid shape” from “search limit reached”. A further page
must terminate without repeating results.

### CH-07 Rank shapes for the player and the passage

Rank only valid shapes. Compare hand span, fingers, barres, skipped
strings, open strings and neck position. Offer a preference for easy shapes
or minimal movement from the preceding and following chords. Reuse the
hand movement rules from ADR-0196 where appropriate. Use deterministic
tie-breaks and show why the first position is suggested.

**Verify** compare two valid positions in isolation and between neighbouring
chords. A preference can change the order without relaxing a hard filter.
An absent neighbour at the beginning or end is safe.

### CH-08 Browse and audition several positions

Show the first ranked shapes together. Include string numbers, muted and
open strings, fingers, barre, base fret, sounding notes and difficulty.
Synchronise the selected diagram with staff, tablature, fretboard or
keyboard previews. Audition using the track's sound and stop on selection
change or close.

**Verify** keyboard navigation, another page, no matches and interrupted
searches. Cancel obsolete results when the track, tuning, filters, caret
or document changes. Measure response and memory during rapid changes.
Closed explorers keep no active search or audio preview.

### CH-09 Identify chords in selected notes

Read the notes sounding at the chosen beat or selected instant, including
ties. Combine voices only when requested. Preserve the actual bass and
spellings while matching pitch classes. For a passage, separate moments
where the note set changes and show which notes contributed to each name.

**Verify** detect inversions, doubled tones and incomplete chords. Offer
plausible alternatives with missing or extra tones explained. C–E–G–A
can suggest C6 or Am7/C. Never silently commit an ambiguous name or merge
successive melody notes into a single chord.

### CH-10 Search backwards from a shape

Let the player enter stopped, open or muted strings on the fretboard or
pick keys on a keyboard. Feed CH-09 with pitches from that input. Allow
a proposed name to reopen CH-02 and show other fingerings without losing
the original shape. Keep exploration separate from writing a note.

**Verify** enter x32010 on a standard guitar, from string 6 to 1. Find
C major, then D major with a capo at 2 using the same relative frets.
Test a bass, a custom tuning, silence and an input with no exact name.

### CH-11 Insert a symbol or diagram

Offer Symbol and Symbol with diagram as explicit choices. Show the target
beat and any existing label. Preserve user spelling and the chosen shape,
including muted strings and base fret. Make replacing a handwritten symbol
deliberate. Follow the existing staff and file-format rules in ADR-0080.

**Verify** attach a diagram to an empty beat and to a sounding chord. Notes
and audio events stay unchanged. Check undo, native round trip, MusicXML
where supported, PDF placement and a custom imported name.

### CH-12 Write a chord as sounding notes

Offer Notes and Notes with symbol or diagram. Honour the chosen beat,
voice, duration, Insert / Replace mode and the selected fingering.
Revalidate the target and current tuning before commit. Explain collisions
with other voices, held notes or insufficient time. Preserve unrelated
lyrics, effects and symbols.

**Verify** insert, replace and undo on guitar, bass and a pitched staff.
Notation, tablature, piano roll, playback and CLI agree on pitches and
duration. If any string or target is invalid, write nothing.

### CH-13 Apply a strum or arpeggio

Add an optional performance choice to CH-12. Preview direction, order and
timing using existing strum and rolled-chord semantics. If the player
chooses separate written notes, show their values and total span before
inserting the pattern. Refuse an unsupported duration or collision.

**Verify** upward and downward order, a held chord and an arpeggiated
pattern. Check generated event times, written duration, repeat playback,
undo and save. A symbol-only operation remains silent.

### CH-14 Keep favourite chords and personal libraries

Save named chord definitions and optional shapes with tags, tuning,
string count and capo context. Offer favourites, filtering and editable
personal copies. On recall, distinguish using the same physical shape
from finding the same sounding harmony under the current tuning.

**Verify** save a favourite, restart, open another instrument and recall
it after a tuning change. Revalidate or suggest alternatives before writing.
Deleting a library item leaves previously inserted music intact.

### CH-15 Verify the complete writing workflow

Run all five walkthroughs on the same build. Repeat PS-02 with
the explorer closed and open, including repeated searches, long selections
and template creation. Review task coverage with the release checks in
Milestone 7, including the final language review from UX-18. Record measured
changes, unverified manual cases and fixes against the relevant ID. Repeat
the walkthroughs on the release candidate during the final checks.

**9E walkthrough.** Start a guitar and bass song from a personal template.
Write C, F and G7, find an open alternative that fits the surrounding
chords, identify it in reverse and save it as a favourite. Change tuning
halfway through, check the positions on both sides, insert a diagram and
then sounding notes, loop the result through a gradual tempo change and
reopen the saved song. Compare the CLI report, rendered events and undo
history before closing, then verify the saved content after reopening.
