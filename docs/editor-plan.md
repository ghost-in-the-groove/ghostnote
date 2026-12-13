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
| First metronome opening | Controls accept input | < 200 ms |
| Detach a panel | Independent window accepts input | < 300 ms |
| Enter a note | Changed note visible at the caret | < 50 ms |
| Scroll or zoom | Frame times during a recorded gesture | 60 fps on a 60 Hz display |

These are goals to validate, not measured results. Record cold and warm runs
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

### PS-04 Make the metronome responsive on first use

Time the first settings opening separately from enabling the click. Compare
first and subsequent openings while stopped, playing and waiting for audio.
Remove the measured delay and show any pending device state immediately.

**Verify** opening settings leaves playback and count-in unchanged. A change
made during initialisation survives readiness or reports a recoverable error.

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
metronome, detach Tracks, open a side panel, use the last Edit submenu and
dock Tracks again. Compare the trace with the starting build and reopen
the song to check its content.

## 9B Interface and usability

Keep transport and frequent entry tools above the score, writing tools to
the left, inspectors to the right, and tracks, instruments, effects and
piano roll below. These are defaults. Preserve movable and detached panels
(ADR-0421) and the existing interface size setting.

## 9C Intuitive score editing

Use the staff for written notes, the measure numbers for ranges and the
barlines for spacing. A player should know what will change before releasing
the pointer. Keep playback navigation available while editing.

## 9D Instruments and templates

The instrument supplies sensible defaults for staff type, string count,
tuning and sound. Keep the actual setup editable. A template opens an
independent song and leaves the source untouched.

## 9E Chord explorer and harmony

Keep three results distinct. A symbol names the harmony, a diagram shows
a fingering, and notes sound. Build on the existing beat symbol and diagram
(ADR-0080), pitch and string rules, and hand movement costs (ADR-0196).
A symbol alone remains silent.
