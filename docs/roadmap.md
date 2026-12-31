# Roadmap

Milestones from `docs/SCOPE.md`. Each task should fit in one working session and
one pull request, with a test that proves it. Tick the box in the same PR.

## Order of work

The milestones below group the tasks by subject. Take the open ones in this
order instead, set on 2026-12-01 when the piano roll, the effects, the rig and
the chat joined 1.0, the lab's tasks placed in it on 2026-12-02 and the
security study's on 2026-12-03: first what a file made to harm can reach,
what measures the app and what the new panels build on, then each task after
the ones it needs, and the translations and the last checks at the end.
Within a step, take the tasks in the order they have below. The
[editor plan](editor-plan.md) adds Milestones 9A through 9E on 2026-12-13.
All five are required for 1.0. Their letters preserve the numbers of the
post-release milestones. Milestone 9F, sampled libraries, joined on
2026-12-21 (ADR-0473).

1. **Foundations**, before four large panels are added, so that each is
   measured and built against the app as it is:
   - a file that reaches another host and a sound bank that holds the app
     (Security: SEC-1 and SEC-2, then SEC-9, SEC-7 and SEC-8), small changes
     and within reach of any file or bank today; then the build pinned and
     the packages attested (Security), so that the first release, whenever
     it comes, has them;
   - the measurements still missing (Milestone 7: what the resource study of
     2026-12-01 could not measure, what the measurement cannot see yet, the
     start-up split), which give every later task its baseline;
   - the measuring tool trusted (The lab, its first task): a run that fails
     or hangs said, the macOS package found, each counter named for what it
     measures, since every later task is measured with it; then the oldest
     systems Ghostnote is offered for named (The lab), and the costs
     of `ghostnote-cli` counted in instructions on each pull request (The
     lab), so that the new panels are held to them from their first pull
     request;
   - each step of `ghostnote-cli edit` declared in one place (under the chat's
     tool list), which the piano roll's gestures and the effects' steps need
     as well;
   - `ghostnote-cli` ready for agents (under the chat's tool list): failures
     that name the right form, every name listable, measures read by range in
     few bytes, and every command of the app reached by a step, so that each
     new panel's commands come with their steps and the chat's tools only
     wrap the command line;
   - accessibility held by `app.smoke` (Milestone 7, the first part of
     "Accessible"), so that the new panels are built to it;
   - the resource study's findings of medium impact (Milestone 7), cheapest
     first: UI-1 and IO-1, whose export queue the audio export uses too;
     UI-2; AUDIO-1, before every track has a chain; LAYOUT-2; then LAYOUT-1,
     LAYOUT-4 and LAYOUT-3, IO-4, AUDIO-4, START-1, PAINT-1 and PAINT-2, each
     done or closed as its measurement shows.
2. **Files**: the import budget, the quadratic loops and the arithmetic, then
   every reader fuzzed (Security), before more is read; FluidSynth's overlay
   brought up to vcpkg's port (Security); export as audio (Milestone 4), its
   encoders chosen together with the decoders the play-along needs, as one
   licence decision, each decoder bounded and fuzzed from its first pull
   request (Security); text tablature and MIDI guitars with one channel per
   string (Milestone 2).
3. **The piano roll**, in its section's order, the lower panel first; then
   export as MIDI as it sounds (Milestone 2), which plays each note's own
   velocity and its played start and length once the model holds them; the
   strip of panels at the right edge and "Simple first, deep on demand" (the
   interface), each panel built to it; the fretboard and the keyboard
   (Milestone 6), drawn from the same played notes.
4. **The audio thread checked** (The lab) before the first effect: the player
   under RealtimeSanitizer and each block timed against its budget, and the
   tests without a window under ThreadSanitizer in the same job; then
   **mixing effects** (Milestone 8), their chain in the lower panel beside the
   piano roll and their parameters in its lanes; then **the guitar rig**
   (Milestone 9), built on that chain and the saturation core.
5. **Playing along with the song's recording** (Milestone 6), its sync points
   in a lane of the lower panel, its decoders chosen in step 2.
6. **Writing and arranging** (Milestones 9A–9E). Start the metadata investigation
   and timing baselines in 9A immediately. Then finish the window and settings
   (9B), direct editing and tempo (9C), instruments and templates (9D), and
   the chord explorer (9E). Follow the prerequisites in the editor plan.
7. **The chat**, once the tools it drives cover the rest, a song's text taken
   as data (Security); its MCP library may be tried earlier.
8. **Before 1.0**: more languages and keys from other programs (Milestone 5),
   once the new panels' strings and commands are in; the resource study's
   findings of low impact, and the smaller tasks found beside it (Milestone 5:
   saving at its edges, the first page before the sequence); Guitar Pro and
   MusicXML files opened with nothing lost; sampled libraries played whole
   (Milestone 9F, its tasks before 1.0), which need none of the steps above
   and can be taken beside them, one at a time; the screen-reader checks; the
   packages installed, upgraded and removed as a person does, on the systems
   named (The lab); the update dialog's links built, not taken, and the
   packages signed or why not said (Security); the whole app measured again
   (Milestone 7). Tasks marked "After 1.0" do not hold 1.0 back.

## Milestone 0 - Foundation

- [x] Repository layout, contributor guide, ADRs, glossary
- [x] CMake presets, vcpkg manifest, pinned JUCE, Qt 6.12 install script
- [x] Task runner `scripts/ghostnote.py` (doctor, check, build, test, format, guard, cli, app)
- [x] Architecture guard and clang-format check
- [x] `ghostnote-cli`: `version`, `render-tone`, `devices`, `tone`
- [x] Every test but the app's under AddressSanitizer and UndefinedBehaviorSanitizer:
      the `sanitize` preset and CI job (ADR-0105)
- [x] Qt Quick window with a test-tone button through JUCE; `--smoke-test`
- [x] CI workflow for Windows, macOS and Linux
- [x] First green build on Windows (MSVC 19.44, Qt 6.12.1, JUCE 9.0.6)
- [x] First green CI run on GitHub (Windows, macOS, Linux)

## Milestone 1 - Musical model (`ghostnote_core`)

Done when a song can be built, edited, undone and saved/loaded from the CLI.

- [x] Rational durations (`Fraction`) and time positions; tuplet arithmetic
- [x] Pitch and spelling (step, alter, octave), MIDI number conversion
- [x] Tuning and fret/string <-> pitch mapping, capo
- [x] Song > Track > Staff > Measure > Voice > Beat > Note hierarchy
- [x] Time and key signatures, tempo map
  - [x] A tempo change from any measure, with the CLI `tempo-from` step and the
        app's measure popup (ADR-0042)
  - [x] Gradual tempo changes, accelerando and ritardando (ADR-0082)
    - [x] In the model and playback, read from Guitar Pro 6-8, kept by the
          native format
    - [x] Drawn after the tempo mark
    - [x] Typed in the CLI and the measure popup
    - [x] Written in MusicXML (words and dashes, both ways) and MIDI (steps)
- [x] Signs and jumps (segno, coda, D.C., D.S., Fine, To Coda) in the play order,
      `.ghost` and the CLI (ADR-0049)
  - [x] Read from Guitar Pro 5 and GPIF, read and written in MusicXML
  - [x] Drawn in the score
  - [x] Set from the measure popup in the app
- [x] Sections of a song (intro, verse, chorus) named where they start
  - [x] In the model, `.ghost` and the CLI `section` step; read from Guitar
        Pro 3-8, read and written in MusicXML and MIDI (ADR-0062)
  - [x] Drawn in the score, boxed above the first staff (ADR-0063)
  - [x] Named from the measure popup in the app
- [x] Note articulations and effects (bend curve, slide, hammer/pull, palm mute,
      dead note, harmonics, vibrato, ties) as data
- [x] Measure validation (voice fills its measure), rests auto-fill
- [x] Command pattern with undo/redo
  - [x] Undoing a meter edit and its relocated automation keeps the song and
        history in step under allocation failure (ADR-0191)
- [x] Native format v1 (zip container + JSON), round-trip tests
- [x] `ghostnote-cli new`, `ghostnote-cli dump --json` (model snapshot used by later tests)

## Milestone 2 - Importers (`ghostnote_io`)

- [x] Self-made test corpus with `SOURCES.md`
- [x] Guitar Pro 7-8 (`.gp`) import with `ghostnote-cli import`
- [x] Guitar Pro 6 (`.gpx`) import
  - [x] Arpeggios of Guitar Pro 6-8 as rolled chords: a strum spread from the
        lowest note upwards, from the highest downwards (ADR-0025, ADR-0076)
  - [x] Drum notes that name an element of the program's kit and a variation,
        as the General MIDI key of that piece (ADR-0177)
- [x] Guitar Pro 3/4/5 (binary) import
  - [x] Keyboards reaching into both clefs on a grand staff, split at middle C
        (ADR-0075)
  - [ ] After 1.0: a mix table's tempo change over several beats read as a
        gradual tempo change, as its volume and pan are (ADR-0194, ADR-0277)
  - [ ] After 1.0: grace notes bent into their note, read instead of dropped
        ("bends from grace notes dropped", ADR-0277)
- [x] MusicXML import (partwise, `.mxl`) with `ghostnote-cli import`
  - [x] Chord symbols and words between beats split the held note into tied
        notes instead of being dropped (ADR-0096)
- [x] MusicXML export (text and `.mxl`) with `ghostnote-cli export`, tested by round trip
- [x] MIDI import/export with `ghostnote-cli import`/`export`, tested by round trip
  - [x] Played velocities as a dynamic per measure, accents and ghost notes (ADR-0045)
- [x] MIDI guitars, one channel per string, as they send it and Guitar Pro's
      MIDI capture takes it (`docs/piano-roll-study.md`)
  - [x] Import: a guitar spread over one channel a string read as one track,
        each note on its channel's string, instead of a track per channel
        (ADR-0257)
  - [x] Export as MIDI with one channel per string, in the app and
        `ghostnote-cli export`: the strings and frets kept, and bends, slides and
        vibrato written as each string's pitch bend instead of dropped; as many
        guitars as MIDI's sixteen channels hold, the rest told (ADR-0258)
- [x] Export as MIDI as it sounds, an option beside the export as written (which
      stays the one read back the same, ADR-0009), in the app and
      `ghostnote-cli export`: what playback plays, for a DAW; its time and memory
      measured beside the export as written (`docs/performance.md`)
  - [x] The notes as they play (ADR-0440): let ring, staccato and tenuto in their lengths;
        tremolo picking, trills, mordents, turns, strums and arpeggios as the
        notes they make; accents, ghost notes and hairpins in the velocities
  - [x] With one channel per string (ADR-0443): bends, slides, vibrato and the whammy bar as
        each string's pitch bend, its range wide enough for them; hammer-ons,
        pull-offs and legato slides without a new attack
  - [x] Palm mutes, dead notes, harmonics, tapping, slap and pop as the
        keyswitches of the SFZ library chosen for the track (ADR-0068, ADR-0070)
        or General MIDI's muted guitar and harmonics programs; what neither
        carries told (ADR-0445)
- [x] Text tablature (ASCII), as most tabs on the web are written: a `.txt`
      file opened or text pasted into the app (Edit ▸ Paste tablature) becomes
      a song; `ghostnote-cli import` reads it, with snapshot tests and a fuzz test
      as the other importers have, on files of a self-made corpus
      (`tests/corpus/text/`)
  - [x] `ghostnote-cli import` reads `.txt` files, with a self-made corpus, its
        snapshots and a fuzz test (ADR-0209)
  - [x] As light as reading a text: one pass over the lines, the time and
        memory of a long file recorded in `docs/performance.md` (release
        build: 20,000 measures in 0.17 s and 38 MiB)
  - [x] Staves found among the prose: blocks of four to eight lines of dashes
        and frets, bar lines, the tuning from the letters at their start (or
        standard tuning, said), the capo and a tuning written above them; chord
        names kept as chord symbols
  - [x] Techniques as text tabs write them: `h`, `p`, `b` with `r`, `/` and
        `\`, `~`, `x`, `PM` and its dashes, `<12>` and `[12]` harmonics, `t`,
        `s`; `|*` and `*|` as repeats, "x2" and "x4" after a bar
  - [x] Rhythm, which text tabs rarely hold, guessed from the spacing inside
        each bar against the time signature (written above or 4/4, said);
        where a rhythm line (`q e s` or `W H Q E S`) is written, taken from it
  - [x] What the first version leaves: lyrics between the blocks, triplets in
        the spacing, a time signature taken from a rhythm line, pre-bends
        written `(7)b9`, techniques across a bar line, a guitar and a bass
        written as one run of ten lines (ADR-0254)
  - [x] Simple: it opens with what it guessed, each guess listed as a warning
        (ADR-0007's way, done); deep on demand: "Reading options" beside the
        warnings sets the tuning, the time signature and the spacing of a
        beat, the song read again as they change, one undo step; `ghostnote-cli
        import` takes them as `--tuning`, `--time` and `--beat-columns`
        (ADR-0256)
  - [x] In the app: Edit ▸ Paste tablature, and `.txt` given a line of its own
        in the Open dialog's filters (ADR-0255)
- [x] `ghostnote-cli import <file> --json` snapshot tests per corpus file
- [x] Export as MusicXML… and Export as MIDI… in the app, beside Export as PDF…,
      telling what the format leaves out
- [x] Import warnings in the app: what opening a file approximated or dropped,
      told when it opens and listed from the status bar while it is open
- [x] Guitar Pro files checked against the losses players report in other
      editors' importers, a corpus file and a test for each: consecutive bends
      kept apart, a harmonic with vibrato, accented titles and names from
      Guitar Pro 3-5, tenutos from Guitar Pro 6-8 (`reported-losses.gp`,
      `reported-losses-v5.gp5`, `reported-losses-v4.gp4`)

## Milestone 3 - Notation engine (`ghostnote_notation`)  -> usable as a viewer

- [x] SMuFL metadata loading (Bravura), glyph metrics
- [x] Selectable engraving and staff strokes in Score settings (ADR-0455)
- [x] Horizontal spacing, beaming, stems, accidentals for one staff
- [x] Tablature staff layout with effects notation
- [x] Systems and pages: line breaking, justification, multi-track scores
  - [x] Grand staves (a piano's treble and bass staves): a brace and barlines
        through both (ADR-0073)
  - [x] Rolled chords of keyboards and other instruments without frets: an
        arpeggio line left of the chord (ADR-0076)
- [x] Repeat barlines, repeat counts and alternate endings (ADR-0016)
- [x] Double barlines: two thin lines closing a section (ADR-0103)
  - [x] In the model and kept by the native format; drawn on every staff
  - [x] Read from Guitar Pro 3-8, read and written in MusicXML
  - [x] Set at the caret: a chip in the measure popup and the CLI `barline`
        step, one undo step
- [x] Triplet feel: pairs of eighths or sixteenths played long and short (ADR-0104)
  - [x] In the model and kept by the native format; heard in playback and MIDI export
  - [x] Read from Guitar Pro 3-8, read and written in MusicXML
  - [x] Changed from a measure on with the CLI `feel` step, one undo step
  - [x] Drawn above the staff where it changes
  - [x] Set in the measure popup
- [x] Tuplet numbers, with a bracket when no beam shows the group (ADR-0040)
- [x] Rhythm under tablature shown without standard notation (ADR-0041)
- [x] Tablature read from arm's length: larger fret numbers and technique
      texts; the time signature only on a tablature that stands alone (ADR-0113)
- [x] Chord diagrams large enough to read at 100 %: wider strings and frets,
      larger dots and marks (ADR-0113)
- [x] Tempo marks at the start and at every tempo change (ADR-0042)
- [x] Dynamics marks under the staff where the loudness changes (ADR-0044)
- [x] Hairpins (crescendo, diminuendo; ADR-0078)
  - [x] In the model, read from Guitar Pro 6-8 and kept by the native format
  - [x] Read and written in MusicXML
  - [x] Drawn under the staff
  - [x] Played as a velocity ramp
  - [x] Typed at the caret
- [x] Whammy bar curves and depths, and tapping, slap and pop, above the staff
      (ADR-0061)
- [x] Grace notes (ADR-0079)
  - [x] In the model, read from Guitar Pro 3-8 and kept by the native format
  - [x] Read and written in MusicXML
  - [x] Drawn as small notes and fret numbers
  - [x] Played by borrowing time
  - [x] Typed at the caret
- [x] Chord symbols: names and diagrams above the staff (ADR-0080)
  - [x] In the model, read from Guitar Pro 3-8 and kept by the native format
  - [x] Read and written in MusicXML
  - [x] Drawn above the staff, with diagrams on fretted staves
  - [x] Typed at the caret
  - [x] Transposed with the notes
- [x] Incremental relayout (only the systems an edit touches)
  - [x] Pages an edit leaves as they were keep their textures instead of being
        painted again
  - [x] Only the measures and systems an edit changed are measured and laid out
        again; the rest is reused (ADR-0052)
- [x] `ghostnote-cli render --svg` snapshot tests: every corpus file on pages
- [x] PDF export: `ghostnote-cli render --pdf` and Export as PDF… in the app, the
      glyphs drawn from the music font's outlines (ADR-0074)
- [x] Score view in the app: pages painted on worker threads and shown as scene
      graph textures, open-file dialog and drag and drop, track and view selection,
      smooth zoom (ADR-0015)
  - [x] Continuous view: the music as one scroll, cut into strips of whole
        systems between them (ADR-0057)
  - [x] Recent scores on the welcome pane and in an Open recent menu, kept for
        the next start (ADR-0071)
- [x] Beat text: words above the beat, "let it ring", "ad lib." (ADR-0081)
  - [x] In the model, read from Guitar Pro 3-8, MusicXML both ways and kept by
        the native format
  - [x] Drawn above the staff
  - [x] Typed at the caret
- [x] Lyrics: a syllable per verse under the beats that sing it (ADR-0084)
  - [x] In the model, read from Guitar Pro 4-8 and kept by the native format;
        verses typed as text placed on the beats with notes
  - [x] Read and written in MusicXML
  - [x] Drawn under the staff
  - [x] Typed at the caret
- [x] Lyrics as a sheet of lines: a row per phrase in the order it is sung,
      each syllable under its note (ADR-0480)
  - [x] In the model, in every format and in the CLI (`ghostnote-cli lyrics`
        and the `lyric` step): Spanish words split by themselves, syllables
        settled on the notes, lines typed, broken, joined, moved and poured
  - [x] Written over the score in the app, a syllable dragged to its note, and
        marked by ear while the song plays; the lyrics popup goes
- [x] Fermatas: short, normal and long holds on notes and rests (ADR-0085)
  - [x] In the model, held in the timeline, playback and MIDI export
  - [x] Read and written in MusicXML and kept by the native format
  - [x] Drawn above the staff, under it for a lower voice
  - [x] Set at the caret
- [x] Slurs: beats slurred to the next, drawn over the notes they join (ADR-0086)
  - [x] Hammer-ons, pull-offs and legato slides slurred on the standard staff, grace notes too (ADR-0097)
  - [x] Slides drawn on the standard staff: lines between notes, into and out of a note (ADR-0098)
- [x] Ghost notes: noteheads between parentheses on the standard staff (ADR-0099)
- [x] Natural harmonics: diamond noteheads on the standard staff (ADR-0100)
- [x] Tremolo picking: slashes through the stem on the standard staff (ADR-0101)
- [x] Clef changes: a measure changes its staff's clef, drawn smaller before the barline (ADR-0087)
- [x] Measure repeats: a measure plays the measure, or the two measures, before it (ADR-0102)
  - [x] In the model and kept by the native format; heard in playback and MIDI export
  - [x] Read from Guitar Pro 6-8 simile marks
  - [x] Drawn on standard notation and tablature
  - [x] Read and written in MusicXML
  - [x] Set at the caret
- [x] Tenuto and portato: held notes, drawn by the notehead, beyond the staccato dot (ADR-0088)
- [x] Staccatissimo: a quarter of the note's length, a wedge in the place of the staccato dot (ADR-0094)
- [x] Breath marks and caesuras: a little off the end of the beat, drawn after it (ADR-0095)
  - [x] In the model and kept by the native format
  - [x] Read and written in MusicXML
  - [x] Drawn on standard notation, clear of the notes, across lines
  - [x] Set at the caret
- [x] Octave lines: 8va, 8vb, 15ma and 15mb over the beats whose notes they write nearer the staff (ADR-0089)
  - [x] In the model and kept by the native format
  - [x] Read and written in MusicXML, read from Guitar Pro 6-8
  - [x] Drawn on standard notation, over barlines, cut and repeated at system breaks
  - [x] Set at the caret
- [x] Trills: notes alternated with the next step of the key, or any note up to an octave away, at their speed (ADR-0090)
  - [x] In the model, played and kept by the native format
  - [x] Read and written in MusicXML, read from Guitar Pro 3-8
  - [x] Drawn on standard notation with a wavy line, and in a lane over tablature
  - [x] Set at the caret
- [x] Mordents and turns: quick notes on the steps of the key at the start of a note (ADR-0091)
  - [x] In the model, played and kept by the native format
  - [x] Read and written in MusicXML, read from Guitar Pro 6-8
  - [x] Drawn on standard notation and in a lane over tablature
  - [x] Set at the caret
- [x] Sustain pedal: beats under the pedal ring on until it comes up (ADR-0092)
  - [x] In the model, played and kept by the native format
  - [x] Read and written in MusicXML and in MIDI files (controller 64)
  - [x] Drawn under standard notation: "Ped.", a line with notches at the changes and a hook
  - [x] Set at the caret
- [x] Fingerings: the finger that plays each note and, on strings, the one that plucks it (ADR-0093)
  - [x] In the model and kept by the native format
  - [x] Read and written in MusicXML, read from Guitar Pro 3-5
  - [x] Drawn over or under the notes, small and left of them for a fretting hand
  - [x] Set at the caret
- [ ] After 1.0: pickup measures: a first measure shorter than its time
      signature, read from Guitar Pro's anacrusis and MusicXML's implicit first
      measure instead of rests before its notes (ADR-0277)
- [x] Volume swells: a note that fades in, out or both, in the model, played,
      drawn and set at the caret, read from Guitar Pro instead of dropped
      (ADR-0277, ADR-0478)
- [x] Strums that last: a brush, an arpeggio or a rasgueado beside the numbers
      of its chord, as long as it is told and before the beat or on it, read
      from Guitar Pro (ADR-0277, ADR-0478)
- [x] Golpes, pick scrapes, left-hand taps, vibratos with the bar, pizzicato and
      arco, buzz rolls, and the hand of a drum stroke (ADR-0478)
- [ ] After 1.0: tremolos between two notes: two notes or chords alternated
      for the length of both, in the model, played, drawn and set at the
      caret, read from MusicXML instead of dropped (ADR-0279)
- [x] Accents written as dynamics (`sf`, `sfz`, `fp` and those read as them):
      the note stressed, and after `fp` the level falling back, in the model,
      played, drawn and set at the caret, read from MusicXML instead of dropped
      (ADR-0279, ADR-0478)
- [ ] After 1.0: common and cut time: a 4/4 or 2/2 time signature drawn as C
      or ¢, kept by the native format, read from and written to MusicXML
      (ADR-0279)

## Milestone 4 - Playback  -> usable as a player

- [x] Sequencer: model -> timed events, tempo map, repeats (ADR-0017)
- [x] FluidSynth integration, MuseScore General SF3
  - [x] SoundFont playback through FluidSynth: sound banks in the renderer and the
        player, `ghostnote-cli soundfont`, `render-audio`/`play --soundfont` (ADR-0043)
  - [x] A SoundFont chosen in the app (any SF2 or SF3, such as MuseScore
        General), kept for the next start, `--soundfont FILE`
  - [x] MuseScore General in the packages, played until another sound is
        chosen, `--included-soundfont` (ADR-0069)
  - [x] The SoundFont in stereo: a drum kit's drums and stereo samples keep
        their place, the track's pan balancing the two sides (ADR-0207)
- [x] SFZ instruments and a guitar SFZ library
  - [x] SFZ instruments through Ghostnote's own sampler, each note bent on its own:
        `ghostnote-cli sfz`, `render-audio`/`play --sfz` (ADR-0066)
  - [x] SFZ instruments for the guitars and the basses: chosen in the app and
        kept for the next start, `--guitar-sfz`/`--bass-sfz`, and
        `--sfz guitars=FILE`/`basses=FILE` in `ghostnote-cli`
  - [x] FLAC samples, read by the sampler like WAV ones (ADR-0067)
  - [x] Takes picked at random for each note (`lorand`/`hirand`), as many
        free guitar libraries do
  - [x] Guitar techniques mapped to a library's keyswitches and controllers:
        palm mutes, dead notes and harmonics, found by name (ADR-0068)
  - [x] A library's legato samples for hammer-ons and pull-offs: a keyswitch
        named for legato or `trigger=legato` regions (ADR-0070)
  - [x] A clean electric guitar SFZ (FreePats, CC0) in the packages: "Use the
        included guitar" and `--included-guitar-sfz` (ADR-0072)
- [x] Articulation rendering (bends, slides, legato, palm mute, harmonics, strums, tremolo picking; ADR-0022, ADR-0023, ADR-0025)
- [x] Overdriven and distortion guitar tracks keep their drive when an SFZ
      library plays them: a drive stage after the sampler, chosen by the
      track's instrument, in `render-audio` and the app (ADR-0203)
- [x] A track's sound changed after it is made: its General MIDI program
  - [x] The model, one undo step "Change sound", the 128 programs named, the
        `edit` step `program` (ADR-0206)
  - [x] In the app: the sound of each track chosen in the song panel and in
        Sound > Track sound, the programs by family, named in each language
  - [x] Changing during the song, as a mix change of the program: in the
        model, playback and the native format, `edit` step
        `mix-change <track> <m> program <n>` (ADR-0208)
  - [x] Sound changes read from Guitar Pro 3-8: a mix table's instrument, a
        Sound automation naming one of the track's sounds (ADR-0208)
  - [x] Sound changes read from and written to MIDI (program changes) and
        MusicXML (a `<sound>`'s MIDI program) (ADR-0208)
  - [x] Sound changes shown in the score: the program's name above the
        track's first staff (ADR-0208)
  - [x] Sound changes set in the app: Sound > Sound from here, at the
        caret's beat, and Remove the sound change here (ADR-0208)
- [x] Mixer (volume, pan, mute, solo): playback (ADR-0020) and the app, in the song panel (ADR-0039)
  - [x] Volume and pan changing during the song: in the model, playback and the
        native format, read from Guitar Pro 3-8, `edit` step `mix-change`
        (ADR-0191)
  - [x] Read from and written to MIDI as channel volume and pan (ADR-0191)
  - [x] MusicXML changes read and written, as a MIDI instrument's volume and
        pan in a `<sound>` (ADR-0191)
  - [x] Guitar Pro 3-5 transitions as gradual changes, reached over the
        table's beats (ADR-0194)
  - [x] The changes shown in the song panel and edited at the caret (ADR-0193)
- [x] `ghostnote-cli render-audio` offline render + event-log tests, with a built-in synthesizer (ADR-0018)
- [x] Real-time playback through the built-in synthesizer, `ghostnote-cli play` (ADR-0019)
  - [x] A disconnected output pauses playback and can be reopened by Play.
        Playback through a named output stays silent on an automatic fallback
        (ADR-0122).
  - [x] A device that restarts at another sample rate gets a player made at that
        rate, from the same place in the music
- [x] Transport, playback cursor and click-to-seek in the app, `ghostnote-cli render --cursor-at`
  and `--time-at`
- [x] Export as audio: File ▸ Export as audio… and `ghostnote-cli render-audio`,
      rendering what the app plays, its effects and rigs included, through the
      same code as playback
  - [x] Written to the file as it is made, so its memory does not grow with
        the song: one minute and the whole large song peak at the same 68 MiB,
        a minute rendered about 115 times faster than real time
        (`docs/performance.md`, ADR-0210)
  - [x] In the app: rendered on a worker, the window going on, its progress
        shown and stoppable (`renderInto` already asks after each block):
        File > Export as audio…, the status bar showing how far it got with
        a button that stops it before publication; the call holds
        the interface thread for 0.02 ms (ADR-0250)
  - [x] WAV in 16 and 24 bits, with TPDF dither from a fixed seed
        (`--no-dither` to leave it out), and 32-bit float: `--format`
  - [x] FLAC; MP3 and Ogg Vorbis through encoders whose licences fit
        AGPL-3.0 (LAME, libvorbis), in `THIRD_PARTY_NOTICES.md`: through
        libsndfile, which decodes them too for Milestone 6, from the CLI and
        the window; the whole large song in 5.0 s as FLAC, 6.5 s as MP3 and
        7.7 s as Ogg Vorbis, the encoder beside the render (ADR-0251)
  - [x] In `ghostnote-cli`: the range (`--measures`, `--loop-named`), the sample
        rate, each track heard to a file of its own (`--stems`, mute and solo
        kept), and `--json` naming what was written
  - [x] Simple: one button that writes the whole song as the mixer has it, in
        the last format chosen; deep on demand: the range (the song, the
        selection, the A-B loop or a saved loop), the sample rate, the stems,
        with or without the master's chain (each stem goes through the
        master's limiter today), normalised to a peak or a loudness (LUFS):
        File > Export as audio (WAV) and Export as audio…, `render-audio
        --no-master --normalize peak|loudness --target`; normalising the
        large song costs 1.0 s more than its plain 2.8 s, with no second
        render and at the same 71 MiB (ADR-0252)
  - [x] Stems rendered side by side instead of one after another (20 stems of
        a minute take 3.2 s): a stem on each thread, each making only its own
        track's sound and events, the same bytes; 0.33 s instead of 1.53 s
        (five minutes 1.18 s instead of 6.87 s), at 81 MiB instead of 71
        (ADR-0253)
  - [x] Tested: a render matches playback's output for the same song,
        sample by sample, with the built-in synthesizer (it matches the
        offline render held in memory today): the file an export writes, the
        whole song, a range and each stem, at two sample rates and three
        device block sizes; playback now moves mix changes along the render's
        grid, held where it pauses or ends (ADR-0191)

## Milestone 5 - Editor

- [x] Selection model and keyboard-driven entry (fret numbers, durations)
  - [x] Drum entry: lanes for the kit pieces, hits toggled at the caret, in the
        CLI and the app (ADR-0035)
  - [x] Keyboard entry in the app: a caret on the score, frets (two digits as one
        undo step), note values and dots, rests, delete, clicks that place the
        caret (ADR-0032)
  - [x] Note names at the caret on any pitched staff, chords, semitone moves, in
        the CLI and the app (ADR-0034)
  - [x] Note effects toggled at the caret: ties, legato, slides, bends, vibrato,
        palm mutes, dead and ghost notes, let ring, harmonics, accents,
        staccato, in the CLI and the app: one key each and a panel in the entry
        bar (ADR-0037, ADR-0038)
  - [x] Dynamics at the caret, holding until the next change; new notes take
        the dynamic in force (ADR-0047)
  - [x] Tuplets at the caret: a triplet button and menu in the entry bar,
        Ctrl+2 to Ctrl+9 (ADR-0050)
  - [x] Voices 1 to 4 at the caret: `voice` in the CLI, Alt+1 to Alt+4 and a
        voice button in the app (ADR-0032)
  - [x] An edit the song refuses says why, in words of the app's and a name
        of the CLI's, and changes nothing (ADR-0180)
- [x] Copy/paste of measures, insert/delete measures, transposition (ADR-0026, ADR-0027)
  - [x] Measures at the caret in the app: insert before or after, delete, time
        and key signatures from that measure on (ADR-0033)
  - [x] Measure selection in the app: Shift+arrows, select all, copy, paste over
        or insert, transpose (ADR-0036)
- [x] Tuning and capo changes, keeping the pitches or the frets
  - [x] `makeRetune()` and the CLI `tuning` step (ADR-0046)
  - [x] Tuning presets and capo in the song panel
- [x] A tuning that changes within a track, as from standard tuning to drop D
  - [x] The model, the native format, the edit step `tuning ... from` and the
        song report (ADR-0201)
  - [x] Read and written in MusicXML, drawn above the staff where the tuning
        changes (ADR-0201)
  - [x] Changed from the measure popup, and followed by the tuner (ADR-0201)
- [x] Edit every element of milestone 1 from the UI
  - [x] Song panel: new song, title, artist, tempo, time and key signatures,
        length, tracks of any instrument, undo and redo, saving (ADR-0031)
  - [x] Every line of the credits (subtitle, album, words, music, copyright,
        transcriber, notes): the CLI `credit` step and the song panel (ADR-0059)
  - [x] Bends of any form at the caret: bend, bend and release, pre-bend,
        pre-bend and release, 1/4 to 2 steps, in the CLI and the effects panel
        (ADR-0055)
  - [x] Strums, pick strokes and tremolo picking on the caret's beat, in the
        CLI and the effects panel (ADR-0056)
  - [x] Kinds of note effects at the caret: slides in and out, harmonics of
        every kind, wide vibrato and marcato, in the CLI and the effects panel
        (ADR-0058)
  - [x] Whammy bar (dives, dips, pre-dives, returns) and tapping, slap and pop
        on the caret's beat, in the CLI and the effects panel (ADR-0060)
  - [x] Dynamics, ppp to fff, from the caret's notes to the next change, in
        the effects panel (ADR-0047)
  - [x] Techniques of strings (hammer-ons, palm mutes, dead notes, harmonics)
        on fretted staves only; the effects panel shows what the caret's
        instrument plays (ADR-0077)
  - [x] Repeats and alternate endings at the caret's measure
    - [x] One undo step, "Change repeats", and the CLI `repeat` and `ending`
          steps (ADR-0016)
- [x] Spanish and English translations (Qt Linguist, ADR-0030)
- [ ] More languages: at least German, French, Italian, Portuguese
      (Brazil), Russian, Japanese, Simplified Chinese and Korean, each
      musical term checked against the words Guitar Pro, MuseScore and Dorico
      use in that language, so players find the names they already know
- [x] A tab waiting to close follows its own save even when another tab is shown
      (ADR-0107)
- [x] Unsaved changes kept through a crash: a copy written a few seconds after
      each change, offered back at the next start (ADR-0106)
  - [x] Recovery claims survive tab changes, a failed recovery stays on offer,
        and Save As updates the source of an already copied revision.
  - [x] The previous recovery generation survives interrupted publication
        and can be found on restart (ADR-0106).
- [x] Saving and PDF export on workers: the window goes on while they are
      written, and edits made meanwhile stay unsaved (ADR-0107)
- [x] Saving and PDF export checked at their edges: two saves asked one after
      the other, a PDF exported while the song plays, and a save from the app
      that fails at its destination, the file before kept whole and the edits
      still unsaved
- [x] One layout and one sequence at a time, only the newest request waiting,
      with counts the smoke test prints (ADR-0110)
- [ ] A song opened shows its first page before its sequence is made: the page
      and the sequence handed over apart, for the same document and revision,
      Play waiting for that sequence, and a second song opened meanwhile the
      only one left; kept only if the time to the first page shows it
      (sequencing the large song takes 22.3 ms, `docs/performance.md`)
- [x] Edits say what they change: a mix change runs no layout or sequence,
      credits, chords, texts, lyrics and sections no sequence (ADR-0111)
- [x] The player prepared on a worker after edits, a new song or a new sound
      bank: events, buffers and new sounds off the interface thread (ADR-0112)
  - [x] The first Play and a device's new sample rate too: playback starts once
        the song's sounds are made, a second with MuseScore General (ADR-0148)
  - [x] The first Play starts at once: the song shown is made ready before it (ADR-0520)
- [x] A track with nothing to play gets no sound until its first note: no
      SoundFont preset or SFZ instrument made for it, live or offline, and the
      mixer still reaching each track by its place in the song
- [x] Layout adjustments: the automatic layout first, then what a writer may
      change where it is not enough, stored on what it adjusts
  - [x] Layout issues: overlapping noteheads, accidentals, fret numbers,
        syllables, chord names and dynamics, and measures wider than the page,
        found on finished pages and reported by `render --issues` (ADR-0150)
  - [x] Two voices on one staff a second apart or in unison do not collide
        (ADR-0151)
  - [x] No layout issue over the corpus and songs made at random (ADR-0150)
  - [x] System and page breaks stored per measure, in files and the CLI (ADR-0152)
  - [x] The line breaker keeps the stored breaks; the cache follows them (ADR-0152)
  - [x] Lock the breaks of a range, and unlock them (ADR-0152)
  - [x] Layout settings of a song: staff size, margins, spacing, in the CLI (ADR-0153)
  - [x] The app and PDF export read the layout settings; a dialog sets them
  - [x] Room before a beat (ADR-0152)
  - [x] Room survives edits, copy and paste (ADR-0152)
  - [x] A measure looser or tighter (ADR-0152)
  - [x] Clear the layout adjustments of a range (ADR-0152)
  - [x] A Layout menu: the commands at the caret, with their keys (ADR-0152)
  - [x] Marks on the score where the layout is adjusted (ADR-0152)
  - [x] Layout issues found on the worker and shown in the status bar (ADR-0150)
  - [x] The caret's system keeps its place on screen after an edit
  - [x] Grips to drag room and spacing on the score; breaks stay with the
        keys and the Layout menu (ADR-0152)
  - Offsets of single marks are not planned: room, spacing and the rules
    cover what the layout gets wrong (ADR-0152)
- [x] Several songs open at once, in tabs, with measures copied between them
      (ADR-0160)
  - [x] One clipboard for every song open: measures copied in one song are
        pasted in another, shared with the song they came from; the CLI
        `edit --from` and `copy ... from` steps
  - [x] Songs in tabs: new, open, close and switch; files opened together
        load in parallel; the transport follows the song shown
  - [x] A later start opens its songs in the window already open (ADR-0519)
- [x] Measures that add up: the app says which measures are short or long and
      by how much, fills them with rests, and types without overwriting what
      follows
  - [x] How much a voice is short or long, and the rests that fill it, in the
        CLI's issues
  - [x] Fill the short voices of a range of measures with rests, one undo step
  - [x] The app counts and lists the short and long measures of the tracks
        shown, found again only where an edit changed them; Fill with rests in
        the Edit menu
  - [x] A mark at a short measure's gap on the page, never printed
  - [x] Insert mode: typing a note on a beat puts a new beat before it, pushing
        what follows on; a measure pushed past its barline runs long (ADR-0021)
- [x] Typing at anyone's pace: the second digit of a fret within 0.7 s, 1.5 s
      or until another key (Edit menu, kept with the window's settings)
- [x] Strings and frets that keep the hand from jumping, suggested for a
      passage and left to the player to change
  - [x] The search, `ghostnote-cli fretting` and the edit step (ADR-0196)
  - [x] Edit ▸ Choose strings and frets (Ctrl+Shift+F) in the app, for the
        selected measures or the caret's
  - [x] A note moved to the string above or below, keeping its pitch and its
        ties (Ctrl+Up/Down, the edit step `string <up|down>`)
- [x] Notes put with the mouse, a way in besides the keyboard
  - [x] The note a click puts where the staff writes it: `enterWritten()`,
        `notePlaceAt()`, the edit step `pitch E5`, `render --note-at` (ADR-0200)
  - [x] Edit ▸ Notes by click (Ctrl+Shift+N) in the app: the note under the
        pointer with its ledger lines, a click puts it, Shift and a click adds
        it to the chord
  - [x] No mode for it: the caret goes to the notation too, where a click marks
        a note and Enter, a letter or a second click writes it (ADR-0491);
        the second click only with the mouse let write in Settings (ADR-0522)
  - [x] The string it goes on, by the hand and shown before it is written, or
        picked with a digit, a click or Ctrl and an arrow; no note moved by
        accident, chords picked by their parts, and how much the score helps
        set at once in Settings (ADR-0503)
  - [x] Dragging a barline or a selection shows every step: the barline stays
        under the pointer and its line keeps its measures until it is let go,
        the selection moves once a frame (ADR-0504)
- [x] What is marked over the score told apart: the measure, the caret, the
      selection and playback, each in a colour and an opacity the reader chooses;
      beats selected as text is, and notes with a box (ADR-0491)
- [x] Keys the player chooses: every command's keys changed in one dialog,
      a clash named before it is kept, the defaults restored, kept with the
      window's settings; the default keys checked on AZERTY, QWERTZ and
      Spanish layouts
  - [x] Edit ▸ Keys…: every menu command's keys given, taken away and
        restored, a clash named before the key moves, the keys that type in
        the score refused, kept with the window's settings (ADR-0202)
  - [x] The default keys checked on AZERTY, QWERTZ and Spanish layouts: no
        AltGr key, shifted digits and signs kept as Qt matches them
        (ADR-0204)
- [x] Help ▸ Keyboard guide… (F1): the score's own keys with what they do, the
      note effects with theirs and the commands used most while typing with
      the keys the player gave them, held by tests to the keys the score keeps
      (ADR-0205)
- [x] Keys from other programs: Edit ▸ Keys… offers sets of default keys
      like Guitar Pro's, MuseScore's and Dorico's for the commands Ghostnote
      shares with them, taken from their published shortcut lists; the keys
      the player chose always win over the set's (ADR-0379)

## The interface

The window redrawn around the score (`docs/interface.md`), after looking at how
Guitar Pro, MuseScore and Dorico lay out the same job.

- [x] The window's bands: the command bar with the menus and the transport, the
      song string, the tool row and the status bar; one set of colours, sizes
      and icons (ADR-0108)
- [x] The note effects as a palette docked at the left of the score, lit with
      the caret's note, each key in the corner of its tile; the zoom keeps
      fitting when a panel opens (ADR-0109)
- [x] The song panel, the popups, the tuner and the dialogs in the interface's
      own controls, each track in its own hue; the measure popup fits a short
      window
- [x] The welcome pane as a home: what to do at the left, the recent scores
      beside it
- [x] The page in the dark theme: dark paper and light ink, black on white
      when it leaves the program (ADR-0114); the staves' lines dimmer than the
      notes and the fret numbers on them (ADR-0174)
- [x] After a review of the whole window: one look for whatever is chosen, the
      paper the brightest surface, the palette's signs from the music font, the
      tuner docked beside the score, measure ticks on the song string, one side
      panel at a time in a narrow window
- [x] The window remembers its size, its panels, its zoom and the dark page
      from one run to the next (ADR-0137)
- [x] Themes, each light or dark: the window light or dark as the system is
      or as chosen, a theme kept for each kind (Ghost Daylight and Sepia light,
      Ghost Midnight and High contrast dark), each held to its contrast by tests
      and kept from one run to the next (ADR-0288); the page the theme's own
      or one chosen for each kind, the marks over it in its colours
      (ADR-0289)
- [x] A command palette: every command by name, with its keys; recent ones
      first, a measure number, a section, "tempo 90" or "3/4" typed into it
      (ADR-0135)
- [x] Following playback a system at a time, held off by a scroll by hand; the
      caret marks where playback starts while it is stopped, and the measure
      playing or the caret's is shaded across every staff (ADR-0170)
- [x] Every track at once at a smaller staff size, two systems a page where
      the staves allow it (ADR-0171)
- [x] A track or a view shown before comes back with its pages instead of being laid
      out again (ADR-0175)
- [x] Nothing runs past the right margin: a measure wider than the page gets smaller
      staves, and a section's name, a beat's text and a tempo mark end with their
      system (ADR-0176)
- [x] The A-B loop as a band over its measures on the score (ADR-0172), and made of
      what is selected with one command (ADR-0522)
- [x] The caret's cell frames the fret number or the note instead of covering it, the
      playback cursor hides while the score is worked on, and a song opens from its top
      (ADR-0173)
- [ ] Simple first, deep on demand, across the app (`docs/interface.md`,
      principle 6; `docs/depth-study.md`), each panel checked as it is touched
      and the new ones built to it
  - [ ] One model, two faces: a panel's face and its full view edit the same
        data, and switching changes and drops nothing (tested)
  - [ ] Two levels at most, behind a door named for what it opens and visible
        on the panel, never only in a context menu; each panel remembers from
        one run to the next whether it was open (ADR-0137); no global switch
        but the simple view (Milestone 12)
  - [ ] Hidden is never silent: a folded section, lane or setting that changes
        the result shows a mark where it is folded, and a reset
  - [ ] Presets are open objects everywhere they exist: picked from a short
        list, heard before they are chosen, opened into everything they are
        made of, saved back or saved as the player's own with tags; Ghostnote's
        read-only and copied with a click
  - [ ] Every action of the full views in the command palette (ADR-0135), with
        keys the player can change (ADR-0202)
  - [ ] Stable identifiers for parameters, macros and snapshots, kept by the
        native format, so the score, the lanes and imported files go on
        pointing at the right thing after a preset or a version changes
  - [ ] The full views drawn only while open: a panel on its face costs what
        the feature cost without the full view (`ghostnote.py usage`)
- [ ] A strip of panels at the right edge, about 36 px wide (decided on
      2026-12-01, `docs/chat-study.md`, section 7; the rails of ADR-0421 are
      that strip, and the chat's button comes with its panel, ADR-0452): at the
      top the panels docked at the right (Song and Track separately, the tuner,
      the chat), one at a time as now; at the bottom the views of the lower
      panel (the piano roll, the fretboard and keyboard, the chain and the
      rig); each icon lit while its panel is open, with its key and its command
      in the palette; the panels' buttons leave the command bar to the
      transport and the practice tools; one side panel at a time in a narrow
      window, as now; the strip draws icons only, nothing more held or done
      while its panels are closed (`ghostnote.py usage`)

## The piano roll

A panel under the score on the song's time axis, for the caret's track: its
notes as a piano roll that edits the same notes as the score, over lanes for its
volume, pan and dynamics. Moved into 1.0 on 2026-12-01 (`docs/SCOPE.md`), after
a look at what players love and hate in the piano rolls of DAWs and score
programs (`docs/piano-roll-study.md`). Every task keeps to the first two's
limits.

- [x] As light as the score: measured with heavy use (`ghostnote.py usage`,
      `docs/performance.md`) on the large and huge songs, the lower panel open,
      playing and edited, before and after each task
  - [x] Nothing held twice: the panel draws the sequence and the mix points
        playback already holds (ADR-0110), with no copy of the song or of the
        sequence of its own
  - [x] Only what shows is drawn: the notes in view found by their time, the
        other tracks' included, drawn as one item rather than an item per note,
        and drawn again only when what shows changes
  - [x] A drag costs one edit: while a bar, a stalk or a point moves, only the
        panel and playback follow it, as the faders do (ADR-0039); letting go is
        one undo step, one layout and one sequence, and a mix or velocity edit
        lays nothing out (ADR-0111)
  - [x] Paid by the songs that use it: a note's played start and length and its
        own velocity held apart from it, so a song without them is as big as
        before (ADR-0129; `+0 B` in `core::approximateBytes()` at
        `21,846,720 B` and `+0 B` in `Sequence` at `20.49 MB` / `40.98 MB`
        repeated); what the link from played to written notes costs a note
        measured (its size: none, a played note is 64 bytes as before,
        ADR-0211; release sequencing is `24.74 ms` mean / `25.23 ms` median,
        `+2.4 ms` or `~15 ns/note` vs `2026-11-26`, `33.04 ms` / `33.14 ms`
        repeated, `+4.1 ms` or `~13 ns/note`; overrides on all `160k` notes add
        `+11.52 ms` / `~72 ns/note` for `playedLength`+`velocity` and
        `+21.48 ms` / `~134 ns/note` with `startOffset` reorder,
        `docs/performance.md`)
  - [x] The audio thread as it is: nothing it does allocates or locks
  - [x] The panel's memory, the processor while it follows playback and the
        time of an edit made in it recorded in `docs/performance.md` (2026-12-19
        `release` package + `bench`: `+10.6`/`+29.5 MiB` WS and `+0.0`/`+14.7 MiB`
        private idle, `+28.0`/`+27.2 MiB` WS and `+15.8`/`+11.9 MiB` private
        playing on `large`/`huge`; playback follow `+4.15 %`/`+4.87 %` of 1 core
        at `62.4`/`62.6 frames/s` with `0` extra wake-ups and `0` audio overruns;
        live drag preview `102.65 µs`, `NotesLaneView::paint` `8.33 ms`,
        `ScoreDocument` edit dispatch `0.64–0.73 ms` and full round-trip
        `40.4–47.8 ms`)
- [x] Simple, done for the player, nothing lost: held by tests and by the app's
      smoke test
  - [x] Few controls and no settings to make it work: what it needs it takes
        from the song (the key, the time signature, the tuning and capo, the
        kit's pieces, the dynamics) and it opens on the caret's notes, zoomed to
        their range
  - [x] Done for the player: the string and fret chosen, the ties, rests and
        beams written, the grid following the zoom and the tuplets in the
        measure, a lane shown when its track has something to show; each of
        these can be changed by hand, and what the player chose is kept
  - [x] Nothing lost: a note moved, lengthened or given another pitch keeps its
        techniques, finger, accent and ties; a beat moved whole keeps its own
        (strum, whammy bar, text, lyrics); what the new place cannot hold, such
        as a natural harmonic on a fret without one, is said rather than
        dropped in silence, and undo brings it all back
- [x] The lower panel: under the score, opened from the View menu, the tool row
      and its keys, its height kept from one run to the next; a ruler of the
      measures and sections, zoomed and scrolled on its own, following playback
      as the score does and never moving by itself otherwise; lanes stacked
      under it, each named, shown or hidden and resized, kept as they were; in a
      short window it gives way to the score (ADR-0265)
- [x] Tracks timeline and table, with a resizable mixer, compact rows,
      editable volume, pan dials, track levels and stereo master peaks
- [x] Independent pan, meter and channel display preferences for Tracks
- [x] Volume and pan in the lower panel: the caret's track's changes (ADR-0191)
      as lines over the measures; a click adds a point, a drag moves it, a key
      or the context menu removes it, a gradual change is drawn as a ramp; each
      edit one undo step, heard at once; the song panel keeps its faders, and
      its small lanes open these
  - [x] First, a track's mix changes asked of core by parameter, place and play
        order, and settled by one module that the importers and the app share;
        the three differences between importers that look accidental decided
        in an ADR (`docs/architecture-review.md`, candidates 3 and 4; ADR-0297)
  - [x] With it, the edits that have no checked function of core get one (a
        track's name, sound and mix; inserting and removing measures and
        tracks), and a `ghostnote-cli edit` step that changes nothing leaves no
        undo step, as the app does (candidate 6)
- [x] The notes, to read: the caret's track as bars on pitch rows, as they
      play (ADR-0300)
  - [x] Each played note knows where it is written (measure, beat, note,
        string), and `ghostnote-cli sequence --notes` prints it (ADR-0211)
  - [x] Bars as they play, ties joined; where let ring or staccato make a note
        differ from its written length, the written length marked too
  - [x] Each bar shows its note's techniques: a bend, a slide, vibrato and the
        whammy bar as a pitch line through it, tremolo picking and trills as
        their strokes, a hammer-on or pull-off joined to the note before without
        a new attack, palm mutes, dead notes and harmonics as marks on it
  - [x] A keyboard at the left with names spelled as the key spells them; the
        key's notes shaded, the others never hidden; rows folded to the pitches
        in use on demand
  - [x] String and fret on each bar of a fretted track; drums as rows named
        after the kit's pieces, the empty ones folded away
  - [x] The other tracks as faint bars in their hues, a track chosen from them
        becoming the caret's
  - [x] Linked to the score both ways: a click on a bar puts the caret on its
        note, the caret's notes and the selection lit in both; the panel opens
        on the caret's notes
- [x] Velocity from the score: each note's velocity as a stalk in a dynamics
      lane, under the dynamics, accents and hairpins that make it (ADR-0045,
      ADR-0078, ADR-0301); a dynamic or a hairpin changed there is written into
      the score, not kept in the lane
- [x] The notes, to edit: the written notes; every gesture one undo step and
      heard as it is made
  - [x] A click on an empty cell adds a note of the last length used in Auto
        or one cell on a fixed grid (1/4 to 1/64). Drag the body to move it
        or the end to resize it. A vertical drag keeps the written onset.
        A key or the context menu removes the note.
  - [x] Starts and lengths on a grid of written values, tuplets among them; the
        score writes the ties, rests and beams, and nothing is reinterpreted
        behind the player's back
  - [x] Pitch on fretted staves: a note keeps its string and changes its fret
        when it can, otherwise it goes where the hand is (ADR-0196); a written
        finger keeps it where it is; commands move it to the string above or
        below
  - [x] Every command with keys the player can change (Edit ▸ Keys…,
        ADR-0202): the arrows go from note to note and move or lengthen the
        selection; the score's commands (copy, paste, transpose, fretting,
        effects) act on the piano roll's selection
  - [x] Each gesture a `ghostnote-cli edit` step, so the piano roll's edits are
        tested headlessly
- [x] A velocity of its own per note, beyond dynamics and accents: an offset
      from what they give or a value of its own, as MuseScore 3 kept them
  - [x] In the model and kept by the native format (ADR-0139), heard in
        playback, shown by `ghostnote-cli sequence --notes`, set by `ghostnote-cli edit`
  - [x] Dragged on the note's stalk in the dynamics lane and marked there, with
        a command that gives the selected notes back to their dynamics
  - [x] Read from and written to MIDI (each note's velocity kept beside the
        measure's dynamic, ADR-0045) and MusicXML (a note's `dynamics`), and
        read from Guitar Pro 7-8 (a note's `Velocity`, ADR-0277)
- [x] A played start and length apart from the written ones, as Dorico keeps
      them: the score stays as written, playback follows what is played
  - [x] In the model and kept by the native format (ADR-0139), heard in
        playback, shown by `ghostnote-cli sequence --notes`, set by `ghostnote-cli edit`;
        a length set by hand wins over the one let ring or staccato give
  - [x] In the piano roll: the written note as a thin line, the played one as
        the bar; which of them is edited always in view; the notes played other
        than written marked; a command that puts the selected notes back to
        their notation
  - [x] Read from and written to MusicXML (a note's `attack` and `release`) and
        MIDI: a MIDI file's notes keep where they were played while the score
        shows them on the grid
- [x] Deep on demand (`docs/depth-study.md`): the face is the notes, the grid
      and the lanes with something to show; the rest one named door away on the
      panel, remembered from one run to the next
  - [x] A lane for any parameter of the track's chain and rig (Milestones 8 and
        9) beside volume and pan; a folded lane with points in it marked
  - [x] The played starts quantized to the grid in one click, the written notes
        untouched; strength and swing behind an arrow that keeps them
  - [x] The selection's played starts and velocities made more human, by an
        amount, as one undo step; given back to their notation by the command
        that already does it
  - [x] The selection's velocities scaled, offset or drawn as a line in the
        dynamics lane
- [x] A piano roll for fretted instruments (ADR-0487): strings and frets on the
      notes, rows by strings, the position of the hand, technique and strums in the
      ruler, sections and chords as they play, bends drawn and dragged, and every
      lane, the ruler and the score itself folded to a line that still reads

## Milestone 6 - Practice tools

- [x] Metronome with count-in, A-B loop, speed 25-200 %
  - [x] Speed and metronome in the sequencer, the CLI and the app's transport; playback keeps its place in the music when the speed changes (ADR-0024)
  - [x] Count-in and A-B loop in the player and the CLI (ADR-0024)
  - [x] Count-in and A-B loop in the app's transport; the loop keeps its place in the music when the speed changes
- [x] Tuner: pitch detection, microphone input, the app panel, `ghostnote-cli tune` and `listen` (ADR-0028, ADR-0029)
- [x] Practice that users ask for by name
  - [x] The speed in steps of 1 %: the slider, − and + beside it, and the Sound
        menu (Ctrl+Shift+Down and Up)
  - [x] Play, pause and turn pages with a MIDI pedal
    - [x] The map of triggers learned from the pedal, the MIDI input,
          `ghostnote-cli midi-inputs` and `pedal` (ADR-0199)
    - [x] In the app: Sound ▸ MIDI pedal…, to choose the input and learn each
          action; Page Down and Page Up turn the pages
    - [x] A pedal's values move a rig's macro: a controller, pitch bend or
          pressure learned from its movement, a range and an invert, heard
          and never written, `ghostnote-cli pedal --macro` (ADR-0441, ADR-0199)
  - [x] A speed trainer that raises or lowers the speed of the loop pass after pass
    - [x] The schedule, the next pass's song taken as the loop goes back to A,
          and `ghostnote-cli trainer` (ADR-0195)
    - [x] In the app: the speed popup and the Sound menu; marking B goes back to A
  - [x] Named loops, saved with the song
    - [x] The model, the native format, the edit steps `loop` and `unloop`, and
          `--loop-named` for `play` and `trainer` (ADR-0197)
    - [x] In the app: Sound ▸ Saved loops, to choose one, save the A-B loop or
          the selected measures by name, and remove one
  - [x] The measure playback goes to after a repeat, an ending or a sign,
        outlined while the measure before it plays (ADR-0198)
- [x] Percussion in the instrument panel (ADR-0458). Keep imported kits,
      edit strokes from the staff, kit, pads or map, mix families and
      extract them on request.
- [x] One header for the lower panel's tabs, which folds to them (ADR-0488): the
      track and the tools in the same place on every tab, named heights, the
      style of the tabs and of the fold button in Settings, the strings' colours
      and the hand's place on the fretboard
- [x] The Song panel, an outline of the song (ADR-0499): its name on a card, what
      it starts with as music writes it, its sections with what changes in each,
      and an icon with a piece that lights for every panel
- [x] A closed lower panel is its tabs, and the right rail no longer repeats them
      (ADR-0500): icons that say what they open, the count-in's clicks on its
      button, one chip for the track being worked on whose arrows stay where they
      are, and the score's four views drawn on the status bar
- [x] Shorter panels (ADR-0501): larger pan dials, menus without what a drag does,
      one icon for View, and a lower panel that spans the window
- [x] Nine menus that draw what each row does (ADR-0502): the song's own measures as
      the command would leave them, choices drawn in one row, submenus beside the
      list, and rows that keep their menu open
- [x] The fretboard and the keyboard: the caret's track on its instrument's
      neck, or on a keyboard for a track without strings, in the lower panel
      beside the piano roll (Guitar Pro's views, loved by players learning a
      part)
  - [x] As light as the piano roll: drawn from the played notes playback
        already holds, which know their string (see "The piano roll"), as one
        item; drawn again only when the notes sounding change, not every frame
  - [x] The notes sounding lit as they play, the caret's beat while stopped;
        the neck with the track's tuning, capo and frets, and a finger number
        where one is written; the other tracks' notes faint in their hues on
        request
  - [x] A click on a string and fret adds that note to the caret's beat, or
        removes it, heard as it is clicked; one undo step
  - [x] Simple: it opens showing the notes; deep on demand ("Show"): the
        next notes faint before they come, the note names or the scale degrees
        of the key, the key's scale or the chord symbol's notes over the whole
        neck, a left-handed neck; each kept from one run to the next
- [x] Playing along with the song's recording: an audio file (WAV, FLAC, MP3,
      Ogg Vorbis) played with the score, its bars matched to the measures,
      slowed down and looped with it without changing its pitch; only played,
      never recorded or edited, as audio recording and clips stay out of 1.0
      (`docs/SCOPE.md`)
  - [x] As light as playing a file: read from the disk on a worker into a ring
        the audio thread reads without locks, never decoded whole into memory;
        its waveform's peaks worked out once and kept beside it; the stretch's
        cost measured, done by a library whose licence fits AGPL-3.0
        (Signalsmith Stretch, MIT; Rubber Band, GPL-2.0-or-later, compared);
        the memory and processor recorded in `docs/performance.md`
  - [x] Kept with the song: the file referred to by its path and hash, never
        copied into the song, found again when it moves; the points that
        match it to the measures in the model and the native format
        (ADR-0139), each edit one undo step
  - [x] Matched simply: the first downbeat placed by the player and the song's
        tempo map doing the rest; deep on demand: a point at any measure
        dragged onto the waveform, shown in a lane of the lower panel, the
        beats the recording's attacks suggest offered, never imposed
  - [x] Practised with it: the speed, the A-B loop, the speed trainer and the
        count-in acting on the recording as on the score; its volume in the
        mixer, the score's tracks muted or not; a fine tuning of the recording,
        for one not at 440 Hz
  - [x] The recording and its sync points read from Guitar Pro 7-8 files where
        they hold them; `ghostnote-cli play` and `render-audio` with the recording

## Milestone 7 - Distribution

- [x] Installers: MSIX/MSI (Windows), DMG (macOS), AppImage/Flatpak (Linux)
  - [x] Portable packages built and smoke-tested by CI: ZIP (Windows), disk image
        (macOS), tarball (Linux), `ghostnote.py package` (ADR-0048)
  - [x] The app icon on the window, `ghostnote.exe`, the macOS bundle and a Linux
        desktop entry, drawn from its SVG at build time (ADR-0064)
  - [x] An MSI installer (Windows) and an AppImage (Linux), built and
        smoke-tested by CI with `ghostnote.py package --installers` (ADR-0065)
- [x] Packages built with the vcpkg that CI tests, at the manifest's baseline
- [x] Update check: the app asks GitHub at start and from the Help menu whether
      a newer Ghostnote is out, the releases or, while none is published, `main`;
      it tells, never installs (`ghostnote-cli update-check`, ADR-0192)
- [ ] Release automation and 1.0
  - [x] Releases drafted from a version tag: the version checked across the
        sources, a changelog, the packages and their checksums on a draft
        that is published by hand (`ghostnote.py release`, ADR-0138)
  - [ ] Checks before 1.0, besides the features
    - [x] Settle failed worker jobs, discard superseded outcomes and
          reserve the output device before its opening notification
          (ADR-0292).
    - [x] Give each audio export temporary files of its own, so that two
          exports to one file never mix or remove each other's (ADR-0293).
    - [x] Preserve new transport and tone requests across audio callbacks
          and settle trainer handovers before releasing mix targets
          (ADR-0294).
    - [x] Settle every other worker job of the app when it throws or is
          cancelled: saving, exports, sounds, the device, recovery copies
          and page painting (ADR-0295).
    - [ ] The whole app measured under load of every kind: its memory and
          latency, the processor while playing and following, the time to open,
          edit, save and export, on large and huge songs with the piano roll,
          effects and rigs in use; recorded in `docs/performance.md` and kept
          within each milestone's limits (`ghostnote.py usage`)
      - [x] What the resource study of 2026-12-01 could not measure
            (`docs/resource-study/measurements.md`): the release build run
            whole through `scripts/usage.py` at its defaults on a quiet
            machine, the app's scenarios with it (start, each view, idle,
            playing); twenty whole-song transpositions first, which peaked at
            831 MiB in the debug build against 391 MiB recorded
      - [x] What the measurement cannot see yet
            (`docs/resource-study/design-and-measurement-gaps.md`): a keystroke
            from the key to the frame that shows it, as a median and a 95th
            percentile, on one track and on all, idle and playing (DESIGN-5);
            memory, threads and handles over 20 cycles of open, edit, switch
            views, undo and close, flat after the second cycle, on the
            generated songs and on the Guitar Pro corpus (DESIGN-4); wake-ups
            and frames a second while idle, after playback and minimised
            (DESIGN-6). Measured 2026-12-01: the generated songs are not flat,
            memory after the huge song closes grows from 357 to 773 MiB over
            the cycles. Windows CI reproduced allocator retention at a
            smaller scale. The desktop app requests the segment heap to
            reduce it (ADR-0307).
      - [x] Start-up split at four points, from the process to the first
            frame, cold and warm, and measured as a person starts it, with the
            sound of the last session restored
            (`docs/resource-study/startup-and-footprint.md`, START-5, START-2).
            Measured 2026-12-02: loading the window is 63 % to 74 % of the
            start, and a person's cold start loads it 94 ms more slowly than
            the checks' start, not yet explained
      - [x] SFZ libraries as people use them, in the release build: a library
            of mono and stereo WAV and FLAC samples shared by several tracks, a
            sample missing and a change of library; the peak committed and the
            working set recorded apart with the time to load, and the render
            the same before and after (the figures recorded so far are from a
            debug build and a made library; `docs/performance.md`,
            `tests/audio/test_sfz_realistic.cpp`, 2026-12-18)
        - [x] When SFZ loading, budgets or opcodes are next touched, unify
              `SfzRegion` bounds, `SfzTarget` limits and
              `SfzParseBudget`/`SfzBankBudget` (fixing `loadSfzBankBounded`
              ignoring `budget.maxRegions`), and open `SfzRoot` once in
              `SfzBank::open` (`docs/architecture-review.md`, candidate 34)
      - [x] Playback on a real output device: the time from the first Play to
            the first sample out, the longest audio callback against its
            block's time, and the dropouts, idle and while editing, with the
            built-in synthesizer, a SoundFont and an SFZ library (measured
            2026-12-18 in `release` on `Windows Audio / OUT 1-2 (2- BEHRINGER
            UMC 404HD 192k)` @ 44.1 kHz / 441 frames, 10 ms budget: `1.1–8.7 ms`
            first Play to first sample out, `0` overruns across all 27 runs;
            `docs/performance.md`)
    - [ ] The resource study's findings each done, or closed with the
          measurement and the reason recorded (`docs/resource-study/README.md`:
          45 findings in eight areas, none of high impact); each change
          measured before and after as its file says, no setting added
      - [x] The window answers while a song is exported: MusicXML and MIDI
            written on the export queue as PDF is, under 1 ms left on the
            interface thread (UI-1, IO-1: 0.07 ms at most, from 100 to 389 ms
            on the large song; ADR-0238)
      - [x] The track list built once for an edit, not once more for every row
            of the song panel, and the tuning presets parsed once (UI-2: 23
            builds an edit down to 1, the change signal 4.3 to 5.9 ms down to
            0.65 to 0.93 ms on the large song)
      - [x] A muted or soloed-out track costs nothing while it stays silent: a
            note held when it comes back still heard, the offline render the
            same byte for byte (AUDIO-1); a track with no voice sounding
            measured, and skipped if it shows (AUDIO-2: at most 0.08 % of a
            core a track, not skipped; ADR-0222)
      - [x] The views kept laid out bounded by bytes, the budget taken from the
            measured working set of the six "All tracks" views of the large
            song (LAYOUT-2, DESIGN-1): 128 MiB besides the six views, the
            one shown last always kept; the six views of every track held
            idle in 360 MiB of working set instead of 546 (ADR-0242)
      - [x] A view's geometry held once: the pages an edit left alone handed
            back as they are, so they are told apart by address (LAYOUT-1,
            LAYOUT-4); the continuous view's relayout recorded, then stacked
            straight into strips if it shows (LAYOUT-3: every track in strips
            laid out again after a one-note edit in 3.7 to 3.9 ms instead of
            30.7 to 31.5, its view keeping 46.6 MB instead of 102.5; ADR-0245)
        - [x] Before the strips change, one entry to lay out a view on pages
              or strips, shared by the app, the PDF export and `ghostnote-cli`, so
              LAYOUT-3 changes one place (`docs/architecture-review.md`,
              candidate 5); checked on the way: `edit lock-breaks` fitting the
              staff space as the view does (`layoutView()`, ADR-0243;
              `lock-breaks` laid out unfitted and now locks the systems the
              view shows)
        - [x] The geometry held once and the pages an edit left alone handed
              back as the same pages, told apart by address (LAYOUT-1,
              LAYOUT-4; ADR-0244): the six views of every track keep 335.6
              MB instead of 468.6, laying the 20 staves out again after a
              one-note edit takes 1.4 ms instead of 4.5 to 4.8, and telling
              their pages apart 10 to 17 µs instead of 2.1 to 2.4 ms
      - [x] Importing MusicXML frees each part's tree once the part is read,
            the 412 MiB recorded for the huge song taken again (IO-4: 413 to
            181 MiB, ADR-0239); `.mxl` export reserves what compact text needs
            (IO-2: 373 to 222 MiB committed)
      - [x] The SoundFont's cost known before any setting changes: the voices
            sounding on each track recorded over the large song; a change kept
            only if nothing is heard to differ (AUDIO-4: 12.8 voices a guitar
            track, 34 a piano track, 0.29 ms of a core a voice each second;
            fewer voices and linear interpolation change the render, not kept;
            ADR-0240)
      - [x] What the welcome pane does not show made on first use, a step at a
            time, each kept only if the start-up split shows it (START-1)
      - [x] Page textures bounded by the window, a page painted and loaded in
            bands, only if the measurement at 200 % on a high-density screen
            asks for it (PAINT-1, PAINT-2, UI-6, DESIGN-2)
      - [ ] The findings of low impact, each with its measurement first: UI-3
            to UI-5, PAINT-3 to PAINT-6, LAYOUT-5, LAYOUT-6, CORE-1 to CORE-5,
            AUDIO-3, AUDIO-5, IO-3, IO-5, IO-6, START-3, START-4, DESIGN-3
    - [x] The architecture review's candidates each explored, then done or
          closed with the decision recorded (`docs/architecture-review.md`); a
          candidate's figures checked again before it is taken up
      - [x] The `ghostnote-cli` cases as data read by one runner, their output
            compared field by field with a reviewed file, so that a new case
            touches no CMakeLists (candidate 1, the one judged strong)
      - [x] The song's tempo set through `changeTempo` at measure 0, in the app
            and in `ghostnote-cli edit`, so that a tempo change starting the song
            no longer masks it (found while exploring candidate 6)
      - [x] The steps of `ghostnote-cli edit` held by characterization tests
            through `runStep` and `stepForms` before they move (candidate 7)
      - [x] The PDF export checked to lay out the same pages as the view
            (candidate 5, ADR-0171)
      - [x] Candidates 2 to 7 explored on 2026-12-01, each left to the task
            that changes its code: 3 and 4, folded into one, and 6 with volume
            and pan in the lower panel (the piano roll); 5 with LAYOUT-3; 7
            with the chat's tool list; 2 until a measure header attribute is
            added or QML is to receive named values, its smaller step (the
            tuning and the mix at the caret moved to `CaretEditor`) when that
            code is next touched
    - [x] The second pass of the architecture review (2026-12-02, candidates 8
          to 19 of `docs/architecture-review.md`): 8 to 14 done, each in a
          change of its own with its figures; 15 to 18 not started, left to
          what their sections name, 19 rejected
      - [x] Test sources found by their names, and our sources given the
            project's warnings from their targets, `document_set.cpp` among
            them (candidate 8)
      - [x] The app's command line read in one module that tests reach, its
            rules between options in one place (candidate 9)
      - [x] The layout job run by `LayoutMemories`, its rules of reuse tested
            without the window (candidate 10)
      - [x] A text tab's reading options in a module of their own, a change
            made while a read runs no longer lost (candidate 11)
      - [x] The CLI's song file declared and opened one way, its warnings
            kept (candidate 12)
      - [x] Values read from words once in the CLI, and `--measures` meaning
            the same in every subcommand (candidate 13)
      - [x] The READMEs checked against the steps and options the code
            declares (candidate 14, ADR-0264)
    - [x] The third pass of the architecture review, on `ScoreDocument` alone
          (2026-12-02, candidates 20 to 24 of `docs/architecture-review.md`):
          20 done, 23 done in its lighter form, 21 and 22 left to what their
          sections name, 24 rejected for now
      - [x] Which state of the song the pages, the sequence, the recovery
            copy and a save hold, decided in one module: a layout that ended
            after a change of the mix no longer took it away (candidate 20,
            ADR-0284)
      - [x] The recovery copy's clock tested through the document: written a
            while after a change though the edits go on, known by its
            revision, moved with its folder (candidate 23)
    - [x] The fourth pass of the architecture review, on audio export, the
          lower panel and mix changes (2026-12-03, candidates 25 to 30 of
          `docs/architecture-review.md`): 25 and 26 done, 28 the first step of
          volume and pan, 27 and 29 left to what their sections name, 30 after
          1.0
      - [x] The lower panel's time held in one module that its ruler, its grid
            and its lanes read, the cursor on their marks whatever speed plays
            (candidate 25, ADR-0286)
      - [x] One track engine behind the player and the offline renderer, so
            that what is exported is what plays by construction (candidate 26,
            ADR-0287)
    - [ ] The fifth pass of the architecture review, on device lifecycle,
          structural commands, tab closing, SFZ bounds and cross-measure rules
          (2026-12-07, candidates 31 to 37 of `docs/architecture-review.md`):
          31, 32 and 33 done (PRs #504, #505, #507); 34 to 37 explored and
          tied to the tasks that touch their areas
      - [x] Output device lifecycle, worker serialization, disconnect detection
            and queued test-tone intent held in `OutputDeviceSession` behind
            `AudioController`, tested directly against a fake `OutputDevice`
            (candidate 31, ADR-0304)
      - [x] Reversible measure slice capture and restoration moved into
            `Song::takeMeasures` / `Song::restoreMeasures` via opaque
            `RemovedMeasures`, removing both `friend class RemoveMeasures`
            declarations while preserving `std::bad_alloc` atomicity
            (candidate 32, ADR-0306)
      - [x] Deferred tab-close and quit coordination moved out of `Main.qml`
            JavaScript into `DocumentSet`, with Catch2 tests for concurrent
            saves and edit-during-save re-prompting (candidate 33, ADR-0305)
      - [x] Cache `MicrophoneInput::deviceDescription()` in `InputCallback`
            (as `SystemAudio` does, ADR-0122) and add
            `backend_juce/src/microphone_input.cpp` to
            `ghostnote_source_warnings()`; extract a shared JUCE device helper
            only when a third JUCE audio adapter arrives (candidate 36)
      - [x] When measure repeats or cross-barline ties are next touched, unify
            barline-adjacent previous-beat lookup across `entry.cpp`,
            `validation.cpp` and `performance.cpp` (resolving the current
            `MeasureRepeat` tie divergence) and share tuning-aware repeat
            expansion between `entry` and MusicXML export (candidate 35)
    - [ ] The sixth pass of the architecture review, on the readers' finish,
          the formats, publishing files, workers' failures, edit names and
          sound banks (2026-12-08, candidates 38 to 45 of
          `docs/architecture-review.md`): 38 done; 39 to 45 tied to the work
          that touches their code
      - [x] Every reader ends in one finish: the song held to the invariants
            once, what parsing throws named after its format by one rule, no
            reader naming the path (candidate 38, ADR-0360)
      - [x] The formats' extensions, names and readers declared once, with one
            rule for text that is not UTF-8 in the readers' finish (candidates
            39 and 44)
      - [ ] One recipe to publish whole files for io, the recovery copy and the
            PDF, with the saving and recovery work (candidate 40)
      - [ ] A worker job's failure told one way for each kind of job, after
            #504 and the dynamics lane (candidate 41)
      - [x] Edit names declared in core, each with a translation a test
            requires, after the translations in progress (candidate 42)
      - [x] The chain of sound banks stacked by one rule for the CLI and the
            app, when their loading is next changed (candidate 43)
    - [x] Guitar Pro files opened with nothing lost: every symbol and datum a
          `.gp3` to `.gp` file holds compared with what Ghostnote holds after
          import (`ghostnote-cli import --json`), over the self-made corpus and a
          sweep of public files; each warning still given either a task or a
          recorded decision (Ghostnote to Guitar Pro is not needed); MusicXML the
          same way (ADR-0277, ADR-0279)
    - [ ] Accessible: every control named and reached from the keyboard,
          checked with a screen reader on each platform (Narrator, VoiceOver,
          Orca); the themes' contrast checked; colour never the only sign of
          anything
      - [x] First, held by `app.smoke`: every control the window shows has an
            accessible name and takes the keyboard's focus, and one that lacks
            either fails the test, so that new panels keep it from their first
            pull request; the main window's tab order goes as it is read
            (ADR-0235)
      - [ ] Then checked by hand with a screen reader on each platform, and the
            themes' contrast measured (themes, palettes and pages measured and
            verified in `tests/app/test_themes.cpp` and `docs/interface.md`;
            manual screen-reader checks on Narrator, VoiceOver and Orca remain)
  - [ ] 1.0, once these checks pass and every task before Milestone 10,
        including [9A–9E](editor-plan.md), is done unless marked "After 1.0"

## The lab

Ghostnote's packages and costs checked on machines and systems like the
players', by the scripts, CTest and CI that already build, test and measure
it, with no one watching and no agent needed. Added on 2026-12-02 after an
outside study of such a lab, its findings read again against the code
(`docs/lab-study.md`, LAB-1 to LAB-15). Built small: a queue, a service, a
fleet of machines or a simulator only when a need shows, the problem it
solves named first; gem5 left out (`docs/lab-study.md`, section 7). The
packages never need the lab, and the lab never needs an agent.

- [x] Results to trust: `scripts/usage.py`, with which every "as light as" of
      the roadmap is measured, says what went wrong instead of hiding it,
      each case held by a test with a small fake program
  - [x] Every run kept: the runs asked for, done and failed with the reason;
        a scenario with one failed run fails, and so does a selection of
        none (LAB-1, LAB-6, LAB-7)
  - [x] A deadline on every system: a run that hangs stopped with every
        process it started, on Linux and macOS as on Windows, and reported as
        timed out, not as failed (LAB-2)
  - [x] Each counter named for what it measures and where the system gives
        it, one it does not give left empty with the reason, never 0; the
        processor's share said to count one core as 100 % (LAB-4)
  - [x] The programs found where each package installs them, the macOS
        bundle among them, in one place the smoke test and the measurement
        share (LAB-3)
  - [x] The tests' parallelism taken from `CTEST_PARALLEL_LEVEL` when it is
        set (LAB-5)
- [x] The systems and processors Ghostnote is offered for, named in an ADR
      before the packages are checked on them
  - [x] Apple Silicon: a native build wanted, a disk image for each
        processor; tried every week by `apple-silicon.yml` while GitHub's
        arm64 runners take no jobs, the packages on Intel until it passes
        (LAB-10, ADR-0285)
  - [x] The oldest Windows, macOS and Linux distributions offered (LAB-9,
        ADR-0296)
- [x] Costs counted on each pull request, since shared runners are too noisy
      to time (`docs/lab-study.md`, section 6; LAB-13)
  - [x] Callgrind over `ghostnote-cli` workloads of a few seconds each, on a
        release build for Linux in a job of its own: importing each format,
        laying out, sequencing, rendering audio, transposing, `read` and
        `find`; each count taken twice first, and held only if it repeats
  - [x] The counts held by a reviewed file, as the reply bytes are
        (ADR-0234): a rise beyond a margin fails with the functions that
        rose, the file is raised with `--record`, and the commit that raises
        it says why
- [x] The audio thread checked, not only promised (`CONTRIBUTING.md`, rule
      3), and the threads checked for data races, before the first effect of
      Milestone 8 (LAB-12, LAB-15)
  - [x] `Player::render`, which the device's callback calls, run by a test
        with no device under RealtimeSanitizer (Clang 20 or later), with all
        it calls, FluidSynth and the sampler included: an allocation, a lock
        or a system call there fails the test
  - [x] Each block timed against its budget, its frames over the sample
        rate: the median, the 99th percentile and the worst, with the sample
        rate and block size the device gave; counted in slots kept
        beforehand and read off the audio thread, printed by `ghostnote-cli
        play` and the app, read by `usage.py`
  - [x] The tests without a window under ThreadSanitizer, in the same job,
        which needs Clang as RealtimeSanitizer does: the worker pool, the
        layouts and renders it runs, the sample ring and a new player handed
        to the audio thread. The app's tests stay out while Qt is not
        built with it, which would report races that are not there. Brought
        forward on 2026-12-03 from after 1.0 (LAB-15): the effects add
        threads and hand-overs, and the job costs little beside
        RealtimeSanitizer's
- [ ] The packages checked as a person gets them, on the systems the ADR
      names (`docs/lab-study.md`, section 5)
  - [x] The MSI installed on the Windows runner, the app started from where
        it installed, the version before upgraded with the player's settings
        and recent scores kept, and the whole removed; the administrative
        extraction kept for its files (LAB-8)
  - [x] The tarball and the AppImage started on the oldest Linux
        distributions named, in containers on the Linux runner (LAB-9)
  - [ ] macOS built, tested, packaged and smoke-tested on an arm64 runner in
        CI and in the packages, once the weekly run of `apple-silicon.yml`
        passes several weeks in a row (LAB-10, ADR-0285)
  - [x] The graphics backend Qt Quick chose written by the smoke test and in
        `usage`'s report, and the smoke test run once on a real backend where
        the runner gives one, besides `offscreen` (LAB-11)
  - [x] Each package's identity kept with its results: version, system,
        processor, SHA-256
- [ ] After 1.0: what the lab adds only when a need shows, the problem it
      solves named first (`docs/lab-study.md`, section 9)
  - [ ] `usage` under limits of memory and processor (control groups on
        Linux, job objects on Windows): the large song opened in 4 GiB
  - [ ] Physical machines, each recording its GPU, driver and audio device;
        virtual machines from clean images; a server of the lab's own over
        MCP; gem5 for a question about the processor that no measurement on
        a real machine answers

## Security

What a file, a sound bank or a package made by someone else can do to
Ghostnote, and the fixes, from the security study of 2026-12-03
(`docs/security-study.md`, SEC-1 to SEC-21). No memory corruption was found
by reading; a small file can still hold the app or the machine, and a file
can reach another host. The fuzzing The lab left for after 1.0 (LAB-14) is
here, before 1.0, once the budget refuses what is already known. Each task is
held by a test that fails before it. The readers stay in Ghostnote's process
(decided on 2026-12-03): one of their own only if fuzzing finds a crash in a
library underneath that cannot be fixed or bounded (`docs/security-study.md`,
section 6).

- [x] A file reaches no other host (SEC-1, SEC-2)
  - [x] Text from a file or the network shown as plain text, through one
        label component for song, recovery and update texts; QML's network
        limited to what the app needs; `app.smoke` opens a song whose texts
        are markup and checks that nothing is fetched (SEC-1)
  - [x] SFZ samples and includes resolved in one place: no absolute names or
        roots, kept under the bank's folder or its parent, regular files
        only, of a capped size; tests with a path outside, an absolute
        include and, on Linux and macOS, a FIFO (SEC-2)
- [x] A sound bank that cannot hold the app
  - [x] A looping voice wrapped with `fmod`; the step, the pitch opcodes and
        sample rates clamped; numbers that are not finite refused; a test
        renders one block of each such region in time (SEC-9)
  - [x] SFZ preprocessing within a budget of files, bytes and line length,
        the defines sorted once (SEC-7)
  - [x] A limit of samples in each decoder and a byte budget for a bank,
        sample names compared after `lexically_normal` (SEC-8)
- [x] An import budget in `ghostnote_io`, shared by every reader: the file's
      size and each entry's, tracks, staves a track, measures, their product,
      beats and notes; a file past it refused with a `FormatError` that names
      the limit (SEC-5)
  - [x] MIDI: the song ends near its last note, end-of-track ignored on
        tracks without notes (SEC-3)
  - [x] Guitar Pro 6 to 8: the binary reader's limits, notes a beat capped,
        every beat counted against the budget (SEC-4)
  - [x] A zip entry inflated into a buffer that grows, not one of its
        declared size (SEC-5)
- [x] No loop quadratic in what a file sets: Guitar Pro's mix tables, chords,
      automations, fermatas and lyric lines looked up by key; warnings kept by
      key, their line in their location, their number capped; text
      tablature's annotations read with a cursor; each held by a test with a
      time limit (SEC-6)
- [x] Arithmetic a file cannot overflow (SEC-10 to SEC-12)
  - [x] `Fraction` checked, throwing on overflow; MusicXML's `<divisions>`
        and `.ghost`'s denominators bounded (SEC-10)
  - [x] Values bounded before arithmetic, FLAC residuals past 32 bits
        refused, numbers that are not finite refused (SEC-11)
  - [x] Every import checked against the model's rules at its end, so that
        what it gives saves and opens again (SEC-12)
- [x] Every reader fuzzed, guided by coverage, after the budget (SEC-14,
      formerly LAB-14): a libFuzzer target each for Guitar Pro 3-5, GPX,
      Guitar Pro 6 to 8, MusicXML and `.mxl`, MIDI, text tablature, `.ghost`,
      SFZ, WAV and FLAC, built with the `sanitize` preset's sanitizers, each
      with its corpus; minutes on each pull request, longer on a schedule;
      each crash kept as a case of the corpus
- [x] The build pinned and the packages attested, before the first release
  - [x] The AppImage's runtime at a fixed tag, checked by SHA-256 and passed
        with `--runtime-file` (SEC-16)
  - [x] Qt's archives checked against SHA-256 digests kept in
        `install_qt.py`, failing when one is missing or differs (SEC-17)
  - [x] Actions pinned by SHA, with SHA pinning required; CI's Python tools
        from a requirements file with hashes (SEC-19, ADR-0280)
  - [x] Each package's provenance attested by the workflow that builds it,
        verified by the release rehearsal, and how to verify it in
        `SECURITY.md` (SEC-15, ADR-0281)
- [x] FluidSynth's overlay on 2.6.3, refusing SF3 samples that are not Ogg,
      with a check that says when it falls behind vcpkg's port (SEC-13)
- [x] The update dialog's links built, not taken: the release page from the
      repository and the version, the commit checked, the builds of `main`
      limited to pushes (SEC-18)
- [ ] Before 1.0: the packages signed on Windows and macOS, or why not said
      in `SECURITY.md`, as the owner decides (`docs/security-study.md`,
      section 6; SEC-15)
- [ ] With each new surface, from its first pull request (SEC-20, SEC-21)
  - [ ] Each new reader (the play-along's decoders, Neural Amp Modeler
        captures, plugins' presets) with its limits in the budget and a fuzz
        target; a plugin scanned in a process of its own
  - [ ] If a third bounded regular-file reader is added (such as
        `SoundFont::open` non-blocking checks, play-along decoders or `.nam`
        captures), deduplicate the Win32/POSIX bounded regular-file reader
        currently copied in `archive.cpp` and `sfz_path.cpp`
        (`docs/architecture-review.md`, candidate 37)
  - [x] The chat: a song's text sent as the file's content, never as
        instructions; no permission widened by what a tool returns; an API
        key sent only over HTTPS or to the loopback

## Milestone 8 - Mixing effects

Equalisation, compression, reverb, delay and the rest a song built around
guitars needs, inside Ghostnote: the basic functions and the way of working of
FabFilter Pro-Q 4, Pro-C 3 and the best reverbs and delays, in interfaces of
Ghostnote's own, integrated with the app and with each other, and as light as they
can be (`docs/effects-study.md`). Every task keeps to the first two's limits.

- [ ] As light as they can be: measured with `ghostnote.py bench` for each effect and
      `ghostnote.py usage` on the large song with an EQ and a compressor on every
      track and both buses, before and after each task
  - [ ] Zero latency by default; linear phase, lookahead and oversampling only
        when asked, their latency always shown
  - [ ] Nothing computed that does not change the sound: bypassed effects,
        bands at 0 dB and gains at unity skipped; an effect asleep once its
        input and its tail are silent, the tail worked out from its decay
  - [ ] One reverb and one delay for the whole song, on the buses, not one a
        track
  - [ ] The audio thread as it is: nothing allocated or locked, parameters
        handed over without locks, denormals flushed to zero in every block
  - [ ] Displays only while shown: spectra, levels and gain reduction read from
        a ring the audio thread fills, analysed and drawn away from it, stopped
        when hidden
  - [ ] Coefficients worked out when a parameter changes, not every sample; the
        reverb's lines in SIMD lanes
  - [ ] Each effect's processor and memory recorded in `docs/performance.md`
- [ ] Integrated, simple, nothing lost
  - [ ] One look across every effect, in the app's theme and the track's hue:
        one header (bypass, preset, A/B, reset), one decibel scale shared by the
        displays and the meters, one set of knobs; every control named for what
        is heard; windows that scale (the frame, its pull requests and how the
        displays get their data and are painted: ADR-0413)
  - [ ] The display is the interface: the controls float over it, a value typed
        with a double click, the fine step with a modifier
  - [x] The caret's track's chain in the lower panel, beside the piano roll, left
        to right: effects added, removed, reordered and bypassed there, each
        edit heard as it is made (ADR-0413)
  - [x] The track card with a small EQ curve, a gain-reduction meter and its
        sends (ADR-0413, its eleventh pull request), carried into the separate
        Track panel in Milestone 9B
  - [ ] The song keeps them: settings in the model and the native format
        (ADR-0139), each gesture one undo step, presets of Ghostnote's and the
        player's; FabFilter's names, style names and look not used
  - [x] Every parameter can change during the song as volume and pan do
        (ADR-0191, ADR-0342; from `ghostnote-cli` until the chain's
        interface)
  - [x] Each of them as a lane in the lower panel, with no step to enable it
  - [x] `ghostnote-cli` lists, sets and renders them (`render-audio`), so each
        effect is tested headlessly (ADR-0340)
- [ ] Simple first, deep on demand (`docs/depth-study.md`): each effect opens
      on its face and keeps its full control one named door away
  - [ ] The face: a preset from a short list, heard before it is chosen, and up
        to four macros of real parameters (the EQ: low, middle, high, air; the
        compressor: amount, speed, output, mix); hovering over one lights what
        it moves
  - [ ] The full view: the display where everything is edited, as Pro-Q and
        Pro-C work; the band controls pinned where they do not cover the curve
        when the player wants
  - [ ] Expert sections (the compressor's side chain, knee and lookahead, mid
        and side, the EQ's dynamic bands) folded, each marked with a reset when
        it is not at its defaults
  - [x] Presets opened into every setting, saved back or saved as the player's
        own with tags; a chain of effects saved and opened whole too (ADR-0457)
- [x] The chain: effects after a track's sound and before its fader and pan,
      where the drive is (ADR-0203); a reverb bus and a delay bus every track
      sends to; a master chain before the output (ADR-0340)
  - [x] MIDI's reverb send (controller 91) read as the track's send and written;
        the chorus (93), sends that move during the song and what MIDI cannot
        hold told; Guitar Pro 3-5's channel reverb read the same way, its
        chorus, phaser, tremolo and mix-table changes told (ADR-0347)
  - [x] Guitar Pro's master effects told where Ghostnote has the same effect:
        the 3-5 master equalizer and reverb, the 6-8 master compressor, reverb
        and equaliser when on (ADR-0347)
  - [x] A reverb send that changes during the song: a track's reverb and delay
        sends are mix changes like the volume and pan; MIDI controller 91 and
        Guitar Pro 3-5 mix tables keep the movement, MIDI writes it back as
        controller 91 (ADR-0456)
  - [ ] Guitar Pro's master equalizer, compressor and reverb mapped once their
        scales can be checked, and a Guitar Pro writer for them (ADR-0347)
- [ ] The equaliser, working as Pro-Q does
  - [x] Bands added on the curve: a faint preview of the band a click adds, its
        kind chosen by where the click falls (a cut at either end, a shelf
        dragged from an end, a bell elsewhere); a drag for frequency and gain,
        the wheel for width; a small panel beside the selected node (ADR-0424)
  - [x] Bell, low and high shelf, low and high cut from 12 to 48 dB/oct, notch;
        up to 24 bands (ADR-0341; from `ghostnote-cli` until the chain's
        interface)
  - [x] Filters matched to the analog response so they do not cramp near the
        top of the spectrum (Vicanek), on state-variable filters retuned sample
        by sample without zipper noise; minimum phase, zero latency (ADR-0341)
  - [x] The spectrum before and after, while shown; a range that grows while
        dragging; a piano and note names along the frequency axis, a frequency
        typed as "2k" or "A4" (ADR-0424)
  - [x] A band heard alone while its node is held; output gain, and an auto
        gain called an estimate (ADR-0424)
  - [x] A warm character from the saturation's core, off until asked, its
        amount a control of its own (ADR-0412)
  - [ ] Then: proportional Q, a band on the left, right, mid or side, dynamic
        bands, the other tracks' spectra to see where they clash
- [x] The compressor, working as Pro-C does
  - [x] Threshold, ratio up to infinity, attack, release, knee, range, mix and
        makeup with auto gain; feedforward, the gain worked out in decibels from
        a smooth detector (Giannoulis, Massberg and Reiss) (ADR-0343; from
        `ghostnote-cli` until the chain's interface)
  - [x] The input, output and gain reduction scrolling under the controls; the
        transfer curve with the live level on it; one scale for both and the
        meters (ADR-0442)
  - [x] A release that follows the music; a side-chain high-pass, heard on
        demand; stereo link (ADR-0343; heard on demand: ADR-0412)
  - [x] Three or four characters of Ghostnote's own (clean, glue, punch, opto),
        each changing the curve it draws, none sounding like another (ADR-0343)
  - [x] Hold, a short lookahead and 2x oversampling, off until asked, their
        latency reported (ADR-0343)
  - [x] A character from the saturation's core, before or after the
        compression, its drive linked in reverse to the threshold so that one
        move trades compression for saturation (ADR-0412)
- [ ] The saturation, on one core shared with the compressor's and the EQ's
      characters, the drive and the amp
  - [x] The core: an emphasis filter before the shaper and its inverse after,
        gain and bias, a smooth shaper with antiderivative antialiasing (Parker,
        Zavalishin and Le Bivic; Vicanek's x/√(1+x²)), a DC blocker, inside 2x
        oversampling, 4x when asked and when exporting; the drive (ADR-0203)
        moved onto it as its overdrive and distortion (ADR-0344)
  - [x] An oversampling of Ghostnote's own, compared with `juce_dsp`'s before it is
        written: 2x by polyphase half-band filters made of allpasses (as
        Laurent de Soras's HIIR, WTFPL, in `THIRD_PARTY_NOTICES.md` if used), in
        SIMD, a few samples of latency; 4x as two 2x stages; the antiderivative
        antialiasing is what lets 2x be enough where others need 4x or 8x
        (ADR-0344)
  - [x] Checked: the aliasing a sine sweep leaves through the shaper measured
        against an 8x reference; the speed measured with `ghostnote.py bench` beside
        `juce::dsp::Oversampling`; if ours does not clearly win, JUCE's used
        behind an interface of Ghostnote's own, as only `ghostnote_audio_juce` sees
        JUCE (ADR-0002); ours kept, faster and cleaner (ADR-0344)
  - [x] Drive, output and mix, dry and wet mixed inside the oversampled stage
        so they stay in phase; the level matched by default, called an estimate
        (ADR-0344; from `ghostnote-cli` until the chain's interface)
  - [x] Four styles that differ and draw different curves: tube (soft, biased,
        the second harmonic), tape (emphasis, high loss, a head bump), warm (the
        lows driven most), clip (hard, odd harmonics) (ADR-0344)
  - [x] Fuzz, fold and bit crushing after them (ADR-0425)
  - [x] Tone after the shaper; before it, which band saturates (keep the lows,
        neutral, keep the highs) (ADR-0344)
  - [x] Low and high cuts; a dynamics control for a drive that follows the
        level (ADR-0425)
  - [x] The curve with the live input on it and the harmonics it adds; the curve
        dragged to change the amount (ADR-0444)
  - [x] Then: up to three bands, each its own drive and style, split where
        asked, each band soloed or muted (ADR-0425)
  - [x] The bands' splits dragged on the spectrum (ADR-0413, the saturation's
        view; ADR-0465)
- [ ] The reverb, on the reverb bus
  - [x] A feedback delay network of 8 to 16 lines, diffusion before it, slow
        random modulation against metallic ringing, a decay set per frequency
        (Jot), early and late reflections; room, hall and plate (Dattorro)
        (ADR-0345; from `ghostnote-cli` until the chain's interface)
  - [x] Space, decay in seconds, pre-delay in ms or in note values, brightness,
        distance, width, a low and a high cut (ADR-0345)
  - [x] The decay drawn per frequency (`reverbDecay()` gives it, ADR-0345;
        ADR-0446)
  - [x] Checked on clean picked notes, where ringing shows first (ADR-0345)
- [ ] The delay, on the delay bus
  - [x] Its time in note values (straight, dotted, triplet) from the song's
        tempo map, or in ms; feedback; stereo and ping-pong, mono by its
        width; a high-pass and a low-pass in the repeats (ADR-0346; from
        `ghostnote-cli` until the chain's interface)
  - [x] A new time or tempo crossfaded without a click, the echoes kept at
        their pitch; its lines sized for the song's slowest tempo, allocated
        with the chain (ADR-0346)
  - [x] A warm or tape character: saturation and wow in the repeats, a time
        that glides as a tape's does (ADR-0412, section 7)
  - [x] Ducking while the track plays (ADR-0412, section 8)
- [ ] A limiter on the master
  - [x] Ceiling, gain and release (auto release in two stages), a lookahead of
        5 ms that cannot overshoot, the true peak held too, its latency the
        same whatever its values (ADR-0348; from `ghostnote-cli` until the
        chain's interface)
  - [x] At the end of the master it takes the soft limiter's place, a clip at
        full scale left as the last guard; renders make up for the master's
        latency, the clicks delayed as long (ADR-0348)
  - [x] Every export measures its loudness (LUFS) and true peak (dBTP); a
        loudness's gain stops at a true-peak ceiling, `--ceiling` (ADR-0348)
  - [x] The gain reduction and the loudness shown while playing (read while
        playing by `Player::meter()` and `ghostnote-cli meters`, ADR-0386;
        shown with the lower panel's meters, and in the limiter's own view with
        the ceiling dragged on them, ADR-0449)
- [ ] A transient shaper for drums and picked guitars
  - [x] Attack and sustain with no threshold, from a fast and a slow follower
        of the level whose ratio in decibels sets the gain, the same at any
        level; speed, stereo link, an output gain, a mix and a soft limit at
        the output; no latency (ADR-0349; from `ghostnote-cli` until the
        chain's interface)
  - [x] The lows left alone on demand (it shapes the whole band), and the
        clip taken from the saturation's core instead of a soft knee
        (ADR-0412)
  - [x] Its two followers and the gain it asks for shown while playing, the
        attack and the sustain dragged on its response (ADR-0449)
- [ ] Utility and meters, on any track and the master: gain, phase, mono, swap,
      mid/side width and the lows kept mono below a frequency; loudness (LUFS,
      ITU BS.1770), stereo correlation and the spectrum
  - [x] The swap and the lows kept mono below a frequency by a Linkwitz-Riley
        crossover on the side, flat when summed, moved during the song without
        a click (ADR-0386; from `ghostnote-cli` until the chain's interface)
  - [x] Meters of the master, the buses and any track: momentary, short-term
        and integrated loudness, peak and true peak, correlation, a spectrum
        in third octaves and each effect's gain reduction, from a ring the
        audio thread fills only while a meter reads it; `Player::meter()` and
        `ghostnote-cli meters` (ADR-0386)
  - [x] The meters shown in the lower panel (the strip at the end of the
        Effects tab's chain, ADR-0413; the utility's own view too, ADR-0449)
  - [x] Effects console with linked channel strips, returns, stereo meters,
        score navigation, triangular pan controls, independent side racks,
        a collapsible inspector and editable automation for the track mix,
        sends and effect parameters
  - [x] Instrument icons chosen per track and shared across the console,
        inspector and track lists (ADR-0474)
  - [x] A playing style for each plucked track, repeated notes that vary, and
        the track's panel with both and its strings at hand (ADR-0495)
  - [x] Any track played as a person plays it, and the articulations the score
        leaves open chosen by its player (ADR-0513, ADR-0514)
  - [x] The panel at any height: the console, one track and a line of 48 px, the
        inspector in pages, a drawing for every effect, and the song heard
        without its effects (ADR-0484)
- [ ] Multiband dynamics, last: up to three bands whose crossovers sum flat
      (Linkwitz-Riley with allpass compensation), and one depth control for the
      common case
  - [x] Two or three bands split by the utility's crossover, the lows through
        the high crossover's allpass so the bands add up flat, each compressed
        by the compressor's curve and detector, one depth, a gain a band; the
        crossovers, depth and bands change during the song without a click;
        each band's gain reduction in the meters (ADR-0389; from
        `ghostnote-cli` until the chain's interface)
  - [x] Its interface in the app: the bands split by crossovers dragged on the
        spectrum before and after it, each band's gain a handle and its gain
        reduction drawn live, the picked band's knobs and the depth (ADR-0450)

## Milestone 9 - The guitar rig

The sound of the instrument itself, as Guitar Pro 8's pedals and amps give it:
pedals, an amp and a cabinet in each track's chain, saved as the track's sound
and changed during the song (`docs/effects-study.md`). Picked by name in a quick
view, opened as a board of pedals and cables as MOD Desktop's pedalboards are
(`docs/depth-study.md`). Built on Milestone 8's chain and saturation core, every
task keeps to the limits of its first two. What a rig is, where it runs and the order of
the pull requests: ADR-0410, whose pull requests have merged. The interface, what
it still needs headless and its pull requests in order: ADR-0441.

- [ ] As light as a rig can be, on top of Milestone 8's limits
  - [x] Only the tracks whose rig has an amp or a pedal run one; a rig asleep
        once its input is silent and its pedals' and amp's memory of it has run
        out (ADR-0410, section 4)
  - [x] Each pedal's and amp's share of the processor shown on it, and the
        rig's on the track (ADR-0441, section 8): on the board's cards and the
        strip's, measured while the song plays and predicted from the timings
        kept while it is stopped ("about N %", "Not timed yet" when no timing
        exists, never a zero); read only while the Rig tab shows a rig, four
        times a second; a block or the input that clipped lights until it is
        clicked (Sound > Rig > Clear the clip lights); the level block says
        why it is greyed
  - [ ] Light models chosen by default, heavy ones on request
  - [x] A guitar playing several rigs in a song holds only the ones it uses,
        switched without a gap or a click (ADR-0432)
  - [x] The song's processor load and the dropouts counted in the status bar,
        only while the song has a rig and plays (ADR-0441, section 8)
  - [x] A bypassed pedal costs nothing; a parallel path's cost shown when it is
        made
  - [ ] A block that will not fit greyed out with the reason in the "+" menus,
        the bar of blocks and the browser (waits for a per-kind cost before a
        block has a file: `RigTimings` keeps timings by key, so a kind timed
        on this machine could grey it, one never timed cannot), and a control
        in the status bar that opens the list of the song's rigs by cost
  - [x] The board drawn only while it is open, and not at all while playback
        runs with it closed (it already was; counted, and the unused meter
        binding removed, `docs/performance.md`)
  - [x] Saturating blocks in a row (drives, fuzz, the amp of Ghostnote's own)
        sharing one oversampled section, measured and left out: it costs more
        or aliases more than a section for each (ADR-0410, section 4)
- [x] One rig across the quick view, board and free view. Switching views
      preserves the song and its rig. The free view keeps the camera and
      enclosure positions separate from audio routing.
- [ ] The quick view, the default: a rig chosen by name from a short list
      (clean, crunch, lead, metal, bass, acoustic) and from a browser of tags
      (style, gain, processor cost), favourites, recent ones and search, heard
      on the track's own notes before it is chosen; a strip in a fixed order
      (input, pedals, amp, cabinet, after the amp), each block a card with its
      switch and two or three main knobs; the rig's macros at the right; A/B
      between two settings; nothing to wire for a chain in a row; "Edit rig"
      opens the board
  - [x] The Rig tab in the lower panel (ADR-0441): the quick view's strip in its
        five sections from `rigStrip()`, a card's switch, drag, menu and "Open",
        paths as one wider card, "+" per section, the door to the Effects and
        back, an empty state, a rig's equaliser edited as the chain's; the
        chooser from a browser, the macros' face and A/B wait for later slices
  - [x] The macros and the snapshots of a rig on screen (ADR-0441): the macros
        and the trim as knobs beside the strip, the row of snapshots (the caret
        chooses; another is heard in place, used from here or given up; "+",
        rename, store over, clear), a knob turned with one shown written into
        it, and the marks of what moves a value; the assign dialog and the
        lanes wait for later slices
- [ ] The board, as MOD Desktop's pedalboards: the same rig as pedals, amps and
      cabinets on a canvas joined by visible cables, in Ghostnote's own look
  - [x] The board shown (ADR-0441, section 6): "Edit rig" (a button in the tab,
        a door on the paths card, Sound ▸ Rig) opens the rig as small cards in
        the strip's place, the input and the output at its ends, joined by
        cables drawn as one scene-graph item (one line for a mono signal, two
        for a stereo one, a mark where two become one); a card has its
        category's colour and icon, its name, its switch and room for its share
        of the processor and the clip light; a block with a missing file says
        so; the block chosen has its full view under the board; the board is
        one stop of Tab, with Left and Right along the cables, Up and Down
        between paths, Enter, Space and Delete, and a list in running order for
        a screen reader; "Lay out again" forgets the cells the player put
  - [x] Blocks dragged in from a bar at the bottom, a tab per category (drive,
        dynamics, filter and wah, pitch, modulation, delay, reverb, amp,
        cabinet, utility), search and favourites; dragged out to remove them;
        a block dropped on a cable goes into it (ADR-0441, section 6: the
        nearest cable lights and shows the place; dropped on a card, after it;
        one undo step; each edit is also a command in Sound ▸ Rig and the
        palette, and the cable into the rig's output has its own core edit and
        a `ghostnote-cli` form)
  - [x] Parallel paths: one output feeding several inputs, several cables into
        one input mixed, a split and a mix block with their levels and pans; no
        loops; laid out left to right by itself, moved by hand if wanted (a
        cable drawn from an output to an input, a cable taken by its end and
        moved or dropped on nothing, a card dragged to a free cell or onto a
        cable; what the song would refuse is said by the pointer before the
        drop, and Escape gives everything back)
  - [x] The board's gaps after the pointer (ADR-0441, section 6): the reasons
        a drop is refused are core's codes (`RigRefusal`) worded in the
        player's language; the cable into the rig's output taken by its end,
        which shows why it can go nowhere; several blocks chosen with Shift
        and a path around them all; a drag near the edge scrolls the board and
        one on bare ground moves the view; in a low panel with a block's view
        open the bar of blocks folds by itself
  - [x] Each block opened into all its parameters, with its own presets and
        the player's own defaults for it (ADR-0441 slice 23, ADR-0457: the
        effects' presets and A/B in the block's header; "Make it my default")
  - [ ] Audio cables only: what MOD's MIDI and control cables do, Ghostnote does
        with the score's marks, the lanes and the macros
  - [ ] Every gesture one undo step; the board's keys in the command palette;
        the whole board reached from the keyboard
- [ ] Macros: up to 8 named controls on a rig's face, each a list of real
      parameters with a range, inverted if wanted; Ghostnote's rigs ship with gain,
      tone, ambience and level mapped; the board shows and edits their targets;
      hovering over one lights the knobs it moves (in the model, the format,
      the sequencer, `ghostnote-cli`, lanes and snapshots moving them,
      ADR-0434; the face and the assign dialog wait for the interface; a MIDI
      pedal moves a rig's macro in Sound ▸ MIDI pedal…, ADR-0441)
- [ ] One assign dialog: a right click on any knob assigns it to a macro, a
      snapshot, a lane of the lower panel or a MIDI pedal (ADR-0199), with a
      range
- [ ] The rig: a track's sound is its instrument and its chain of pedals, amp
      and cabinet, before the mixing effects
  - [ ] Saved and reused: a rig kept with the song, saved by name, shared
        between songs as a plain file that carries its captures and impulse
        responses (referred to by their hash), no cloud needed; rigs of Ghostnote's
        own for clean, crunch, lead, metal, bass and acoustic, read-only and
        copied with a click; presets for each pedal, the amp and the cabinet too
        (the presets, the designed cabinets and the six rigs with their macros
        and snapshots are in the model, the format and `ghostnote-cli`, ADR-0436,
        ADR-0437; their list and the copy with a click wait for the interface)
  - [x] The player's own rigs as files in a library: a `rigs` folder beside an
        index of names, tags, favourites, recents and each file's size and date,
        so that listing opens none that did not change; saving a rig, or a
        built-in one as a copy, with its files, rename, remove, tags
        (`rigs --library`, ADR-0441)
  - [x] The browser of rigs in the Rig tab (ADR-0441, section 4): one list of
        Ghostnote's six and the player's own, searched and filtered by style,
        gain, cost, favourites and recent; moving hears each rig on the track
        (the audition), Enter chooses in one step, Escape and every other way
        out give the song's rig back; Listen with the song stopped; Save to my
        rigs, Open rig..., a dropped `.ghostrig`, and rename, tags, favourite
        and remove in a row's menu
  - [x] Captures and cabinets in the window (ADR-0441, section 7): a `.nam` or a
        response chosen or dropped is read, hashed, checked and described on
        one worker and put in as one step; the capture's view with its author,
        licence, gear, tone, sizes and why, the cabinet's with each response,
        its curve and the mix, "Missing: name" with Find..., and the name,
        author and licence edited
  - [ ] Changed during the song, as a sound change is (ADR-0208): a rig chosen
        at the caret, heard from there, named above the staff (in the model,
        the format, the score, playback and `ghostnote-cli`, ADR-0432; the
        caret's command waits for the interface)
  - [ ] Snapshots: up to 8 a rig, each the switches and values that differ,
        switched without a gap and keeping the tails; a changed knob marked,
        saved into the snapshot or reverted by command; a sound change in the
        score names a rig and a snapshot, the heavier change of rig shown as
        such (the model, the format, the score, playback and `ghostnote-cli`,
        ADR-0434; the marks on a changed knob, written into the snapshot as it
        is turned (ADR-0441, section 5), the commands to revert it or give it
        to the rig and the caret's command wait for the interface)
  - [x] Stable identifiers for blocks, parameters, macros and snapshots, so a
        rig edited or updated keeps the song's sound changes and lanes pointing
        at the right thing (ADR-0410, section 2)
  - [x] The level into the rig matched to what its amp and captures were made
        for, whatever the instrument's loudness; a clip or a mismatch said
        (matched, clips counted by block and the probe's limit told, in playback,
        `ghostnote-cli` and the window, ADR-0410 section 12, ADR-0448)
  - [x] Guitar Pro's pedals and amps read where the file holds them and Ghostnote
        has the same, into the same rig the board shows, the rest told (ADR-0433;
        the sounds a Sound automation switches to wait for the rig changes)
- [x] A gate for high-gain guitars: threshold with hysteresis, floor, attack,
      hold and release, a trigger filtered to the pick's attack; or opened by
      the score's own notes, which no noise can fool (ADR-0427)
- [x] Drives on the saturation core: overdrive and distortion (the drive,
      ADR-0203), fuzz (ADR-0411)
- [x] Wahs: one filter swept by the pedal's position
  - [x] Wah marks, open and closed, in the model and kept by the native format,
        drawn, set at the caret, read from Guitar Pro files and MusicXML, and
        a lane for a rig's parameters (ADR-0429)
  - [x] A wah moved by those marks or by hand; an auto-wah opened by each note
        or by the level (ADR-0431)
- [x] Pitch made note by note, without latency or artefacts on chords: an octave
      below, and a whammy pedal the score's whammy bar can move (ADR-0410,
      section 7)
- [x] A volume pedal moved during the song, and a compressor pedal among the
      compressor's settings (ADR-0430)
- [x] Modulation: chorus, tremolo, phaser (a vibe among its settings) and
      flanger, their rates in note values from the tempo map; a rotary speaker
      for organ parts (ADR-0426, ADR-0428)
- [x] An amp of Ghostnote's own: the saturation core in two or three stages with
      filters between them and a tone stack (gain, bass, middle, treble,
      presence, master); light enough for every track, the choice when the
      processor is short (ADR-0416)
- [ ] Captures of real amps and pedals (Neural Amp Modeler): `.nam` files, a
      neural network that copies what an amp at fixed settings does to the
      guitar's signal, played by NeuralAmpModelerCore (MIT licence, recorded in
      `THIRD_PARTY_NOTICES.md`); the community shares thousands (TONE3000)
  - [x] Measured first (`tools/nam-bench`, `docs/performance.md`, ADR-0212):
        on one core at 48 kHz a Standard takes about 8 %, an A2-Full the same,
        an A2-Lite about 2 %, a Nano 2 % and a Feather 3 %; nothing is
        allocated once a model is prepared; the trainer now writes an A2-Lite
        and an A2-Full together in one file
  - [ ] Measured again on an idle machine and on the reference machine (the
        first figures were taken under other builds' load, good to about
        20 %), then inside Ghostnote's chain on its own songs (done idle and
        inside the chain, on a guitar note; corpus songs `guitar-techniques.gp`
        and `rig-chain.gp` benchmarked in `tests/bench/bench_captures.cpp` and
        recorded in `docs/performance.md` on the reference machine, under
        background CPU load — an idle reference-machine rerun is left)
  - [x] Light first (ADR-0212): A2-Lite by default; one door deeper a single
        "Quality" control (Automatic, Light, Full), Automatic playing Full on
        as many tracks as a processor budget timed once on the player's
        machine allows (headless: `rig-probe`, `rigs --costs`; the app times
        the blocks of the song's rigs when nothing plays and keeps them with
        its settings, `RigTimings`, ADR-0441); Full when exporting; a
        choice the player makes kept with the song; a capture asleep in
        silence; run only on the tracks whose rig has one
  - [x] Off the audio thread: a capture loaded, prepared for the largest
        block and given its size on a worker and handed over ready, the old
        one freed there; the audio thread only calls `process()`; files that
        swap their network while playing (`SlimmableWavenet`) not played
  - [x] A song played at a rate other than the capture's (48 kHz) resampled
        around it (r8brain-free-src, MIT, about 0.25 % of a core a track);
        never oversampled, as the capture learnt its amp at that rate
  - [ ] A capture holds its knobs where they were when it was made: a tone
        stack before and after it, and the capture's own name, author and
        settings shown
  - [x] Kilobytes each (about 135 KiB deflated for both A2 sizes): 34
        included in the packages, published by their authors under MIT; each
        one's author and licence shown, the player's own files loaded from disk
        (ADR-0521)
- [ ] A cabinet: impulse responses loaded from WAV files of any rate and length,
      trimmed to what is heard (a cabinet is mostly in its first 10-20 ms),
      convolved outside the oversampling; a few of Ghostnote's own included, one
      made for the included clean guitar; each one's author and licence shown
  - [x] A convolution of Ghostnote's own, compared with `juce::dsp::Convolution`
        before it is written: the first partition direct, in SIMD, with no
        latency, the rest in FFT partitions; a fast FFT whose licence fits
        (pffft, BSD-like, in `THIRD_PARTY_NOTICES.md`), as JUCE's own FFT is
        slow on Windows and Linux without Intel's IPP
  - [x] Nothing done twice: two microphones' impulse responses summed into one
        when loaded (a convolution is linear, so the sound is the same at half
        the cost); an impulse response's spectra worked out once and shared by
        every track that uses it; a mono guitar convolved once; nothing
        computed in silence
  - [x] Loaded, resampled and transformed on a worker and handed to the audio
        thread without locks; one changed during the song (a snapshot, a rig)
        crossfaded over a few milliseconds, two convolutions running only
        during the fade
  - [x] Checked: the output compared sample by sample with direct convolution,
        the exact reference, at every partition and block size; the speed
        measured with `ghostnote.py bench` beside `juce::dsp::Convolution`; if ours
        does not clearly win, JUCE's used behind an interface of Ghostnote's own
        (ADR-0002)
- [ ] After 1.0: a spring reverb (dispersive allpass chains), once patent
      US8391504 is checked; it waits on that check, not on code, so 1.0 does
      not wait on it

## The chat

A panel at the right where the player asks in words and an agent they choose
does it in Ghostnote: Claude Code, Codex, Gemini CLI, OpenCode, a model on their
own machine or a key of their own. It knows where the caret is and what is
shown, and it reads, edits, plays and shows the score through Ghostnote's own
tools, the steps of `ghostnote-cli edit`, each turn one undo step. Ghostnote serves
the tools over MCP from the open song and hosts the agents over ACP; local
models and API keys go through a loop of its own. Added to 1.0 on 2026-12-01
(`docs/SCOPE.md`), after a look at the music programs that already have
servers of tools, at the two protocols and at what keeps the tokens down
(`docs/chat-study.md`). Every task keeps to the first two's limits. Where its
code lives, the eight tools, how an edit lands, what is allowed and the order
of its twenty pull requests are in ADR-0452.

- [x] Few tokens: what Ghostnote sends held to its limits by tests, and recorded
      (`docs/chat-study.md`, section 5)
  - [x] At most eight tools, their whole definition under 4 KB; the grammar
        of the edit steps a resource read on demand, by section, never in the
        definitions
  - [x] Each message's context a header under 300 bytes (the song, the track
        and staff, the caret's measure and beat, the selection, the view); the
        song's summary under 1 KB with the first message and again only when
        it changes; the whole song only when the player widens the context to
        it
  - [x] Measures read in the compact notation of `ghostnote-cli read` (below);
        JSON only when asked
  - [x] A tool's reply under 4 KB by default, saying how much more there is,
        with a cursor; up to 32 KB when asked; an edit replies with what
        changed (measures, issues raised or cleared, the undo step's name),
        never with the song
  - [x] One call for one intention: many steps in one `edit`, applied as one
        undo step; several tracks and a range in one `read`; `find` filters in
        Ghostnote and sends the matches only
  - [x] The tool list and Ghostnote's instructions the same byte for byte from one
        turn to the next (no clock, no counts, a fixed order), so the
        providers' prompt caches hit; what changes goes after them
  - [x] A set of tasks replayed in the tests (write four measures, a drum
        fill, transpose a section, change a tuning, explain a passage, clear a
        validation issue): the bytes sent and the tool calls of each recorded
        in `docs/performance.md`; a change that raises them says why
- [ ] Fast, and nothing while it is not used: measured with `ghostnote.py usage`
      and recorded in `docs/performance.md`
  - [ ] The chat closed: no QML of it loaded, no thread, no process, no socket;
        memory and start-up as before
  - [ ] The chat open and idle: no timer and no polling, the song's changes
        reaching the context through the document's signals; the panel open in
        under 100 ms and under 20 MB besides the agent's own process; the
        agent started at the first message and stopped after ten idle minutes
  - [ ] A read under 5 ms on the large song (release build); an edit costing
        what the same edit typed costs, one undo step, one layout and one
        sequence; the relay of `ghostnote-cli mcp` under 1 ms a call; nothing of
        the chat on the audio thread
  - [x] The answer appended as it streams, at most once a frame; the score
        laid out only when an edit lands; a long chat drawing only the messages
        in view
- [x] `ghostnote-cli` ready for agents, before the chat's tools are built on
      it, since `read`, `edit`, `find` and `ghostnote-cli mcp --in FILE` are
      the command line in another wrapper: every failure said so that the
      call can be put right, every name it takes listed, the song read by
      range in few bytes, and every command of the app reached by a step.
      Seen on 2026-12-01: `new --track guitar` failed with a line of text
      under `--json`, naming no preset; `dump --json` spends about 400 bytes a
      measure and track, `edit --help` 5 KB at once, and `edit --json`
      replies with the song's summary
  - [x] With `--json`, a failure one JSON object too, `{"error": {"message",
        "hint", "valid"}}`, with the same exit codes; a name not known (a
        preset, a tuning, a key, a step's word) answered with the names
        allowed or the command that lists them, a wrong step with its right
        form (ADR-0230)
  - [x] Every name a command takes listed by a command: the instrument
        presets beside `tunings` (`instruments`, `keys`, `font --glyphs`;
        ADR-0230)
  - [x] `read <FILE> [--measures FIRST LAST] [--tracks T...]`: measures in a
        compact notation, one line per measure and staff in the terms of the
        edit steps, at most a third of the bytes of `dump --json` for the same
        measures, and written back by `edit` to the same song (an ADR);
        `find <FILE>` filtering notes, techniques, sections and issues in
        Ghostnote and printing the matches only (the `write` step; ADR-0231)
  - [x] `edit --help [SECTION]`: the steps' grammar by section (the song,
        measures, notes, techniques, the caret...), drawn from the steps'
        table; with no section, the sections named first; `edit --json` able
        to reply with what changed alone (the measures, the issues raised or
        cleared, the undo step's name) (`edit --changes`; ADR-0232)
  - [x] Every command of the app reached by a step of `ghostnote-cli edit` or
        named in a list of those that need the window (playing, the view,
        files), held by a test, so that a panel's new command comes with its
        step (`ghostnote-cli app-commands`; ADR-0233)
  - [x] The bytes of `read`, `find`, `edit`'s reply and the help held by the
        tests under the limits of "Few tokens"; a change that raises them
        says why (pages of 4 KB with a cursor, `tests/cli/reply_bytes.py`;
        ADR-0234)
- [x] Ghostnote's tools over MCP (the revisions 2025-11-25 and 2026-07-28 on
      one connection, ADR-0452), served by the app on the song the player sees
  - [x] The tools: `context` (the caret, the selection, the song's summary),
        `read` (as `ghostnote-cli read`), `edit` (the steps of `ghostnote-cli
        edit`, parsed by `ghostnote_steps`), `find` (as `ghostnote-cli
        find`: notes, techniques, sections, issues),
        `play` (play, stop, loop, speed), `view` (a measure, a track, a view
        shown), `render` (an image of measures, only on request) and `file`
        (save, export, open; always asking)
  - [x] The tool list built from the steps' declarations, so a new step of
        `ghostnote-cli edit` reaches the chat with no code of its own; a wrong
        step answered with the parser's message, naming the right form
    - [x] First, each step of `ghostnote-cli edit` declared in one place, its form,
          what it reads and what it runs, where the app may use it
          (`docs/architecture-review.md`, candidate 7): a row each in the
          table of `ghostnote_steps`, which the app links when it first runs
          steps (ADR-0218)
  - [x] `ghostnote-cli mcp`: over standard input and output, a relay to the
        running app through a local socket with a token, for the agents that
        only take a server they start (every ACP agent does); with `--in
        FILE`, the same tools on a file, for the tests and for agents run
        outside Ghostnote
  - [x] The library chosen after trying cxxmcp, mcpp, cpp-mcp and gopher-mcp
        (licence fit for AGPL-3.0, maturity, size), or JSON-RPC of Ghostnote's own
        over the JSON it already reads if they cost more than they give (an
        ADR)
  - [x] Reached from outside (Claude Desktop, an agent in a terminal) only
        when the player turns it on, on the local socket, with a token; no
        server on the loopback (ADR-0452)
- [x] Agents hosted over ACP, JSON-RPC over the agent's standard input and
      output (`QProcess`), with no SDK
  - [x] Initialise, a session with Ghostnote's MCP server, prompts, the answer
        streamed, permission asked, cancel; a chat resumed where the agent
        allows it
  - [x] The registry's agents offered when installed: Claude Code (through
        `claude-agent-acp`), Codex, Gemini CLI, OpenCode; one that is missing
        named with how to install it, nothing installed by Ghostnote
  - [x] Sign-in left to each agent's CLI, as "use the CLI's sign-in"; no
        secrets of these kept by Ghostnote
  - [x] Ghostnote's tools offered and nothing else: whatever an agent asks to do
        outside them (a command, a file written) asks the player and is
        refused by default
- [x] Local models and API keys through a loop of Ghostnote's own, the OpenAI chat
      API with tools, over the network code of the update check (ADR-0192)
  - [x] Ollama, LM Studio and llama.cpp's server found on the machine and
        their models listed; any server of that API given by its address
  - [x] A key for a provider's API kept in the system's keychain (Windows'
        Credential Manager, macOS' Keychain, the Secret Service), never in the
        settings or the song
  - [x] The loop: the tool calls run, their replies sent, until the answer or
        a limit of tool calls a turn; streamed; stopped at any time
  - [x] Made for small models: the context window read from the server, the
        history trimmed to it, the oldest tool replies shortened first
- [x] The chat panel, opened from the strip of panels (`docs/chat-study.md`,
      section 7)
  - [x] A header with the agent picker, a new chat and the history; chats kept
        as text in the app's data, never in the song
  - [x] The chip of what goes with the message, removed or widened to the
        track or the song with a click; `@` naming a place or a track
        (`@m12-16`, `@Bass`, `@Chorus`)
  - [x] Each action of the agent one line with its undo, its calls unfolded
        on request; the measures it changed lit in the score; each turn one
        undo step named after the request, undone whole
  - [x] Permissions asked in the chat: allow once, always in this chat, deny;
        reading never asks; saving, exporting and opening files always ask
  - [x] Deep on demand (`docs/interface.md`, principle 6): the tokens and the
        cost of each turn where the agent reports them, the bytes sent, the
        model, each tool's permission, the player's own instructions, the
        address for outside agents
  - [x] From the command palette, a sentence that is no command offers "Ask in
        the chat"; every action of the panel in the palette, with keys
- [x] Safe and private: nothing leaves the machine until the player picks an
      agent and writes, and then only what the chip shows, the panel naming
      where it goes; a turn that fails leaves the song as it was; no telemetry,
      no account, no server of Ghostnote's
- [x] Tested with no network: a fake ACP agent and a fake server of the OpenAI
      chat API replaying recorded turns; the MCP tools through `ghostnote-cli mcp
      --in FILE` in CTest; the panel in the app's smoke test

## Milestone 9A - Performance and stability

Keep the score visible during edits and measure the time until a player can
work. Start with the [reported problems and baselines](editor-plan.md#9a-performance-and-stability).

- [x] [PS-01](editor-plan.md#ps-01-keep-staves-visible-when-metadata-changes) Keep staves visible when metadata changes
- [ ] [PS-02](editor-plan.md#ps-02-establish-timing-and-memory-baselines) Establish timing and memory baselines
- [x] [PS-03](editor-plan.md#ps-03-reduce-time-to-the-first-usable-window) Reduce time to the first usable window
- [x] [PS-04](editor-plan.md#ps-04-make-the-tuner-responsive-on-first-use) Make the tuner responsive on first use
- [ ] [PS-05](editor-plan.md#ps-05-shorten-the-wait-for-a-detached-panel) Shorten the wait for a detached panel
- [x] [PS-06](editor-plan.md#ps-06-stop-transient-scrollbars-in-tracks) Stop transient scrollbars in Tracks
- [x] [PS-07](editor-plan.md#ps-07-keep-long-menus-and-submenus-reachable) Keep long menus and submenus reachable
- [ ] [PS-08](editor-plan.md#ps-08-keep-note-entry-and-navigation-responsive) Keep note entry and navigation responsive

## Milestone 9B - Interface and usability

Give the score more room and make the controls easy to find. See the
[window and settings plan](editor-plan.md#9b-interface-and-usability).

- [x] Preview pending changes in menus and dialogs and size short fields to their values.

- [x] [UX-01](editor-plan.md#ux-01-reclaim-the-left-end-of-the-command-bar) Reclaim the left end of the command bar
- [x] [UX-02](editor-plan.md#ux-02-separate-song-and-track) Separate Song and Track
- [x] [UX-03](editor-plan.md#ux-03-unify-the-controls-for-a-selected-track) Unify the controls for a selected track
- [x] [UX-04](editor-plan.md#ux-04-make-track-rows-compact-and-resizable) Make track rows compact and resizable
- [x] [UX-05](editor-plan.md#ux-05-give-the-master-a-fixed-place) Give the master a fixed place
- [x] [UX-06](editor-plan.md#ux-06-test-a-meter-behind-the-volume-slider) Test a meter behind the volume slider
- [x] [UX-07](editor-plan.md#ux-07-apply-the-chosen-volume-control) Apply the chosen volume control
- [x] Editable mix readouts and track names at different mixer widths, with
      optional short names stored in the song (ADR-0460)
- [x] [UX-08](editor-plan.md#ux-08-make-the-lower-panel-easy-to-open-and-size) Make the lower panel easy to open and size
- [x] [UX-09](editor-plan.md#ux-09-put-score-orientation-beside-view-and-zoom) Put score orientation beside view and zoom
- [x] [UX-10](editor-plan.md#ux-10-match-the-pointer-to-the-action) Match the pointer to the action
- [x] [UX-11](editor-plan.md#ux-11-distinguish-the-active-theme-in-search) Distinguish the active theme in search
- [x] [UX-12](editor-plan.md#ux-12-open-preferences-from-a-single-command) Open preferences from a single command
- [x] [UX-13](editor-plan.md#ux-13-make-preferences-searchable) Make preferences searchable
- [x] [UX-14](editor-plan.md#ux-14-organise-appearance-and-editing-preferences) Organise appearance and editing preferences
- [x] [UX-15](editor-plan.md#ux-15-organise-playback-and-file-preferences) Organise playback and file preferences
- [x] [UX-16](editor-plan.md#ux-16-make-the-tuner-readable-at-playing-distance) Make the tuner readable at playing distance
- [x] [UX-17](editor-plan.md#ux-17-clarify-labels-and-help-throughout-the-window) Clarify labels and help throughout the window
- [x] [UX-18](editor-plan.md#ux-18-make-messages-actionable) Make messages actionable

## Milestone 9C - Intuitive score editing

Let a player edit what they see and hear the selected passage. See the
[score and tempo plan](editor-plan.md#9c-intuitive-score-editing).

- [x] [SE-01](editor-plan.md#se-01-show-select-and-write-as-distinct-tools) Show Select and Write as distinct tools
- [x] [SE-02](editor-plan.md#se-02-explain-replace-and-insert-at-the-point-of-entry) Explain Replace and Insert at the point of entry
- [x] [SE-03](editor-plan.md#se-03-add-r-as-a-shortcut-for-a-rest) Add R as a shortcut for a rest
- [x] [SE-04](editor-plan.md#se-04-select-notes-and-open-their-properties) Select notes and open their properties
- [x] [SE-05](editor-plan.md#se-05-preview-and-change-pitch-by-vertical-drag) Preview and change pitch by vertical drag
- [x] [SE-06](editor-plan.md#se-06-move-a-note-in-time-by-horizontal-drag) Move a note in time by horizontal drag
- [x] [SE-07](editor-plan.md#se-07-select-a-range-from-the-measure-numbers) Select a range from the measure numbers
- [x] [SE-08](editor-plan.md#se-08-duplicate-by-dragging-a-copy) Duplicate by dragging a copy
- [x] [SE-09](editor-plan.md#se-09-play-and-adjust-a-loop-from-the-selection) Play and adjust a loop from the selection
- [x] [SE-10](editor-plan.md#se-10-drag-a-barline-to-change-measure-width) Drag a barline to change measure width
- [x] [SE-11](editor-plan.md#se-11-pan-and-zoom-around-the-pointer) Pan and zoom around the pointer
- [x] [SE-12](editor-plan.md#se-12-edit-metadata-where-it-is-printed) Edit metadata where it is printed
- [x] [SE-13](editor-plan.md#se-13-extend-a-song-when-writing-reaches-the-end) Extend a song when writing reaches the end
- [x] [SE-14](editor-plan.md#se-14-show-how-much-time-a-voice-has-left) Show how much time a voice has left
- [x] [SE-15](editor-plan.md#se-15-complete-a-gap-with-rests) Complete a gap with rests
- [x] [SE-16](editor-plan.md#se-16-insert-or-duplicate-several-measures) Insert or duplicate several measures
- [x] [SE-17](editor-plan.md#se-17-turn-a-selected-passage-into-a-section) Turn a selected passage into a section
- [x] [SE-18](editor-plan.md#se-18-group-writing-tools-on-the-left) Group writing tools on the left
- [x] [SE-19](editor-plan.md#se-19-expose-measure-and-structure-commands) Expose measure and structure commands
- [x] [SE-20](editor-plan.md#se-20-give-each-tuplet-a-musical-icon) Give each tuplet a musical icon
- [x] [SE-21](editor-plan.md#se-21-control-rhythm-on-tablature-per-track) Control rhythm on tablature per track
- [x] [SE-22](editor-plan.md#se-22-open-the-written-tempo-map-from-bpm) Open the written tempo map from BPM
- [x] [SE-23](editor-plan.md#se-23-edit-tempo-points-precisely) Edit tempo points precisely
- [x] [SE-24](editor-plan.md#se-24-draw-and-hear-gradual-tempo-changes) Draw and hear gradual tempo changes
- [x] Configure the transport timeline and entry tools, edit voice dynamics
      and use a zoomable written tempo map with a separate seek ruler.

## Milestone 9D - Instruments and templates

Start a song from an instrument, an ensemble or a personal setup. See the
[instrument and template plan](editor-plan.md#9d-instruments-and-templates).

- [x] [IT-01](editor-plan.md#it-01-group-the-instrument-catalogue-by-family) Group the instrument catalogue by family
- [x] [IT-02](editor-plan.md#it-02-open-add-track-from-the-track-list) Open Add track from the track list
- [x] [IT-03](editor-plan.md#it-03-preview-and-configure-a-new-instrument) Preview and configure a new instrument
- [x] Add track as one window: families with drawings, one search over
      instruments, tunings and General MIDI sounds, a live sample of the track,
      several tracks in a row and a button on the command bar (ADR-0485)
- [ ] [IT-04](editor-plan.md#it-04-personalise-a-track-in-either-panel) Personalise a track in either panel
- [x] [IT-05](editor-plan.md#it-05-filter-tuning-presets-by-instrument) Filter tuning presets by instrument
- [x] [IT-06](editor-plan.md#it-06-edit-open-strings-individually) Edit open strings individually
- [ ] [IT-07](editor-plan.md#it-07-handle-string-count-and-tuning-scope) Handle string count and tuning scope
- [x] [IT-08](editor-plan.md#it-08-explain-and-preview-the-two-retuning-choices) Explain and preview the two retuning choices
- [x] [IT-09](editor-plan.md#it-09-save-personal-tunings) Save personal tunings
- [x] [IT-10](editor-plan.md#it-10-define-what-a-song-template-carries) Define what a song template carries
- [x] [IT-11](editor-plan.md#it-11-create-songs-from-built-in-templates) Create songs from built-in templates
- [x] [IT-12](editor-plan.md#it-12-save-and-manage-personal-templates) Save and manage personal templates

## Milestone 9E - Chord explorer and harmony

Build a chord, find playable shapes, recognise notes and write the result.
See the [chord plan](editor-plan.md#9e-chord-explorer-and-harmony).

- [x] [CH-01](editor-plan.md#ch-01-describe-a-chord-independently-of-a-fingering) Describe a chord independently of a fingering
- [x] [CH-02](editor-plan.md#ch-02-find-and-build-a-chord-by-name) Find and build a chord by name
- [x] [CH-03](editor-plan.md#ch-03-resolve-the-instrument-at-the-target-measure) Resolve the instrument at the target measure
- [x] [CH-04](editor-plan.md#ch-04-define-the-filters-for-playable-shapes) Define the filters for playable shapes
- [x] [CH-05](editor-plan.md#ch-05-reject-impossible-fingerings) Reject impossible fingerings
- [x] [CH-06](editor-plan.md#ch-06-bound-the-search-and-remove-duplicates) Bound the search and remove duplicates
- [x] [CH-07](editor-plan.md#ch-07-rank-shapes-for-the-player-and-the-passage) Rank shapes for the player and the passage
- [x] [CH-08](editor-plan.md#ch-08-browse-and-audition-several-positions) Browse and audition several positions
- [x] [CH-09](editor-plan.md#ch-09-identify-chords-in-selected-notes) Identify chords in selected notes
- [x] [CH-10](editor-plan.md#ch-10-search-backwards-from-a-shape) Search backwards from a shape
- [x] [CH-11](editor-plan.md#ch-11-insert-a-symbol-or-diagram) Insert a symbol or diagram
- [x] [CH-12](editor-plan.md#ch-12-write-a-chord-as-sounding-notes) Write a chord as sounding notes
- [x] [CH-13](editor-plan.md#ch-13-apply-a-strum-or-arpeggio) Apply a strum or arpeggio
- [x] [CH-14](editor-plan.md#ch-14-keep-favourite-chords-and-personal-libraries) Keep favourite chords and personal libraries
- [ ] [CH-15](editor-plan.md#ch-15-verify-the-complete-writing-workflow) Verify the complete writing workflow

## Milestone 9F - Sampled libraries: SFZ in full and Decent Sampler

The free libraries a player can download, heard as their makers meant: pianos,
orchestras and drum kits written in SFZ, not only guitars, and the presets
made for Decent Sampler, all through Ghostnote's one sampler. The decisions,
what each format's words become and the order of the pull requests:
[ADR-0473](adr/0473-sampled-libraries-sfz-in-full-and-decent-sampler.md).
Every task records how many regions of the reference libraries are played
whole before and after it; the libraries themselves never enter the
repository. Every reader is bounded and fuzzed from its first pull request.

### Measure, and make room for a second format

- [ ] **SL-01** Count the regions played whole. `ghostnote-cli` reports, for
      an instrument, how many regions play as written and, for each opcode
      not played, how many regions it touches. A sweep prints one table for a
      folder of libraries. Name the reference set and commit its totals.
- [ ] **SL-24** Count idle opcodes apart: one that changes nothing at the
      standing controller values (a vibrato on a wheel at rest) counts as
      played and is reported by name. The first sweep found 0.4 % of the
      reference set's regions played whole without this.
- [ ] **SL-27** Includes as libraries write them: the budget counts the
      files a program reaches apart from its `#include` lines, each file read
      once, so the full drum kits of the reference set open.
- [ ] **SL-02** One sampler, several readers. The region and the bank take
      names of their own, apart from the SFZ text. A bank loads from a
      folder, an archive or recordings in memory through one interface, with
      the decoder passed in and the budgets in one place. No change in sound:
      the renders of the tests are identical before and after.
- [ ] **SL-03** `ghostnote-cli instrument FILE` and `--instrument
      [PLACE=]FILE` replace `sfz` and `--sfz`; the app says "sampled
      instrument". No alias is kept.
- [ ] **SL-04** A sampled instrument named by one track (with RSE-07): the
      library's name and the preset's path, never a path of the machine;
      saved in the native format; an edit step and one undo step; the player
      and the renderer resolve it alike. A song opened without the library
      keeps the choice, plays through the place below and says so.

### SFZ in full

- [ ] **SL-05** Stereo. A stereo sample stays stereo when its channels
      differ (done, ADR-0507); `pan`, `width`, `position`. A library with
      neither keeps the mono voice at its cost of today, measured.
- [ ] **SL-06** Samples kept at the width they were recorded, 16-bit or
      float, the budget counted in bytes as kept (done, ADR-0473). Measure
      each reference library's size and the peak while it opens, and decide
      from the figures whether streaming from disk (SL-23) is needed before
      1.0.
- [ ] **SL-07** Filters: `fil_type`, `cutoff`, `resonance`, key and velocity
      tracking, the filter envelope, the second filter and the three
      `eqN` peaks, on the equaliser's state-variable core, made only for the
      regions that ask. A stereo voice with one filter costs at most twice a
      mono one.
- [ ] **SL-08** Layers that fade into each other by velocity and key
      (`xfin_`, `xfout_`, their curves), envelope shapes, and velocity moving
      pitch and envelope times.
- [ ] **SL-09** Chance and time: `delay`, `delay_random`, and a generator
      seeded per track, so a song renders the same samples twice.
      `offset_random`, `pitch_random` and `amp_random` are played (ADR-0493).
- [ ] **SL-10** Which region plays and how many: `sw_previous` and its kin,
      `loprog`/`hiprog`, `on_loccN`, `note_polyphony`, `polyphony`,
      `loop_crossfade`, `direction`, exclusive groups as sets, and up to 256
      voices with the quietest released one taken first.
- [x] **SL-11** A sampled kit for the percussion tracks: a fourth place,
      `percussion`. A stroke picks its key, chokes are the kit's own
      groups and the piano roll has a row for each key of the kit
      (ADR-0507); each hi-hat sets the kit's controller, as far open as it is
      (ADR-0508), and moves it while it rings (ADR-0511). Only the samples
      its song plays are in memory, as those of the guitars and basses, and
      they go when the song is closed (ADR-0512). A track sets how loud each
      group of its microphones is (ADR-0515).
- [ ] **SL-12** AIFF samples through a bounded reader of Ghostnote's own,
      fuzzed; Ogg Vorbis samples through the libsndfile backend.
- [ ] **SL-25** LFOs and envelopes at the standing controller values: pitch,
      volume, amplitude, cutoff and pan, each voice its own, with `<curve>`
      and `_curveccN`; Decent Sampler's modulators into the same stage. A
      vibrato that is always on stays; one on a wheel waits for the score.
- [ ] **SL-26** The library's way first: for each technique the score asks
      for, the library's recorded samples, then its own control, then
      Ghostnote's imitation, never two at once. A vibrato mark picks the
      library's vibrato articulation, else deepens its LFO for that note to
      at least Ghostnote's depth for the mark's width, else plays Ghostnote's
      own with the library's held still. Bends, slides and the mix stay
      Ghostnote's.

### Decent Sampler presets

- [ ] **SL-13** Read a `.dspreset` in its folder into the same regions:
      mapping, loops, tuning, volume and pan across the three levels, the
      envelope, triggers, round robins and controller gates. A backend of its
      own with its row in the module table. What a preset holds that is not
      played is reported by name. XML within a budget; a fuzzer; each mapping
      tested against the same instrument written as SFZ.
- [ ] **SL-14** A library in one file: a `.dslibrary` read in place through
      the bounded archive reader, nothing unpacked to disk. Its
      `DSLibraryInfo.xml` names the presets, which the scan of sound
      libraries lists.
- [ ] **SL-15** Tags that silence and limit each other, their volume, true
      legato samples, envelope curves and loop crossfades from a preset.
- [ ] **SL-16** The starting values of a preset's panel applied through
      their bindings when it loads. The panel itself is never drawn.
- [ ] **SL-17** A group's filters and gain played in the voice. The preset's
      own effects offered as effects of the track's chain when the
      instrument is chosen for a track, in the same undo step; what has no
      counterpart named.

### In the app, and proved

- [ ] **SL-18** A track's sound lists the instruments of the libraries
      found, previews one and says what it loses (with RSE-09). Cancelling a
      preview restores the old sound.
- [ ] **SL-19** For players: what plays and what does not, where free
      libraries are found and what they take in memory. The voice's cost,
      the opening times and the peaks in `docs/performance.md`. At least
      95 % of the reference set's regions played whole (idle opcodes counting
      as played), the rest named with their counts.

### After 1.0

- [ ] **SL-20** After 1.0: controllers that move while a note sounds. The
      sustain pedal reaches the library (`sustain_sw`; its pedal samples play
      since ADR-0516, chosen as a note is struck), a track's dynamics reach
      the controller a library names for them, smoothed.
- [ ] **SL-21** After 1.0: the modulation of SL-25 follows a moving
      controller, with Decent Sampler's controller bindings.
- [ ] **SL-22** After 1.0: a library's named controls listed, set per track,
      kept with the song and shown as plain sliders and choices; a technique
      pointed at a control by hand when the library's names are not found.
- [ ] **SL-23** After 1.0, unless SL-06's figures say before: samples
      streamed from disk, a head of each in memory and the rest handed to the
      voice without a lock.

## Milestone 10 - VST3 and LV2 (after 1.0)

Effects and instruments of other makers in Ghostnote's chains, for what the built-in
ones do not cover. Every task keeps to the limits of Milestone 8's first two.

- [ ] VST3 effects in a track's chain, on the buses and on the master, beside
      Ghostnote's own
- [ ] VST3 instruments playing a track instead of the SoundFont or SFZ
- [ ] LV2 plugins too, for the free ones MOD's pedalboards use (AIDA-X among
      them), on the platforms where they build
- [ ] Plugins scanned and loaded so that one that crashes does not take the app
      down
- [ ] A plugin's state kept with the song; a song opened without the plugin
      says what is missing and keeps its state for when it is back
- [ ] Their latency compensated, their parameters changed during the song as
      Ghostnote's are, their windows opened from the chain
- [ ] `ghostnote-cli render-audio` with the song's plugins, so a render sounds as
      the app does
- [ ] Their processor and memory shown per plugin and recorded in
      `docs/performance.md`

## Milestone 11 - Lessons in the app (after 1.0)

An interactive tutorial in levels, from the fundamentals to the advanced: each
lesson asks for one thing at a time on a practice song, with a card beside what
to touch, and moves on when the app sees it done (`docs/tutorial-study.md`).

- [ ] The lesson files and `ghostnote-cli lessons`, which lists them and runs
      every lesson from its practice song, each goal reached by its own Show me
      and not before; one sample lesson (an ADR)
- [ ] The lessons in the app: the card and the spotlight, Help ▸ Tutorial and
      Continue lesson, "Learn Ghostnote" on the welcome pane, progress kept from
      run to run, one signal for a command that ran; Level 0; nothing loaded
      while no lesson is open (`ghostnote.py usage`)
- [ ] The map of levels; hints, Show me, Skip and Put it back; the end of a
      lesson and of a level; a challenge closing each level
- [ ] Levels 1 to 9, one pull request each, every text in Spanish too, every
      control a lesson points at found by a test
- [ ] Doors to the lessons from the panels, the keyboard guide and the
      command palette
- [ ] The map and the card checked with a screen reader on each system

## Milestone 12 - The simple view (after 1.0)

Two views of the same song, chosen in the band under the command bar: a simple
view to write tablature with as much done by itself as it can, and the advanced
view, the window as it is; switching loses nothing
(`docs/simple-view-study.md`).

- [ ] What the simple view edits, one list in the model; `ghostnote-cli find
      --beyond-simple` and `edit --view simple`; a switch that changes nothing
      and simple edits that keep what they do not show, tested (an ADR
      amending interface principle 6)
- [ ] The selector and View ▸ Simple view / Advanced view, kept from run to
      run; the simple window: one track's tablature with its rhythm, the
      continuous view, a short tool row; the caret kept on a switch, a layout
      per view
- [ ] What the simple view does not edit drawn or marked, a line in the status
      bar, doors to the advanced view at the same place
- [ ] Done by itself: measures added and filled with rests, a note carried tied
      into the next measure, a new song from one card
- [ ] The first start asks which view on the welcome pane; the lessons' Levels
      0 and 1 taught in the simple view
- [ ] The switch and the simple window measured (`bench`, `usage`) and checked
      with a screen reader

## Milestone 13 - The practice view (after 1.0)

A view to learn, rehearse and polish a song on the instrument: a track's notes
coming towards the player along a highway made for its instrument (a neck, a
keyboard, a drum kit, a fingerboard without frets, a line of pitch, or plain
pitches for anything else), in step with the score, the tablature and the
sound; and, for a player who plugs in a MIDI instrument or a microphone, the
playing heard and judged. It reads the song as it is played and writes nothing
into it, so any song Ghostnote opens is practised as it is. One panel with one
or more panes replaces a list of modes: docked beside the score, floating on
another display or filling the window, a highway per pane, all on one
transport. Planned in ADR-0438, whose sections the tasks name and whose order
this is. Every task keeps to the first's limits.

- [ ] As light as the lower panel, and nothing while it is closed: measured
      (`ghostnote.py usage`, `bench`) before and after each task and recorded
      in `docs/performance.md` (ADR-0438, 17)
  - [ ] Closed: no QML of it loaded, no thread, no device opened, no file
        read; start-up, memory, typing and playback as before
  - [ ] Nothing held twice: cues read from the sequence playback already
        holds, for the seconds in view; no copy of the song or of the sequence
  - [ ] A frame costs one number: the cues in view sent to the graphics card
        when the window of time moves on, the song's time alone each frame;
        no allocation per frame; no frame while the song is stopped or the
        view hidden, and what the graphics card held given back
  - [ ] 60 frames a second without a missed one over ten minutes of the large
        song on the oldest systems named (The lab), the display's own rate on
        the reference machine; an hour's playing with memory, threads and
        handles flat
  - [ ] The audio thread as it is: nothing new allocates, locks or waits on
        it; the same samples with the view open
- [ ] What to play, read from the song as it is played, without a window
      (ADR-0438, 2 to 4 and 16)
  - [ ] A module of its own (`ghostnote_practice`): a highway's kind taken
        from the track, its rows, the cues of a span of seconds, and the
        generic kind, rows by pitch, so that every track has a highway;
        `ghostnote-cli cues`; its benchmark and its memory
  - [ ] Strings: a cue's string and fret, the hand's place along the neck and
        its moves told before they come, tunings that change during the
        song, capos, any number of strings
  - [ ] One table from the model's techniques to the marks a cue carries,
        every technique held by a test to be on it or named as not shown; a
        tremolo, a trill or an ornament one cue
  - [ ] Cues across the loop's end, repeats and jumps, the count-in and the
        speed trainer's passes: what comes after B is what plays after B
  - [ ] The song's clock: each block stamped by the player for any reader,
        without a lock; the output device's latency reported; where the song
        is heard at a moment, never backwards, exact across a loop and a seek
  - [ ] Heard notes, the judge and its verdicts (hit, early, late, wrong,
        missed, extra, not judged), each input judged only on what it hears;
        a stand-in player that writes a performance with the faults asked
        for, `ghostnote-cli perform` and `judge`: the faults put in are the
        faults found
- [ ] Drawn (ADR-0438, 5 to 8)
  - [ ] The backend chosen by measurement, in an ADR: the same 5,000 cues
        through an item drawing with QRhi, through Qt Quick 3D and through
        scene graph geometry; frame times on the reference machine and on
        integrated graphics, the processor, what each adds to the packages,
        to memory and to start-up; frames timed by `ghostnote.py usage`;
        what draws where Qt Quick has no graphics card
  - [ ] The practice view in the window: the panel and its commands in the
        View menu, one pane on the caret's track, the flat highway for every
        kind's rows, the place kept when the view opens, closes or changes
        while the song plays; `app.smoke` in every theme;
        `docs/interface.md` saying which motion is the music's
  - [ ] The string highway in depth: the neck with the track's strings and
        frets, cues with their length, chords as one shape with their name,
        the hit line, the string and fret lit while a note sounds
  - [ ] The view following the hand along the neck, ahead of its moves; a
        left-handed neck; seven to twelve strings
  - [ ] The marks drawn on strings: bends, pre-bends and releases as the
        cue's own curve, slides, hammer-ons and pull-offs, vibrato, trills
        and the whammy bar
  - [ ] Then palm mute, dead and ghost notes, harmonics, tap, slap and pop,
        tremolo picking, let ring, pick strokes and strums, fingers
  - [ ] Beside the score, filling the window, the whole screen, floating on
        another display; any of them changed while the song plays
  - [ ] The look, from the themes: colours for strings, hands and the kit's
        pieces, sets that hold for colour blindness, a shape beside every
        colour; colour by scale degree, interval or the chord's notes;
        measures, beats, sections, tempo and meter changes on the highway;
        how far ahead in seconds or beats; reduced motion and no
        distractions; looks kept per kind and saved by name
  - [ ] Quality that adapts to the frames' times, never back and forth; the
        budgets measured on the oldest systems named
- [ ] The other kinds, each a function to rows and a drawing (ADR-0438, 7)
  - [ ] Keys: a keyboard, flat and in depth, cues to scale, a colour for each
        hand from its staff, fingers, the pedal's spans, loudness; the range
        fitted or set; one hand practised while the other is played
  - [ ] Drums: a row for each piece in use, the bass drum a bar across, the
        hi-hat's three states, ghost notes and accents, flams, drags and
        rolls; a kit drawn and lit on request
  - [x] Sticking in the model, the native format and MusicXML (ADR-0478)
  - [ ] Which foot, in the same places, then both on the drum highway (an ADR)
  - [ ] Pitch, for a voice or a wind instrument: a line of pitch with its
        length and loudness, bends and vibrato in its shape, the lyrics'
        syllables, breath marks, written names for an instrument that
        transposes
  - [ ] Fretless: a fingerboard without frets, positions and their changes,
        slides and vibrato as curves, the bow's strokes
  - [ ] Generic by voice and by track as well as by pitch; a kind added by a
        test, to hold that a new instrument changes nothing else
- [ ] Heard through MIDI (ADR-0438, 9 to 13)
  - [ ] MIDI notes stamped where they arrive; ports opened by one owner
        shared with the pedal, several at once, none until a pane listens;
        live into the judge
  - [ ] Verdicts on the highway and on the score, as played or at the end;
        what was not judged shown as such
  - [ ] The offsets kept by device: the output's latency, a test of taps for
        the instrument, a moving line and a click for the screen
  - [ ] The wait: the player holds at the next target by itself, to the
        frame, and goes on at a hit
  - [ ] The practice log: a file for each song outside the song, its format,
        what tells a song from another, `ghostnote-cli practice-log`,
        exported as JSON and CSV (an ADR)
  - [ ] A pass's summary; the score's measures tinted by how they went; a
        hard passage looped from the summary
  - [ ] The player's kit learned piece by piece, as the pedal is; a guitar's
        string from its channel (ADR-0257)
  - [ ] The ways to practise as presets of four choices, in a menu: free
        play, follow along, wait, the trainers, a performance judged at the
        end
- [ ] Heard through a microphone or an instrument input (ADR-0438, 9)
  - [ ] The round trip of two devices measured with clicks, kept for each
        pair; the input's channel chosen; `ghostnote-cli latency`
  - [ ] Notes found in sound as it arrives: attacks, the pitch over a window
        sized by the track's lowest note, ends, how sure; `ghostnote-cli
        hear`; a song rendered by Ghostnote judged without a fault, shifted
        or detuned judged so; how well by instrument and by noise in
        `docs/performance.md`
  - [ ] Judged by ear in the app: the listener off the audio and main
        threads, the level and its threshold, cents shown live on the pitch
        and fretless highways, nothing punished under the confidence asked
  - [ ] Chords checked against what is written, kept if its table says so
  - [ ] Techniques heard (a bend reached, vibrato, a slide), each kept only
        if it measures
- [ ] Practice that adapts (ADR-0438, 11 to 13)
  - [ ] The speed trainer by result: up after passes played well, down after
        passes that were not
  - [ ] Hard passages found in the log and offered as named loops; the speed
        each passage is mastered at
  - [ ] Help that fades at each good pass, down to the hit line alone
  - [ ] Time practised, goals by day and week, one session beside another,
        today's passages
- [ ] Several players, and the game (ADR-0438, 14 and 15)
  - [ ] Several panes, side by side or stacked, a track and a kind each
  - [ ] An input and a judge for each pane, one interface's channels and any
        number of MIDI ports; each player's figures and all together; a
        band's session saved by name
  - [ ] The game, off until asked and then nothing of it computed: points,
        streaks, multipliers, records by song and passage, medals,
        challenges; then light and particles as decoration, inside the
        frame's budget
- [ ] Sight reading, passages not seen before shown once, with the lessons
      (Milestone 11)
- [ ] The view and its controls checked with a screen reader on each system

## Milestone 14 - Preserve the sound of Guitar Pro 8 RSE (after 1.0)

Open the same score in Guitar Pro 8 and Ghostnote. Preserve the character
of each instrument, the player's phrasing and the sound of the effects
as closely as possible. Keep Ghostnote's improvements to articulation,
rigs and mixing. Compare against Guitar Pro's Realistic
Sound Engine (RSE) at each stage using the
[reference scores and acceptance criteria](adr/0467-rse-playback-parity.md).

Start with a clean electric guitar. Carry one phrase through import, playback
and export before adding more instruments. Use the existing sampler, mixer
and rig where they fit (Milestones 4, 8 and 9). No plug-in host is required.
Each task below gets a reproducible check. Repair regressions and document
intentional differences with a before and after comparison. Work on one
instrument family or effect per pull request.

### Establish the reference

- [x] **RSE-01** Check the terms for local bank access and comparison
      renders separately. Record the permitted uses and the versions they
      cover before enabling either. Keep Guitar Pro assets out of packages,
      songs, tests and CI. [Access review](adr/0467-rse-playback-parity.md#reference-configuration-and-access-review-rse-01-2026-12-20)
      and [explicit local selection](adr/0471-local-sample-banks.md) describe the limits.
- [x] **RSE-02** Write short original scores, pin the Guitar Pro and standard
      bank versions and list the cases each must pass. Reserve unseen phrases
      and mixes for the final comparison.
- [ ] **RSE-03** Compare repeated local WAV exports with one another and
      with `ghostnote-cli --json render-audio`. Report differences by track,
      measure and note. Check the comparison itself with a late attack, a
      wrong pitch, a missing note and a changed gain.

### Find and play a local bank

- [x] **Local instrument selection** Load a selected version 1 GP bank into
      the sampler without extracting files. Use the same recordings for
      playback and rendering. Test with generated tones and invalid archives.

- [ ] **RSE-04** Find Guitar Pro's standard library automatically and scan
      user-selected folders in the background. List sets, versions and
      duplicates through the CLI without decoding audio. Check a moved
      library and an incremental rescan. `sound-libraries` lists candidates
      by file name, including set names and the installed Windows version
      where available. Incremental rescans remain open.
- [ ] **RSE-05** Resolve a set from its JSON description. Read the
      `AMARCHIVE` directory and `Samples.xml` inside a `.gp7bank` in place.
      Fuzz the reader with generated archives. Reject invalid ranges,
      oversized maps and references outside the bank.
- [ ] **RSE-06** Decode one referenced Ogg Vorbis sample on a worker and
      play a dry note. Compare pitch, attack, level and release with the
      first reference. Test a truncated sample and a missing take.
- [x] **Local matching** (ADR-0472) Resolve portable score references against
      installed sets, including older instrument hints, changes within one
      MIDI program, drum pieces and sampled guitar and bass attacks.
- [ ] **RSE-07** Resolve a track's chosen sound in the player and renderer.
      Report the actual source and any fallback. Removing the library and
      opening the song again must preserve the choice and keep it playable.
- [ ] **RSE-08** In audio settings, list detected SF2, SF3 and SFZ files
      alongside local Guitar Pro banks. Add, rescan or forget a folder
      without changing its files. Show unsupported versions.
- [ ] **RSE-09** Search, preview and assign sounds per track. Cancelling a
      preview restores the old sound. Undo, save and reopen a choice without
      storing machine paths in the song.
- [ ] **RSE-10** Import the starting bank and its settings from a `.gp` score.
      Two tracks with the same General MIDI program and different banks must
      stay distinct through a native save and a render.

### Match the performance

- [ ] **RSE-11** Match a pitch played on different strings and frets, with
      alternate tuning and a capo. Check pickup or microphone selection,
      mono and stereo against isolated notes. SFZ string selection is
      covered by ADR-0468. Reference comparisons remain open.
- [ ] **RSE-12** Match soft to hard attacks, accents and repeated takes.
      Check a crescendo and repeated notes at a fixed velocity for jumps
      in level, timbre and timing. For the first level comparison see
      [FreePats dynamics](../src/audio/README.md#freepats-dynamics).
- [ ] **RSE-13** Match note endings, ties, let ring, damping and retriggers.
      Test a ringing chord interrupted on just one string.
- [ ] **RSE-14** Match picked and fingered attacks, palm mutes, dead notes
      and harmonics. Check transitions between techniques on the same string.
- [ ] **RSE-15** Match hammer-ons, pull-offs and slides. Check the pitch
      path and whether the destination has a fresh attack.
- [ ] **RSE-16** Match bends, releases and vibrato. A bent note in a chord
      must leave the pitches of its neighbours alone.
- [ ] **RSE-17** Match strum direction, arpeggios, tremolo picking and
      timing variation at two tempos. Check the order and spacing of attacks.
- [ ] **RSE-18** Extend the guitar cases to steel, nylon and bass, including
      slap and pop. Compare the same phrase across instruments.
- [ ] **RSE-19** Resolve kit pieces and strokes (ADR-0458). Check ghost
      notes, rolls, open and closed hi-hats and cymbal chokes.
- [ ] **RSE-20** Cover the remaining standard bank families. Check sustained
      and released notes, pedal and overlapping voices where applicable.
      Account for every set and report any untested articulation.

### Match the processed track and the band

- [ ] **RSE-21** Match one pedal at a time using the same dry phrase.
      Check bypass, order and control ranges against the import in ADR-0433.
- [ ] **RSE-22** Match clean, crunch and high-gain amps and cabinets at
      several input levels. Check the rig receives the undriven instrument.
- [ ] **RSE-23** Match track EQ, compression, modulation and time effects,
      including tracks without an amp. Compare transients and effect tails.
- [ ] **RSE-24** Change bank and rig together during a phrase (ADR-0435).
      Check automation, sounding notes and tails across a switch, a repeat,
      a seek and an A-B loop.
- [ ] **RSE-25** Match faders, pan, sends and buses with isolated tracks
      and a band mix. Verify a muted track and a moving fader.
- [ ] **RSE-26** Match the mix with mastering bypassed and enabled.
      Identify the contribution of each master effect and check headroom,
      stereo balance and loudness.

### Prove the result

- [ ] **RSE-27** Compare the player, exported tracks and full render with
      the same settings. Check block sizes, sample rates, offline export
      and playback with no library installed.
- [ ] **RSE-28** Measure cold and warm starts, first note, peak memory and
      block times. Stress repeated edits, bank switches and long playback.
      Record the figures in `docs/performance.md`.
- [ ] **RSE-29** Run the reserved scores through every stage and conduct
      blind listening comparisons. Rate fidelity and preference separately.
      Publish coverage, deviations and verdicts. Leave required cases open
      while regressions or unexplained differences remain.
