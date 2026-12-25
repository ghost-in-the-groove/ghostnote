# Architecture

## Modules

```mermaid
flowchart TD
    app["app (Qt Quick / QML)"] --> core
    app --> audio_juce
    app --> audio_sndfile
    app --> audio_nam
    app -.-> io
    app -.-> notation
    cli["cli (ghostnote-cli, headless)"] --> core
    cli --> audio_juce
    cli --> audio_fluid
    cli --> audio_sndfile
    cli --> audio_nam
    cli -.-> io
    cli -.-> notation
    cli --> update
    app --> update
    audio_juce["audio/backend_juce (JUCE)"] --> audio
    audio_fluid["audio/backend_fluid (FluidSynth)"] --> audio
    audio_sndfile["audio/backend_sndfile (libsndfile, pugixml, yyjson)"] --> audio
    audio_nam["audio/backend_nam (NeuralAmpModelerCore, r8brain)"] --> audio
    audio["audio (sequencer, synth, WAV)"] --> core
    io["io (importers/exporters)"] -.-> core
    notation["notation (layout engine)"] -.-> core
    update["update (newer Ghostnote on GitHub)"] --> core
    core["core (musical model)"]
    files["files (names as UTF-8, publication)"]
```

Every module but core may use `files` as well; the arrows are left out.

Dashed modules do not exist yet. Boundaries are enforced twice: CMake target
links (a module can only use what it links) and `scripts/verify_architecture.py`
(include rules, run by `scripts/ghostnote.py check`). Both come from the one table in
`scripts/module_table.py` (ADR-0395), which the guard checks against CMake and which
also decides the tests `check --changed` runs.

| Module | Target | Responsibility | Milestone |
|---|---|---|---|
| `src/core` | `ghostnote_core` | Musical model, commands with undo/redo; whether a song is well formed, the invariants every reader holds what it reads to (ADR-0399) | 1 |
| `src/files` | `ghostnote_files` | A file's name as UTF-8 text and back, whatever the system's code page; a temporary name beside a file and the rename that publishes it over its target, retried while Windows refuses it (ADR-0391); the recording an imported score links to, found on this system (ADR-0385) | 0+ |
| `src/io` | `ghostnote_io` | Native `.ghost` format (ADR-0006), MusicXML import and export (ADR-0007, ADR-0008), MIDI import and export (ADR-0009), with the reverb send as controller 91 (ADR-0347), Guitar Pro 3-8 import (ADR-0010), its channel reverb read as the track's send (ADR-0347), imported instrument references and studio effects (ADR-0472), text tablature import (ADR-0209) | 1, 2 |
| `src/notation` | `ghostnote_notation` | SMuFL font metrics (ADR-0011); layout of standard notation and tablature into a display list, staves aligned in systems, line breaking and pages, or strips of one endless page for a continuous view, SVG output (ADR-0012, ADR-0013, ADR-0014, ADR-0057), PDF output with the glyphs drawn from the font's outlines (ADR-0074), rendering styles shared with the desktop painter (ADR-0455); where the keyboard entry caret shows and the caret a click picks (ADR-0032) | 3 |
| `src/audio` | `ghostnote_audio` | Sequencer: songs as played, in seconds (ADR-0017); the built-in synthesizer, offline rendering (ADR-0018) and real-time playback (ADR-0019); WAV and FLAC reading (ADR-0067), WAV writing; the tuner's pitch detection (ADR-0028); what a foot pedal's MIDI messages ask for (ADR-0199); sound banks (ADR-0043), SFZ instruments through its own sampler (ADR-0066), with a drive for overdriven guitars (ADR-0203); mixing effects on each track, on the reverb and delay buses and on the master, run alike by playback and the offline render (ADR-0340), among them an equaliser of matched filters (ADR-0341) and a compressor (ADR-0343), every parameter changing during the song (ADR-0342), and a saturation on an oversampled core that the drive shares (ADR-0344), and a reverb, a feedback delay network in SIMD lanes and Dattorro's plate, its pre-delay following the tempo (ADR-0345), and a delay whose time in note values follows the tempo map, crossfaded when it changes (ADR-0346), and a transient shaper that raises or lowers the attack and the sustain from two followers of the level, at no latency (ADR-0349), and a limiter on the master that looks ahead and holds the true peak under its ceiling, its latency made up for in renders (ADR-0348), and multiband dynamics, three bands from the utility's crossover that add up flat, each compressed by the compressor's parts under one depth (ADR-0389); every export measures its loudness and true peak (ADR-0348); meters of the master, the buses and the tracks (loudness, peaks, correlation, a spectrum) worked out off the audio thread from rings it fills only while read (ADR-0386) | 0, 4, 6 |
| `src/audio/backend_juce` | `ghostnote_audio_juce` | System audio devices via JUCE: output, the input the tuner listens to (ADR-0029), and the MIDI inputs foot pedals send through (ADR-0199) | 0, 4, 6 |
| `src/audio/backend_fluid` | `ghostnote_audio_fluid` | SoundFonts (SF2, SF3) as sound banks, through FluidSynth (ADR-0043), in stereo (ADR-0207) | 4 |
| `src/audio/backend_nam` | `ghostnote_audio_nam` | Captures of real amps and pedals (Neural Amp Modeler files) played in a rig's capture blocks through NeuralAmpModelerCore, read from the bytes the rig carries, resampled around by r8brain-free-src for songs not at 48 kHz (ADR-0212, ADR-0410) | 9 |
| `src/audio/backend_sndfile` | `ghostnote_audio_sndfile` | Audio files through libsndfile (ADR-0251): exports encoded as FLAC, MP3 (LAME) and Ogg Vorbis, and recordings decoded | 4, 6 |
| `src/update` | `ghostnote_update` | Whether a newer Ghostnote is out: what to ask GitHub's API and what its answers say, the releases or, while none is published, the commits on `main` since the build; the commit the build was made from, read at every build (ADR-0192) | 7 |
| `src/steps` | `ghostnote_steps` | Shared editing language, compact notation, command map and reply pages. Each step declares its verb, forms and implementation once (ADR-0218, ADR-0452) | 0+ |
| `src/chat` | `ghostnote_chat` | Tool definitions, context and calls against a song host, independent of the window and transport (ADR-0452) | 1.0 |
| `src/cli` | `ghostnote-cli`, `ghostnote_cli_json` | Headless access to every feature and JSON output | 0+ |
| `src/app` | `ghostnote`, `ghostnote_app_qml` (its QML module, which the app tests link, ADR-0390) | Qt Quick UI; paints the notation display list into page textures for the Qt scene graph, opens and lays out scores on worker threads (ADR-0015), saves, exports PDF and keeps recovery copies of unsaved songs on workers too (ADR-0106, ADR-0107); shares note selection and move commands between the score and piano roll, previews score gestures and pending popup choices before submitting document edits, enters notes and edits measures at a caret, toggles note effects and sets their kinds, bends and beat effects, selects, copies, pastes and transposes measures, also from one song open to another, a tab each (ADR-0160) (ADR-0031, ADR-0032, ADR-0033, ADR-0036, ADR-0038, ADR-0055, ADR-0056, ADR-0058, ADR-0060) | 0+ |

## Rig views

The strip, board and free workspace use the same `RigEditor`. Its free view
identifies blocks by their song identifiers and draws the cables of the
current rig. Moving an enclosure changes the view. Dropping it onto a wire
uses the board's routing command. A circuit selects a built-in amp preset.
A capture plays the NAM asset in its block, independent of the faceplate.
The track keeps its selected instrument during both rig and direct auditions.

## Key decisions

- **One model, many views.** Tablature, staff, piano roll and timeline read the
  same `ghostnote_core` objects (`Song > Track > Staff > Measure > Voice > Beat >
  Note`, ADR-0004). A live song is a `Document`: every edit is a reversible
  command, so undo/redo is uniform (ADR-0005). A document can hand over
  its steps for replay in one group and join consecutive edits by revision
  (ADR-0452).
- **Notation is a pure function.** `ghostnote_notation` turns the model into a
  display list (glyphs, lines, positions) without Qt. The app paints that list
  into page textures for the Qt scene graph (ADR-0015); tests snapshot it as
  SVG/JSON and check the app's pixels without a screen. Systems are laid out
  independently of each other (in parallel), so re-layout can be incremental
  per system.
- **Qt draws, JUCE plays** (ADR-0002). JUCE is used as a headless library inside
  `ghostnote_audio_juce`; nothing else sees JUCE types.
- **Headless first** (ADR-0003). Every feature is reachable from `ghostnote-cli` and
  verifiable by tests without a screen or speakers.

The command bar samples note velocities from the played sequence on a
sequence or width change. Playback moves a clip over the cached profile.
The tempo graph places points in written time and maps ruler clicks back
to the first played occurrence. Drag previews stay in the view until release.

The Tracks timeline and piano roll share the document's played sequence.
Each view keeps its own time window. The piano roll reuses its pitch rows
for both the keyboard and the labels inside notes. For a fretted track the
position of the hand, the technique, the sections and the chords of its ruler are
worked out from the song and the sequence by `rollGuide()`, once for each, and
kept nowhere (ADR-0487); the folded score is the same notes lane drawn as a line
of tablature. Visual grips leave the
hit regions and the mapping from played time to score positions unchanged.
The Track inspector and mixer rows share one strip. Previews and commits
target the same document channel. The strip and stereo master subscribe
to the same meter hub as the effects panel. A display can clear its peak
without changing the signal or another display's history. Each track keeps
both channel peaks so switching display styles preserves the held peaks.
Mixer appearance belongs to the user settings and never changes the song.
The optional short label belongs to the track (ADR-0460). Changing it leaves
the notation and playback sequence intact. Both panels read the same track
data and commit edits through the document.

Track lists and console strips resolve the same instrument icon (ADR-0474).
The native song stores just the optional key. Each QML engine caches a
silhouette the first time a view requests it. Icon edits leave layout and
playback untouched.

The Effects console shares the document, chain editor and meter hub. Its
horizontal list recycles channel strips. Pooled strips release their meters.
The inspector and full editor share a selection and only the active view
creates its graphs. Explicit track selection calls the score's focusTrack,
preserving the measure. Mixing, linking and selecting a return leave the
score alone. The console keeps the open racks by track and their expanded
insert by effect ID. Only a visible, expanded rack creates its own pinned
parameter editor. Closing the console discards this temporary state.
The automation lane maps the playback cursor to written beats through
`TimeAxis`. A write gesture updates one parameter in one document command.
A return fader edits the gain of a Utility of its own, marked by its
identifier (`core::isReturnFader()`), and adds that effect on demand, so the
song, undo history and offline renderer use the same path. The fader reads
the gain of every Utility the return is heard through.

### Sound libraries

The CLI and desktop use the same bounded directory scan in `audio`.
Opening the library panel starts a worker. Folder preferences stay on
the machine. Discovery does not load samples or change a song (ADR-0467).
The sequencer passes the tablature string through both playback and
offline rendering to SFZ instruments that request it (ADR-0468).

Reading direction is a window preference. The score view positions the
same page display lists along either axis and loads the sheets near the
viewport. Paper orientation belongs to the document layout settings and
uses the existing undoable layout command.

### Chord exploration

The score view loads the explorer on demand. A modal session keeps the
instrument at the caret and the original fingering while browsing alternatives.
Reverse lookup uses core identification directly. A short typing delay feeds
the existing cancellable position search. The library stores favourites
separately from the song. Inserting a symbol or diagram uses the same undo
history as the quick chord field.

## Threads

| Thread | Owner | Rules |
|---|---|---|
| Main / GUI | Qt event loop (also JUCE's message thread) | Owns the model; all edits happen here |
| Audio callback | JUCE device | No allocation, locks, I/O or logging; reads immutable snapshots / lock-free queues |
| Workers | `core::WorkerPool::shared()`, one thread fewer than the cores (ADR-0053) | Jobs of `forEachIndex`: layout, import, export, sequencing, offline render; the calling thread takes jobs too. Never used by the audio callback |

The app's job lanes settle successful and failed worker jobs on the GUI
event loop. A lane delivers an outcome only if its request is still current
after the idle notification. Output-device jobs reserve the device before
notifying observers that it is opening (ADR-0292). Every other worker job
of the app settles its caller too: `whenDone()` takes a failure handler
beside the result's, and exactly one of them runs (ADR-0295).

Playback starts and test-tone requests carry generations. An older
callback can finish only the generation it rendered. At a trainer pass,
the control thread settles ownership of the faders before freeing the
retired song (ADR-0294).

Open question (milestone 4): on Linux, Qt's event loop does not service JUCE's
message queue. Device-change notifications may need a dedicated JUCE message
thread there. Tracked in ADR-0002.
## Percussion (ADR-0458)

Core owns the percussion catalogue, stroke identity, per-track kit and reversible commands. The Guitar Pro reader resolves source slots, the native format preserves them, and notation and playback consume the resolved strokes. The instrument panel reads the active kit and indexes shared measures only while open.
