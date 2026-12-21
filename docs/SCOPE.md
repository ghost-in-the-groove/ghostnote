# Scope of Ghostnote 1.0

Agreed with the project owner on 2026-11-22. Changes to this file are product
decisions: discuss them first, then record why in the commit message.

## Goal

A free, modern, open-source alternative for writing, reading and practising
guitar tablature and scores, on Windows, macOS and Linux.

## In 1.0

**Notation**
- Tablature and standard staff in sync, for guitar, bass and other fretted
  instruments, any tuning and capo.
- General notation for single-staff instruments and piano (grand staff), up to
  4 voices per staff.
- Measures, key and time signatures, tuplets, ties, dynamics, repeats, voltas,
  Coda/Segno.
- Page view and continuous view; SMuFL symbols (Bravura font).
- Lyrics under the staff (planned after 1.0, written early for songbooks:
  ADR-0084).

**Writing and arranging** (2026-12-13, [editor plan](editor-plan.md))
- Responsive start-up, panels and editing, separate Song and Track controls,
  compact mixing and searchable preferences.
- Direct editing on the score, measure selection and loops, a tempo map editor
  and a choice of rhythm under tablature.
- Instruments by family, per-string tuning, built-in and personal song templates.
- A chord explorer that names selected notes, finds playable shapes for the
  current tuning and capo, and inserts symbols, diagrams or sounding notes.

**Files**
- Import Guitar Pro `.gp3`, `.gp4`, `.gp5`, `.gpx`, `.gp` (7-8).
- Import and export MusicXML and MIDI; MIDI guitars' one channel per string,
  read and written, and MIDI also exported as it sounds, techniques included
  (2026-12-01).
- Import text tablature (ASCII), from a file or pasted (2026-12-01).
- Export as audio: WAV, FLAC, MP3 and Ogg Vorbis, the whole mix or each track
  on its own (2026-12-01); in one click, or a range, with or without the
  master's limiter, normalised to a peak or a loudness (2026-12-02).
- Export the score as PDF (planned for 1.1, written early: ADR-0074).
- Versioned native project format.
- Several songs open at once, in tabs, with measures copied from one to
  another (ADR-0160).

**Sound**
- FluidSynth with MuseScore General SF3 for every instrument.
- Guitar articulations on SFZ instruments, through Ghostnote's own sampler
  (ADR-0066): bends and vibrato (each note bent on its own), slides, legato
  (hammer-on/pull-off), palm mute, dead notes, harmonics. Requires a free SFZ
  guitar library with a compatible licence (milestone 4 task); fallback:
  articulations simulated on SF2.
- Sampled libraries beyond guitars: SFZ in full (stereo, filters, layers
  that fade, LFOs, drum kits) and Decent Sampler presets through the same
  sampler, each technique played the library's way first, and an instrument
  chosen for one track (ADR-0473; 2026-12-21). Controllers that move during
  a note and a library's own controls come after 1.0.
- Basic mixer: volume, pan, mute, solo per track.
- Mixing effects of Ghostnote's own: EQ, compressor, saturation, reverb and delay
  on send buses, a master limiter, a transient shaper, utility and meters
  (moved into 1.0 on 2026-12-01: `docs/effects-study.md`).
- A guitar rig: pedals, an amp of Ghostnote's own and captures of real amps
  (Neural Amp Modeler), cabinets from impulse responses, rigs saved and
  changed during the song; picked by name, or opened as a board of pedals and
  cables, as MOD Desktop's (moved into 1.0 on 2026-12-01:
  `docs/depth-study.md`).

**Piano roll**
- A panel under the score on the song's time axis: a track's notes as a piano
  roll that edits the same notes as the score, over lanes for its volume, pan
  and dynamics (moved into 1.0 on 2026-12-01: `docs/piano-roll-study.md`).
- A note's own velocity, and a played start and length apart from the written
  ones, kept by the native format, MusicXML and MIDI.

**Practice tools**
- Metronome with count-in, A-B loop, speed 25-200 %, tuner (microphone input).
- A fretboard and a keyboard showing the notes as they play, and adding them
  (2026-12-01).
- Playing along with the song's recording: an audio file matched to the
  measures, slowed down and looped without changing its pitch; only played,
  never recorded (2026-12-01).

**Chat**
- A chat panel where the player asks in words and an agent they choose does
  it in Ghostnote: Claude Code, Codex, Gemini CLI, OpenCode, a model on their own
  machine or a key of their own. It knows where the caret is, and reads,
  edits, plays and shows the score through Ghostnote's own tools (MCP, the steps
  of `ghostnote-cli edit`), each turn one undo step; nothing sent until the player
  writes, as few tokens as the tools allow, and nothing running while it is
  closed (2026-12-01: `docs/chat-study.md`).

**Platforms**
- Windows 10 (`1809` or later, `x86_64`; `1903` or later for UTF-8 CLI paths)
  and Windows 11 (`x86_64`), macOS 15 or later (`x86_64` now, Apple Silicon
  `arm64` natively once its runners pass in CI; Rosetta 2 meanwhile), and Linux
  (`x86_64`, glibc 2.39 or newer: Ubuntu 24.04 LTS or equivalent), with CI and
  installers for all three (ADR-0285, ADR-0296).
- Each package installed, started, upgraded and removed on the systems named as
  a person does before release (2026-12-02: `docs/lab-study.md`).

**Throughout**
- Simple first, deep on demand: every feature usable from its face, with full
  control one named door away, both views of the same data
  (`docs/interface.md`, principle 6; 2026-12-01).
- Before release: the whole app measured under load, Guitar Pro files opened
  with nothing lost, and the app checked with a screen reader (2026-12-01).

## Not in 1.0

- Audio recording, clips, DAW timeline (a recording to play along with is in
  1.0, only played).
- VST3 and LV2 plugins, planned for after 1.0 (`docs/effects-study.md`).
- Lessons in the app, in levels from the fundamentals to the advanced, and a
  simple view beside the advanced one over the same song, planned for after
  1.0 (2026-12-10: `docs/tutorial-study.md`, `docs/simple-view-study.md`).
- A practice view: a track's notes coming along a highway made for its
  instrument, and the playing heard through MIDI or a microphone and judged,
  planned for after 1.0 (2026-12-12: ADR-0438). The fretboard, the keyboard
  and the practice tools above stay in 1.0.
- Advanced orchestral notation: parts/cues, cue notes, cross-staff beaming.
- A model of Ghostnote's own, an account or a server: the chat uses the agent or
  the model the player already has (`docs/chat-study.md`).
- A lab of physical or virtual machines, or a simulator such as gem5, as a
  condition of a release: the lab grows after 1.0 as needs show
  (2026-12-02: `docs/lab-study.md`).

## Constraints

- Licence AGPL-3.0-or-later; every dependency and asset must be compatible.
- macOS signing/notarisation needs an Apple Developer account (paid); without it
  users must approve the app manually.
