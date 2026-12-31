# Performance

Ghostnote keeps a small set of micro-benchmarks for its hot paths and reruns them
whenever a change touches one. Numbers are recorded here so regressions are
visible in review.

## Running

```
python scripts/ghostnote.py bench                 # all benchmarks, release preset
python scripts/ghostnote.py bench -- "[core]"     # only one module (Catch2 filter)
```

Benchmarks live in `tests/bench/`, build in the optimised `release` preset and are
never part of `check` or CI: shared CI runners are too noisy to compare timings.
Counted instructions, which do repeat on them, are planned for each pull request
(`docs/lab-study.md`, section 6; the roadmap's "The lab").

## Rules

- Measure before and after; keep a change only when the gain is clear and the code
  stays readable. Record the result below with the reason for the change.
- Compare runs on the same machine. Report the mean and keep an eye on the
  standard deviation: a change smaller than it is noise.
- The same machine drifts between sessions by more than that. When a row looks
  off, build the commit that recorded it in a second worktree and run the old
  and new `ghostnote_benchmarks` alternately; only that difference is the code's.
- The audio thread has a hard budget (one buffer); everything else is judged by
  what a user would notice: opening a large song, editing, scrolling, rendering.

## Results

Reference machine: AMD Ryzen 9 5900X (12 cores, 24 threads), 32 GB RAM,
Windows 11, MSVC 19.44, `release` preset (RelWithDebInfo).

| Date | Benchmark | Mean | Note |
|---|---|---|---|
| 2026-11-23 | sum 10k mixed durations (one long voice) | 998 µs | first measurement |
| 2026-11-23 | sum 10k mixed durations (one long voice) | 358 µs | `Duration::length()` normalises once instead of chaining two multiplications (2.8x) |
| 2026-11-23 | sort 10k fractions | 28 µs | |
| 2026-11-23 | build a 20-track x 500-measure song (80k beats, 160k notes) | 9.2 ms | first measurement |
| 2026-11-23 | copy that song (full snapshot) | 5.2 ms | undo will use commands, not snapshots |
| 2026-11-23 | insert a measure at the start of that song | 0.29 ms | all 20 staves shift |
| 2026-11-23 | sum every voice length of that song | 1.6 ms | about 19 ns per beat |
| 2026-11-23 | seconds at the end of that song (tempo map walk) | 11.6 µs | O(measures); playback will precompute a timeline |
| 2026-11-23 | build the 20-track song, notes with effects attached | 16.8 ms | `Note` grew from 16 to 80 bytes |
| 2026-11-23 | build the 20-track song | 13.2 ms | harmonic fret in tenths (int16), `FretPosition` and tuplet counts in one byte each, fields ordered by size: `Note` 48 bytes, `Beat` 64 |
| 2026-11-23 | copy the 20-track song | 10.7 ms | was 14.8 ms with 80-byte notes; the rest is copying each note's (usually empty) bend curve |
| 2026-11-23 | validate the 20-track song (fills, frets, ties) | 3.0 ms | about 19 ns per note, half of it summing voice lengths; well under a 60 Hz frame, so the editor can validate the whole song after every edit without caching or threads |
| 2026-11-23 | edit one measure of that song and undo | 0.60 µs | the command swaps the measure in and out (ADR-0005); most of the time is building the new measure |
| 2026-11-23 | remove 100 measures from all 20 tracks and undo | 211 µs | 2000 measures and 100 headers moved out and back, nothing copied |
| 2026-11-23 | remove a 500-measure track and undo | 0.31 µs | the track is moved into the command and back; a copy would take about 0.5 ms |
| 2026-11-24 | copy the 20-track song; insert a measure at its start; build it | 63 µs, 17 µs, 14.4 ms (11.6 ms, 260 µs, 13.1 ms before, same machine and run) | measures shared between copies until one changes (ADR-0051): a copy counts 10,000 references instead of copying 160k notes, and the staves shift 16-byte handles. The app takes this copy on the interface thread after every edit. Building pays an allocation per measure the first time it changes |
| 2026-11-23 | write `song.json` of the 20-track song (7.9 MB of JSON) | 42.8 ms | yyjson document, then compact text (ADR-0006) |
| 2026-11-23 | read that `song.json` back into a song | 35.3 ms | parsing is a small part; most is building the model and parsing pitches and durations |
| 2026-11-23 | save the 20-track song as a `.ghost` file (JSON + deflate) | 70.4 ms | 41 KB: the benchmark song repeats one pattern, real songs compress far less |
| 2026-11-23 | open that `.ghost` file | 51.3 ms | inflate + read; fast enough for open/save. If it ever shows, write tracks in parallel or emit JSON directly |
| 2026-11-23 | import the 20-track song from MusicXML (33 MB, string and fret on every note) | 265 ms | first version; pugixml alone parses the text in about 100 ms |
| 2026-11-23 | same | 238 ms | each `<note>`'s children found in one pass instead of a dozen `child()` scans; per-measure buffers reused; beats and chords reserved once |
| 2026-11-23 | same | 118 ms | parts after the first read on all cores (ADR-0007); what is left is mostly the XML parse. The result equals the song built in memory and does not depend on the number of threads |
| 2026-11-23 | export the 20-track song as MusicXML (124 MB of indented text: standard and TAB staff for every guitar) | 155 ms | one thread; imports back to the same song |
| 2026-11-23 | same | 88 ms | one part per thread into separate buffers, joined in score order (ADR-0008); same text on any number of threads |
| 2026-11-23 | export it as `.mxl` | 669 ms, 1.09 MB | deflate of the indented text dominates |
| 2026-11-23 | same | 391 ms, 566 KB | archives get compact XML (no indentation), which halves what deflate reads; deflate level 1 was only 40 ms faster but gave 5.5 MB |
| 2026-11-23 | export the 20-track song as MIDI (1.2 MB, 160k notes) | 84.7 ms | first version, one thread; the sounding notes alone take 15 ms |
| 2026-11-23 | same | 45 ms | each track encoded on its own thread into its own chunk, joined in order (ADR-0009): the same bytes on any number of threads. One thread: 74 ms. What is left is mostly the sounding notes and the slowest track |
| 2026-11-23 | import the 20-track song from MIDI | 357 ms | first version: grids fitted per beat on every staff, voices, rhythms spelled |
| 2026-11-23 | same | 287 ms | plain durations and grid spellings computed once instead of normalising fractions for every note |
| 2026-11-23 | same | 40.5 ms | tracks written on all cores, warnings merged in track order: the same song on any number of threads. One thread still takes 287 ms, mostly fraction arithmetic in the grids: the place to look if single-core machines matter |
| 2026-11-23 | import the 20-track song from GPIF (39 MB: every bar, voice, beat and note under its own id) | 434 ms | first measurement; one thread |
| 2026-11-23 | same | 299 ms | each note's and beat's children and properties found in one pass instead of a search per feature (a note asked for a dozen properties) |
| 2026-11-23 | same | 240 ms | bars, voices, beats and notes looked up in tables indexed by id (Guitar Pro numbers them from 0) instead of hash maps |
| 2026-11-23 | same | 125 ms | each staff read on its own thread, warnings merged in reading order (ADR-0010): the same song, warnings and errors on any number of threads. One thread: 211 ms; most of what is left is the XML parse. Parsing without end-of-line and attribute normalisation gained nothing |
| 2026-11-23 | import 2 of those tracks from a `.gpx` container written as literal bytes only (4.4 MB) | 55 ms | the same GPIF alone: 17 ms, so unpacking took 38 ms, reading the stream bit by bit |
| 2026-11-23 | same | 28 ms | bits taken from a 64-bit buffer with a shift and a mask; back references copied as a block |
| 2026-11-23 | same | 28 to 31 ms (38 to 46 ms before, same machine and run) | reading the part configuration had unpacked the container a second time; it is now unpacked once for both files. The GPIF alone: 17 ms |
| 2026-11-23 | load the Bravura SMuFL metadata | 10.5 ms | yyjson parse of a 1.2 MB file; done once per run |
| 2026-11-23 | lay out one 500-measure staff of the large song (4000 two-note chords, 2000 beams) | 3.5 ms | first version, one thread: about 0.9 µs per chord; 12k glyphs, 15.5k lines |
| 2026-11-23 | lay out 8 measures of that staff (a screenful) | 54 µs | relayout after an edit costs far less than a frame |
| 2026-11-23 | lay out all 20 staves of the large song | 78 ms | one thread; staves are independent, so systems can lay them out in parallel when it shows |
| 2026-11-23 | write the 500-measure staff as SVG (30k elements) | 29 ms | `std::format` per element; only tests and the CLI write SVG |
| 2026-11-23 | lay out one 500-measure staff, same song | 3.8 to 4.1 ms (3.84 ms before, same machine and run) | staff writers spaced by a system (ADR-0013), ties, articulations and technique lanes; per-measure buffers reused, the first staff moved instead of copied, drawing helpers inline |
| 2026-11-23 | lay out 8 measures of that staff | 61 to 65 µs (54 µs before) | about 8 µs of fixed cost per call: the writer, its lanes and the system's buffers |
| 2026-11-23 | lay out the tablature of that staff | 1.4 ms | 8000 fret numbers |
| 2026-11-23 | lay out its notation and tablature together | 5.2 ms | the two staves cost about what they cost apart: the shared spacing pass is cheap |
| 2026-11-23 | lay out 8 measures of notation and tablature | 81 µs | |
| 2026-11-23 | write notation and tablature of the staff as SVG (46k elements) | 43 ms | text and knockout rectangles for every fret number |
| 2026-11-23 | lay out notation and tablature of the 500-measure staff on A4 pages (125 systems, 21 pages) | 3.4 to 3.6 ms | first version (ADR-0014): every measure measured, line breaks by dynamic programming, systems justified and laid out on every core. One thread: 9.4 ms, so measuring costs about as much as the layout itself |
| 2026-11-23 | lay out all 20 staves of the large song on A4 pages | 21 ms | one thread: 132 ms (the 20 staves on one line: 84 to 90 ms); 6x faster on every core, the same pages on any number of threads |
| 2026-11-23 | lay out one 500-measure staff, notation and tablature, 8 measures of each | 3.8 ms, 1.3 ms, 5.8 ms, 74 µs, 83 µs | the same layout with springs (ADR-0014); within run-to-run noise of the rows above |
| 2026-11-24 | lay out notation and tablature of one track on A4 pages; all 20 staves | 2.9 ms, 23 ms (3.05 ms, 27.5 ms before, same machine and run) | pages filled in one pass: each system copied into its page already moved, the page's room reserved first, and pages filled on all cores when there are more than 200k items to copy (threads cost more than one track's 40k items) |
| 2026-11-24 | the same again after a one-note edit (measure 250 of the first track) | 0.46 ms, 4.1 ms | incremental relayout (ADR-0052): 2 of 500 measures measured, 1 of 125 systems laid out (2 of 126 for the 20 staves), line breaks found again, pages stacked again. Measures the edit left alone are shared (ADR-0051) and compare by address; compared by value, the 10,000 measures of the 20 staves took 7 ms more (11.4 ms) |
| 2026-11-23 | paint an A4 page of notation and tablature (588 glyphs, 840 lines, 391 texts) at 100 % (6.6 px per staff space) | 28 ms | first version (ADR-0015): all glyphs in one path, all letters in one path |
| 2026-11-23 | the same | 5.4 ms | each glyph filled on its own, outlines made once per glyph and size: Qt's rasteriser fills many small paths much faster than one large one (glyphs alone: 22 ms to 2.8 ms) |
| 2026-11-23 | the same on a high-density screen (2 device pixels per pixel), and at 200 % | 8.5 ms, 19 ms | 70 ms and 131 ms before; pages are painted on worker threads, so this is latency, not stutter |
| 2026-11-23 | paint an A4 page of the 20-staff score (1960 glyphs, 2781 lines, 1282 texts), high density | 11.5 ms | 132 ms before |
| 2026-11-23 | sequence the 20-track song (500 measures, 160k notes, 320k events) | 74 ms | first version (ADR-0017): every note timed through the play order with fraction arithmetic, then one sort of all events |
| 2026-11-23 | the same with every four measures repeated (1000 measures and 320k notes played) | 133 ms | |
| 2026-11-23 | sequence the 20-track song | 42.5 ms | each written note timed once in its measure (a repeat only adds a sum), tempo as precomputed segments in doubles instead of fractions per call; events made track by track on all cores. Repeated: 62 ms |
| 2026-11-23 | the same | 33 ms | the track lists merged pairwise, each round on all cores, instead of through a heap (20 ms of the 42); notes timed in blocks on all cores. Repeated: 45.5 ms |
| 2026-11-23 | sounding notes of the 20-track song | 10.7 ms | 16 ms before: each voice read on its own thread and the lists merged pairwise instead of one stable sort of every note. The sequencer starts from them: 26 ms, repeated 40 ms (2.8x and 3.3x the first version) |
| 2026-11-23 | one second of 32 voices of the built-in synthesizer at 48 kHz: plucked strings, piano partials, sawtooths, drums | 5.2, 8.5, 6.0, 5.1 ms | first version (ADR-0018): 3.4 to 5.5 ns per voice and frame, so 20 tracks of 32 voices take under a fifth of one core. Keeping the four partials in local arrays so that they could be one vector operation made the piano slower (11.6 ms) and was dropped |
| 2026-11-23 | render the first 10 s of the large song (20 guitar tracks) offline | 26.4 ms | tracks on every core, mixed in track order (ADR-0018): 380 times faster than real time. One thread: 113 ms |
| 2026-11-23 | sequence the 20-track song, articulations applied (ADR-0022, ADR-0023) | 32.3 ms | each note's effects read from the score, and passes for let ring, legato and slides. 27.1 ms on the same machine just before. Repeated: 47 ms (41 before) |
| 2026-11-23 | the same | 27.9 ms | the written note's beat and note kept in 32 bits, so a sounding note stays 80 bytes (sounding notes: 13.2 to 11.2 ms), and the legato and slide passes skipped when no note moves: 3 % over the sequencer without articulations. Repeated: 42 ms |
| 2026-11-23 | the synthesizer able to glide (plucked, piano, sawtooth, drums), and the 10 s offline render | 5.2, 8.3, 6.1, 4.8 ms; 24.6 ms | a string reads its delay line from a moving position, so its length can change while it rings: no measurable cost. One thread: 111 ms |
| 2026-11-23 | detect the pitch of one tuner window (48 kHz, 30 to 1600 Hz, 3201 samples) of a guitar's low E | 1.61 ms | first version (ADR-0028): the YIN difference function at every lag up to 1601, one multiply-add per sample and lag |
| 2026-11-23 | the same; a high E; a window of noise | 0.39 ms, 0.10 ms, 1.07 ms | lags past the first dip under the threshold are no longer computed (YIN never looks at them), and each difference is four independent sums. Noise has no dip, so every lag is still computed: the worst case, 3 % of one core for a window every 33 ms |
| 2026-11-23 | find the keyboard entry caret on the 21 A4 pages of one 500-measure track (last measure), and the caret a click on a page picks | 0.37 µs, 1.5 µs | first version (ADR-0032): a linear search of each page's measure boxes and columns; nothing to gain beside a 3.5 ms relayout |
| 2026-11-23 | an edit in the app on a 20-track, 500-measure song (160k notes): time the interface thread spends on it, an edit that adds or removes a track | 41 to 60 ms, 99 to 119 ms before; 10 to 25 ms, 37 to 40 ms | the edit's sequence built and compared on the layout's worker thread instead (ADR-0031), and a track's tuning fields made only when they open. What is left is the copy of the song (10 ms) and, when the tracks change, the song panel's rows made again. Measured in a release build with timers that are not kept |
| 2026-11-24 | an edit in the app on that song: time until its pages show (median of 48 edits, release build) | 79 ms before (50 to 147); 50 ms (15 to 139) | the edit's sequence (about 74 ms) is built on a worker beside the layout instead of after it, so the pages no longer wait for it: plain edits show in about 18 ms instead of 50, edits that change the tracks in about 50 ms instead of 80 (the song panel's rows, made again on the interface thread, hold them). The layout itself takes 7 ms instead of 3 while the two share the cores. Measured with timers that are not kept |
| 2026-11-24 | the same: time the song's change signal takes, a plain edit and an edit that changes the tracks (add, remove, mute, volume) | 1.1 to 1.8 ms, 26 to 31 ms before; 2.9 to 4.0 ms | the song panel's tracks are a list model that changes, inserts or removes only the rows that differ, so its rows are kept instead of made again; the same with the panel open or closed. The copy of the song (9 ms) is what is left |
| 2026-11-24 | run 64 empty jobs on every core: what a parallel call costs before any job works | 27 µs (697 µs before) | `forEachIndex` hands its jobs to a pool of threads kept waiting, and the calling thread takes jobs too, instead of starting and joining threads on every call (ADR-0053) |
| 2026-11-24 | lay out one track of the large song on A4 pages | 2.8 to 3.1 ms (3.4 to 4.1 ms before, same machine, the two builds run alternately) | measuring and laying out the systems are two parallel calls; most of what they saved was starting 24 threads twice |
| 2026-11-24 | lay out all 20 staves on A4 pages; import from MIDI; export MusicXML; sequence the large song | within run-to-run noise (about ±10 % here) | each of their jobs takes milliseconds, so starting threads was a small part of them |
| 2026-11-25 | read an SFZ instrument of 64 samples (12 MB of 16-bit WAV, 2 s each at 48 kHz) | 5.1 ms | each sample read and made mono on a core of its own (ADR-0066) |
| 2026-11-25 | one second of 32 voices of the SFZ sampler at 48 kHz; each voice bending a whole step | 16.6 ms; 17.0 ms | first measurement: four-point Hermite interpolation of every frame, each of its four frames checked against the sample's end and its loop; three times the built-in plucked string |
| 2026-11-25 | same | 10.3 ms; 11.2 to 11.8 ms (16.3 to 17.1 ms; 16.9 to 17.4 ms before, same machine, the two builds run alternately) | inside the sample and its loop the four frames are read in a row; only the frames at the edges take the checks. The output is the same, frame for frame |
| 2026-11-25 | decode a minute of 16-bit stereo FLAC (libFLAC's default level); the same minute as WAV | 37.6 ms; 17.0 ms | about 1600 times real time (ADR-0067): a library's FLAC samples take about twice as long to read as WAV ones |
| 2026-11-25 | read the outlines of the glyphs Ghostnote draws from `Bravura.otf` | 0.65 ms | first version (ADR-0074): the CFF charstrings of the glyphs run once; the app does it on its first PDF export |
| 2026-11-25 | write the 21 A4 pages of one 500-measure track (notation and tablature) as PDF; compressed | 60 ms; 89 ms | first version (ADR-0074): every number formatted with `std::format`. 2.1 MB, 0.3 MB compressed |
| 2026-11-25 | same | 1.7 ms; 4.1 ms (one thread: 8.8 ms; 45 ms) | numbers written with `std::to_chars` straight into the page's content, and each page written and compressed on a core of its own; the document is the same byte for byte. On one thread, zlib at its default level is most of the time left |
| 2026-11-25 | seconds at the end of the large song | 0.28 ms (1.58 ms before, same machine) | since fermatas (ADR-0085) every beat of every voice was walked to find them, its duration summed on the way: each voice is now looked over for a held beat first, and summing stops at the last one. The sequencer and the MIDI export ask for the same holds measure by measure |
| 2026-11-25 | lay out notation and tablature of one track on A4 pages, on one thread; all 20 staves, on one thread | 10.7 to 11.0 ms; 152 ms (13.2 ms; 178 ms before; the build before lyrics, run alternately with this one: 10.4 to 10.7 ms; 143 to 150 ms) | each staff writer looked through every beat of its staff for lyrics (ADR-0084) when it was made, and the page layout makes writers for every line: measures without lyrics are now skipped one by one, and the syllables held into a line are found when it is drawn |
| 2026-11-26 | export a song of 20 tracks, 1500 measures and 240k notes with `ghostnote-cli export`, release build: as MusicXML; as compressed MXL (peak working set) | 158 MB; 121 MB before. Now 114 MB; 113 MB | the parts written on several threads are joined into the document one by one, each let go once copied, and an MXL packs them where they lie without joining them first; the archive is written straight into the result instead of a buffer of its own copied out. The MXL's peak is mostly reading the `.ghost` file. The files are the same byte for byte, but the MXL's entries now carry their sizes in their headers instead of after their data. Times unchanged (0.2 s; 0.3 s) |
| 2026-11-26 | load the same song from its `.ghost` file and save it again (`ghostnote-cli edit --in --out`, release build): peak working set | 135 MB before; 125 MB | `song.json` is zipped from yyjson's own buffer instead of a copy of it (10 MB for this song). The file holds the same entries |
| 2026-11-26 | import a 22.9 MB MusicXML file (20 tracks, 3000 measures) with `ghostnote-cli import`: peak working set; time | 189 MB, 4.4 s before; 167 MB, 4.4 s | the text read from the file, or unpacked from an `.mxl` or Guitar Pro container, is parsed in place (`load_buffer_inplace`), so the XML document holds no copy of it. The song and warnings are the same. Measured with the debug build |
| 2026-11-26 | one second of a paused player of the large song (20 tracks, built-in synthesizer) once nothing rings, in 512-frame blocks | 412 µs before; 44 µs | paused with no voice sounding, the block is silent and no track's sound runs; what is left is asking each sound whether it rings. A SoundFont's synthesizer, which works through its mixing buffers even with no voice, should save more per track; not measured |
| 2026-11-26 | with a copy of the large song alive, as the app keeps one for its layout and sequence: remove 100 measures from every track and undo; transpose every track a semitone and undo; edit one measure and undo (the copy taken each run: 66.5 µs of it) | 1.72 ms before; 57.8 ms; 72.0 µs. Now 0.114 ms; 27.6 ms; 66.5 µs | the commands keep the measures they take as the song shared them (`Staff::sharedMeasure()`, `swapMeasure()`) instead of asking for a measure to change, which copied every measure the copy of the song still held. Whether an edit changes the sound is told by comparing only the beats that differ, without copying the two measures |
| 2026-11-26 | the same without a copy alive: remove 100 measures and undo; edit one measure and undo | 236 µs before; 2.1 µs. Now 48 µs; 0.90 µs | the same: no measure is moved out, copied or compared as a whole |
| 2026-11-26 | open an SFZ instrument of 64 stereo samples (16-bit WAV, 10 s each at 44.1 kHz: 108 MB of files, 113 MB of samples once mono) with `ghostnote-cli sfz`: peak working set; time | 338 MB, 570 ms before; 177 MB, 310 ms | each task that reads a sample file averages its channels in place as soon as it is decoded, so the stereo of a file is let go before the task reads the next one. Before, every file stayed decoded in stereo until the last was read, and a mono copy was made beside each: three times the samples kept. What is left is the samples kept and the files being read on 24 cores. The samples are the same, sample for sample. Measured with the debug build |
| 2026-11-26 | transpose every track of a song of 20 tracks, 1500 measures and 240k notes 20 times in a row (`ghostnote-cli edit --in`, release build): peak working set; undo steps kept; time | 1151 MB, 20, 2.3 s before; 404 MB, 5, 1.6 s | the history lets its oldest steps go once they hold more than 256 MiB (ADR-0121); each of these steps keeps every measure it replaced, 49 to 58 MB. The newest step is always kept |
| 2026-11-26 | sequence the large song; the same with every four measures repeated; load its sequence into a player whose sounds are kept | 29.4 ms; 44.3 ms; 3.26 ms before. Now 22.3 ms; 28.9 ms; 2.27 ms | the sequence keeps its events by track, as each track makes them, and the player and the offline renderer read each track's own: the five rounds that merged 20 lists into one, and the pass that split it by track again, are gone. `events()` merges them only for the CLI and the tests |
| 2026-11-26 | the release build with link-time optimisation (MSVC `/GL`, `/LTCG`, through `GHOSTNOTE_IPO`): the 72 benchmarks; the size of `ghostnote-cli` | median unchanged (x1.00); importing the large song from MusicXML or GPIF 16 % slower, writing PDF pages 17 to 34 % slower, building a song 40 % faster, sequencing and rendering unchanged; 9.4 MB before, 7.1 MB | not turned on: a quarter smaller but no faster on this toolchain, and slower where it matters most. `cmake --preset release -DGHOSTNOTE_IPO=ON` turns it on to measure GCC and Clang, not measured yet |
| 2026-11-26 | the model's size on Windows x64 (MSVC), from `bench -- "[memory]"`: its value types; the large song (20 tracks, 500 measures, 80k beats, 160k notes) | Note 48 B, NoteEffects 40 B, BendCurve 24 B, Harmonic 4 B, Beat 144 B, BeatEffects 40 B, Voice 24 B, Measure 104 B; 20.6 MB of tracks, 129 bytes per note | measured with `approximateBytes()` (vectors by capacity, ADR-0121). Small next to what else is held for the same song (its sequence's events, an SFZ library's samples of 100 MB and more, an undo history of up to 256 MiB): no change to how the model is stored (ADR-0129) |
| 2026-11-26 | the scans for the tempo in force: `Song::tempoAt()` from the start at each of the large song's 500 measures, a tempo change in every one; one track on A4 pages without tempo changes and with one in every measure, every other one gradual | 103 µs for the 500 lookups (0.2 µs each); 2.52 ms and 2.55 ms | no index of tempo or dynamic context: layout carries the tempo along a system and looks it up once per system, the ramp ends and the dynamic before a system stop at the nearest change or struck note, and nothing asks `tempoAt()` for every measure. A score of thousands of measures with a change in each is where to measure again |
| 2026-11-26 | the geometry pages hold, vectors by capacity: notation and tablature of one track of the large song on A4, and all 20 staves; laying them out again after a one-note edit | 21 pages, 2.9 MB; 126 pages, 34.7 MB; 0.48 ms (1 of 125 systems laid out) and 3.78 ms (2 of 126) | the page cache keeps its systems besides the pages it returns, so the geometry is held twice, and an edit copies every system into new pages. Sharing it needs pages made of references to systems, which changes how the app paints them: not done while one track's pages hold a few MB and relaying them out takes half a millisecond; a full score of this size is where it would pay |
| 2026-11-27 | find the layout issues of all 20 staves of the large song on A4 pages (126 pages, none found) | 31.2 ms, 0.25 ms a page (57 ms with one sweep per system) | first version (ADR-0150): the boxes of the roles that must not touch, swept from the left in bands two staff spaces high, so that a box of a 20-staff system meets the few at its height instead of every staff's. On one thread; the app will look only at the pages an edit changed |
| 2026-11-27 | the app's layout issues after an edit: find those of all 20 staves of the large song on A4 pages (126 pages); tell which of those pages a layout left as they were, each compared to the end with the same page laid out again | 20.7 ms, 0.16 ms a page; 1.95 ms, 15 us a page | the layout worker keeps the issues of the pages it laid out last and checks again only the pages that differ (ADR-0150): an edit that changes one page costs about 2.1 ms on the worker instead of 20.7 ms, and nothing on the interface thread but a pointer compared per page |
| 2026-11-27 | lay out the notation of one 500-measure track on A4 pages, on one thread: as it is; with a second voice a whole step under the first on every beat | 8.1 to 8.8 ms (unchanged); 16.05 ms and 17.15 ms against 15.79 ms and 16.82 ms without the rule, in two runs of each build in turn | two voices on one staff kept apart (ADR-0151): only columns with chords of several voices are looked at, their few chords against each other, nothing allocated. 2 % on the worst case, where every column moves a chord; nothing on one voice |
| 2026-11-27 | the large song without breaks: copy it; insert a measure at its start; write and read its `song.json`; save and open its `.ghost` file | 66 µs; 24 µs; 46.3 ms; 42.7 ms; 75.0 ms; 59.0 ms (77 µs; 19 µs; 46.8 ms; 45.4 ms; 76.3 ms; 55.6 ms on `main`: fastest of three runs of each build, run in turn) | measure layouts (ADR-0152): a scope without breaks is one null pointer, so a song without them copies, saves and opens as before and writes the same bytes; the differences are run-to-run noise |
| 2026-11-27 | the same with a system break before every measure, in the song's measure layouts and in each of the 20 tracks' | 73 µs; 25 µs; save 83.2 ms; open 57.9 ms; `song.json` 8.2 MB (7.9 without), `.ghost` 70 KB (41 KB) | the most breaks a song holds: each scope is one 1 KB vector of two-byte entries, shared by copies; inserting a measure copies the 21 vectors once |
| 2026-11-29 | a step of a grip's drag on one track of the large song on A4 pages: copy the song, give one column of measure 250 a quarter staff space more room, lay the copy out with the cache that laid out the step before; laying out again after a change of room alone | 0.67 ms; 0.52 ms (1 of 125 systems laid out) | the app shows each step of a drag without editing the song (ADR-0152): the copy shares every measure but the one the room replaces, so copying it and running the command cost about 0.15 ms, and the layout lane runs only the newest step; letting go makes a song equal to the last step's by value, whose layout reuses every system |
| 2026-11-29 | the short and long voices of the large song's 20 tracks, as the app finds them after a layout: all of them; again after an edit that takes a beat from one measure, given what was found before | 1.23 ms; 54 µs | the app keeps what it found in every measure the new song shares with the one it checked (ADR-0051), so an edit sums only the measures it replaced; the 54 µs are the walk over 10,000 measure addresses, `validate()` takes 3.4 ms for the whole song |
| 2026-11-29 | the gaps of short voices the app marks over a page it shows: the first A4 page of all 20 staves of the large song with every voice a beat short (10,000 short voices, 60 on the page) | 27 µs | the worst case: the issues of measures the page does not show are passed over by their index, and each gap on the page costs one free-slot caret band |
| 2026-11-29 | one second of a chord of six SFZ voices at 48 kHz, clean and through the distortion a distortion guitar's track plays through | 1.87 ms; 3.07 ms | first version (ADR-0203): the clipper and the cabinet run at twice the rate, two `tanh` a frame. 1.2 ms a second for a driven track, 0.12 % of one core; clean tracks are not touched |
| 2026-11-29 | lay out the notation of one 500-measure track of the large song on A4 pages, on one thread: as it is; with a sound change at the start of every measure | 7.7 ms; 10.2 ms | first version (ADR-0208): each measure of the track's first staff looks for its sound changes with one binary search, which finds none in a song without them; 500 names above the staff cost about 5 µs each. An edit of a sound change lays out again only its measure and the next |
| 2026-12-01 | what a sequence of the large song holds, from `bench -- "[memory]"` (notes and measures by capacity, events by count): as it is; with every four measures repeated | `PlayedNote` 64 B before and after, `NoteEvent` 32 B; 160k played notes 10.2 MB, 320k events 10.2 MB, 20.5 MB in all; 320k notes and 640k events, 41.0 MB | each played note knows where it is written (ADR-0211): measure, beat, grace, note and string fit in what four 64-bit indices and the 6 bytes after `struck` left, as 32-bit indices, so the link costs a note no memory. Sizes from the `dev` build, which optimisation does not change; release-build sequencing time and override deltas measured on 2026-12-18 under "The piano roll" below |
| 2026-12-01 | import a 2.8 MB text tab with `ghostnote-cli import` (5,000 six-string staves of four measures, 20,000 measures, each with a PM line, chord names and a line of prose): processor time; peak working set | 4.0 s; 115 MiB (opening the same song from `.ghost`, with the same report: 1.8 s; 152 MiB) | first version (ADR-0209), one pass over the lines, which stay views into the text; what each column holds is counted once per staff. Time and memory grow in step with the file: 5,000, 10,000, 20,000 and 40,000 measures take 1.2, 2.4, 5.4 and 11.7 s and 40, 65, 115 and 214 MiB (a busier run). Measured with the debug build, the others' builds running |
| 2026-12-02 | import a 3 MB text tab with `ghostnote-cli import` (5,000 six-string staves of four measures, each with a PM line, chord names and a line of prose): as it is; with a verse under every staff (80,000 syllables); with a four-string bass under every guitar, written as runs of ten lines, and the same staves with a blank line between: processor time; peak working set | 2.7 s, 99.6 MiB (the build before: 3.2 s, 99.2 MiB); 3.4 s, 127.6 MiB; 5.2 s, 171.6 MiB against 4.9 s, 171.5 MiB | what the first version left (ADR-0254): each string is read once across its whole staff, bar lines included, so the reader is still one pass over the lines. The verse costs what the song holds of it: the same song opened from `.ghost` takes 34 MiB more with its lyrics than without. Parting the runs compares the pitch classes of the letters with the tuning presets (a first try built a tuning for every parting it scored and took 1.8 s more). Debug build, lowest of two or three runs, the machine busy with other builds |
| 2026-12-02 | import the 3 MB text tab of the row above with `ghostnote-cli import`, release build: as it is; placed by a beat of four columns (`--beat-columns 4`, ADR-0256); with a verse under every staff; with a bass under every guitar as runs of ten lines, and the same staves apart; twice as long (10,000 staves, 40,000 measures, 5.9 MB). Opening the same song from `.ghost` (`dump`), without and with the verse: processor time; peak working set | 0.17 s, 38.1 MiB; 0.16 s, 38.1 MiB; 0.22 s, 45.5 MiB; 0.36 s and 0.33 s, 61.4 MiB; 0.34 s, 66.9 MiB. From `.ghost`: 0.06 s, 54.5 MiB; 0.08 s, 66.1 MiB | the release figures the debug rows left to take (ADR-0209, ADR-0254): 16 times faster and 2.6 times lighter than the debug build. Time and memory grow in step with the file (twice the staves, twice the time and 29 MiB more): the reader is still one pass over the lines. Reading the text costs about three times what opening its `.ghost` does, and holds less at its peak. Processor time and peak working set read from the process's handle once it ends (Windows counts the time in 15.6 ms steps), lowest time and highest peak of seven runs, another session's tests running |
| 2026-12-02 | the large song of the benchmarks (33 MB of MusicXML) imported from a file; written as a `.ghost` file; exported as `.mxl` (`bench -- "[io]"`, the two builds run alternately three times, the machine busy with other builds) | 90 to 105 ms; 71 to 73 ms; 360 to 438 ms before. Now 80.6 ms (one run of three 185 ms); 70 to 72 ms (one 80 ms); 363 to 393 ms | IO-4 and IO-2 of the resource study. A file is read part by part, each part parsed on its own on the thread that reads it and freed once read, at most four at a time (ADR-0239): the parsing that ran on one thread before any part was read is now spread over four. Finding the parts takes 3 ms for the 33 MB; walking through every tag of each part took 32 ms and was not kept. The `.mxl` export reserves 150 bytes of text per beat or note for the compact text archives get (measured 148, against 258 for indented text), and the zip buffer starts at a 32nd of what it packs instead of a quarter; the archive written is the same, entry for entry. The text import (`import the large song from MusicXML`) still parses the text whole and did not change |
| 2026-12-01 | export the large song of Heavy use (20 guitar tracks, 1000 s) with `ghostnote-cli render-audio --out`, built-in synthesizer, release build: one minute of it (`--measures 1 30`) as 16-bit WAV; the same as 32-bit floats; as 20 stems; the whole song (wall, processor; peak working set / private) | 0.52 s, 1.72 s; 0.50 s, 1.73 s; 3.23 s, 3.58 s; 5.53 s, 30.1 s. 68.7 / 63.6 MiB; 68.3 / 63.2; 68.7 / 64.0; 68.5 / 63.8 | first version (ADR-0210): the file is written a second at a time as it renders, so a minute and the whole song peak at the same memory (the debug build: 110 MiB for one minute and for five). A minute renders 115 times faster than real time. The whole song committed 75 MiB on 2026-11-27, when every event dispatched was logged; it is logged now only with `--events`. The stems render one after another, each its track alone on one thread, and each renderer sequences every track: rendering them side by side, or all from one renderer, is where to look when stems are slow. Median of three, with other builds running on the machine |
| 2026-12-01 | one second of the large song playing in the player, 512-frame blocks, built-in synthesizer: all 20 tracks heard; 19 of them muted | 10.58 ms; 10.45 ms before. Now 10.66 ms; 0.58 ms | a track that mute or solo keeps quiet runs no sound once it is mixed at silence (ADR-0222, AUDIO-1): its events are only followed, so that the notes it holds are struck again when it is heard again. Soloing one track of twenty costs about what that track does alone (18x less than before). The offline renderer leaves such a track out too; 76 WAV files of corpus songs with tracks muted and soloed, whole, one measure and as stems, are the same bytes before and after. Before and after run alternately, three rounds, lowest mean of each |
| 2026-12-01 | the same through MuseScore General | 73.7 ms; 73.9 ms before. Now 73.8 ms; 3.70 ms | 20x less with one track heard. FluidSynth ends the voices a reset silenced only as it renders, so a muted track's sound runs one more block, unmixed, before it stops; without it a paused player would never go idle |
| 2026-12-02 | the voices each track's sound holds as the large song of the benchmarks renders through MuseScore General, read every 64 frames and after every note struck (`bench -- "[voices]"`, its first 30 s): its 20 tracks as electric guitars; as grand pianos | 12.75 voices on average and 16 at most a track, for 1.88 notes held and 2 at most (6.80 voices a note held); 34.0 and 42 (18.1 a note held) | AUDIO-4 of the resource study (ADR-0240): the voices are mostly the release tails of notes let go, which are the sound. Against the single-thread row above (74.9 ms a second for 255 voices in this check's runs) a voice costs 0.29 ms of one core for each second it sounds. The large song of `scripts/usage.py` plays grand pianos, its MusicXML naming no instrument: its render through the SoundFont (464 s of processor time for 1000 s, Heavy use) pays for 34 voices a track, not 13. Polyphony and interpolation were tried and not kept (`docs/resource-study/audio-playback.md`, AUDIO-4) |
| 2026-12-01 | one second of a sound with no voice sounding, 512-frame blocks: built-in synthesizer; SoundFont (MuseScore General); SFZ sampler; the sampler through the distortion | 7.6 µs; 135 µs; 4.1 µs; 0.78 ms | AUDIO-2 measured: at most 0.08 % of a core for a track resting through the distortion, 0.014 % through a SoundFont (twenty resting SoundFont tracks: 0.27 %, against 7.4 % to play them). Not skipped: the gain is that small, and a skip would let FluidSynth's output depend on how its renders are split (its 64-frame blocks) unless it caught up before the next note, while the drive would have to know its tail had passed. A track with sound changes runs one such sound per program, also left as is |
| 2026-12-02 | export the large song from the app's document (`ghostnote_app_tests "Export benchmarks"`, release build, the two builds run alternately three times): the time the export call holds the interface thread, as MusicXML; as `.mxl`; as MIDI (median of five calls each) | 100 to 155 ms; 349 to 389 ms; 29 to 32 ms before. Now 0.016 to 0.032 ms; 0.014 to 0.018 ms; 0.015 to 0.016 ms (longest 0.069 ms) | UI-1 and IO-1 of the resource study: MusicXML and MIDI are written on the export queue's worker, as the PDF is (ADR-0238), with the song shared, not copied. The time until the file is on the disk is unchanged (103 to 153 ms; 358 to 362 ms; 30 to 36 ms), and so are the bytes written. MIDI now goes through `io`'s atomic write (flushed, then renamed) like the others |
| 2026-12-02 | export the large song as audio from the app's document, through the built-in synthesizer into a 16-bit WAV file, its 1000 s (`ghostnote_app_tests "Export benchmarks"`, release build, three runs of five calls each): the time the call holds the interface thread; the time until the file is written | 0.017 to 0.030 ms (median), 0.253 ms at most; 2.8 to 5.3 s | ADR-0250: rendered on the export queue's worker a second at a time, the window going on; the window reads how far it got five times a second, and a stop is heard after the second being rendered. The render and the bytes are `ghostnote-cli render-audio`'s (5.53 s for the same song on 2026-12-01); the spread here is other builds sharing the machine |
| 2026-12-02 | export the large song of Heavy use (20 guitar tracks, 1000 s) with `ghostnote-cli render-audio --out`, built-in synthesizer, release build, as 16-bit WAV, 16-bit FLAC, MP3 and Ogg Vorbis at their default quality: the whole song, the encoder on the render's thread and on a thread of its own; one minute of it (`--measures 1 30`); peak working set / private; the file | 4.53, 7.10, 9.68, 9.78 s, then 3.41, 4.99, 6.47, 7.68 s; 0.46, 0.40, 0.57, 0.52 s; 71.4 / 65.7 MiB for each format (0.3 MiB more with the writer thread); 192.4, 29.3, 7.2 and 6.3 MB (100, 15.2, 3.8 and 3.3 %) | ADR-0251: FLAC through libFLAC at level 5, MP3 through LAME at quality 0.8 (58 kb/s here, the guitar parts simple), Ogg Vorbis through libvorbis at 0.6 (50 kb/s). An encoder costs as much as the render of 20 tracks on every core or more (LAME about 6 s of one core for the 1000 s), so `renderInto()` hands each block to a writer thread and renders the next meanwhile, one block more held: 25 to 34 % off the whole song, the same bytes. The Windows package grows by 683 KiB (LAME's DLL, mpg123's and 18 KiB of libsndfile). Median of three, other builds running on the machine |
| 2026-12-02 | export the large song of Heavy use (20 guitar tracks, 1000 s) with `ghostnote-cli render-audio --out`, built-in synthesizer, release build, 16-bit WAV: the whole song; without the master's chain (`--no-master`); normalised to a peak; to a loudness; one minute of it (`--measures 1 30`) as 20 stems; the same normalised to a loudness. Peak working set / private | 2.78, 2.77, 3.77, 3.78 s; 1.56, 3.38 s (medians 2.82, 3.15, 3.78, 4.56; 1.59, 4.85 s). 71.4 to 71.6 / 65.5 to 66.3 MiB in every case | ADR-0252: normalised, the render goes into a scratch file of floats as it is measured (384 MB for the whole song) and is read back, scaled and encoded, with no second render: 1.0 s more for a peak or a loudness, at the same peak memory. Normalised stems take the mix's gain, so the mix renders once more, measured only, and every stem is read back: twice the time of the minute's stems, which still render one after another. Leaving the limiter out costs nothing. Lowest of three rounds of the six run in turn, each started once the machine was quiet (medians in brackets: other sessions' builds came and went) |
| 2026-12-02 | export the large song of Heavy use (20 guitar tracks, 1000 s) as stems with `ghostnote-cli render-audio --stems`, built-in synthesizer, release build, 16-bit WAV, the builds before and after run in turn: one minute (`--measures 1 30`, 20 files); the same normalised to a loudness; five minutes (`--measures 1 150`); the whole song as one file. Peak working set / private | 1.53, 2.72, 6.87, 2.87 s before; 0.33, 0.76, 1.18, 2.81 s after. 71.4 / 65.7 MiB before in every case; 81.3 / 75.6, 77.1 / 71.6, 81.1 / 75.5 and 71.5 / 65.7 MiB after | ADR-0253: the stems render side by side, as many at once as the machine has threads (12 cores, 24 threads: all 20), each on one thread and making only its own track's sound and events: 4.6 to 5.8 times faster, the same bytes as WAV, FLAC and normalised. The processor time doubles (2.7 to 5.2 s for the minute), the cores' second threads each slower than one alone. A first version, every renderer still making every track's events, peaked at 148 MiB: 20 copies of the song's events at once. The 3.2 s the roadmap gave for the minute's stems (2026-12-01) had come down to 1.5 s since, a stem's other tracks no longer run (ADR-0222). Median of three rounds of the eight run in turn, each started once the machine was quiet; the whole song six times each, in alternate order, as the second of two 192 MB files written one after the other ran up to 0.6 s slower whichever build wrote it |
| 2026-12-02 | an edit in the app on the large song of the benchmarks (20 tracks, 500 measures), release build, offscreen, 48 tempo changes and 44 mix changes with their undos, song panel closed and open, two runs: the time the song's change signal takes (median) and how many times the track list is built per edit | 4.3 to 5.7 ms, 23 builds; mix changes 4.5 to 5.9 ms, 23 builds, before. Now 0.65 to 0.76 ms, 1 build; mix changes 0.78 to 0.93 ms, 1 build | UI-2 of the resource study: `tracks()` was built by the track list model, the two sound menus and each of the 20 rows of the song panel, which exist with the panel closed too. It is now built once for each state of the song and handed out after that, a row asks the panel's own count, and the tuning presets are parsed once instead of on every lookup. The 1.1 to 1.8 ms recorded on 2026-11-24 predate the sound menus. Measured with timers that are not kept |
| 2026-12-02 | what the app's layout worker keeps of the views of the large song, from `bench -- "[memory]"` (the systems kept for the next edit and the pages or strips, vectors by capacity): the six views of one track; of every track; of one track of 1500 measures. Counting the largest, every track as notation and tablature on pages, after a layout | 28.4 MB (6.3 MB the largest); 468.6 MB (108.4 MB the largest, both continuous); 85.2 MB. 0.25 ms, 1.12 ms before | the views kept are bounded by 128 MiB as well as by six (ADR-0242, LAYOUT-2, DESIGN-1), the one laid out last always kept: the largest view of every track fits with views of one track around it, and the six views of one track of a song three times as long all stay. The cache counts each system once, when it lays it out, so only the pages are counted whole after a layout |
| 2026-12-02 | the app holding the large song of Heavy use, release build, `scripts/usage.py`, held 10 s, working set / private MiB: open on one track; every track shown (`--track all`); every track shown in each of the six views in turn (`--every-view`) | 245.9 / 261.4; 320.5 / 341.3; 545.5 / 585.7 before. Now 245.7 / 259.2; 320.3 / 340.5; 360.3 / 371.7 | the five views of every track kept besides the one shown took 225 MiB; with the budget, 40 MiB. The peak while the six views are laid out stays (663 / 693 before, 690 / 724 after): a view is laid out whole before the views used longest ago go. Median of three, other sessions' builds and tests running on the machine |
| 2026-12-02 | `ghostnote-cli` on the large song of Heavy use, release build: one track as PDF pages; every track as notation and tablature on fitted PDF pages; the same in strips; `edit lock-breaks` of every track | 0.133, 0.221, 0.184, 0.319 s before; 0.124, 0.225, 0.193, 0.340 s after | one entry lays out a view on pages, in strips or as a scroll (ADR-0243): the same steps in the same order, and the PDF files and the strips and scroll as `--json` the same bytes before and after. Lowest of eleven runs of each build in turn, the machine busy with other builds (medians up to four times higher). `lock-breaks` now fits the staff space as the view does, so on 20 tracks it locks the 51 systems the view shows (at 0.61 mm) instead of 167 (at 1.75 mm) |
| 2026-12-02 | the large song laid out again after a one-note edit, release build, the two builds run in turn (`bench`, "Notation benchmarks" and `[relayout]`): the 20 staves on A4 pages; one track; through the view as the app lays it out, every track as notation and tablature on pages; one track; every track in strips. Telling which of the 20 staves' 126 pages an edit left as they were | 4.5 to 4.8 ms; 0.55 to 0.85 ms; 12.5 to 14.1 ms; 1.0 to 1.6 ms; 35.6 to 39.2 ms; 2.1 to 2.4 ms before. Now 1.37 ms; 0.22 ms; 3.8 to 6.5 ms; 0.20 to 0.28 ms; 32.8 to 34.5 ms; 10 to 17 µs | the cache keeps the pages it hands back and of each system only where it is on them (ADR-0244, LAYOUT-1): a page an edit left alone comes back as the same page (124 of 126, 41 of 42), told apart by address (LAYOUT-4), and a page filled again copies the systems that did not move. A change of breaks that lays out 100 of 150 systems moves 40 more, laid out again: 1.7 ms instead of 1.3 to 1.6. Strips gain no time until LAYOUT-3: their one endless page is filled again |
| 2026-12-02 | what the app's layout worker keeps of the views of the large song, from `bench -- "[memory]"` (vectors by capacity, a page the cache and the view share counted once): the six views of one track; of every track; of one track of 1500 measures; every track as notation and tablature on pages; the same in strips | 28.4 MB; 468.6 MB; 85.2 MB; 104.6 MB; 108.4 MB before. Now 20.1 MB; 335.6 MB; 60.3 MB; 52.3 MB; 102.5 MB | the geometry is held once (ADR-0244): the systems kept besides the pages go. A view of strips still keeps its endless page (46.6 MB) besides its strips (55.9 MB) until LAYOUT-3. Counting the bytes a view holds looks each page up among the cache's: 0.19 ms instead of 0.11 |
| 2026-12-02 | the app holding the large song of Heavy use, packed build, `ghostnote.py usage -- --only idle`, held 10 s, working set / private MiB, two runs of each build in turn (each the median of three): open on one track; every track shown; every track shown in each of the six views in turn | 244.5 / 260.7 and 243.4 / 259.2; 316.2 / 339.6 and 320.0 / 340.5; 354.1 / 368.8 and 377.6 / 392.1 before. Now 241.6 / 257.8 and 242.1 / 258.3; 286.3 / 307.7 and 284.8 / 308.2; 350.4 / 363.7 and 349.0 / 376.4 | every track shown holds 32 MiB less (ADR-0244). The six views stay near the 128 MiB budget of ADR-0242, which now holds more views laid out |
| 2026-12-02 | the continuous view of the large song laid out again after a one-note edit, release build, the two builds run in turn three times (`bench -- "[relayout]"`): every track as notation and tablature in strips; one track | 30.7 to 31.5 ms; 1.25 to 1.48 ms before, on the quietest run (up to 67.8 ms and 3.9 ms with other builds running). Now 3.7 to 3.9 ms; 0.20 ms (up to 9.7 ms and 0.57 ms) | the strips are stacked straight, each from its own top (ADR-0245, LAYOUT-3), so to the page cache a strip is a page (ADR-0244): 41 of 42 strips, 17 of 18, handed back as they were. Strips now cost what pages do (3.7 to 4.0 ms, 0.20 ms) |
| 2026-12-02 | what the app's layout worker keeps of the views of the large song, from `bench -- "[memory]"`: the six views of every track; every track as notation and tablature in strips; the six views of one track; of one track of 1500 measures | 335.6 MB; 102.5 MB; 20.1 MB; 60.3 MB before. Now 213.6 MB; 46.6 MB; 13.3 MB; 40.1 MB | a view of strips no longer keeps the endless page they were cut from besides the strips (ADR-0245) |
| 2026-12-02 | the app holding the large song of Heavy use, packed build, private MiB, two runs of each build in turn: every track in the continuous view as notation and tablature; as notation (held 8 s); every track shown in each of the six views in turn (`ghostnote.py usage -- --only idle`, held 10 s, each the median of three) | 377.8 and 378.3; 380.4 and 381.2; 379.7 and 384.9 before. Now 344.7 and 338.5; 367.9 and 365.2; 407.6 and 396.1 | a view of strips holds 13 to 40 MiB less (ADR-0245). The six views in turn hold more: the views being smaller, the 128 MiB budget of ADR-0242 keeps five where it kept two (the next row; peak 504 to 520 before, 562 to 591 now). Typing 40 notes, the views of one track and every track shown on pages unchanged |
| 2026-12-02 | why the six views in turn hold more after ADR-0245: the app counting, after each layout, the views it keeps, their bytes and the heap it has allocated (a trace in its layout job, packed build, offscreen, the large song of `scripts/usage.py` with `--track all --every-view`, two runs of each build: main with ADR-0245 undone, and main) | 2 views kept, 77.7 MiB counted, 147.9 MiB of heap allocated before. Now 5 views, 112.9 MiB, 183.1 MiB, the same in both runs | the heap grows by what the counts grow, 35.2 MiB: the views are smaller, so the 128 MiB budget of ADR-0242 keeps more of them, and going back to one lays out nothing. No leak and no heap held on to: no layout issues kept, the heap committed following the heap allocated. The notation library alone, the six views kept as the app keeps them on the large song of the benchmarks, ends at 96.5 MiB counted and 158.2 MiB private, against 115.1 and 180.7 before. Nothing to change |
| 2026-12-02 | the dev build with the test sources found by their names (ADR-0260): a build with nothing to do, five times; a build after `tests/CMakeLists.txt` changed, which configures again, three times; the check of the folders a build runs first (`cmake -P VerifyGlobs.cmake`, ten times) | 3.2 to 8.0 s; 15.6 to 46.1 s before. Now 3.2 to 8.1 s; 16.2 to 35.2 s; 83 to 91 ms on the quickest runs for 39 globs | the five test folders join the 34 globs of the CLI's case folders (ADR-0213) that each build checked already. Both builds measured with other sessions' builds running, which is the spread; the tests are the same 2180 |
| 2026-12-02 | the app's start with its command line read in one module (ADR-0261): `ghostnote --hold 1 --settings <folder>` on the offscreen platform, dev build, fifteen runs after one that warms the disk, from the application made to the QML engine made, which takes in the translations, declaring and reading the options, the settings and the recovery folder | median 43.6 ms (40.1 to 65.9) before. Now 43.1 ms (41.0 to 70.8) | the same: reading the 37 options was never what the start waits on. The options read are kept as before, in one `CommandLine` on `main()`'s stack that `Startup` copies its `StartupOptions` from, now with the panels' seven flags and the settings folder |
| 2026-12-02 | the layout job of one view through `LayoutMemories::layOut()` (candidate 10 of the architecture review), release build, `ghostnote_app_tests "Layout memories benchmarks"`: one track of 120 measures on a 50 by 70 mm page, one of them wider than the page | the same code ran inside `ScoreDocument`, where nothing timed it alone | 74 ns to give a view shown again its pages; 34.6 us to lay out an edit to the last measure and check its page again; 1.15 ms to lay the view out for the first time and check every page | moved as it was: the same layouts, the same issues found, the smoke tests' layout counts unchanged. Nothing more is kept: `ViewLaidOut` is what a layout hands back, moved into the `ScoreLayout` the window gets, and a view shown again copies its list of page issues once, as before |
| 2026-12-02 | reading options kept in `TextReadings` (ADR-0262), release build, `ghostnote_app_tests "Text readings benchmarks"`: a tab of three staves, two sizes | the same rules ran inside `ScoreDocument`, where nothing timed them alone | 10.6 ns to decide what to do about options asked; 88.8 ns to record a reading put in place and return to the state before, as undo does; 17.4 us to read the tab again, on a worker | what the window does for a reading is nothing next to the read itself. Memory: an open song read from text keeps one more `io::TextTabOptions`, those asked last, 32 bytes, and its tunings while some are asked |
| 2026-12-02 | the CLI's song file opened one way, its warnings on stderr (candidate 12 of the architecture review): `ghostnote-cli read` on the 50 songs of `tests/corpus`, and `read gp/band.gp` timed 25 times, dev build | the warnings dropped; `read band.gp` median 48.3 ms (33.2 to 62.0) | 23 of the 50 songs say what they could not keep, 38 lines and 6.1 KiB of stderr in all, at most 4 lines (703 bytes) for one; `read band.gp` median 47.2 ms (32.6 to 152.7) | the same time: checking the extension and that the file exists before it is read costs nothing next to reading it. Nothing more is kept: the warnings are printed as they come and dropped with the read |
| 2026-12-02 | the values `ghostnote-cli` reads from words in one module (ADR-0263), release build, `bench -- "[values]"` | a tuning by its open strings parsed inline, as the commands and steps did: 161 ns | the same through `readTuning()`: 169 ns; a time signature 17 ns, a key 28 ns, a duration 18 ns; a tuning that is none 643 ns, its failure listing the presets | the same work: the readers call the parsers each place called, and a failure builds the list of names it did before. Nothing is kept; the CLI's steps library holds the readers once instead of the executable and the steps each holding theirs |
| 2026-12-02 | the bytes of `ghostnote-cli`'s replies to an agent on a song of 128 measures and four tracks (`tests/cli/reply_bytes.py`, held at `tests/cli/reply_bytes.json`): `read`, all its pages; its first page; `--json read`, all pages; `find --issues` on the song in 5/4 (512 issues), all pages; `edit --changes` raising those 512 issues; `edit --help`; the list of commands; `render --help` | 27,397 B; 4,023 B; 28,884 B; 22,371 B in six pages; 4,054 B (45 listed); 2,614 B; 3,323 B (was 5,581); 4,005 B (was 4,876) | ADR-0234: replies cut into pages of 4096 bytes with a cursor, up to 32768 when asked; joining the pages costs 1 % over one reply of 27,155 B. A change that raises a figure raises it in `reply_bytes.json` and says why |
| 2026-12-02 | read the large song in the compact notation (`bench -- "[read]"`, release build): 4 measures of its 20 tracks; 4 measures of one track; the whole song; the 80 `write` lines of the 4 measures run back on it, unchanged | 0.65 ms; 30 us; 78 ms; 0.37 ms | first version (ADR-0231): what the chat's `read` tool will run on the open song, whose limit is 5 ms; the 4 measures are 6.0 KB of text, the whole song 724 KB against 8.7 MB from `dump --json`. The debug build takes 10.9 ms, 0.32 ms, 561 ms and 6.8 ms. Through `ghostnote-cli`, a call is mostly opening the file: about 1 s in the debug build whatever is read |
| 2026-12-02 | the READMEs held to what the code declares (ADR-0264), dev build: the steps of the `app-commands` table fitted to the steps' forms; `cli.readme_names_what_is_declared`, median of 5; the app's options against its README; the bytes of `app-commands` and `--json app-commands` | the table's steps checked by their verbs only; no check of either README; 10,264 B and 9,624 B | its 111 steps fitted to the 98 forms in 13 ms; 3.0 s (2.0 to 7.2), 46 runs of `ghostnote-cli` for 36 subcommands, 132 options and 98 forms; 0.14 s with the process's start; 10,306 B and 9,666 B | tests only. The 42 bytes more are four steps of `edit.measure` written as their forms instead of `...`; nothing the app or the CLI does changes, and nothing more is kept |
| 2026-12-02 | one second of a song of 20 guitar tracks playing in the player, 512-frame blocks, built-in synthesizer, release build: no mix changes; a gradual volume change and a pan change every two measures on every track | 14.98 ms; 15.78 ms before. Now 14.95 ms; 15.89 ms | playback moves a track's mix changes along the offline renderer's grid of 256 frames, through the same function, so that an export is what playback plays, sample by sample (ADR-0191): two levels looked up every 256 frames instead of one a block, for tracks with mix changes alone, 0.7 % more for twenty of them; nothing allocated. A track without mix changes mixes as before. The render's own mixing is the same arithmetic. Before and after run alternately, three rounds of seven, lowest of each; a benchmark not kept |
| 2026-12-08 | one second at 48 kHz of a chord of six SFZ voices through the distortion, less the same chord clean; a sampler with no voice sounding, through the distortion (`bench -- "sampler benchmarks"`, release build, under load, three rounds: median and lowest) | 1.78 ms (lowest 1.14); 40 µs, was 1.1 to 1.75 ms | the drive on the saturation core (ADR-0344): the same cost while it sounds as the first version (1.2 ms), the curve antialiased and the half-band filters doing what `tanh` and linear interpolation did; and asleep on silence, as an effect chain is, so a resting distortion track costs 40 µs a second instead of 0.78 ms. Where it sleeps and wakes is counted sample by sample, so its output still depends on the samples alone |
| 2026-12-10 | the command palette, ten texts typed and taken back a key at a time (`palm mute`, `export pdf`, `8va`...): the search alone, `CommandSearch` built with `cl /O2` against Qt 6.12, 236 commands, with the bold names of the 12 rows shown; making the commands ready as it opens; the palette in the app (debug build, 283 commands), `refresh()` and the list laid out, 1,720 keys | 10 µs a key, was 300; 290 µs, was 205; 12.3 ms a key, was 54.5 | ADR-0420: the commands are folded and sketched once as the palette opens, a growing text searches only what the shorter one found, Backspace shows again what a shorter text found, the bold names are made for the rows shown, and the rows change in place so that the list keeps its items. The old and new search built from one harness and run in turns, three rounds; the app's two runs in turns with `main`'s. `bench -- "[palette]"` (hidden) holds the search's cases |
| 2026-12-17 | whole-song transposition of the large song (20 tracks x 500 measures, `release` preset, 100 samples mean): `apply` and `revert`; `Document::redo` and `undo`; `execute` and `undo` with a snapshot alive | 1.87 ms; 6.19 ms; 30.94 ms before. Now 180.0 µs; 3.96 ms; 25.98 ms | CORE-1: `ReplaceMeasure` takes an optional `SoundChange` hint (`Unknown`, `Changed`, `Unchanged`) and caches the result of `soundTheSame()` on first `apply()`; `makeTranspose` marks pitched measures as `Changed` and `resetLayout`/`setVerse` mark `Unchanged`, skipping beat copies and allocations during `apply()` and `redo()` |
| 2026-12-18 | SFZ library of 64 mixed samples (16 mono WAV, 16 stereo WAV, 16 mono FLAC, 16 stereo FLAC; 10 s each at 44.1 kHz: 43.14 MiB on disk, 107.7 MiB mono floats), `release` preset (`ghostnote-cli` and `bench -- "realistic SFZ library footprint and switching"`): open; open with 1 missing sample; 1 vs 4 shared tracks (`render-audio`); library switch A -> B -> A | `sfz` load 49.3 ms (peak WS 144.0 MiB, peak commit 167.2 MiB); missing 47.8 ms (144.2 / 167.3 MiB); render 1 track 148.4 / 169.4 MiB, 4 tracks 147.0 / 169.4 MiB; in-process switch 51.2 / 50.8 ms (settled 118.7 / 120.3 MiB WS, 116.9 / 118.7 MiB commit) | Release figures replacing the 2026-11-26 debug row (which took 310 ms and 177 MB peak working set on WAV-only samples): mono/stereo WAV and FLAC share one `SfzData` across 4 tracks with no per-track sample growth, missing samples drop only their region cleanly, old banks release on switch, and renders before and after are byte-for-byte identical (see section below) |
| 2026-12-23 | lay out notation and tablature of one track on A4 pages; all 20 staves; one track after a change of layout settings; a step of a drag of a grip (`release` preset, best of three rounds with the build before run in turns, 24 threads) | 2.01 ms; 18.5 ms; 1.99 ms; 0.37 ms (2.87, 24.7, 2.80, 0.52 ms before) | a staff writer asked for a list for each chord's noteheads, column, beam, dots and accidentals and gave it back at once, and the threads queued for the memory: nearly half of the samples taken of the running threads were in the heap. A beam is the first and last of its notes, a column a part of one list, and the others keep their room from one measure to the next: 27,700 requests for memory a layout instead of 126,600. |
| 2026-12-23 | what an identity for each strike costs (`release` preset, the build before and after in turns, lowest mean of three rounds): sequence the large song; one second of it playing, all 20 tracks heard, 512-frame blocks; one second of 32 sampled voices, each bending; one second of 32 plucked strings; what its events hold | 28.8 ms; 10.7 ms; 30.2 ms; 5.13 ms before. Now 28.7 ms; 10.8 ms; 31.0 ms; 5.11 ms. 320k events of 32 B, as before | one key on two strings is two notes (ADR-0486): the number and the staff fit in the 8 bytes `NoteStrike` had, and every holder of notes looks among those held on the key instead of in a table of 128. Differences are within what two runs of one build differ by, with other builds running on the machine |
| 2026-12-24 | the app on a song of 16 tracks and 480 measures, window of 2293 x 912 at 150 %, `release` preset under load, the build before and after run in turns: the interface thread's work for a step of a drag of the symbols panel's edge, alone, with Tracks, with the piano roll and with Effects under the score (median); from a tab to its first frame, coming back to Tracks and to Effects; private memory with both seen | 29 to 31, 35 to 46, 29 to 41, 32 to 57 ms; 94 to 109 ms, 268 to 291 ms; 383 to 395 MB before. Now 5 to 7, 14 to 16, 18 to 19, 11 to 13 ms; 16 to 23 ms, 28 to 53 ms; 391 to 397 MB | ADR-0489: only the symbols in sight are laid out while the edge moves and none of their pictures is painted, the two panes are kept while the song stays, and a painted item waits while it is hidden: 47 % of a step with Tracks open was painting the piano roll's lanes. The first showing of each costs the same, and so does an edit with both kept (4.3 and 5.0 ms, 4.0 and 4.3 before). |
| 2026-12-24 | songs that grew with the square of their size, processor time of the optimised CLI, medians: one track of 2000 measures of which all but the first repeat it (draw a page; play; export MIDI; export MusicXML); loading 32,000 loops; importing a MIDI file with 100,000 notes sounding at once | 246; 782; 396; 72 ms; 2213 ms; 3835 ms before. Now 42; 273; 35; 34 ms; 39 ms; 182 ms | what each repeated measure plays is found in one pass over the staff (`repeatSources()`), loop names are compared through a set and the waiting attacks are ended by index. The sequencer still looks each repeated measure up on its own. |
| 2026-12-24 | the app on a song of 16 tracks and 480 measures, window of 2293 x 912 at 150 %, optimised builds on a shared machine, before and after in turns, medians of 5: from asking for it to its first frame, the first time in a run and the second: Tracks; Effects; piano roll; instrument; rig; song panel; settings; chord explorer | 232, 40; 523, 221; 195, 26; 172, 16; 209, 13; 96, 5; 27, 11; 149, 11 ms before (without ADR-0489's kept panes). Now 30, 11; 58, 22; 36, 22; 20, 15; 45, 10; 7, 7; 13, 11; 36, 9 ms; Add track (ADR-0485) 76, 38 ms | ADR-0494: what was not opened is made while the person is still, in slices, and the lower panel keeps its rows while it is closed. About 55 MB more private memory once all is made. 40 digits typed with pauses of 0.45 to 0.9 s, two runs: median 29 ms a key and the six slowest 32 to 50 without the queue; 34, and 42 to 75, while it works. An edit with all made and closed 1.5 to 2.5 ms more than with nothing made. |
| 2026-12-24 | the same song, first opened in an empty window: longest block of the interface thread (three runs); making the output object; in the console, removing the last track, undoing that, removing the third, undoing that (interface thread, to its first frame) | 173 to 216 ms; 73 to 87 ms, in the first sound; 275, 203, 259, 269 ms before. Now 60 to 84 ms; the same, ahead of it; 23, 36, 40, 44 ms | ADR-0494: the symbols beside the score are made after its first page, and the console's list changes in place instead of taking a new array. |
| 2026-12-24 | songs of 16 and of 40 tracks and 200 measures beside one of 4 tracks, window of 2293 x 912 at 150 %, `release` preset, before and after in turns, medians of 6: longest block of the interface thread with Effects showing as the song opens, as one goes back to it, as a track is added; with the panel closed, the same | 254 and 318, 142 and 198, 44 and 206 ms; 80 and 64, 0 and 26, 31 and 192 ms before. Now 108 and 121, 73 and 74, 36 and 86 ms; 68 and 50, 36 and 34, 0 and 12 ms | ADR-0494: the console's channels are made a few in each frame and its pane stays while a song opens. Closed, it adds no channel. Going back to the song costs the closed panel a little more, as the list of tracks is made ahead again sooner and has to go. |
| 2026-12-24 | songs of 16 and of 40 tracks and 200 measures by turns, window of 2293 x 912 at 150 %, `release` preset, before and after in turns, medians, to the first frame: the other song with the Tracks tab showing; the same with the panel over the score; the tab, just after the other song | 179 and 173, 208 and 197, 79 and 94 ms before. Now 133 and 114, 130 and 123, 28 and 32 ms | ADR-0492: the rows of the tracks are made a few in each frame. The last of them comes at most 0.05 s later than before. |
| 2026-12-24 | the same drag of the symbols panel's edge with the piano roll under the score, song of 16 tracks and 480 measures, window of 2293 x 912 at 150 %, `release` preset under load, before and after in turns, nine drags of 60 steps each: the interface thread's work for a step (median of each drag); steps over 16.7 ms | 24 to 29 ms; 40 to 48 of 60 before. Now 15 to 16 ms, one drag 29; 8 to 24 of 60, that one 46 | ADR-0489: the roll's time is held a little wider than its room while the edge moves, so its lanes are painted as it starts and as it rests. The slow steps left are the one or two in which the drag starts, and four that are as slow with the panel closed. |
| 2026-12-26 | the app on a song of 16 tracks and 480 measures, window of 2293 x 912 at 150 %, `release` preset on a shared machine, before and after in turns. The first time each is shown, with nothing made ahead: Tracks; piano roll; instrument; rig; Effects. Going back to one shown before, medians of 3: piano roll; rig; instrument; Settings ▸ Score; Panels; Audio; Editor | 360, 241, 229, 243, 332 ms; 74, 25, 20, 65, 57, 33, 30 ms before. Now 110, 165, 67, 90, 128 ms; 14, 16, 17, 23, 22, 20, 21 ms | ADR-0496: menus and the tools of the other tabs are made when used, a lane shown again unchanged is not painted, and the rows of Settings are kept. Effects was made again in between by another change, so its two figures are not the same panel. |
| 2026-12-26 | the same song, window and machine: the interface thread's work for a step of a drag, median. The left edge with the lower panel closed; over Tracks; the right edge with it closed; over Tracks. The edge of the window over Tracks | 19.0, 30.6, 10.8, 22.5 ms; 53 ms before. Now 10.6, 12.5, 7.5, 9.7 ms; 37 ms | ADR-0496: 270 empty texts no longer have Qt go over 3,900 items at each move, and the fitted song is stretched, not painted, while the edge moves. Over the piano roll, instrument, rig and Effects every edge takes 6 to 14 ms. A third of what is left of the window's own is Qt looking for safe areas in every item. |
| 2026-12-26 | the same, with the instrument drawn as it is (ADR-0497): a step of dragging the left, right and bottom edge over it; going back to its tab; the first time, with nothing made ahead | 25.2, 22.6, 23.3 ms; 28 to 38 ms before. Now 11.5, 9.9, 10.2 ms; 11 to 15 ms; 84 to 95 ms | ADR-0496: its picture is stretched while an edge moves and painted as it rests, and its pane is kept, reading neither the caret nor what plays while hidden. |
| 2026-12-26 | the same song, window and machine, before and after in turns: from a letter typed in a search, or taken back, to its first frame, mean of a word written and deleted twice (a letter that changes nothing takes 7). Settings; symbols; keys; keyboard guide; add an effect; effect presets; the console's channels; percussion; rigs; the free rig's blocks; the rig library's pedals; 1,200 sounds | 30.3, 16.8, 12.9, 11.6, 24.7, 13.7, 12.8, 9.7, 8.1, 26.5, 35.0, 20.4 ms before. Now 14.4, 12.8, 8.7, 8.8, 10.4, 9.3, 10.8, 7.1, 7.2, 7.8, 7.5, 11.0 ms | `FoundRows` changes only the rows that differ, the rig's lists are read once instead of at each letter, and Settings remembers what a typed word is worth in each word of its options. The first letter in Settings and in the symbols still takes about 40 ms: it makes the rows. The command palette, the chords, adding a track and the block bar gained nothing from the same and are as they were. |
| 2026-12-29 | a sampled guitar of 4250 mono 24-bit FLAC samples (1004.5 MiB as floats), `release` preset, the builds before and after run in turns with other builds running: one second of 32 sampled voices, held, and each bending a whole step (`bench -- "sampler benchmarks"`, mean); a song of four guitars exported from the start of the process (`render-audio`, median of 4), on 24 threads and on 4; the same song with a second instrument over the same samples for the basses, and its peak working set | 40.7 ms, 46.1 ms; 2.38 s, 3.73 s; 4.21 s, 2066 MiB before. Now 5.2 ms, 17.3 ms; 1.26 s, 2.50 s; 1.48 s, 1067 MiB | the steady part of a note is made four frames at a time and asks nothing of the C library, the paths of the samples are resolved on every core, and instruments share the samples they both play (ADR-0509). 90 songs rendered as floats are the same bytes before and after on x86-64. With one instrument the peak is that of before |
| 2026-12-29 | a sampled drum kit of 1367 stereo 24-bit FLAC samples (904 MiB as floats), its files in the system's cache, `release` preset: a render of 8 to 14 s from the start of the process, three grooves of several forces, the kit read whole and as each plays it; the peak working set. With the kit read as played, in the player: opening it; preparing 480 measures of 15,360 strokes; the same again; with one new note, a soft snare, a loud crash, a ride | 0.43 to 0.46 s, 933 to 941 MiB whole. Now 0.17 to 0.29 s, 91 to 123 MiB. 59 ms; 35 ms; 11 ms; 15, 36, 34 ms | ADR-0512: a sample for each stroke as the kit opens, and the takes a song strikes before it plays. The renders are the same bytes. |
| 2026-12-29 | the same sampled guitar with its 4250 mono samples written in 16 bits, a song of four guitars exported with `render-audio` (`release` preset, the builds before and after run in turns with other builds running, median of 6), and its peak working set; the same with the samples of 24 bits | 1.40 s, 1048 MiB; 1.56 s, 1049 MiB before. Now 1.38 s, 557 MiB; 1.50 s, 1049 MiB | a sample that 16 bits hold exactly is kept in them (ADR-0473) and the voice makes floats of the four frames it reads, which costs it 0.2 to 0.6 ns a frame over the 2.4 to 3.6 of floats. The render is the same bytes before and after, with samples of either width, on x86-64 |
| 2026-12-29 | a sampled drum kit of 1403 stereo samples written in 16 bits, `release` preset, the builds before and after run in turns with other builds running: the peak working set of a render of 38 short grooves, the kit read whole (median), and what a kit holds, read whole and as four of the grooves play it | 947 MiB; 914 MiB, 74 to 103 MiB before. Now 505 MiB; 457 MiB, 37 to 52 MiB | each side of a sample that 16 bits hold exactly is kept in them (ADR-0473). The renders are the same bytes and take the same time, 0.56 s |
| 2026-12-29 | a song of 10 tracks and 2048 measures (296,960 notes), `release` preset, the programs before and after run in turns with other builds running: the processor time of `ghostnote-cli sequence` on it, from the start of the process, least of 9; the same with the human touch and the smart articulations of every track that has them | 0.52 s before. Now 0.55 s; 0.86 s | ADR-0513, ADR-0514: a track without them asks its player nothing, and what it differs by is less than what the runs do among themselves. With them it is 1 µs for each note played |
| 2026-12-30 | sampled instruments read whole and as a song plays them, `release` preset, files in the system's cache: what each holds in memory, and opening it. A guitar of 4348 mono samples in 16 bits, with a song of four guitars and every technique (128 s); a bass of 3692 mono samples in 24 bits, 19 s; an acoustic guitar of 4220 stereo samples in 24 bits, the first song; a piano of 1320 stereo samples in 16 bits, 11 s. In the player: preparing the first song, and the same again | 506, 1015, 2043, 845 MiB; 1.0 to 1.4 s whole. Now 56, 46, 237, 92 MiB; 0.1 to 0.4 s, and 7 to 105 ms with the song's samples. Again, up to 6 ms | ADR-0512 for every instrument: a sample for each key as it opens, and what a song may strike before it plays, read on every core. 40 s of each and 60 starts at random are the same samples of sound. The acoustic guitar did not fit in stereo, and was averaged to one side: now it is heard in stereo. |
| 2026-12-30 | from Play to the song playing, `release` preset, a guitar, a bass and a kit of sampled instruments, the device open at once: Play pressed as the song is shown, and a second later; 3 runs each. A band of 19 s; four guitars and every technique, 128 s | 93 to 122 ms, and 680 the first time the files were read; 47 to 52 ms. Now 3 to 4 ms; 2 to 4 ms | ADR-0520: the song shown is made ready half a second later, on a worker. The interface thread was held 0.6 ms at most. The time a real device takes to open comes on top, before and now. |

The painting and export benchmarks (`-- "[app]"`) live with the app tests, which need Qt;
`bench` builds and runs them after the others when the app is built.

`python scripts/ghostnote.py bench -- "[memory]"` prints the size of the model types
and what a sequence of the large song holds;
`-- "[io]"` prints the size of the large song as JSON, as a `.ghost` file, as
MusicXML, as `.mxl`, as MIDI and as GPIF.

### Periodic runs

**2026-11-23, after the score's tempo marks, tuplets and rhythm under
tablature.** Every benchmark ran again; the notation ones had been tagged
`[!benchmark]`, which Catch2 hides unless asked, and now run with the others.
Paths whose code did not change came out 10 to 15 % slower than their rows:
the sounding notes take 12.7 ms against 11.2 ms, and the build of the commit
that recorded the sequencer's 27.9 ms sequences the song in 31.4 to 32.3 ms
today, as the current build does. The machine moved, not the code. The one
regression was opening a `.gpx` file (see its row above), now fixed.

| Benchmark | Last row | This run |
|---|---|---|
| sounding notes of the 20-track song | 11.2 ms | 12.7 ms |
| sequence it; with every four measures repeated | 27.9 ms; 42 ms | 32.1 ms; 47.7 ms (the old build: 31.4 to 32.3 ms; 47.3 to 48.0 ms) |
| render its first 10 s offline; on one thread | 24.6 ms; 111 ms | 28.1 ms; 116 ms |
| build, copy and validate the 20-track song | 13.2 ms, 10.7 ms, 3.0 ms | 9.4 ms, 10.0 ms, 4.1 ms (± 1.2) |
| seconds at its end (tempo map walk) | 11.6 µs | 18.7 µs (± 5.1) |
| MusicXML import; export; export on one thread | 118 ms; 88 ms; 155 ms | 110 ms; 98 ms; 157 ms |
| MIDI export; import | 45 ms; 40.5 ms | 31.4 ms; 44.6 ms |
| GPIF import; on one thread | 125 ms; 211 ms | 125 ms; 238 ms |
| 2 tracks from a literal-only `.gpx` | 28 ms | 41 ms; 28 to 31 ms once unpacked once |
| lay out one 500-measure staff; 8 of its measures | 3.8 to 4.1 ms; 61 to 65 µs | 3.7 ms; 58 µs |
| lay out its tablature alone | 1.4 ms | 2.6 ms: the rhythm under it is new (ADR-0041) |
| notation and tablature: the staff; 8 measures; as SVG | 5.2 ms; 81 µs; 43 ms | 5.2 ms; 81 µs; 46 ms |
| one track on A4 pages; on one thread | 3.4 to 3.6 ms; 9.4 ms | 4.2 ms; 11.1 ms |
| the 20 staves on A4 pages; on one thread | 21 ms; 132 ms | 24.1 ms; 153 ms |
| paint an A4 page: 100 %, high density, 200 %, the 20-staff page | 5.4, 8.5, 19, 11.5 ms | 5.6, 8.6, 19.3, 11.6 ms |
| 1 s of 32 voices: plucked, piano, sawtooth, drums | 5.2, 8.3, 6.1, 4.8 ms | 5.4, 8.9, 6.1, 5.1 ms |
| one tuner window: low E, high E, noise | 0.39, 0.10, 1.07 ms | 0.40, 0.10, 1.12 ms |
| find the caret; pick it from a click | 0.37 µs; 1.5 µs | 0.37 µs; 1.6 µs |

**2026-11-25, after the SFZ sampler, the FLAC decoder and the techniques.**
Every benchmark ran again, the new ones for the sampler and the decoder with
them (rows above). Paths whose code did not change came out within the noise,
except three that allocate the song's measures, which took longer and varied
more than before (build: ± 4.6 ms); the code behind them has not changed
since their rows, so they are watched for the next run rather than chased.

| Benchmark | Last row | This run |
|---|---|---|
| sounding notes of the 20-track song | 12.7 ms | 12.9 ms |
| sequence it; with every four measures repeated | 32.1 ms; 47.7 ms | 30.2 ms; 44.9 ms |
| render its first 10 s offline; on one thread | 28.1 ms; 116 ms | 23.2 ms; 116 ms |
| build, copy (shared measures) and validate the 20-track song | 14.4 ms, 63 µs, 4.1 ms | 18.3 ms (± 4.6), 81 µs, 2.9 ms |
| insert a measure at its start | 17 µs | 32 µs |
| seconds at its end (tempo map walk) | 18.7 µs | 12.0 µs |
| MusicXML import; export; export on one thread; `.mxl` | 110 ms; 98 ms; 157 ms; 391 ms | 110 ms; 74 ms; 153 ms; 374 ms |
| MIDI export; import | 31.4 ms; 44.6 ms | 32.2 ms; 42.4 ms |
| GPIF import; on one thread | 125 ms; 238 ms | 103 ms; 210 ms |
| 2 tracks from a literal-only `.gpx` | 28 to 31 ms | 30.9 ms |
| lay out one 500-measure staff; 8 of its measures | 3.7 ms; 58 µs | 3.7 ms; 61 µs |
| notation and tablature: the staff; 8 measures; as SVG | 5.2 ms; 81 µs; 46 ms | 5.0 ms; 88 µs; 53 ms |
| one track on A4 pages; on one thread | 2.8 to 3.1 ms; 11.1 ms | 2.2 ms; 10.3 ms |
| the 20 staves on A4 pages; again after an edit | 23 ms; 4.1 ms | 21.9 ms; 4.1 ms |
| paint an A4 page: 100 %, high density, 200 %, the 20-staff page | 5.6, 8.6, 19.3, 11.6 ms | 5.5, 8.6, 18.9, 11.4 ms |
| 1 s of 32 voices: plucked, piano, sawtooth, drums | 5.4, 8.9, 6.1, 5.1 ms | 5.5, 8.9, 6.3, 5.1 ms |
| one tuner window: low E, high E, noise | 0.40, 0.10, 1.12 ms | 0.42, 0.10, 1.14 ms |
| find the caret; pick it from a click | 0.37 µs; 1.6 µs | 0.39 µs; 1.6 µs |

**2026-11-25, after the grand staff, the included guitar SFZ and the
installers.** Every benchmark ran again on the build of `main` before the PDF
writer (its rows above were measured with it). Paths whose code did not
change came out within the noise, and the three that allocate the song's
measures, watched since the last run, are back at their rows (build: 10.4 ms
± 2.8). Three others moved without a change to their code: importing GPIF on
every core (132 ms ± 24, 103 ms last time and 125 ms before), painting a page
for a high-density screen (11.3 ms ± 2.3) and the tuner's window of noise
(1.54 ms ± 0.13; its code has not changed since it was measured at 1.07 ms).
The first two spread as widely as they moved; the third is watched for the
next run.

| Benchmark | Last row | This run |
|---|---|---|
| sounding notes of the 20-track song | 12.9 ms | 12.2 ms |
| sequence it; with every four measures repeated | 30.2 ms; 44.9 ms | 32.1 ms; 45.5 ms |
| render its first 10 s offline; on one thread | 23.2 ms; 116 ms | 21.8 ms; 114 ms |
| build, copy (shared measures) and validate the 20-track song | 18.3 ms (± 4.6), 81 µs, 2.9 ms | 10.4 ms (± 2.8), 68 µs, 4.0 ms (± 1.1) |
| insert a measure at its start | 32 µs | 21 µs |
| seconds at its end (tempo map walk) | 12.0 µs | 12.4 µs |
| MusicXML import; export; export on one thread; `.mxl` | 110 ms; 74 ms; 153 ms; 374 ms | 103 ms; 100 ms; 165 ms; 393 ms |
| MIDI export; import | 32.2 ms; 42.4 ms | 25.2 ms; 45.4 ms |
| GPIF import; on one thread | 103 ms; 210 ms | 132 ms (± 24); 220 ms |
| 2 tracks from a literal-only `.gpx` | 30.9 ms | 29.7 ms |
| lay out one 500-measure staff; 8 of its measures | 3.7 ms; 61 µs | 4.1 ms (± 0.8); 65 µs |
| notation and tablature: the staff; 8 measures; as SVG | 5.0 ms; 88 µs; 53 ms | 5.3 ms; 84 µs; 48 ms |
| one track on A4 pages; on one thread | 2.2 ms; 10.3 ms | 2.1 ms; 10.6 ms |
| the 20 staves on A4 pages; again after an edit | 21.9 ms; 4.1 ms | 22.1 ms; 4.3 ms |
| paint an A4 page: 100 %, high density, 200 %, the 20-staff page | 5.5, 8.6, 18.9, 11.4 ms | 5.7, 11.3 (± 2.3), 19.4, 11.5 ms |
| 1 s of 32 voices: plucked, piano, sawtooth, drums | 5.5, 8.9, 6.3, 5.1 ms | 5.4, 8.8, 6.3, 5.1 ms |
| 1 s of 32 SFZ voices; each bending a whole step | 10.3 ms; 11.2 to 11.8 ms | 10.3 ms; 11.8 ms |
| read an SFZ of 64 samples | 5.1 ms | 4.9 ms |
| decode a minute of FLAC; of WAV | 37.6 ms; 17.0 ms | 39.1 ms; 17.6 ms |
| one tuner window: low E, high E, noise | 0.42, 0.10, 1.14 ms | 0.41, 0.10, 1.54 ms |
| find the caret; pick it from a click | 0.39 µs; 1.6 µs | 0.38 µs; 1.6 µs |

**2026-11-25, after beat text, tapping and gradual tempo changes.** Every
benchmark ran again on the gradual tempo changes with their drawing and
editing. Paths whose code did not change came out within the noise, and the
tuner's window of noise, watched since the last run, is back at its row
(1.08 ms). One moved with its code: the seconds at the end of the song take
19.6 µs against 12.4 µs, as `Song::secondsAt()` now finds where the position
lies before walking the tempo changes, and does a little more for each change
to follow ramps (ADR-0082). It only serves the song's length in the
command-line reports, so it was left as it is. The release build of the same
work had stopped on MSVC's warning C4723 (a division by a constant zero slope
the optimiser saw); `rampSeconds()` now returns before it.

| Benchmark | Last row | This run |
|---|---|---|
| sounding notes of the 20-track song | 12.2 ms | 10.6 ms |
| sequence it; with every four measures repeated | 32.1 ms; 45.5 ms | 30.8 ms; 48.1 ms |
| render its first 10 s offline; on one thread | 21.8 ms; 114 ms | 23.1 ms; 121 ms (± 11) |
| build, copy (shared measures) and validate the 20-track song | 10.4 ms (± 2.8), 68 µs, 4.0 ms (± 1.1) | 10.6 ms, 68 µs, 3.1 ms |
| insert a measure at its start | 21 µs | 22 µs |
| seconds at its end (tempo map walk) | 12.4 µs | 19.6 µs |
| MusicXML import; export; export on one thread; `.mxl` | 103 ms; 100 ms; 165 ms; 393 ms | 106 ms; 71 ms (± 22); 148 ms; 354 ms |
| MIDI export; import | 25.2 ms; 45.4 ms | 28.9 ms (± 5.2); 40.3 ms |
| GPIF import; on one thread | 132 ms (± 24); 220 ms | 94 ms (± 14); 203 ms |
| 2 tracks from a literal-only `.gpx` | 29.7 ms | 27.4 ms |
| lay out one 500-measure staff; 8 of its measures | 4.1 ms (± 0.8); 65 µs | 3.7 ms; 63 µs |
| notation and tablature: the staff; 8 measures; as SVG | 5.3 ms; 84 µs; 48 ms | 5.1 ms; 92 µs; 43 ms |
| one track on A4 pages; on one thread | 2.1 ms; 10.6 ms | 2.4 ms; 10.4 ms |
| the 20 staves on A4 pages; again after an edit | 22.1 ms; 4.3 ms | 25.9 ms (± 3.0); 4.2 ms |
| paint an A4 page: 100 %, high density, 200 %, the 20-staff page | 5.7, 11.3 (± 2.3), 19.4, 11.5 ms | 5.3, 8.5, 19.9, 11.9 ms |
| 1 s of 32 voices: plucked, piano, sawtooth, drums | 5.4, 8.8, 6.3, 5.1 ms | 5.1, 8.3, 6.1, 4.8 ms |
| 1 s of 32 SFZ voices; each bending a whole step | 10.3 ms; 11.8 ms | 10.6 ms; 11.7 ms |
| read an SFZ of 64 samples | 4.9 ms | 4.8 ms |
| decode a minute of FLAC; of WAV | 39.1 ms; 17.6 ms | 35.6 ms; 16.2 ms |
| one tuner window: low E, high E, noise | 0.41, 0.10, 1.54 ms | 0.40, 0.10, 1.08 ms |
| find the caret; pick it from a click | 0.38 µs; 1.6 µs | 0.42 µs; 1.5 µs |

**2026-11-25, after lyrics, fermatas and slurs.** Every benchmark ran again
on the slurs (ADR-0086). Two paths had moved with their code, and both are
fixed (rows above): the seconds at the end of the song, 80 times slower since
fermatas, and laying out pages on one thread, 27 % slower since lyrics, which
the same layout on every core hid within its noise (2.6 ms ± 1.4 against
2.4 ms). The other paths came out within the noise.

| Benchmark | Last row | This run |
|---|---|---|
| sounding notes of the 20-track song | 10.6 ms | 10.6 ms |
| sequence it; with every four measures repeated | 30.8 ms; 48.1 ms | 31.0 ms; 45.8 ms |
| render its first 10 s offline; on one thread | 23.1 ms; 121 ms (± 11) | 21.0 ms; 109 ms |
| build, copy (shared measures) and validate the 20-track song | 10.6 ms, 68 µs, 3.1 ms | 10.6 ms, 67 µs, 3.1 ms |
| insert a measure at its start | 22 µs | 22 µs |
| seconds at its end (tempo map walk) | 19.6 µs | 1.58 ms; 0.28 ms fixed |
| MusicXML import; export; export on one thread; `.mxl` | 106 ms; 71 ms (± 22); 148 ms; 354 ms | 116 ms (± 16); 55 ms; 152 ms; 338 ms |
| MIDI export; import | 28.9 ms (± 5.2); 40.3 ms | 28.1 ms; 41.0 ms |
| GPIF import; on one thread | 94 ms (± 14); 203 ms | 93 ms (± 15); 206 ms |
| 2 tracks from a literal-only `.gpx` | 27.4 ms | 31.0 ms |
| lay out one 500-measure staff; 8 of its measures | 3.7 ms; 63 µs | 3.6 ms; 74 µs (± 12) |
| notation and tablature: the staff; 8 measures; as SVG | 5.1 ms; 92 µs; 43 ms | 4.9 ms; 108 µs (± 13); 43 ms |
| one track on A4 pages; on one thread | 2.4 ms; 10.4 ms | 2.6 ms (± 1.4); 13.2 ms, 10.7 ms fixed |
| the 20 staves on A4 pages; again after an edit | 25.9 ms (± 3.0); 4.2 ms | 27.5 ms; 4.7 ms |
| paint an A4 page: 100 %, high density, 200 %, the 20-staff page | 5.3, 8.5, 19.9, 11.9 ms | 5.3, 8.2, 20.2, 11.0 ms |
| 1 s of 32 voices: plucked, piano, sawtooth, drums | 5.1, 8.3, 6.1, 4.8 ms | 5.2, 8.4, 6.0, 4.8 ms |
| 1 s of 32 SFZ voices; each bending a whole step | 10.6 ms; 11.7 ms | 9.9 ms; 10.7 ms |
| read an SFZ of 64 samples | 4.8 ms | 4.6 ms |
| decode a minute of FLAC; of WAV | 35.6 ms; 16.2 ms | 35.8 ms; 16.3 ms |
| read the glyph outlines of `Bravura.otf` | 0.65 ms | 0.68 ms |
| write a track's 21 pages as PDF; compressed; the same on one thread | 1.7 ms; 4.1 ms; 8.8 ms; 45 ms | 1.4 ms; 3.9 ms; 8.3 ms; 43.5 ms |
| one tuner window: low E, high E, noise | 0.40, 0.10, 1.08 ms | 0.39, 0.10, 1.07 ms |
| find the caret; pick it from a click | 0.42 µs; 1.5 µs | 0.37 µs; 1.5 µs |

**2026-11-25, after tenuto, octave lines, trills, mordents and turns.** Every
benchmark ran again on the mordents and turns (ADR-0091). A beat grew from 136
to 144 bytes with its octave line (ADR-0089) and no path moved with it: all
came out within the noise. MIDI import, a little slower at first (44.2 ms
± 5.7), ran again alone at 41.4 ms.

| Benchmark | Last row | This run |
|---|---|---|
| sounding notes of the 20-track song | 10.6 ms | 10.0 ms |
| sequence it; with every four measures repeated | 31.0 ms; 45.8 ms | 30.6 ms; 45.6 ms |
| render its first 10 s offline; on one thread | 21.0 ms; 109 ms | 20.0 ms; 107 ms |
| build, copy (shared measures) and validate the 20-track song | 10.6 ms, 67 µs, 3.1 ms | 10.2 ms, 68 µs, 2.8 ms |
| insert a measure at its start | 22 µs | 22 µs |
| seconds at its end (tempo map walk) | 0.28 ms | 0.26 ms |
| MusicXML import; export; export on one thread; `.mxl` | 116 ms (± 16); 55 ms; 152 ms; 338 ms | 97 ms (± 14); 54 ms; 153 ms; 335 ms |
| MIDI export; import | 28.1 ms; 41.0 ms | 30.6 ms (± 4.8); 41.4 ms |
| GPIF import; on one thread | 93 ms (± 15); 206 ms | 96 ms (± 14); 206 ms (± 16) |
| 2 tracks from a literal-only `.gpx` | 31.0 ms | 28.6 ms |
| lay out one 500-measure staff; 8 of its measures | 3.6 ms; 74 µs (± 12) | 3.8 ms; 64 µs |
| notation and tablature: the staff; 8 measures; as SVG | 4.9 ms; 108 µs (± 13); 43 ms | 5.1 ms; 88 µs; 40 ms |
| one track on A4 pages; on one thread | 2.6 ms (± 1.4); 10.7 ms | 2.2 ms; 10.0 ms |
| the 20 staves on A4 pages; again after an edit | 27.5 ms; 4.7 ms | 23.5 ms (± 2.3); 3.5 ms |
| paint an A4 page: 100 %, high density, 200 %, the 20-staff page | 5.3, 8.2, 20.2, 11.0 ms | 5.2, 8.0, 18.4, 10.8 ms |
| 1 s of 32 voices: plucked, piano, sawtooth, drums | 5.2, 8.4, 6.0, 4.8 ms | 5.2, 8.4, 5.9, 4.8 ms |
| 1 s of 32 SFZ voices; each bending a whole step | 9.9 ms; 10.7 ms | 10.0 ms; 10.7 ms |
| read an SFZ of 64 samples | 4.6 ms | 4.2 ms |
| decode a minute of FLAC; of WAV | 35.8 ms; 16.3 ms | 35.8 ms; 16.0 ms |
| read the glyph outlines of `Bravura.otf` | 0.68 ms | 0.68 ms |
| write a track's 21 pages as PDF; compressed; the same on one thread | 1.4 ms; 3.9 ms; 8.3 ms; 43.5 ms | 1.4 ms; 4.0 ms; 8.4 ms; 43.0 ms |
| one tuner window: low E, high E, noise | 0.39, 0.10, 1.07 ms | 0.39, 0.10, 1.06 ms |
| find the caret; pick it from a click | 0.37 µs; 1.5 µs | 0.37 µs; 1.5 µs |

**2026-11-25, after the sustain pedal.** Every benchmark ran again once the
pedal was read from MIDI files (ADR-0092). As first merged, the sequencer's
pedal pass sorted every measure of every track, pedal marks or not: 34.8 ms to
sequence the 20-track song, which has none, against 31.0 ms without the pass.
It now looks for marks one track per core and stops when there are none:
31.8 ms. The full run came out up to 15 % slower on paths nothing changed
(FLAC, the synthesizers, painting), the machine busier than for the last row;
the groups that ran again alone came back to the last row's times, and the
table gives the faster of the two runs. Building the 20-track song stayed at
16.8 ms (± 2.1) against 10.2 ms, though no code it runs has changed since the
last row: a run on a quiet machine is due before reading anything into it.

| Benchmark | Last row | This run |
|---|---|---|
| sounding notes of the 20-track song | 10.0 ms | 10.6 ms |
| sequence it; with every four measures repeated | 30.6 ms; 45.6 ms | 31.8 ms; 45.4 ms |
| render its first 10 s offline; on one thread | 20.0 ms; 107 ms | 20.4 ms; 108 ms |
| build, copy (shared measures) and validate the 20-track song | 10.2 ms, 68 µs, 2.8 ms | 16.8 ms (± 2.1), 64 µs, 3.2 ms |
| insert a measure at its start | 22 µs | 18 µs |
| seconds at its end (tempo map walk) | 0.26 ms | 0.26 ms |
| MusicXML import; export; export on one thread; `.mxl` | 97 ms (± 14); 54 ms; 153 ms; 335 ms | 120 ms (± 26); 55 ms; 164 ms (± 22); 351 ms |
| MIDI export; import | 30.6 ms (± 4.8); 41.4 ms | 28.7 ms; 42.5 ms |
| GPIF import; on one thread | 96 ms (± 14); 206 ms (± 16) | 100 ms (± 20); 218 ms (± 36) |
| 2 tracks from a literal-only `.gpx` | 28.6 ms | 28.8 ms |
| lay out one 500-measure staff; 8 of its measures | 3.8 ms; 64 µs | 4.1 ms; 69 µs |
| notation and tablature: the staff; 8 measures; as SVG | 5.1 ms; 88 µs; 40 ms | 5.4 ms; 95 µs; 43 ms |
| one track on A4 pages; on one thread | 2.2 ms; 10.0 ms | 2.2 ms; 11.0 ms |
| the 20 staves on A4 pages; again after an edit | 23.5 ms (± 2.3); 3.5 ms | 24.3 ms (± 3.5); 4.4 ms |
| paint an A4 page: 100 %, high density, 200 %, the 20-staff page | 5.2, 8.0, 18.4, 10.8 ms | 5.3, 9.0 (± 1.6), 20.9 (± 2.8), 11.0 ms |
| 1 s of 32 voices: plucked, piano, sawtooth, drums | 5.2, 8.4, 5.9, 4.8 ms | 5.9, 8.7, 6.0, 4.9 ms |
| 1 s of 32 SFZ voices; each bending a whole step | 10.0 ms; 10.7 ms | 10.9 ms; 10.8 ms |
| read an SFZ of 64 samples | 4.2 ms | 3.5 ms |
| decode a minute of FLAC; of WAV | 35.8 ms; 16.0 ms | 40.8 ms (± 7.8); 17.7 ms |
| read the glyph outlines of `Bravura.otf` | 0.68 ms | 0.70 ms |
| write a track's 21 pages as PDF; compressed; the same on one thread | 1.4 ms; 4.0 ms; 8.4 ms; 43.0 ms | 1.5 ms; 3.9 ms; 8.7 ms; 43.7 ms |
| one tuner window: low E, high E, noise | 0.39, 0.10, 1.06 ms | 0.39, 0.10, 1.07 ms |
| find the caret; pick it from a click | 0.37 µs; 1.5 µs | 0.36 µs; 1.5 µs |

**2026-11-25, after fingerings, staccatissimo, breath marks and split
beats.** Every benchmark ran again, on a quiet machine, once fingerings
(ADR-0093), staccatissimo (ADR-0094), breath marks (ADR-0095) and the beats
MusicXML import splits under chord symbols and words (ADR-0096) were in.
Nothing moved beyond run-to-run noise, and building the 20-track song is back
to 11.0 ms: the 16.8 ms of the last row was the busier machine. The split
costs nothing on files without marks between beats, since the importer only
looks for a beat to split where no beat starts at a mark.

| Benchmark | Last row | This run |
|---|---|---|
| sounding notes of the 20-track song | 10.6 ms | 10.2 ms |
| sequence it; with every four measures repeated | 31.8 ms; 45.4 ms | 29.1 ms; 44.2 ms |
| render its first 10 s offline; on one thread | 20.4 ms; 108 ms | 20.9 ms; 111 ms |
| build, copy (shared measures) and validate the 20-track song | 16.8 ms (± 2.1), 64 µs, 3.2 ms | 11.0 ms, 74 µs, 3.2 ms |
| insert a measure at its start | 18 µs | 22 µs |
| seconds at its end (tempo map walk) | 0.26 ms | 0.26 ms |
| MusicXML import; export; export on one thread; `.mxl` | 120 ms (± 26); 55 ms; 164 ms (± 22); 351 ms | 106 ms (± 17); 54 ms; 150 ms; 339 ms |
| MIDI export; import | 28.7 ms; 42.5 ms | 28.4 ms; 41.5 ms |
| GPIF import; on one thread | 100 ms (± 20); 218 ms (± 36) | 98 ms (± 14); 215 ms (± 18) |
| 2 tracks from a literal-only `.gpx` | 28.8 ms | 29.6 ms |
| lay out one 500-measure staff; 8 of its measures | 4.1 ms; 69 µs | 4.1 ms; 70 µs |
| notation and tablature: the staff; 8 measures; as SVG | 5.4 ms; 95 µs; 43 ms | 5.5 ms; 97 µs; 42 ms |
| one track on A4 pages; on one thread | 2.2 ms; 11.0 ms | 2.2 ms; 11.0 ms |
| the 20 staves on A4 pages; again after an edit | 24.3 ms (± 3.5); 4.4 ms | 25.1 ms (± 2.0); 3.9 ms |
| paint an A4 page: 100 %, high density, 200 %, the 20-staff page | 5.3, 9.0 (± 1.6), 20.9 (± 2.8), 11.0 ms | 5.4, 8.6, 19.5, 11.6 ms |
| 1 s of 32 voices: plucked, piano, sawtooth, drums | 5.9, 8.7, 6.0, 4.9 ms | 5.2, 8.4, 6.0, 4.9 ms |
| 1 s of 32 SFZ voices; each bending a whole step | 10.9 ms; 10.8 ms | 9.9 ms; 10.8 ms |
| read an SFZ of 64 samples | 3.5 ms | 3.7 ms |
| decode a minute of FLAC; of WAV | 40.8 ms (± 7.8); 17.7 ms | 35.7 ms; 16.2 ms |
| read the glyph outlines of `Bravura.otf` | 0.70 ms | 0.71 ms |
| write a track's 21 pages as PDF; compressed; the same on one thread | 1.5 ms; 3.9 ms; 8.7 ms; 43.7 ms | 1.5 ms; 4.1 ms; 8.5 ms; 44.0 ms |
| one tuner window: low E, high E, noise | 0.39, 0.10, 1.07 ms | 0.39, 0.10, 1.10 ms |
| find the caret; pick it from a click | 0.36 µs; 1.5 µs | 0.38 µs; 1.5 µs |

The app's own memory was measured for the first time: the peak working set
and private bytes of the release build while it opens a song and takes a
screenshot, in a 2880 x 1935 pixel window.

| Song | Working set | Private bytes |
|---|---|---|
| one page (a corpus file) | 221 MB | 216 MB |
| the same, Qt Quick's software renderer instead of Direct3D | 160 MB | 119 MB |
| 8 tracks, 177 measures, all tracks as notation and tablature | 247 MB | 278 MB |
| the same song, its first track only | 241 MB | 273 MB |

About 100 MB is the graphics driver's, and most of the rest is Qt Quick
itself. The larger song costs the same with one track shown as with eight, so
its extra memory follows the pages the view keeps loaded (the visible ones and
a page's height either side), each painted into a 32-bit image of about 8 MB
at this size before it becomes a texture, not the song. Painting pages into
8-bit images (the ink is one colour) would save the images' share of it;
not worth doing at these sizes.

**2026-11-25, after tremolo picking on the stem and measure repeats.** Every
benchmark ran again once tremolo picking through the stem (ADR-0101) and
measure repeats (ADR-0102), with their MusicXML and caret editing, were in.
Playback now reads each measure through `repeatSource()`, and the sounding
notes and the sequence of the 20-track song take what they took. Two parallel
paths came out slower, the MusicXML export (79 ms) and the GPIF import
(114 ms), while their one-thread times stayed put. Run again, the export took
98, 97 and 84 ms; the build of `main` from before these changes, run the same
way right after, took 98, 56 and 92 ms. On this machine the parallel export
swings between about 55 and 98 ms from run to run whatever the code, so its
rows compare best on the one-thread time.

| Benchmark | Last row | This run |
|---|---|---|
| sounding notes of the 20-track song | 10.2 ms | 9.7 ms |
| sequence it; with every four measures repeated | 29.1 ms; 44.2 ms | 29.3 ms; 44.8 ms |
| render its first 10 s offline; on one thread | 20.9 ms; 111 ms | 19.2 ms; 108 ms |
| build, copy (shared measures) and validate the 20-track song | 11.0 ms, 74 µs, 3.2 ms | 10.6 ms, 67 µs, 3.2 ms |
| insert a measure at its start | 22 µs | 23 µs |
| seconds at its end (tempo map walk) | 0.26 ms | 0.28 ms |
| MusicXML import; export; export on one thread; `.mxl` | 106 ms; 54 ms; 150 ms; 339 ms | 90 ms; 79 ms (84 to 98 ms again, `main`'s build 56 to 98 ms); 153 ms; 354 ms |
| MIDI export; import | 28.4 ms; 41.5 ms | 26.1 ms; 41.6 ms |
| GPIF import; on one thread | 98 ms; 215 ms | 114 ms; 216 ms |
| 2 tracks from a literal-only `.gpx` | 29.6 ms | 28.7 ms |
| lay out one 500-measure staff; 8 of its measures | 4.1 ms; 70 µs | 4.0 ms; 69 µs |
| notation and tablature: the staff; 8 measures; as SVG | 5.5 ms; 97 µs; 42 ms | 5.4 ms; 94 µs; 42 ms |
| one track on A4 pages; on one thread | 2.2 ms; 11.0 ms | 2.1 ms; 11.1 ms |
| the 20 staves on A4 pages; again after an edit | 25.1 ms; 3.9 ms | 24.1 ms; 3.9 ms |
| paint an A4 page: 100 %, high density, 200 %, the 20-staff page | 5.4, 8.6, 19.5, 11.6 ms | 5.8, 8.5, 18.3, 10.9 ms |
| 1 s of 32 voices: plucked, piano, sawtooth, drums | 5.2, 8.4, 6.0, 4.9 ms | 5.2, 8.3, 6.0, 4.8 ms |
| 1 s of 32 SFZ voices; each bending a whole step | 9.9 ms; 10.8 ms | 9.8 ms; 10.6 ms |
| read an SFZ of 64 samples | 3.7 ms | 3.8 ms |
| decode a minute of FLAC; of WAV | 35.7 ms; 16.2 ms | 35.8 ms; 16.1 ms |
| read the glyph outlines of `Bravura.otf` | 0.71 ms | 0.70 ms |
| write a track's 21 pages as PDF; compressed; the same on one thread | 1.5 ms; 4.1 ms; 8.5 ms; 44.0 ms | 1.3 ms; 3.8 ms; 8.3 ms; 43.4 ms |
| one tuner window: low E, high E, noise | 0.39, 0.10, 1.10 ms | 0.39, 0.10, 1.07 ms |
| find the caret; pick it from a click | 0.38 µs; 1.5 µs | 0.37 µs; 1.5 µs |

## Heavy use

The benchmarks time one function on a song built in memory. `scripts/usage.py`
runs the packaged programs as a person would, on large songs it writes to disk
(self-made guitar tracks), and records what each run costs the machine: wall
and processor time (all threads), peak working set and committed private
memory, bytes read and written, and the size of the programs and the install
folder, in MiB (1024 x 1024 bytes). With `--hold` and `--play` the app stays
open on its welcome pane, on an open song, or playing it, and the script
samples its processor and memory use meanwhile.

```
python scripts/ghostnote.py usage                 # pack the app, then measure it
python scripts/ghostnote.py usage --no-package    # measure the last package again
python scripts/usage.py --bin build/release/bin --no-app --only export
```

The large song has 20 guitar tracks of 500 measures (121k notes, 24.6 MiB of
MusicXML, 0.32 MiB as `.ghost`); the huge one 1500 measures (360k notes,
73.3 MiB of MusicXML, 0.95 MiB as `.ghost`). Each scenario runs three times and
reports the median.

### Chat on the large song

Run `python scripts/ghostnote.py usage -- --only "app: chat" --runs 3 --hold 3`
for the three cases in ADR-0452. Add `--offscreen` for a headless run and
`--json chat.json` for each run's figures. Keep the rendering backend and
window size the same across runs.

Each process opens the same score. **Closed** checks that neither the panel
nor its controller was created. **Open** shows the panel and leaves it idle.
**Turn** also sends a prompt to a recorded stream on loopback, approves only
the expected edit to the first section, checks the edit and streamed answer,
then undoes the turn and checks that the original revision is back. The log
for this turn lives in a temporary directory.

The window check samples every 30 ms. Panel time runs from the open request
to the first sample with a visible panel of nonzero size. Turn time runs
from sending to the completed answer and settled edit, including the wait
for the scripted approval. Process peaks include the turn. The hold starts
after undo has settled. The chat table subtracts the closed run's median
private memory during the hold from each case's median. The idle table also
gives CPU use, wake-ups and frames during the hold.

**2026-12-16, Windows, release build.** The large file for this measurement
has 20 tracks, 500 measures and 120,624 notes. The separate tool benchmark
uses a generated song with 160,000 notes. Three runs per case with
`scripts/usage.py --bin build/release/bin --only "app: chat" --runs 3 --hold 3 --offscreen`
and software rendering gave these medians.

| Case | Panel ms | Turn ms | Private MiB above closed | Wake-ups/s | Frames/s |
|---|---:|---:|---:|---:|---:|
| Closed | – | – | 0.0 | 0.7 | 0.0 |
| Open | 55.5 | – | 3.8 | 8.7 | 4.0 |
| After a turn | 50.4 | 57.3 | 6.9 | 8.7 | 4.0 |

Opening met the 100 ms and 20 MiB targets. With the composer focused,
the window kept drawing frames during the hold. Median CPU use was
1.56% of one core while open and 0.00% while closed and after undo.
These runs include the recorded server in the process for the turn.
They exclude a hosted process and any remote service latency.

**2026-12-16, Windows, development build.** Three runs per case with
`scripts/usage.py --bin build/dev/bin --only "app: chat" --runs 3 --hold 3 --offscreen`
and software rendering. Medians on the large song follow. The private
memory difference uses the unrounded medians.

| Case | Panel ms | Turn ms | Private MiB above closed | Wake-ups/s | Frames/s |
|---|---:|---:|---:|---:|---:|
| Closed | – | – | 0.0 | 0.7 | 0.0 |
| Open | 497.2 | – | 3.1 | 6.0 | 2.7 |
| After a turn | 500.0 | 441.7 | 8.5 | 4.7 | 2.0 |

The open panel stayed within 20 MiB but exceeded the 100 ms opening
target in this build. The composer had focus during the hold. Median
CPU use rounded to 0.00% of one core in all three cases. These figures
exclude a hosted process.

**2026-11-27, Windows package.** Before: the package of `main` that morning.
After: with the release build optimised as MSVC's release (ADR-0144), the
packages trimmed (ADR-0145), XML element text kept in its element on import,
and MusicXML files written from their parts. Both packages measured one after
the other on the reference machine. Times: wall s, CPU s; memory: peak working
set / peak private MiB.

| Scenario | Before | After |
|---|---|---|
| CLI: import the huge MusicXML, save `.ghost` | 0.82, 1.41; 579 / 572 | 0.72, 1.27; 412 / 407 |
| CLI: open the huge `.ghost`, save it again | 0.82, 0.81; 209 / 342 | 0.65, 0.66; 206 / 341 |
| CLI: transpose the huge song 20 times | 2.63, 2.64; 395 / 398 | 2.01, 1.98; 391 / 397 |
| CLI: export the huge song as MusicXML (274 MiB) | 0.66, 1.92; 353 / 609 | 0.56, 1.69; 337 / 334 |
| CLI: export it as `.mxl` | 1.56, 2.48; 227 / 374 | 1.56, 3.59; 224 / 373 |
| CLI: export it as MIDI | 0.42, 0.94; 194 / 219 | 0.40, 0.70; 191 / 219 |
| CLI: render the large song's 1000 s of audio, built-in synthesizer | 3.28, 35.5; 72 / 75 | 3.34, 34.4; 69 / 75 |
| the same through MuseScore General | 34.6, 478; 397 / 403 | 35.4, 478; 394 / 402 |
| App: start, show the welcome pane, quit | 1.66, 0.70; 161 / 150 | 1.63, 0.72; 159 / 150 |
| App: open the large song, first track | 1.77, 1.70; 258 / 336 | 1.77, 1.42; 266 / 341 |
| App: open it with all its tracks | 1.91, 2.59; 354 / 418 | 1.91, 2.27; 347 / 417 |

The app held open for 10 s (after only; `--hold` is new), with the share of
one core it used over the last 4.5 s, once opening has settled, and its
working set then. In the first seconds after a song opens the app paints the
pages around the view (about 12 % of a core for 5 s on the large song).

| App state | CPU | Working set |
|---|---|---|
| welcome pane, idle | 0.0 % | 132 MiB |
| the large song open, idle | 0.0 % | 250 MiB |
| playing it, built-in synthesizer | 9.0 % | 238 MiB |
| playing it through MuseScore General | 19.4 % | 562 MiB |
| playing it, guitars through the included SFZ | 14.9 % | 261 MiB |

Programs: `ghostnote.exe` 16.7 to 8.4 MiB, `ghostnote-cli.exe` 9.1 to 3.1 MiB. Install
folder: 162.2 MiB in 172 files to 112.4 MiB in 120; zip 83.0 to 68.4 MiB, of which
the SoundFont is 38.1 MiB.

**2026-11-28, Windows package.** Before: the package measured as "After"
above. After: the tracks' synthesizers share one loaded SoundFont
(ADR-0146), and a `.ghost` file's `song.json` is read where it was inflated
and written as the song is walked (ADR-0147). Both packages measured one
after the other on the reference machine; peak working set / peak private MiB.
The times did not change beyond what they vary from run to run.

| Scenario | Before | After |
|---|---|---|
| CLI: open the huge `.ghost`, save it again | 206 / 341 | 157 / 180 |
| CLI: export it as MIDI | 191 / 219 | 157 / 180 |
| CLI: sequence it | 191 / 219 | 186 / 183 |
| CLI: one track of the large song as PDF pages | 69 / 75 | 58 / 62 |
| CLI: render the large song through MuseScore General | 394 / 402 | 209 / 217 |
| App: playing it through MuseScore General, held 10 s | 560 / 618, 20.5 % of a core | 379 / 433, 16.7 % of a core |

Rendering through MuseScore General with `ghostnote-cli` now takes about 2.6 MiB
for each track past the first, against 12.3 MiB before. Programs and install
folder: within 0.3 MiB of the package before (`ghostnote.exe` 8.7 MiB, install
folder 112.7 MiB in 120 files).

What the numbers point at next:

- Rendering through MuseScore General is the costliest thing Ghostnote does:
  477 s of processor time for the large song's 1000 s of audio, about 2.4 %
  of a core for each track, where the built-in synthesizer takes 30 s for
  the same song. The time goes to FluidSynth's voices; building its DSP in
  single precision did not make it faster (measured, not kept).
- Importing the huge MusicXML peaks at 412 MiB for 73 MiB of XML: pugixml holds
  the whole document as a tree while the song is built from it.
- Exporting the huge song as `.mxl` commits 373 MiB: the parts' text is held
  whole while it is deflated into the file.
- The app holds about 120 MiB more with the large song open than on its
  welcome pane; part of it is the laid-out pages' geometry, held twice (the
  2026-11-26 row in Results).

**2026-12-01, resource study.** A time-boxed study of how Ghostnote uses the
processor, the memory and the disk is in `docs/resource-study/` (start at its
`README.md`). Its measurement ran only the command line, on the debug build
and on smaller songs, so it adds no row here; it names what to measure next,
and the roadmap's "Checks before 1.0" carries that as tasks.

**2026-12-01, Windows package, the whole run.** This run is the baseline for
the checks before 1.0. What was measured:
- Program: the release package of `main` at e7c94495.
- Command: `python scripts/ghostnote.py usage --no-package -- --json usage.json`,
  that is `scripts/usage.py` whole at its defaults.
- Machine: the reference machine, quiet (one thread of 24 was busy with
  another program).
- Settings: three runs per scenario, the app on the real screen in a
  1280 x 860 window.

How it was taken in full, and against which figures, is in
`docs/resource-study/measurements.md`. Times: wall s, CPU s. Memory: peak
working set / peak private MiB.

| Scenario | Time | Memory |
|---|---|---|
| CLI: import the huge MusicXML, save `.ghost` | 0.79, 1.30 | 413 / 407 |
| CLI: import the huge MIDI | 0.34, 1.55 | 181 / 183 |
| CLI: open the huge `.ghost`, save it again | 0.61, 0.66 | 158 / 180 |
| CLI: transpose the huge song 20 times | 2.16, 2.19 | 400 / 406 |
| CLI: export the huge song as MusicXML (274 MiB) | 0.57, 3.25 | 337 / 334 |
| CLI: export it as `.mxl` | 1.53, 3.58 | 224 / 373 |
| CLI: export it as MIDI | 0.28, 0.83 | 158 / 180 |
| CLI: sequence it | 0.28, 0.70 | 190 / 187 |
| CLI: render the large song's audio, built-in synthesizer | 2.80, 32.3 | 71 / 65 |
| the same through the included SoundFont | 32.8, 464 | 200 / 203 |
| CLI: one track of the large song as PDF pages | 0.10, 0.23 | 59 / 63 |
| App: start, show the welcome pane, quit | 1.60, 0.70 | 169 / 160 |
| App: open the large song, first track | 1.76, 1.80 | 278 / 347 |
| App: open it with all its tracks | 1.95, 3.05 | 431 / 427 |
| App: open it in the continuous view | 1.85, 1.77 | 322 / 353 |
| App: open it in notation only | 1.85, 1.36 | 285 / 355 |
| App: open it in tablature only | 1.83, 1.50 | 280 / 355 |

| App state, held 10 s | CPU | Working set / private |
|---|---|---|
| welcome pane, idle | 0.0 % | 142 / 126 MiB |
| the large song open, idle | 0.0 % | 246 / 267 MiB |
| playing it, built-in synthesizer | 4.9 % | 254 / 269 MiB |
| playing it through the included SoundFont | 21.2 % | 397 / 421 MiB |
| playing it, guitars through the included SFZ | 5.9 % | 276 / 290 MiB |

Programs: `ghostnote.exe` 9.8 MiB, `ghostnote-cli.exe` 3.5 MiB. Install folder:
114.5 MiB in 121 files. Zip: 66.1 MiB.

The study measured 831 MiB for the twenty transpositions, on 400 measures.
That figure came from its debug build: on the same song the release build
takes 311 MiB and keeps all 20 undo steps, and the debug build 834 MiB here.
On the default song the release build takes 400 MiB, against 391 MiB on
2026-11-27, with the same 5 steps kept.

Against the rows above:
- Lower:
  - playing through the built-in synthesizer and the SFZ costs less: 4.9 %
    against 9.0 %, and 5.9 % against 14.9 %. The built-in synthesizer's share
    varies from run to run, though: it took 13.2 % and 5.6 % later that night,
    in the two passes of "A key to its frame, use over cycles, and idle"
    below;
  - MIDI export and rendering through the built-in synthesizer are faster.
- Higher:
  - MusicXML export takes twice the processor time in the same wall time;
  - opening the large song with all its tracks peaks at 431 MiB against
    347 MiB;
  - the app starts 10 MiB larger;
  - playing holds 15 to 18 MiB more working set.

None of these has been traced to a change yet.

**2026-12-02, MusicXML files read part by part.** IO-4 and IO-2 of the
resource study (ADR-0239). The three file scenarios of `scripts/usage.py`,
the release CLI of `main` against the CLI with the change, run alternately
seven times each, medians. The machine was busy with other builds, so the
wall times varied too much to compare (the import took 0.82 to 3.51 s before
and 0.88 to 4.81 s after); the benchmark row of 2026-12-02 in Results is the
one for time. The memory did not vary. Times: wall s, CPU s. Memory: peak
working set / peak private MiB.

| Scenario | Before | After |
|---|---|---|
| CLI: import the huge MusicXML, save `.ghost` | 1.64, 1.58; 413 / 408 | 1.39, 1.17; 181 / 176 |
| CLI: export the huge song as MusicXML | 1.41, 2.20; 337 / 333 | 1.59, 1.92; 337 / 333 |
| CLI: export it as `.mxl` | 2.77, 3.67; 224 / 373 | 2.03, 2.61; 224 / 222 |

How many parts may be in flight at once set the import's peak: 146 MiB with
one, 159 with two, 172 with three, 179 with four, 232 with eight and 379 with
all twenty (three to five runs each). Four was kept: on the large song of the
benchmarks it reads the file in 89 to 106 ms, eight in 84 to 86 ms and all
twenty in 90 to 101 ms, against 119 to 122 ms for the whole tree in the same
runs. The `.mxl` export committed 151 MiB it never touched: each part's text
reserved room for indented XML, and the zip buffer a quarter of its input.

## Switching tracks

How long the app takes, after another track or "All tracks" is chosen, to show
the new pages: from the track change in QML to the textures of the first two
pages, measured with the QML profiler (`qmlprofiler`) and timers in the
`release` app, on a Guitar Pro 6 song of 16 tracks (not in the corpus) whose "All
tracks" view is 72 pages, in a 2293 x 912 window on the reference machine.

**2026-11-28.** Switching from one track to "All tracks":

| | Before | After |
|---|---|---|
| first page's texture | 72 ms | 32 ms |
| second page's texture | 110 ms | 49 ms |
| then a scroll to the caret | 150 ms, animated | none: the view starts there |
| layout issues of the 72 pages | 3.6 to 6 ms | 1.3 ms |

Where the time went, and what changed:

- The indeterminate progress bar shown while a layout runs animates on the
  render thread, and its frames held the synchronisation of the frame that
  brought the new pages for two vsyncs (32 ms). Most layouts end in a few
  tens of milliseconds, so the bar now shows only once the work has gone on
  for 300 ms.
- The pages that leave the view when the page count changes leave the window
  before they are deleted, and still painted themselves again for the new
  layout. A page out of any window no longer paints.
- The view scrolled to the caret from where the pages of the track before
  stood. It now goes to the caret at once when the new track's pages come.
- The layout issues (ADR-0150) of a view shown for the first time are checked
  page by page on every core instead of on the layout worker alone.

Memory is as before: nothing new is kept. In the `dev` (debug) build the
first switch to "All tracks" of that song takes about 3.5 s, 3.1 s of it the
layout itself, and switching back to a view already laid out (ADR-0175) about
0.1 s; the `release` build is the one to judge speed by.

## A key to its frame, use over cycles, and idle

What `scripts/usage.py` reads from the app itself (ADR-0214):
- typing: the time from a key to the frame that shows its note;
- cycles: memory, threads and handles at each step of many cycles of use;
- holds: wake-ups and frames a second while held.

The full tables, with how they were taken, are in
`docs/resource-study/design-and-measurement-gaps.md`.

**2026-12-01 and 02, release package, reference machine.** The release
package of `main` (dda8da3e) with the hooks, at b7d1a855. Command:
`python scripts/ghostnote.py usage --no-package -- --only "<part>"`, in parts
under the measurement lock, from 23:46 to 00:18 UTC. Settings: the defaults,
in a 1280 x 860 window on a 1920 x 1080 screen at 165 Hz. The machine was in
use: the held and typing figures come from the faster of two passes.

| Measure | Baseline |
|---|---|
| key to frame, large song, one track: median, 95th percentile | 30.7 ms, 42.2 ms (29.1, 40.0 playing) |
| key to frame, large song, all tracks | 59.5 ms, 68.5 ms (62.4, 94.4 playing) |
| key to layout, one track; all tracks (medians) | 9.0 ms; 22.4 ms |
| 20 cycles over the Guitar Pro corpus: private bytes at start, after cycles 2, 10, 20 | 125.7, 236.0, 260.5, 284.3 MiB; threads and handles flat |
| 20 cycles over the large and huge songs in turn: at start, after the huge song closes in cycles 2, 10, 20 | 123.9, 357.4, 695.5, 773.0 MiB; threads and handles flat |
| idle on the welcome pane, minimised or after playback: wake-ups, frames a second | 0.4, 0 |
| context switches a second: idle; after playback | 165 (as many as the screen's refreshes); 266 |
| large song open and idle on screen: wake-ups a second | 0.6 to 5.6 in three measurements, no frames |
| playing, built-in synthesizer: wake-ups, frames, switches a second; CPU | 135, 62, 1524; 5.6 % of a core (13.2 % in the slower pass) |
| playing, window minimised | 63, 0, 403; 1.0 % of a core (6.9 % in the slower pass) |

What the numbers point at next:
- **Memory after large songs close, and its growth.** After the huge song
  closes the app holds 357 MiB at cycle 2 and 773 MiB at cycle 20. On the
  corpus' small songs it holds about 160 MiB over start, levelling off late.
  See [Windows heap retention after closing songs](#windows-heap-retention-after-closing-songs)
  for a follow-up on a Windows runner.
- **The wake-ups with a large song open on screen**: 4.8 and 5.6 a second in
  two passes, with no frame drawn.
- **165 context switches a second while idle**, likely one per refresh of the
  screen, and 100 more after playback, which points at the audio device left
  open.
- **The 31 ms from a key to its note on one track, 60 ms on all tracks.** The
  layout is under a third of it on one track, about 40 % on all; the rest is
  the page's paint and the frame.

**2026-12-02, PAINT-1 and PAINT-2: a page painted in bands (ADR-0248).** The
release builds of the branch base (c25b26b6: `main` with START-1) and of the
branch with bands (c291bda2), side by side, measured in turns (base, bands, bands,
base) under the measurement lock, 07:27 to 07:51 UTC; a case taken while
the machine was over 30 % busy was taken again. The large song of Heavy
use, one track, in a window of 1200 x 600 (Qt's units): held 12 s, its
memory read 6 s after the first frame, and typed into
(`--type-notes 40`), at 100, 200 and 400 % on three pixel ratios. The
reference machine's main screen is 5160 x 2160 at 150 %, measured at its
own ratio of 1.5 and at 1 (`QT_SCALE_FACTOR`); its second screen is
2880 x 1800 at 225 %, a ratio of 2.25. Medians of the two runs of each
build.

| Case | Key to frame, median; 95th percentile | Private bytes | Graphics memory, dedicated; shared |
|---|---|---|---|
| ratio 1, 100 % | 19.6 to 13.7 ms; 22.6 to 18.2 ms | 164.5 to 164.1 MiB | 25.0 to 25.6; 6.7 to 7.7 MiB |
| ratio 1, 200 % | 25.9 to 15.6 ms; 29.5 to 20.5 ms | 190.0 to 178.5 MiB | 35.3 to 26.3; 16.7 to 8.7 MiB |
| ratio 1, 400 % | 43.3 to 20.4 ms; 47.5 to 23.4 ms | 271.7 to 204.7 MiB | 77.6 to 34.8; 56.7 to 14.7 MiB |
| ratio 1.5, 100 % | 22.1 to 14.9 ms; 26.8 to 20.0 ms | 179.0 to 181.5 MiB | 44.3 to 43.6; 10.7 to 11.7 MiB |
| ratio 1.5, 200 % | 33.9 to 17.0 ms; 38.7 to 21.8 ms | 226.5 to 211.7 MiB | 66.5 to 49.8; 32.7 to 14.7 MiB |
| ratio 1.5, 400 % | 74.3 to 24.3 ms; 95.5 to 29.4 ms | 416.1 to 253.0 MiB | 162.0 to 66.8; 124.7 to 28.7 MiB |
| ratio 2.25, 100 % | 30.8 to 16.1 ms; 53.9 to 21.2 ms | 208.2 to 214.5 MiB | 78.3 to 77.2; 20.7 to 18.7 MiB |
| ratio 2.25, 200 % | 54.5 to 21.1 ms; 61.1 to 28.1 ms | 314.9 to 280.7 MiB | 130.8 to 90.1; 72.7 to 28.7 MiB |
| ratio 2.25, 400 % | 75.4 to 35.5 ms; 79.9 to 46.8 ms | 439.4 to 302.0 MiB | 193.4 to 127.6; 132.7 to 52.7 MiB |

The layout stays at 2.5 to 3.3 ms of each key. `bench` (the painting
benchmarks, the same release build): an A4 page of notation and tablature
at 200 % on a high-density screen paints in 21.0 ms, one band of it (a
system, 22.6 of the page's 169.7 staff spaces) in 3.3 ms, and cutting the
page into its seven bands takes 0.04 ms.

What it shows:
- **A typed note paints one band**, a system, instead of its page: a run of
  40 notes painted 45 to 54 bands, those loaded at the start included,
  where the base painted 40 or 41 pages. From a key to its frame takes 21 ms
  at 200 % on the dense screen, about as long as a plain screen at 100 %
  took before.
- **The textures follow the window.** At 200 % and 400 % the bands loaded
  hold far less than the pages did: on the dense screen 34 to 137 MiB less
  of private bytes and 41 to 66 MiB less on the graphics card.
- **At 100 % nothing is saved**, since a page is inside the view: on the
  dense screen the window holds 6 MiB more, the items of the pages shown
  being held as their bands' too.
- **The worst key of a run** at 200 % and 400 % took 163 to 308 ms in the
  base. With bands it takes 26 to 45 ms at 200 %; at 400 % 28 to 55 ms in
  four runs of six and 166 to 191 ms in the other two, traced in the next
  entry.

**2026-12-02, the slowest key at 400 %: the zoom put back as a window
opens.** A probe build (not kept) printed each typed key's times, paints and
kept textures, and each band's paints and texture sizes frame by frame. In
its runs the slowest key was always a run's first: 148 to 207 ms at 400 %,
against 20 to 57 ms for the others. In the side-by-side runs below, `main`'s
reached 244 ms. A window that opens puts back the zoom it had (ADR-0137),
and it did so with the 180 ms motion of a zoom chosen by hand, from 100 %.
Each band not painted yet started a paint at every frame of that motion and
threw the one before away when it came back. None was shown, nor the first
note typed, until the motion stopped and the last paint came back. The 163
to 308 ms of the build before bands were most likely the same, with whole
pages; they were not traced.

Two changes:
- the zoom put back now shows at once;
- a page or band whose first paint is on its way waits for its size to settle,
  as a painted one does (PAINT-4). While a zoom chosen by hand moves, a band
  coming into view shows that first paint instead of nothing.

Measured as the entry above: the release builds of `main` with bands
(7c349dde) and of the branch, in turns (main, branch, branch, main) under
the measurement lock, 10:13 to 10:35 UTC.

| Case | Slowest key of each run | Key to frame, median | Private bytes |
|---|---|---|---|
| ratio 1, 200 % | 23.1, 38.7 to 23.5, 27.1 ms | 15.1 to 15.9 ms | 179.6 to 167.4 MiB |
| ratio 1, 400 % | 27.2, 31.3 to 35.7, 33.4 ms | 21.4 to 21.4 ms | 206.1 to 182.3 MiB |
| ratio 1.5, 200 % | 52.7, 69.6 to 29.0, 37.9 ms | 18.1 to 17.6 ms | 211.8 to 187.3 MiB |
| ratio 1.5, 400 % | 57.7, 174.6 to 38.7, 41.0 ms | 24.9 to 24.8 ms | 251.6 to 224.5 MiB |
| ratio 2.25, 200 % | 42.9, 101.1 to 52.8, 38.4 ms | 22.0 to 22.1 ms | 280.8 to 238.5 MiB |
| ratio 2.25, 400 % | 173.2, 244.3 to 77.3, 66.4 ms | 34.0 to 38.7 ms | 339.0 to 308.0 MiB |

What it shows:
- **In these runs no key waited for the window to open.** At 400 % at
  ratios 1.5 and 2.25 the slowest key took 39 to 77 ms instead of 58 to
  244 ms. On `main` it went over 100 ms in three runs of the six at 400 %.
  On the dense screen the slowest key is still twice the median. At ratio 1 it was never that slow: 27 to 36 ms in
  both builds.
- **The medians do not move.** On the dense screen at 400 % the median went
  from 34.0 to 38.7 ms here. In a run of the second change alone (09:10 to
  09:21 UTC) it was 32.8 ms in both builds. The dense screen is the noisier.
- **12 to 42 MiB less held** once the window has opened: the paints at sizes
  no frame kept are gone.
- **Qt keeps the last image it uploaded until another frame comes.** Qt's
  Direct3D 11 backend, the one used on Windows, keeps each image it makes a
  texture of in its command buffer's `imageRetainPool`, which
  `resetCommands()` empties. A window with nothing moving draws no frame.
  A band painted at 400 % on the dense screen held its 49 MiB twice: 377 MiB,
  and 328 MiB once the probe asked for one more frame. The band a typed note
  paints is most likely held the same way. Not changed here: asking for one
  more frame after an upload would let it go.
- **A song opened at a fit** ("page" or "width") still zooms from the zoom
  before, and fits again as the view settles its width. Its bands show their
  first paint meanwhile and are painted again once it stops.

## Windows heap retention after closing songs

**2026-12-08, Windows Server 2022 CI, Qt 6.12.1.** Twenty cycles with the
same generated 20-track songs of 500 and 1,500 measures. The Hyper-V display
gave the app a 1028 × 749 window. Both release builds used Direct3D 11 by
default. The historic magnitude of 357.4 to 773.0 MiB on the reference
machine did not reproduce. The runner did reproduce larger private commit
after repeated closes. The numbers below are MiB.

| Build and heap | Private commit after close 2 | After close 20 | Highest after any close | Process peak |
|---|---:|---:|---:|---:|
| Historical `b7d1a85`, default | 192.0 | 256.1 | 481.9 | 867.0 |
| Historical, segment heap | 151.9 | 166.0 | 171.1 | 847.5 |
| Main `2ef9b14`, default | 148.7 | 206.1 | 347.5 | 604.7 |
| Main, segment heap | 120.5 | 139.6 | 140.6 | 536.5 |

The tracked closed document, its current song and its first displayed page
were released after every close in all runs. The default-heap busy blocks
measured by `HeapWalk` went from 71.3 to 70.4 MiB on the historical build
and from 60.0 to 63.7 MiB on main between closes 2 and 20. Growth persisted
with score painting bypassed and with Qt Quick's software backend. Forcing
QML garbage collection left the high-commit samples in place.

On the historical build in the heap-trim run, asking Windows to optimize
its heap resources immediately after close 20 dropped private commit from
501.0 to 195.3 MiB while busy blocks stayed at 71.7 MiB. On main the same
intervention dropped it from 203.8 to 162.9 MiB with busy blocks at 63.3 MiB.
Those interventions establish that Windows was keeping decommittable heap
pages after the score workload. The segment-heap runs changed the heap via
the executable manifest with rendering enabled. Their total cycle time
went from about 113 to 117 s on the historical build and from 110 to 119 s
on main, including heap inspection and fixed waits. The exact split of the
historical reference machine's 415.6 MiB remains unmeasured.

[CI logs and samples](https://github.com/ghost-in-the-groove/ghostnote/actions/runs/48070785785)

## The start, moment by moment

The app stamps six moments of its start, and `--hold` prints them as
milliseconds from the creation of the process (ADR-0246). `scripts/usage.py`
starts the package as a person does (`--settings`, the sound of the last
session restored), warm and cold, and as the checks do. The full table and how
it was taken are in `docs/resource-study/startup-and-footprint.md`.

**2026-12-02, release package, reference machine.** The release package of
the branch at e2ae60a4, whose code is `main` at 7888dfc2 with the stamps.
Command: `python scripts/ghostnote.py usage --no-package -- --only "start"
--runs 5`, under the measurement lock, 02:18 to 02:20 UTC, medians of five
runs. Settings: the defaults otherwise, held 3 s in a 1280 x 860 window, the
included SoundFont restored. Other work kept the machine 20 % busy on
average, with peaks of 66 %.

| Measure | Baseline |
|---|---|
| a person's start, warm: main, window loaded, first frame | 20, 532, 618 ms |
| a person's start, cold: the same | 164, 848, 926 ms |
| the checks' start, cold: the same | 133, 705, 793 ms |
| the SoundFont the start restores, read on its worker: warm, cold | 546, 871 ms |
| loading the window (engine to loaded): a person's warm and cold, the checks' cold | 455, 594, 500 ms |
| held: private bytes, a person's cold start and the checks' | 134.6 MiB, 124.1 MiB |

What the numbers point at next:
- **Loading the window, 63 % to 74 % of the start**: START-1, building less
  of the window before its first frame.
- **A person's cold start loads its window 94 ms more slowly than the
  checks' start**, not yet explained: the SoundFont it restores is asked for
  only at the end of the load and read 23 ms after it, so the settings it
  reads and writes are what is left to look at. Opening the SoundFont later
  (START-2's second half) would gain no time to the first frame on this
  evidence, only about 10 MiB until a song is played.
- **A cold start loses 114 to 145 ms before main**, loading the program and
  its libraries from a copy just written.

**2026-12-02, START-1: what the welcome pane does not show made on first use
(ADR-0247).** The release packages of `main` at eec66e1d (before) and of the
branch with the steps kept (after), measured in turns in one session under
the measurement lock, 04:52 to 05:11 UTC, with no build or test of other work
running. Settings as above.

Warm starts holding the welcome pane, the checks' start (`--size 1280x860
--hold 1`), 20 of each interleaved; one pair taken while the machine was over
22 % busy was dropped and taken again:

| Measure, medians | Before | After | Paired difference |
|---|---|---|---|
| engine to window loaded | 398.9 ms | 252.5 ms | -129.6 ms |
| window loaded to first frame | 84.0 ms | 77.4 ms | -4.1 ms |
| first frame, from the process | 583.4 ms | 415.8 ms | -129.3 ms |

`python scripts/usage.py --bin STAGE/bin --stage STAGE --only "start" --runs
5` on each package, two passes in turns (before, after, before, after), then
`--only "welcome pane, idle"` once each; medians of five runs:

| Measure | Before, passes 1 / 2 | After, passes 1 / 2 |
|---|---|---|
| a person's start, warm: window loaded, first frame | 423, 499 / 511, 592 ms | 293, 367 / 361, 447 ms |
| a person's start, cold: the same | 648, 724 / 747, 832 ms | 607, 688 / 503, 578 ms |
| the checks' start, cold: the same | 618, 695 / 756, 847 ms | 596, 675 / 507, 581 ms |
| "start, show the welcome pane, quit": processor time | 0.66 / 0.78 s | 0.50 / 0.62 s |
| held, a person's warm start: private bytes; handles | 137.1 / 133.5 MiB; 1878 / 1859 | 115.0 / 117.0 MiB; 1260 / 1260 |
| the welcome pane held 10 s: working set, private bytes | 137.3, 122.3 MiB | 116.2, 106.5 MiB |

Each step against the build before it, the same warm start, 15 to 20 pairs,
paired median from the engine to the window loaded: the song panel -66.9 ms,
the six larger dialogs -26.4 ms, the seven popups over the score -32.7 ms,
the seven small dialogs -11.7 ms; not kept, within the noise: the command
palette -4.2 ms and the tuner pane -1.3 ms.

What it shows:
- **The window loads in a third less time**: 130 ms of the 400 it took, and
  the first frame of a warm start comes 130 to 145 ms sooner.
- **What is not made is not held**: a held window keeps 16 to 22 MiB less
  and about 600 fewer handles.
- **Cold starts gain less evenly**, 20 to 266 ms to the first frame in these
  passes: reading the program from a copy just written weighs more there,
  and moves with the machine.
- **The 94 ms a person's cold start loaded its window more slowly does not
  come back**: 19, -30, -1 and -26 ms against the checks' start in these
  four passes. Marks around the window's completion, in a build not kept,
  put a person's warm start at 14 to 20 ms more to the first frame, 13 of
  them before the engine (`docs/resource-study/startup-and-footprint.md`).
  The 94 ms was the load of that earlier pass.

**2026-12-13, PS-03: draw each menu on first use.** A QML trace of the
welcome window found 280 menu items. Their labels and icons were made
before the first frame, even for nested menus. Search and shortcuts need
the commands immediately. The menu now builds just its own row visuals
before it measures its width on first opening and keeps them for reuse.

Windows, Qt 6.12.1, release preset (RelWithDebInfo), offscreen at 1280 × 860
and 1× scale, Segoe UI, without the profiler. Compare `3dcd9b24` with the
same sources plus this change. One warm-up per build, then five pairs per
row, reversing the order each round. Each process had an isolated settings
folder. The score was `tests/corpus/gp/band.gp`. The restored session had
Note Effects, Song and Tracks open. The missing device case saved a
nonexistent output and requested `--play` on opening the score.

Run with `--hold 0.35 --size 1280x860 --settings <folder>`. Load is the
engine-to-loaded interval and Frame is time from process creation to the
first swap. Ready measures from launching the process until the driver
prints `hold:` after servicing the event loop, including initial layout
and paint for a score. It approximates when a command can run and does
not wait for audio output. Private commit was sampled 140 ms into the
hold with `process_counters` from `scripts/usage.py`. The last row uses
`fresh_copy` for the executable and its local DLLs. System and Qt libraries
may still be cached. All other rows are warm starts.

Before → after, medians except the slowest ready time, which is also the
nearest-rank 95th percentile for five samples.

| Launch | Load (ms) | Frame (ms) | Ready (ms) | Worst ready (ms) | Private (MiB) |
| --- | ---: | ---: | ---: | ---: | ---: |
| Welcome, no recent file | 284.0 → 225.8 | 400.8 → 338.3 | 431.4 → 355.7 | 484.1 → 382.2 | 70.5 → 62.0 |
| Welcome, one recent file | 280.0 → 235.5 | 392.0 → 344.1 | 411.8 → 362.5 | 493.6 → 375.6 | 70.8 → 62.0 |
| Open the score | 301.1 → 234.4 | 415.8 → 347.5 | 440.6 → 375.8 | 539.4 → 397.0 | 87.3 → 75.9 |
| Open with panels restored | 288.8 → 234.5 | 404.1 → 365.0 | 517.8 → 465.4 | 559.6 → 568.6 | 107.8 → 95.4 |
| Open and request Play, missing device | 292.0 → 232.0 | 427.9 → 346.6 | 520.1 → 437.9 | 595.4 → 468.3 | 83.2 → 74.7 |
| Welcome, fresh executable and DLL copies | 282.5 → 250.8 | 477.6 → 435.1 | 545.6 → 474.5 | 795.5 → 526.2 | 70.6 → 62.0 |

The welcome window was ready 75.7 ms sooner by the two medians and
used 8.5 MiB less private memory. The slowest restored-panel run took
9 ms longer. All measured release starts met the provisional 1.5 s target
on this setup.

A separate release probe timed the first synchronous activation of each
menu's row visuals in order after the welcome window appeared. It sampled
process private commit immediately around that step. This isolates the
work moved to first use, excluding popup placement, animation and display.
Commit changes depend on allocator reuse. Five runs, with the same menus
and submenus still closed when measured.

| Menu | Items incl. separators | Median (ms) | Worst / p95 (ms) | Median extra commit (KiB) |
| --- | ---: | ---: | ---: | ---: |
| File | 11 | 2.44 | 2.67 | 108 |
| Edit | 28 | 4.33 | 4.54 | 812 |
| View | 29 | 3.90 | 4.11 | 960 |
| Layout | 20 | 2.45 | 2.56 | 144 |
| Sound | 20 | 3.17 | 3.46 | 896 |
| Help | 7 | 0.75 | 0.79 | 260 |

## Amp captures

What a Neural Amp Modeler capture costs, measured before Ghostnote plays one
(roadmap, Milestone 9; the reports it quotes are in `docs/effects-study.md`,
section 10). `tools/nam-bench` is a standalone program, outside Ghostnote's build,
that plays `.nam` files through NeuralAmpModelerCore (MIT, commit `d3189ed`
of 2026-11-10, after v0.6.0) as Ghostnote would: float samples, the A2 fast path
NeuralAmpModelerCore enables by default, fast tanh as its plugin does, MSVC
`/O2` without `/arch:AVX2` like Ghostnote's build. Its README says how to build
and run it.

**Models.** Processor and memory cost depend on the architecture, not on what
the weights learnt, so `tools/nam-bench/make_models.py` writes one file per
architecture with random weights, from the trainer's own configurations: the
"A1" WaveNets Nano, Feather, Lite and Standard (trainer v0.12.3) and the A2
sizes, A2-Lite (3 channels) and A2-Full (8 channels; both 23 layers; trainer
v0.13.0). NeuralAmpModelerCore supports A2: it reads the new layer format,
has a fast path for exactly these two shapes, and plays the trainer's packed
file, both sizes in one `.nam` (a `SlimmableContainer`: Lite up to size 0.5,
Full above), choosing one with `SetSlimmableSize`. Since v0.13.0 the trainer
trains only that pair; the A1 sizes are no longer offered. The core's own
example models (`wavenet_a1_standard.nam`, a packed `A2.nam`) cost the same
as the generated files of the same architecture, within the noise.

**Machine and method.** Intel Core Ultra 7 255H laptop (6 performance cores,
8 efficient, 2 low-power efficient; 16 threads), 31 GB RAM, Windows 11 Pro
(26200), MSVC 19.44. One thread pinned to one performance core at high
priority, as an audio thread runs; 48 kHz; each figure is the minimum over 60
repetitions of one second of audio (a plucked low E struck every half
second, about -18 dBFS), after one second of warm-up; load and prepare times
are the minimum of 10. "44.1 kHz" is a 44.1 kHz song played through the
capture: 128-sample blocks resampled to 48 kHz, the model, and back, with
r8brain-free-src 6.5 (MIT; `CDSPResampler24`, 2 % transition band). Memory
and allocations come from the same program linked to the debug C runtime,
whose allocation hook sees every `malloc` and `new`.

**Noise.** Three other large C++ builds shared the machine. Run A (13:44,
total processor load 80 to 86 %) and run B (13:49, 35 to 48 % when it
started, 87 % when it ended) disagree by up to 1.5x on the larger models (a
Standard at 128 samples: 11.1 % against 8.0 %), because an all-core load
lowers the clock of every core of a laptop. Within a run the median is 10 to
50 % above the minimum. The table gives run B's minimums: upper bounds for an
idle machine, good to about 20 %. Block size changes nothing beyond that
noise. An efficient core (logical processor 15, end of run B) gave figures
10 to 25 % above these, steadier from one repetition to the next.

Percentage of one core, minimum, 48 kHz unless said; files as compact JSON,
then deflated as in a zip; memory held by a model prepared for 512-sample
blocks.

| Model | Weights | File | 64 | 128 | 256 | 512 | 44.1 kHz | Load; prepare | Held |
|---|---|---|---|---|---|---|---|---|---|
| A1 Nano | 842 | 18 KiB; 8 KiB | 2.4 % | 2.1 % | 2.0 % | 2.2 % | 2.5 % | 0.7; 1.9 ms | 0.88 MiB |
| A1 Feather | 3,026 | 64 KiB; 29 KiB | 3.2 % | 2.8 % | 2.8 % | 3.3 % | 3.3 % | 1.9; 3.7 ms | 1.74 MiB |
| A1 Lite | 6,554 | 138 KiB; 60 KiB | 4.6 % | 4.9 % | 5.8 % | 5.5 % | 4.9 % | 3.1; 5.4 ms | 2.61 MiB |
| A1 Standard | 13,802 | 290 KiB; 125 KiB | 7.6 % | 8.0 % | 7.7 % | 7.9 % | 7.9 % | 6.6; 8.4 ms | 3.93 MiB |
| A2-Lite | 1,871 | 42 KiB; 18 KiB | 1.7 % | 1.9 % | 1.6 % | 1.5 % | 1.7 % | 1.0; 2.6 ms | 0.49 MiB |
| A2-Full | 12,146 | 258 KiB; 110 KiB | 6.8 % | 8.0 % | 6.4 % | 7.9 % | 8.5 % | 4.8; 9.4 ms | 1.32 MiB |
| A2 packed, playing Full | 14,017 | 300 KiB; 128 KiB | 7.5 % | 6.1 % | 7.9 % | 8.8 % | 8.2 % | 14.4; 14.4 ms | 1.33 MiB |
| A2 packed, playing Lite (run A) | | | 2.4 % | 2.3 % | 2.5 % | 2.5 % | 2.7 % | 20.2 ms with the switch | |
| the two resamplers alone | | | | | | | 0.23 % | | |

Medians at 128 samples, run B: Nano 2.2 %, Feather 4.6 %, Lite 7.7 %,
Standard 9.4 %, A2-Lite 2.1 %, A2-Full 9.9 %. The core's example `A2.nam` is
664 KiB because it is written indented, and 141 KiB deflated: what a package
carries is the deflated size.

What it shows:

- The reports hold for the Standard (about 8 %) and overstate the small A1
  sizes (a Feather 3 % rather than 4, a Nano 2 % rather than 3). A2-Full
  costs what a Standard does, not a fraction of it; A2-Lite is the cheapest
  model of all, a quarter of a Full. Whether it sounds as good as a Standard
  is the trainer's claim, not measured here.
- Resampling a 44.1 kHz song around a capture adds about 0.25 % of a core per
  track; the capture runs on 48,000 samples a second either way, so its own
  cost does not change. Captures are never oversampled.
- Loading takes 1 to 15 ms and preparing (`Reset`, which prewarms) 2 to 15 ms:
  longer than a 64-sample buffer (1.3 ms), so both belong on a worker thread,
  and neither is long enough for the interface to show progress.
- A prepared model holds 0.5 to 4 MiB, far more than its weights (a
  Standard's are 54 KiB): the rest are the buffers `Reset` sizes, larger in
  the A1 models with their 512-sample dilations.
- **Allocation.** Once `Reset(sampleRate, maxBufferSize)` has run, `process()`
  made no allocation and no free, in every architecture, at every block size,
  and with the varying block lengths a resampler hands it, as long as none is
  longer than `maxBufferSize`. The code agrees: `Reset` sizes every buffer
  (`SetMaxBufferSize`) and prewarms; `process()` writes into them. Loading
  (`get_dsp`), `Reset` and `SetSlimmableSize` allocate, and the packed
  container's `SetSlimmableSize` takes a `std::mutex` and resets the size it
  switches to: all three belong off the audio thread. The container's
  `process()` reads one atomic index. The other slimmable kind,
  `SlimmableWavenet`, swaps in its new network inside `process()` through a
  `std::atomic<std::shared_ptr>` (a lock in MSVC's library) and frees the old
  one there; Ghostnote should not play it until that changes.

**Recommendation** (ADR-0212). Include captures as the trainer now writes
them, A2-Lite and A2-Full in one file, and play the Lite by default: about 2 %
of a core a track, so eight captured guitars take about 15 % of one core,
against about 65 % on Full. The rig's face shows no size; one door deeper a
capture has "Quality: Automatic, Light, Full". Automatic plays Full on as many
tracks as fit a processor budget, timed once on the player's own machine, and
Light on the rest; rendering to a file always plays Full; a choice the player
makes stays with the song. Shipping A1 sizes as well would add files for no
gain, and the trainer no longer makes them. Package cost: about 128 KiB
deflated per included capture with both sizes (18 KiB for a Lite alone), so
five captures add 0.6 MiB to a 68 MiB package.

**Captures that could be shipped.** 34 published under MIT ship since ADR-0521. What had been
looked at before, when none was found:

| Candidate | Author | Licence | Size | Use |
|---|---|---|---|---|
| [NeuralAmpModelerCore `example_models`](https://github.com/sdatkinson/NeuralAmpModelerCore/tree/main/example_models) | Steven Atkinson | MIT, with the code | `A2.nam` 141 KiB deflated | test files, amp unnamed: only with the author's word on what they are |
| [pelennor2170/NAM_models](https://github.com/pelennor2170/NAM_models) | members of the NAM Facebook group, each named in the file name | GPL-3.0, as the collector states | a 36 MiB repository, mostly A1 Standards | GPL-3.0 can go with AGPL-3.0, but each author should confirm it |
| [TONE3000](https://www.tone3000.com) | thousands of creators | none: its [sharing policy](https://www.tone3000.com/policy) names no licence for captures | | only with a creator's written CC-BY or CC0 grant |
| Captures made for Ghostnote | the project | CC0 | about 128 KiB each | the trainer (MIT) on amps the project can reamp |

TONE3000's site still forbids passing its captures on; the seven in its own repository are MIT.

## The piano roll

Each task of the piano roll (`docs/roadmap.md`, "The piano roll") is measured
before and after with `scripts/usage.py` on the large and huge songs of Heavy
use, the lower panel open, still, playing and typed into.

**2026-12-02, the lower panel (ADR-0265).** Release packages of the branch
base (`main` at 1903ff5b) and of the branch, the base's `ghostnote.exe`
swapped into a copy of the branch's package, measured in turns under load from
other work on the reference machine; a run taken while the machine was over
30 % busy is left out. A 1280 x 860 window (Qt's units) on the 150 % screen,
the panel at its first height, 300; held 10 s, read over the last 4.5 s. The
cases: the base; the branch with the panel closed; the branch with the panel
open; and the branch closed in a window 300 shorter, whose score is as tall as
the score over the open panel. Medians of two to four runs, private bytes in
MiB.

| Case | Large, still | Large, playing | Huge, still | Huge, playing |
|---|---|---|---|---|
| base | 220.6 | 220.0 | 292.2 | 303.9 |
| panel closed | 223.1 (224.1 against 222.8 in six more pairs) | 219.3 | 295.2 | 303.4 |
| panel open | 205.6 | 204.8 | 277.9 | 290.5 |
| panel closed, window 300 shorter | 198.8 | 196.0 | 267.4 | 282.9 |

- **Opening the panel holds less, not more**: the score above it shows fewer
  bands (ADR-0248), 13 to 15 MiB less on both songs. Against the shorter
  window with as tall a score, the open panel holds 7 to 11 MiB more, about
  what the 300 rows of the window's buffers take (a colour pair and a depth
  buffer of 1920 x 450 pixels, about 10 MiB): the panel's own items are within
  the noise. Closed, it costs nothing that shows.
- **Playing, it follows for nothing**: 62.5 frames and 125 wake-ups a second
  in every case, and the processor between 4.5 and 12.5 % of a core as the
  machine's load allowed, in no order between the cases. The ruler is painted
  again only when the view turns a page.
- **Typing with the panel open** (40 notes, one track of the large song): from
  a key to its frame 15.8 ms (median) and 22.7 ms (95th percentile), against
  15.9 and 23.2 ms for the base; the layout 3.2 against 3.5 ms. The panel's
  marks are worked out again with each new sequence, off the frame's path.
- **Opening at start** (`--lower-panel`): from the engine to the window loaded
  252 to 292 ms against 248 to 263 ms for the base, ready to hold after 0.49 to
  0.57 s against 0.48 to 0.54 s.
- **What the measuring found.** The first build of the branch woke the
  interface thread 188 times a second while playing, panel open or closed,
  against 125 for the base, with 1870 context switches a second instead of
  1490. Three properties added to the window had put signals bound in QML on
  the bits of three signals the render thread emits every frame (ADR-0265,
  decision 8), and Qt posted an event for each, every frame. With the panel's
  state moved off the window, playback wakes it 125 times a second as before,
  and the smoke test checks the window's frame signals.

**2026-12-18, ADR-0211 played-to-written link and per-note timing/velocity
overrides in the release build (ADR-0211, ADR-0303, ADR-0306).** Reference
machine, `release` preset, `ghostnote.py bench -- "[memory],[adr0211],sequencer benchmarks"`
through the shared build slot on the `20`-track × `500`-measure large song
(`80,000` beats, `160,000` notes):

| Variant | `core` track bytes | `Sequence` bytes | 15-round median (mean / sd) | Catch2 100-sample mean (sd) | Delta vs plain |
|---|---:|---:|---|---|---|
| `soundingNotes` (plain) | — | — | `10.81 ms` (`10.86` / `0.46`) | `11.44 ms` (`0.79`) | — |
| `Sequence` plain (no overrides, `160k` notes) | `21,846,720 B` (`21.85 MB`) | `20.49 MB` (`10.24` notes + `10.24` events + `0.01` measures) | `25.23 ms` (`25.22` / `0.42`) | `24.74 ms` (`0.91`) | baseline (`+2.4 ms` / `~15 ns/note` vs `2026-11-26` `22.3 ms`) |
| `Sequence` `len+vel` (`playedLength` + `velocity` on every note) | `21,846,720 B` (`+0 B`) | `20.49 MB` (`+0 B`; WS `+18.38 MiB`, commit `+18.93 MiB`) | `36.74 ms` (`36.82` / `0.56`) | `35.99 ms` (`1.07`) | `+11.52 ms` (`+45.7 %`, `~72 ns/note`) |
| `Sequence` `start+len+vel` (`startOffset` + `playedLength` + `velocity`, reordered) | `21,846,720 B` (`+0 B`) | `20.49 MB` (`+0 B`; WS `+16.34 MiB`, commit `+16.65 MiB`) | `46.71 ms` (`46.70` / `0.55`) | `44.82 ms` (`1.26`) | `+21.48 ms` (`+85.2 %`, `~134 ns/note`) |
| `Sequence` repeated plain (every 4 measures repeated, `320k` notes) | `21,846,720 B` | `40.98 MB` (`20.48` + `20.48` + `0.02`; WS `+42.39 MiB`, commit `+42.72 MiB`) | `33.14 ms` (`33.16` / `0.46`) | `33.04 ms` (`1.18`) | baseline (`+4.1 ms` / `~13 ns/note` vs `2026-11-26` `28.9 ms`) |
| `Sequence` repeated `start+len+vel` (`320k` notes) | `21,846,720 B` (`+0 B`) | `40.98 MB` (`+0 B`; WS `+38.94 MiB`, commit `+39.58 MiB`) | `76.46 ms` (`76.73` / `1.05`) | `76.27 ms` (`1.74`) | `+43.32 ms` (`+130.7 %`, `~135 ns/note`) |

- **Sizes (`release`)**: `PlayedNote` `64 B`, `NoteEvent` `32 B`, `PlayedMeasure` `24 B`, `NoteTiming` `4 B`, `NoteVelocity` `2 B`, `core::Note` `56 B`, `core::NoteEffects` `48 B`, `core::Beat` `144 B`, `core::Measure` `120 B`. Because `NoteTiming` and `NoteVelocity` live inline inside `NoteEffects` (and fit in `PlayedNote`'s padding), `core::approximateBytes()` (`21,846,720 B`) and `Sequence` storage (`20.49 MB` / `40.98 MB`) cost `+0 B` extra when overrides are unused or used.
- **Sequencing overhead**: on plain songs without overrides (`!timingOverride.isCustom()`), `Sequence` takes `24.74 ms` (`25.23 ms` median; `33.04 ms` / `33.14 ms` repeated), `+2.4 ms` (`~15 ns/note`) and `+4.1 ms` (`~13 ns/played note`) above the `2026-11-26` row before ADR-0211 (with ADR-0211, ADR-0303, ADR-0306, rig/wah lanes, and bass techniques added since). Only notes with custom played timing pay the cross-measure timing walk (`+11.52 ms` / `~72 ns/note` when every note sets `playedLength` + `velocity`) and `stable_sort` reorder (`+21.48 ms` / `~134 ns/note` when every note also sets `startOffset`).

**2026-12-19, piano roll memory, playback follow, and edit timing (`release` package and `release` preset).** Reference machine (AMD Ryzen 9 5900X, 12 cores / 24 threads, Windows 11 26300, MSVC 19.44, Direct3D 11), `main` at `f766ed5d`, measured through the shared build slot.

1. **Panel memory and processor while following playback (`scripts/usage.py`, `release` package).** `1280 × 860` window (`--size 1280x860`), `--hold 10` (second 5 s sampled), `--lower-panel` opening the `piano-roll` tab (`NotesLaneView` + `DynamicsLaneView` stacked under `TimeAxis`), built-in synthesizer for `--play`, medians of `3` runs on the generated `large` (`20` tracks × `500` measures, `120,624` notes, `0.32 MiB` `.ghost`) and `huge` (`20` tracks × `1500` measures, `360,032` notes, `0.95 MiB` `.ghost`) songs:

| Scenario | WS (MiB) | Private commit (MiB) | Peak WS / commit (MiB) | Held CPU (% of 1 core) | Total CPU (s) | Wake-ups/s | Switches/s | Frames/s | Audio median / p99 / worst (µs, 0 overruns) |
|---|---:|---:|---|---:|---:|---:|---:|---:|---|
| Large, idle (panel closed) | `232.0` | `248.0` | `282.6 / 276.9` | `0.00 %` | `1.50` | `0.4` | `165.3` | `0.0` | — |
| Large, idle (`--lower-panel`) | `242.6` | `248.0` | `289.4 / 292.0` | `0.00 %` | `1.59` | `0.2` | `165.5` | `0.0` | — |
| Huge, idle (panel closed) | `298.1` | `314.2` | `452.9 / 437.5` | `0.69 %` | `2.36` | `6.2` | `229.5` | `0.0` | — |
| Huge, idle (`--lower-panel`) | `327.5` | `328.9` | `446.9 / 430.5` | `0.35 %` | `2.42` | `1.2` | `173.9` | `0.0` | — |
| Large, playing (panel closed) | `236.3` | `247.8` | `285.0 / 279.6` | `6.24 %` | `1.89` | `130.6` | `1520.1` | `62.4` | `208.4 / 264.5 / 340.9` |
| Large, playing (`--lower-panel`, following) | `264.4` | `263.6` | `292.1 / 293.9` | `10.39 %` | `2.67` | `130.8` | `1516.7` | `62.4` | `205.5 / 264.5 / 306.0` |
| Huge, playing (panel closed) | `317.8` | `332.7` | `446.2 / 428.9` | `6.23 %` | `3.23` | `131.2` | `1538.5` | `62.6` | `212.6 / 269.1 / 312.6` |
| Huge, playing (`--lower-panel`, following) | `345.0` | `344.6` | `448.0 / 430.7` | `11.10 %` | `3.38` | `129.6` | `1526.0` | `62.6` | `215.6 / 296.4 / 392.0` |

- **Memory delta (`--lower-panel` vs closed)**: `+10.6 MiB` WS (`+0.0 MiB` private commit) on idle `large`, `+29.5 MiB` WS (`+14.7 MiB` private) on idle `huge`, `+28.0 MiB` WS (`+15.8 MiB` private) on playing `large`, and `+27.2 MiB` WS (`+11.9 MiB` private) on playing `huge` (`+2` threads, `+17` to `+20` handles).
- **Playback follow cost**: opening the piano roll adds `+4.15 %` of one core on `large` (`10.39 %` vs `6.24 %`) and `+4.87 %` on `huge` (`11.10 %` vs `6.23 %`) with zero extra event-loop wake-ups (`130.8` vs `130.6` / `129.6` vs `131.2`), zero dropped frames (`62.4` / `62.6 frames/s`), and `0` audio block overruns.
- **Typing in the score (`--type-notes 40`, `large` song)**: with the panel closed (`36` of `40` notes shown), key-to-frame took `13.1 ms` median / `23.6 ms` p95 / `41.4 ms` worst (`5.0 ms` layout). With `--lower-panel` open, `29` of `40` notes hit the `3 s` page-paint timeout on the shared desktop (`11` of `40` shown, `35.1 ms` median / `169.9 ms` p95 & worst, `17.5 ms` layout).

2. **Piano roll view, drag preview, and follow micro-benchmarks (`ghostnote.py bench -- "[piano-roll]"`, `release` preset).** Measured on the `20`-track × `500`-measure `largeSong()` (`80,000` beats, `160,000` notes) with an `18 s` (`1080 × 200` / `1080 × 64`) viewport at `60 px/s` (`88` pitch rows, `2,520` visible bars across `20` tracks, `36` ruler marks), Catch2 `100`-sample mean (`sd`):

| Operation | Mean (`sd`) |
|---|---|
| `notesLaneRows` unfolded (`20` tracks) | `525.98 µs` (`87.18 µs`) |
| `notesLaneRows` folded (`20` tracks) | `103.35 µs` (`20.66 µs`) |
| `timeMarks` (`18 s` window at `60 px/s`) | `675.6 ns` (`91.8 ns`) |
| `notesLaneGeometry` (`18 s`, primary + `19` ghost tracks) | `96.45 µs` (`2.55 µs`) |
| `notesLaneGeometry` live drag preview step (no `Song` copy) | `102.65 µs` (`13.09 µs`) |
| `dynamicsLaneGeometry` (`18 s` window) | `9.13 µs` (`0.96 µs`) |
| `TimeAxis::setPosition` following (within page) | `9.59 ns` (`0.14 ns`) |
| `TimeAxis::setPosition` following (triggers page turn) | `317.85 ns` (`9.03 ns`) |
| `NotesLaneView::paint` (`1080 × 200`, `2,520` bars) | `8.33 ms` (`0.79 ms`) |
| `DynamicsLaneView::paint` (`1080 × 64`) | `748.92 µs` (`12.88 µs`) |

3. **Time of edits made in the piano roll (`ghostnote.py bench -- "[piano-roll]"`, `release` preset).** Measured on `largeSong()` (`20` tracks × `500` measures, measure `250`) both as `core::Document` command + undo (`100`-sample Catch2 mean / `sd`) and as full `ScoreDocument` edits with `NotesLaneView` + `DynamicsLaneView` repaint (`n = 15` median / max):

| Edit | `core` command + undo (`100`-sample mean / `sd`) | `ScoreDocument` interface dispatch (`n=15` median / max) | `ScoreDocument` + lane paint round-trip (`n=15` median / max) | Layouts triggered |
|---|---|---|---|---:|
| `addRollNote` (`voice 1`) | `4.37 µs` (`0.76 µs`) | `0.678 ms` (`0.926 max`) | `40.67 ms` (`48.38 max`) | `1` |
| `moveRollNote` (`pitch +2`) | `2.39 µs` (`0.09 µs`) | `0.731 ms` (`0.861 max`) | `42.78 ms` (`45.19 max`) | `1` |
| `resizeRollNote` (`1/8 -> 1/16`) | `2.57 µs` (`0.73 µs`) | `0.671 ms` (`1.025 max`) | `42.24 ms` (`44.60 max`) | `1` |
| `setRollNoteVelocity` (`val = 96`) | `2.35 µs` (`0.17 µs`) | `0.639 ms` (`0.856 max`) | `40.35 ms` (`45.60 max`) | `1` |
| `applyRollTimings` (`start -15, len 220`) | `1.12 µs` (`0.10 µs`) | `0.660 ms` (`1.016 max`) | `47.84 ms` (`60.27 max`) | `1` |
| `humanizeRollNotes` (`8` notes) | `2.37 µs` (`0.23 µs`) | — | — | — |
| `quantizePlayedStarts` (`8` notes) | `1.92 µs` (`0.36 µs`) | — | — | — |

- Every `ScoreDocument` piano roll edit holds the interface thread for `0.64–0.73 ms` (median; `<= 1.03 ms` worst) and completes full worker relayout/resequencing plus lane painting in `40.4–47.8 ms`. On `main` at `f766ed5d`, `setRollNoteVelocity` and `applyRollTimings` still trigger `1` layout (`ADR-0111` no-layout velocity/timing separation pending).

**2026-12-23, the strings, the hand and the technique over the notes (ADR-0487).**
Reference machine, `release` preset, `ghostnote.py bench -- "[piano-roll]"`, the same
`largeSong()` and `18 s` window, mean of 100 samples (`sd`):

| Operation | Mean (`sd`) |
|---|---|
| `NotesLaneView::paint` (`1080 × 200`, `2,520` bars), notes alone | `8.85 ms` (`0.17 ms`) |
| the same with the strings, frets and joins | `9.13 ms` (`0.13 ms`) |
| the same lane as a line of tablature (the score folded) | `0.84 ms` (`0.03 ms`) |
| `rollGuide()` (`500` measures, `8,000` notes of one guitar) | `2.91 ms` (`0.14 ms`) |
| zoomed out to the end (`86,440` bars), notes alone | `20.4 ms` (`0.74 ms`), `291 ms` before the plain blocks |
| the same with the strings | `21.3 ms` (`1.12 ms`), `303 ms` before |
| `DynamicsLaneView::paint` (`1080 × 64`) zoomed out to the end (`4,320` stalks) | `1.20 ms` (`0.20 ms`), `20.8 ms` before |

- The strings, frets and joins add 3 % to a paint of the notes, which happens on an edit,
  a scroll or a zoom and never while the song plays: the lit notes are an item of their own.
- A bar under `4 px` is a plain block and stalks closer than `3 px` have no heads: most of a
  paint of the whole song was antialiased shapes a pixel or two wide. In a view as wide as
  the first rows nothing changes.
- `rollGuide()` runs on the interface thread at the first paint after an edit, once for
  each song and sequence; it grows with the notes of the staff shown, not with the tracks.
- An edit made in the piano roll takes what it took: `0.69` to `0.82 ms` of the interface
  thread to add, move or resize a note, `44.6` to `49.9 ms` until the lanes are painted.

## The guitar rig's convolution

**2026-12-10, the cabinet's convolution against JUCE's (ADR-0410, section
10).** Reference machine, `release` preset, `ghostnote.py bench --
"[convolution]"`, under load from other work: the mean of 100 samples, each
a second of mono noise at 48 kHz through a response of noise falling 60 dB
over its length, in blocks of 64, 128 and 512 frames. Ghostnote's at
partitions of 64, 128 and 256 frames (pffft in SSE, the first partition in
SSE2 lanes); `juce::dsp::Convolution` at zero latency, its response loaded
untrimmed and unnormalised and faded in before timing. The outputs differ by
3.5e-6 at most.

| Response, blocks | Ours, 64 | Ours, 128 | Ours, 256 | JUCE's |
|---|---|---|---|---|
| 20 ms, 64 | 0.78 ms | 0.88 ms | 1.56 ms | 5.42 ms |
| 20 ms, 128 | 0.78 ms | 0.86 ms | 1.56 ms | 6.55 ms |
| 20 ms, 512 | 0.77 ms | 0.87 ms | 1.58 ms | 5.26 ms |
| 100 ms, 64 | 1.71 ms | 1.34 ms | 1.74 ms | 6.51 ms |
| 100 ms, 128 | 1.84 ms | 1.27 ms | 1.76 ms | 7.02 ms |
| 100 ms, 512 | 1.67 ms | 1.27 ms | 1.72 ms | 5.53 ms |
| 500 ms, 64 | 6.46 ms | 3.52 ms | 2.73 ms | 12.82 ms |
| 500 ms, 128 | 6.65 ms | 3.57 ms | 2.75 ms | 9.67 ms |
| 500 ms, 512 | 6.55 ms | 3.40 ms | 2.76 ms | 6.67 ms |

The slowest block of ten seconds, then the mean block, in µs:

| Response, blocks | Ours, 128 | JUCE's |
|---|---|---|
| 20 ms, 64 | 16.5 / 1.18 | 53.5 / 7.29 |
| 20 ms, 512 | 27.6 / 9.19 | 99.4 / 63.8 |
| 100 ms, 64 | 14.4 / 1.74 | 28.6 / 9.24 |
| 100 ms, 128 | 32.4 / 3.42 | 63.3 / 18.3 |
| 100 ms, 512 | 48.4 / 13.8 | 108.2 / 65.7 |
| 500 ms, 128 | 56.2 / 9.51 | 48.9 / 26.1 |
| 500 ms, 512 | 57.3 / 36.3 | 141.4 / 96.1 |

- **Ours clearly wins and is kept**: at partitions of 128, 6 to 7.6 times as
  fast as JUCE's through 20 ms, 4.4 to 5.5 times through 100 ms and 2 to 3.6
  times through 500 ms, the gap narrowing as JUCE's blocks, which are its
  partitions, grow. Its cost does not depend on the caller's blocks: the
  partitions are counted from its reset.
- **128 frames is the default partition.** The direct first partition costs
  its taps every frame (64 taps: 0.78 ms a second), the later ones a
  product of spectra each per partition: 64 is best for short responses,
  256 for long ones; 128 is within 30 % of the best everywhere and best at
  the 100 ms of a usual cabinet.
- **Evenness.** The products of the later partitions are spread over the
  frames of the partition before; what is left at a partition's end (one
  forward and one inverse transform of 256 frames, one product) makes the
  slowest block 15 to 50 µs longer than the mean one, shorter than JUCE's
  slowest in eight of the nine cases.
- **Memory.** A prepared response holds its first partition's taps and a
  spectrum of 256 floats per later partition, 1 KiB per 128 frames of
  response (187 KiB for 500 ms), once, shared by every convolution that
  plays it. A convolution holds a spectrum per later partition too, its
  input's, and five buffers of 256 floats: 5 KiB plus 1 KiB per 128
  frames of response, all allocated when it is made.

## Files a rig carries

**2026-12-10, assets in the song (ADR-0414).** Reference machine, `release`
preset, `ghostnote.py bench -- "asset benchmarks"` and `"native format
benchmarks"`, under load from other work: the mean of 100 samples.

| What | Time |
|---|---|
| SHA-256 of an 8 MiB asset (the largest one may be) | 24.9 ms (about 340 MB/s) |
| Encode the large song (20 tracks, 500 measures) as a `.ghost` file | 68.3 ms |
| The same with a cabinet playing two 192 KiB responses | 80.6 ms (+12 ms) |
| Decode the large song from a `.ghost` file | 54.3 ms |
| The same with the two responses, each checked against its hash | 57.4 ms (+3 ms) |

The responses are 500 ms of stereo 32-bit float at 48 kHz, as noise, which
does not compress, as a recorded response barely does. Each asset adds its
bytes and 438 bytes on average to the file: 41,180 bytes without them,
435,272 with them (394,092 added for 393,216 bytes of responses), the entry's
headers and its line in `song.json`. They are deflated at the fastest level,
which costs most of the 12 ms of the save; the hash is computed once, when a
file is loaded or read, never on save. In memory an asset is its bytes once:
the copies of the song that undo keeps share them (`AssetRef`), and opening a
file with assets keeps the archive's bytes only until its blocks' files are
read. A song without assets writes and reads the same bytes as before.

**2026-12-16, each asset hashed once when opened (ADR-0447).** Reading checked
an asset's bytes and then hashed them again to make it; now one pass does
both. The large song with the two responses, the two builds run in turns three
times under load from other work (60 samples each): 77.5, 81.9 and 75.1 ms
before, 71.8, 78.0 and 71.2 ms now, about 4 ms less. With an 8 MiB capture it
is the 25 ms of the table above. A song whose files are all there does
nothing else new; one that misses a file compares its hash with those of the
seven built-in cabinets, hashed once a run (about 80 KB).

## The cabinet

**2026-12-11, the cabinet block (ADR-0410, section 10).** Reference machine,
`release` preset, `ghostnote.py bench -- "[cabinet]"`, under load from other
work: the mean of 100 samples.

| What | Time |
|---|---|
| Resample a second of mono noise from 44.1 to 48 kHz | 12.2 ms |
| Resample a second from 96 to 48 kHz (making the noise included) | 24.9 ms |
| Prepare a cabinet of two 1 s responses at 44.1 kHz for 48 kHz: read, trim, resample, level, blend, transform | 11.1 ms |
| The same, kept: a second track playing the same cabinet | 20 ns |
| A cabinet over a second of 48 kHz frames in blocks of 128 (a 300 ms response, 14,421 frames) | 2.72 ms |

Preparing runs on the thread that prepares the song, never on the audio
thread, and only when a cabinet's files or blend change; a response is kept
once by hash, blend and rate, so twenty tracks playing one cabinet prepare it
once and hold its spectra once (about 113 KiB for 300 ms at 48 kHz). The
trimming keeps what is heard: the two noisy 1 s responses lose two thirds of
their length, which the convolution would otherwise pay for on every block. A
cabinet costs its convolution (between the 1.3 ms of a 100 ms response and the
3.5 ms of a 500 ms one, above) and little else: two convolutions run only
during the 64 frames of a crossfade.

## Captures

**2026-12-11, the capture block (ADR-0212, ADR-0410 section 9).** Reference
machine, `release` preset, `ghostnote.py bench -- "[capture]"`, holding the
build slot (no other build ran): the mean of 100 samples. Each size the
trainer makes, with random weights (`tests/audio/nam_models.hpp`, as
`tools/nam-bench/make_models.py` writes them), played through a rig's capture
block over a second of a decaying guitar note in blocks of 128 frames; the
network runs in steps of 64 frames at 48 kHz.

| Capture | At 48 kHz | Share of a core | At 44.1 kHz, resampled around | ADR-0212's figure |
|---|---|---|---|---|
| A1 Nano | 20.7 ms | 2.1 % | 22.3 ms | 2 % |
| A1 Feather | 28.6 ms | 2.9 % | 30.7 ms | 3 % |
| A1 Lite | 48.6 ms | 4.9 % | 50.7 ms | 5 % |
| A1 Standard | 66.6 ms | 6.7 % | 68.6 ms | 8 % |
| A2-Lite | 16.1 ms | 1.6 % | 17.4 ms | 2 % |
| A2-Full | 65.3 ms | 6.5 % | 67.0 ms | 6.5 to 8.5 % |

Preparing an A1 Standard for 44.1 kHz (parsing its JSON, building and
warming the network, measuring its rest output, building the resamplers)
takes 20.3 ms, on the thread that prepares the song. Inside the chain a
capture costs what NeuralAmpModelerCore costs alone: ADR-0212's figures
hold, the Standard and the A2-Full a little under them now that nothing
else was building. The resamplers around a capture at 44.1 kHz cost
1.3 to 2.1 ms a second, about 0.15 % of a core, under the 0.25 % ADR-0212
expected. A sleeping capture costs nothing: the chain stops calling it
after its settle time of silence.

**2026-12-20, captures inside full song chains (`[capture-song]`).** Same
reference machine (AMD Ryzen 9 5900X, 12 cores / 24 threads, 32 GB RAM,
Windows 11 Home 10.0.26300, MSVC 19.44.35230.0, `release` preset
`RelWithDebInfo` with `/O2 /Ob1 /DNDEBUG`), running
`ghostnote_benchmarks.exe "[capture]"` while holding the build slot (no other
C++ build ran). **Not an idle run:** post-reboot background processes kept CPU
load around 33 % busy (`LoadPercentage` 80–84 %, clock reported at 3701 MHz),
so even the unchanged 1-second `[capture]` baseline ran ~1.4–1.9× slower than
on 2026-12-11 (at 48 kHz, mean: A1 Nano 29.2 ms, A1 Feather 37.4 ms, A1 Lite
83.1 ms, A1 Standard 118.1 ms, A2-Lite 29.8 ms, A2-Full 124.1 ms; at 44.1 kHz:
41.7, 57.5, 95.4, 126.8, 33.4, 130.3 ms; prepare A1 Standard for 44.1 kHz:
37.7 ms). Treat the absolute percentages below as loaded upper bounds; rerun
on a quiet reference machine for idle absolute figures.

*Solo corpus song: `tests/corpus/gp/guitar-techniques.gp`* (1 electric guitar
track, 3 measures, 14.85 s with repeats; `Overdrive -> [variant] -> Cabinet
(synthetic 300 ms 24-bit IR) -> Reverb`; `audio::Player`, single thread,
128-frame blocks, 1 warm-up + 5 timed runs; each `Player` retained while
measuring `PrivateUsage` delta):

| Rate | Variant | Min (share of core) | Mean (share) | Load (+private MiB) | Render delta | Sleep after end (silent cost) |
|---|---|---|---|---|---|---|
| 48 kHz | no capture | 236.5 ms (1.59 %) | 260.6 ms (1.75 %) | 3.9 ms (+1.32 MiB) | +0.00 MiB | 4.02 s (0.041 ms/s) |
| 48 kHz | built-in Amp | 305.8 ms (2.06 %) | 328.8 ms (2.21 %) | 1.2 ms (+1.43 MiB) | +0.00 MiB | 4.13 s (0.034 ms/s) |
| 48 kHz | A2-Lite | 681.8 ms (4.59 %) | 742.6 ms (5.00 %) | 15.0 ms (+1.43 MiB) | +0.00 MiB | 3.87 s (0.041 ms/s) |
| 48 kHz | A2-Full | 2127.5 ms (14.33 %) | 2216.1 ms (14.92 %) | 59.7 ms (+2.47 MiB) | +0.00 MiB | 3.95 s (0.041 ms/s) |
| 48 kHz | A1 Standard | 2162.0 ms (14.56 %) | 2211.7 ms (14.89 %) | 40.8 ms (+2.21 MiB) | +0.00 MiB | 3.97 s (0.041 ms/s) |
| 44.1 kHz | no capture | 244.6 ms (1.65 %) | 244.9 ms (1.65 %) | 16.0 ms (+1.62 MiB) | +0.00 MiB | 3.97 s (0.038 ms/s) |
| 44.1 kHz | built-in Amp | 305.5 ms (2.06 %) | 307.0 ms (2.07 %) | 1.2 ms (+1.61 MiB) | +0.00 MiB | 4.09 s (0.040 ms/s) |
| 44.1 kHz | A2-Lite | 777.1 ms (5.23 %) | 788.9 ms (5.31 %) | 15.1 ms (+1.23 MiB) | +0.00 MiB | 3.82 s (0.037 ms/s) |
| 44.1 kHz | A2-Full | 1862.6 ms (12.54 %) | 2054.5 ms (13.84 %) | 59.6 ms (+2.25 MiB) | +0.00 MiB | 3.90 s (0.021 ms/s) |
| 44.1 kHz | A1 Standard | 2044.2 ms (13.77 %) | 2129.4 ms (14.34 %) | 40.9 ms (+1.93 MiB) | +0.00 MiB | 3.89 s (0.022 ms/s) |

*Multi-track corpus song: `tests/corpus/gp/rig-chain.gp`* (7 tracks, 4
measures, 8.00 s; 3 tracks with `Amp`, 4 `Amp` blocks replaced with the capture
and the synthetic IR attached to every cabinet, inserting one after an `Amp` or
capture where the imported rig lacked one; `audio::Player`, single thread,
128-frame blocks, 1 warm-up + 3 timed runs):

| Rate | Variant | Min (share of core) | Mean (share) | Load (+private MiB) | Render delta | Sleep after end (silent cost) |
|---|---|---|---|---|---|---|
| 48 kHz | built-in Amp | 353.7 ms (4.42 %) | 417.2 ms (5.22 %) | 13.0 ms (+4.19 MiB) | +0.00 MiB | 4.61 s (0.195 ms/s) |
| 48 kHz | A2-Lite | 1144.6 ms (14.31 %) | 1155.3 ms (14.44 %) | 61.4 ms (+4.82 MiB) | +0.00 MiB | 4.44 s (0.192 ms/s) |
| 48 kHz | A2-Full | 3557.4 ms (44.47 %) | 3592.9 ms (44.91 %) | 247.5 ms (+6.84 MiB) | +0.00 MiB | 4.55 s (0.183 ms/s) |
| 48 kHz | A1 Standard | 3353.1 ms (41.91 %) | 3431.0 ms (42.89 %) | 162.1 ms (+7.64 MiB) | +0.00 MiB | 4.54 s (0.191 ms/s) |
| 44.1 kHz | built-in Amp | 405.4 ms (5.07 %) | 406.2 ms (5.08 %) | 38.5 ms (+4.45 MiB) | +0.00 MiB | 4.62 s (0.163 ms/s) |
| 44.1 kHz | A2-Lite | 987.8 ms (12.35 %) | 1107.1 ms (13.84 %) | 61.8 ms (+4.11 MiB) | +0.00 MiB | 4.44 s (0.179 ms/s) |
| 44.1 kHz | A2-Full | 3543.2 ms (44.29 %) | 3617.0 ms (45.21 %) | 251.3 ms (+5.97 MiB) | +0.00 MiB | 4.55 s (0.179 ms/s) |
| 44.1 kHz | A1 Standard | 3378.8 ms (42.23 %) | 3494.1 ms (43.68 %) | 164.2 ms (+7.62 MiB) | +0.00 MiB | 4.54 s (0.178 ms/s) |

*Offline export: `OfflineRenderer` on `rig-chain.gp`* (48 kHz, default
`threads = 0`, 2 s tail = 10.00 s rendered, 1 warm-up + 3 timed runs):

| Variant | Min (speed vs realtime) | Mean (speed vs realtime) |
|---|---|---|
| built-in Amp | 218.9 ms (45.7×) | 241.2 ms (41.5×) |
| A2-Lite | 427.2 ms (23.4×) | 513.3 ms (19.5×) |
| A2-Full | 1375.7 ms (7.3×) | 1447.9 ms (6.9×) |
| A1 Standard | 1097.0 ms (9.1×) | 1191.4 ms (8.4×) |

*Isolated capture-rig silence sleep* (1 s guitar then silence, 128-frame
blocks): at 48 kHz, A2-Lite and A2-Full slept after 138.7 ms (0.090 and
0.088 ms/s while asleep) and A1 Standard after 90.7 ms (0.106 ms/s); at
44.1 kHz, A2-Lite and A2-Full slept after 148.0 ms (0.097 and 0.053 ms/s) and
A1 Standard after 98.7 ms (0.097 ms/s).

What it shows:

- Relative to `no capture` / `built-in Amp` in the same loaded run, A2-Lite
  remains ~4× cheaper than A2-Full and A1 Standard on both corpus songs (on
  `guitar-techniques.gp` at 48 kHz: +3.0 % vs +12.7 % and +13.0 % core over
  `no capture`; on `rig-chain.gp` across 3 captured tracks: +9.9 % vs +40.1 %
  and +37.5 % core over `built-in Amp`).
- Every timed `Player` render pass showed `+0.00 MiB` private commit delta
  after warm-up across all variants and rates. Per-allocation hook checking is
  not available in MSVC release builds (`_CrtSetAllocHook` is debug-CRT only),
  so zero audio-thread heap allocation remains covered by the ADR-0212 check.
- `PrivateUsage` on `load()` fluctuates at the sub-MiB level due to CRT heap
  pooling across sequential `Player` instances, and the first `load()` at
  44.1 kHz showed background scheduling spikes (16.0 ms / 38.5 ms vs 1.2 ms
  immediately after).
- Both corpus songs slept cleanly after their reverb tails (~3.8–4.1 s on
  `guitar-techniques.gp`, ~4.4–4.6 s on `rig-chain.gp`), dropping playback cost
  to 0.02–0.20 ms/s; the capture blocks themselves sleep within 91–148 ms.

## The probe of the level into a rig

When a song is prepared, each instrument a rig plays is probed once (ADR-0410,
section 12): four notes of half a second rendered and measured. The built-in
guitar takes 0.42 ms on a release build (`bench -- "[rigcost]"`). What a rig
clips is counted block by block; its cost is below.

## Points and clips inside a rig

**2026-12-16, the meter's points in a rig and its clips by block (ADR-0448).**
Reference machine, `release` preset, holding the build slot, `ghostnote.py
bench -- "[rigpoints]"`: a rig of an overdrive, an amp, a reverb and a utility
over 512 frames (10.7 ms of sound), the shortest mean of ten runs of 50
samples, since the processor's clock moves a run by up to half.

| What | Time |
|---|---|
| The rig, no point asked, its clips counted | 91.7 µs |
| The same, before and after its amp copied | 91.6 µs |
| The same, its output copied and what each block takes off kept | 92.6 µs |
| 512 samples looked over for those above full scale, none of them | 0.04 µs |
| The same, all of them above | 0.26 µs |

With no point asked a rig adds one test of a pointer to each block. Its clips
are counted always: at most seven looks for this rig, 0.3 µs of 92. A second
of eight guitars, each through such a rig (`bench -- "[rigmacros]"`, the
program before and after the change in turn, ten runs each), took 112.9 ms
before and 103.9 ms after in the median and 90.5 and 94.1 ms at the shortest:
the difference is the machine's, whose runs go from 90 to 120 ms. With two
points of one of the rigs asked it took 108.8 ms, and 105.6 ms with its input
and output. Copying holds no memory until a point is asked: then a ring and
two buffers of a block, kept for the player's life.

## What a rig's blocks cost

**2026-12-11, the predicted costs (ADR-0410 section 12).** Reference machine,
`release` preset, `ghostnote.py bench -- "[rigcost]"`, holding the build slot:
each kind of block alone in a rig, timed by the probe `rig-probe` and the app
use (the shortest of three runs over a quarter of a second of a guitar-like
sound, in blocks of 128 at 48 kHz), as a share of one core.

| Block | Share of a core | Kept (0.2 % or more) |
|---|---|---|
| reverb (room, hall and plate alike) | 0.51 to 0.52 % | yes |
| rotary speaker | 0.29 % | yes |
| multiband | 0.26 % | yes |
| amp (clean, crunch, lead) | 0.24, 0.24, 0.30 % | yes, by voicing |
| compressor, oversampled | 0.23 % | yes |
| chorus | 0.14 % | no |
| flanger | 0.12 % | no |
| distortion, overdrive, fuzz | 0.12, 0.12, 0.10 % | no |
| limiter, saturation | 0.08 % | no |
| phaser, compressor | 0.07, 0.06 % | no |
| delay, tremolo | 0.06, 0.05 % | no |
| eq, gate, utility, transient shaper | 0.005 % or less | no |

The captures (1.6 to 6.7 %, above) and the cabinets (by the length of the
response) are kept too. The probe runs a warm-up and three runs over a
quarter of a second of sound, which the engine works through faster than it
plays (the timings the app keeps, below, say how long that takes); it is run
when the machine is idle, once per rate and block size, and kept.

## The timings the app keeps

**2026-12-16, ADR-0441 slice 10.** The app times the kinds of block a song's
rigs use itself (`RigTimings`, `src/app/src/rig_timings.hpp`): only when the
song has a rig and the device's rate is known, nothing plays and no key or
button has been pressed for 30 seconds, one block at a time on a thread pool
of its own at the lowest priority, giving a block up the moment playback
starts (the measurement looks at a flag every eight blocks), and keeps the
results in the settings with the machine's identity.

`dev` build (unoptimised, so an upper bound for the `release` one; `release`
was not built for this), `ghostnote-cli rig-probe --again` on a song of one
guitar through an amp, a capture of two sizes, a reverb, a rotary speaker and a
multiband (six timings, as the app takes them), process start included (35 ms),
three runs: 0.84, 1.32 and 1.30 s, that is 0.15 to 0.22 s a block; a second
probe of the same file, with nothing to time, 39 ms. The quarter of a second
the ADR spoke of is sound, not time: the engine works through it faster than it
plays, and a block that is given up stops within eight blocks of 128 frames. A
song with every kind a rig can hold is a few seconds of one worker's time, once
for each machine, build and rate.

`tests/app/test_rig_timings.cpp` (`ghostnote_app_tests "[cost]"`, hidden), `dev`
build, three runs, the interface thread when there is nothing to time:

| What | Cost |
|---|---|
| a song with no rig opened or edited (`setSong()`, no timer, no filter, no worker) | 145 to 162 ns |
| an edit of a song with eight rigs, waiting for the quiet (the timer and the filter already there) | 184 to 200 ns |
| a look at the song's eight rigs once the quiet has come, with everything known (on the worker) | 2.3 to 3.0 ms, once |

A song with no rig, a device not known or an app that has not allowed it keeps
nothing running: the timer and the application's event filter, which sees every
key and mouse event, are there only while a block waits to be timed, and are
taken away once a look found nothing left. A song edited asks for one more look
after its quiet, which finds the known blocks in the store.

## What a layer of an octaver or a whammy costs

**2026-12-11, the layers (ADR-0410 section 7).** Reference machine, `release`
preset, `ghostnote.py bench -- "[pitch]"`, holding the build slot: a sound of
1 to 6 layers (the dry sound; the octaver as made; with its second layer; that
octaver through a whammy with its dry sound on), a six-string chord held one
second at 48 kHz in blocks of 128, the shortest of three runs; the private
bytes the process gained making the sound (Windows only).

| Sound | Layers | Voices | ms a second | × the dry sound | Bytes made |
|---|---|---|---|---|---|
| built-in | 1, 2, 3, 6 | 6, 12, 18, 36 | 0.96, 1.98, 3.00, 6.03 | 1.00, 2.06, 3.11, 6.26 | 0, 0, 0, 2.2 MB |
| SFZ (sine) | 1, 2, 3, 6 | 6, 12, 18, 36 | 3.99, 7.98, 11.99, 23.97 | 1.00, 2.00, 3.00, 6.01 | 0, 0, 0.6 MB, 0.6 MB |
| SoundFont (the tests' own) | 1, 2, 3, 6 | 6, 12, 18, 36 | 1.58, 3.16, 4.73, 9.51 | 1.00, 2.00, 2.99, 6.01 | 1.3, 4.1, 4.1, 12.5 MB |

- **A layer costs one dry sound again**, in voices and in time, for every
  kind of sound: the voices of its notes, nothing else. The whammy's glides
  on the 256-frame grid do not show.
- **No sample memory.** Every layer's sound is the bank's, which holds one
  copy of the samples: an SFZ's `SfzData` and a SoundFont's loaded font
  (ADR-0146) are shared. The bytes made are what each sound holds of its
  own, rounded by the allocator's pages: next to nothing for the built-in
  synthesizer and an SFZ, and about 2 MB for each FluidSynth instance a
  SoundFont layer makes (its channels and voice pool), whatever the size of
  the SoundFont.
- **In the rig they cost nothing**: the two blocks pass the sound through
  and sleep, so the predicted costs above, which time a block's processing
  of sound, keep none for them. A layer's voices are the track's sound's,
  which that table does not model.

**2026-12-11, layers across changes of rig (ADR-0410 section 7, ADR-0432).**
Same machine and preset, `ghostnote.py bench -- "source layers over rig
changes"`: a six-string chord held over three rigs of a second each (an
octave down, an octave up, a whammy a fifth up, each beside the dry sound,
which they share), 48 kHz in blocks of 128, the shortest of three runs; the
most voices seen after any block. Against it, the same four layers with every
rig making every one, as if none slept.

| Sound | Layers | Voices at most, as the rigs ask | ms a second | Voices at most, every layer always | ms a second |
|---|---|---|---|---|---|
| built-in | 4 | 12 | 1.88 | 24 | 3.29 |
| SoundFont (the tests' own) | 4 | 12 | 3.25 | 24 | 6.40 |

- **The voices are the rig in force's**: the dry sound and its layer, 12, not
  the 24 of every layer; the time halves with them. During the 64 frames of
  a change both rigs' layers sound, which no block of 128 shows apart.
- A layer cut at a change frees its voices at once: a FluidSynth instance
  frees them as it next runs, so the cut runs it for one frame, silent.
- The sounds made are one per distinct layer (four here), so the memory of
  the table above counts for each: about 2 MB a SoundFont layer.

## Mixing effects

The chain's first pull request (ADR-0340): a utility on tracks, buses and the
master, measured with the "mixing effects benchmarks" against the player's and
the render's own rows, which are the same large song without effects.

**2026-12-08, the chain and the utility.** Reference machine, `release`
preset, under load from other work: the plain and the effects benchmarks run
in turns, five rounds, 60 samples each; the median and the lowest of the
rounds' means. The render's rows come from four rounds of the branch's build
in turns with the same build before the change below. The song with effects
has a utility (-3 dB, 120 % wide) on each of its 20 tracks, every track sent
to both buses (0.4 and 0.2), and a utility on the reverb bus, the delay bus
and the master. One second of audio is 48,000 frames, played in 512-frame
blocks and rendered in blocks of a second, as an export renders.

| Benchmark | Median | Lowest |
|---|---|---|
| 1 s of the large song playing, all 20 tracks heard (no effects) | 12.51 ms | 11.28 ms |
| the same with the chains, sends and buses above | 12.22 ms | 11.50 ms |
| the same with a utility at unity on each track (skipped) | 11.55 ms | 11.27 ms |
| 1 s of a chain of 16 utilities over sounding stereo frames | 146 µs | 142 µs |
| 1 s of the same chain over silence (asleep) | 41 µs | 37 µs |
| render 10 s of the large song on every core (no effects) | 21.97 ms (23.41 before the pieces) | 21.40 ms (23.05) |
| render 10 s of the song with the effects above on every core | 23.50 ms (28.35 before the pieces) | 22.67 ms (27.43) |
| render 10 s of the large song on one thread (no effects) | 119.2 ms (117.8 before the pieces) | 116.4 ms (114.5) |

- **Playing, the effects cost about 0.2 ms a second (2 %)**, less than the
  spread between rounds: twenty utilities, forty sends, three bus and master
  chains. A utility runs at about 9 µs per second of stereo frames (0.001 % of
  a core), filling the block included; the sends add one multiply-add per
  frame and channel to a bus.
- **An effect that changes nothing costs nothing**: a utility at unity on
  every track plays as fast as no effect at all, and a song with none runs
  the same code as before, two tests a block for each track.
- **Asleep, a chain only looks for sound**: 41 µs a second for the chain of
  16, writing the silence it reads included, whatever the chain holds.
- **The render mixes in pieces.** Its tracks ran side by side, but it then
  mixed them one after the other over the whole block it was asked for:
  with the sends, three passes a track over 48,000 frames that left the
  cache each time, and the effects cost 4.9 ms per 10 s of the song (21 %).
  It now mixes in pieces of 2048 frames, every track adding to a piece of
  the mix and of the buses while it stays in the cache, the pieces side by
  side on the render's threads; each frame sums the same tracks in the same
  order, so not one sample changes. The effects then cost 1.5 ms per 10 s
  (7 %), and a render without effects gains 6 %. On one thread the
  difference is within the noise.
- **Memory.** A `Track` grows from 168 to 208 bytes (its chain and its sends)
  and the `Song` from 472 to 544 (the buses' and the master's chains), empty
  until a song holds effects; song.json writes nothing for a song without
  them. In the player, a chain is 40 bytes on each track, and each effect a
  processor of 576 bytes (two 64-frame crossfade buffers) and 8 bytes per
  parameter. A bus that nothing sends to and that holds no effect gets no
  frames; a used one holds two of the largest block (4 KiB at 512 frames).

### The equaliser

**2026-12-08, the equaliser (ADR-0341).** Reference machine, `release`
preset, under load from other work: the player's and the render's plain rows
and the "equaliser benchmarks" in turns, four rounds, 60 samples each; the
median and the lowest of the rounds' means. The usual equaliser has six bands
(a low cut of 24 dB/oct, a low shelf, three bells, a high shelf: seven
sections); the full one 24 bells a third of an octave apart.

| Benchmark | Median | Lowest |
|---|---|---|
| 1 s of an eq of 24 bells over sounding stereo frames | 3.30 ms | 3.25 ms |
| 1 s of an eq of 24 cuts of 48 dB/oct (96 sections) | 12.41 ms | 12.40 ms |
| 1 s of the usual eq of 6 bands | 1.11 ms | 1.11 ms |
| 1 s of an eq of 24 bells, every band retuned each 512-frame block | 6.94 ms | 6.58 ms |
| 1 s of the large song playing, all 20 tracks heard (no effects) | 11.79 ms | 11.48 ms |
| the same with the usual eq on each of its 20 tracks | 32.03 ms | 30.87 ms |
| render 10 s of the large song on every core (no effects) | 21.69 ms | 21.44 ms |
| the same with the usual eq on each track | 36.81 ms | 35.23 ms |

- **A section costs about 1.4 ns a frame on each side**, 0.13 to 0.16 ms
  per second of stereo frames: the usual equaliser takes 0.11 % of a core,
  the full one 0.33 %, the steepest (96 sections) 1.2 %. On the large song,
  the usual equaliser on all 20 tracks adds 20 ms a second of playing (2 %
  of a core) and 15 ms per 10 s of the render on every core.
- **The filter runs as fast as its state's chain.** Each section's frames
  depend on the frame before, so a section waits on the latency of the
  sums from one frame's state to the next, not on how many it does. The
  first build kept the state in the section and updated it as Simper
  writes it: 6.87 ms for the 24 bells, 55 ms for the song. With the state
  in locals for the length of a piece (MSVC, with no type-based alias
  analysis, read it again after every store to the frames): 5.61 and 42 ms.
  With the sums gathered on the input and the two states, the chain three
  operations long instead of five and the output three products instead of
  five: 3.28 and 31 ms. Packing both sides in one vector register would
  halve it again; it is left for when equalisers are many.
- **Retuning** every band every block, as a hand dragging the whole curve
  would, costs twice the steady figure: the coefficients move every frame
  for 256 frames of each 512, each step working out the filter's taps again
  (one division), and each block designs the 24 bands again.
- **An eq that changes nothing costs nothing**: a band of no shape,
  bypassed or at 0 dB has no section, and a flat eq is skipped whole (a
  test checks the frames bit for bit); on silence it falls asleep once its
  sections' tails have rung out, as every effect does (ADR-0340).
- **Memory.** An eq holds its 145 values in the song (1,160 bytes, writing
  only those off their defaults to song.json). In the player its processor
  adds 96 sections of 168 bytes (coefficients now, gliding to and by how
  much, and the state of both sides) and the 24 bands it was designed from,
  about 17 KiB, allocated when the chain is built, never on the audio
  thread.

### Effect parameters during the song

**2026-12-08, effect changes (ADR-0342).** Reference machine, `release`
preset, under heavy load from other work: this branch's build and `main`'s
in turns, three rounds, 60 samples each; the median and the lowest of the
rounds' means. The rows without changes stay within the noise of `main`'s
(the lowest means: 24 bells 3.45 against 3.32 ms, the usual eq on the large
song 30.3 against 30.1 ms, 16 utilities 0.156 against 0.151 ms). The song
with changes is the large song with the usual eq on each of its 20 tracks,
two of its bells' gains changing gradually twice a measure all through
(40,000 changes); the eq whose gains glide has 24 bells, each changing
gradually every half second, so every grid block designs and glides all 24.

| Benchmark | Median | Lowest |
|---|---|---|
| 1 s of an eq of 24 bells, every band's gain changing during the song | 10.08 ms | 9.81 ms |
| (the same eq standing still) | 3.54 ms | 3.45 ms |
| sequence the large song, an eq on each track changing twice a measure | 31.35 ms | 30.84 ms |
| (the large song without them) | 29.16 ms | 28.94 ms |
| 1 s of the large song playing, an eq on each track changing twice a measure | 40.82 ms | 38.76 ms |
| (the same eqs standing still) | 37.24 ms | 30.29 ms |
| render 10 s of the large song, an eq on each track changing, on every core | 47.14 ms | 44.04 ms |
| (the same eqs standing still) | 37.26 ms | 36.51 ms |

- **A change costs a design once every 256 frames**: an eq whose 24 bands
  all glide all the time costs 10 ms a second of audio (1 % of a core),
  three times one standing still and half again one retuned every 512-frame
  block, since the grid is 256 frames. On the large song, two bands gliding
  on every track all the time add 4 to 8 ms to a second of playing and 10 ms
  to 10 s of the render.
- **Sequencing** 40,000 changes adds 2 ms to the large song's 29.
- **Nothing for a chain without changes**: it takes no lane and runs as it
  did. The utility's new glide (over 256 frames, across blocks) first cost
  the 16-utility chain 0.55 ms instead of 0.15: its matrix read from its
  members after every store to the frames, which MSVC must assume alias
  them (both floats). Read into locals, the loop is vectorised again and
  the chain costs what it did.
- **Memory.** A change is 48 bytes in the song (40,000 of them: 1.9 MB). The
  sequence holds a point of 24 bytes each time a change is played, by lane
  (0.96 MB for that song), and each chain copies its lanes when it is made,
  so the player and the render hold them once more, never allocating on the
  audio thread.

### The compressor

**2026-12-08, the compressor (ADR-0343).** Reference machine, `release`
preset, under load from other work: the player's, the render's and the
mixing effects' rows and the "compressor benchmarks" in turns, three rounds,
60 samples each; the median and the lowest of the rounds' means. The noise
the compressor hears peaks at -6 dBFS against a threshold of -18 dB, so it
compresses all the time; the song's compressors are at -30 dB, each track's
in another character, on top of the utilities, sends and buses of "Mixing
effects" above.

| Benchmark | Median | Lowest |
|---|---|---|
| 1 s of a compressor over stereo noise, compressing throughout | 1.33 ms | 1.30 ms |
| the same, glue, its side chain high-passed | 1.97 ms | 1.53 ms |
| the same, its sides half linked, its release following the music | 2.16 ms | 2.14 ms |
| the same, looking ahead 5 ms, oversampled 2x | 5.19 ms | 5.06 ms |
| 1 s of a compressor over stereo frames below its threshold | 295 µs | 289 µs |
| 1 s of the large song playing, the utilities, sends and buses | 12.22 ms | 11.74 ms |
| the same with a compressor on each of its 20 tracks, its buses and its master | 36.29 ms | 33.07 ms |
| render 10 s of the large song, the utilities, sends and buses, on every core | 24.92 ms | 23.56 ms |
| the same with the compressors | 63.86 ms | 62.34 ms |

- **A compressor costs about 1.3 ms per second of stereo frames while it
  compresses** (0.13 % of a core, about the usual six-band equaliser), 0.3 ms
  while the sound stays below its knee, when it works out no logarithm and no
  gain. On the large song, 23 compressors add 24 ms a second of playing (2.4 %
  of a core) and 39 ms per 10 s of the render on every core.
- **Its own log2 and exp2, its state in locals.** The first build called
  `std::log2` and `std::exp2` every frame and kept its state in its members,
  which MSVC read again after every store to the frames: 2.88 ms a second,
  1.08 ms below the threshold, 67 ms for the song. With the state in locals
  for the length of a block and the sides' paths made at compile time: 1.86,
  0.39 and 49 ms. With a log2 from the exponent and a short series on the
  mantissa, and an exp2 from a power of two and a short series, each within
  1e-7 dB: 1.33, 0.30 and 36 ms.
- **What the options cost**: the side chain's high-pass and the average
  level a few tenths of a millisecond; two sides apart twice the detector,
  the logarithm and the gain (each side its own); 2x oversampling four
  times as much, two half-band filters of 32 products on each side and the
  detector at twice the rate, which is why it waits until asked.
- **A compressor that changes nothing costs nothing**: dry, at a ratio of 1
  or a range of 0 without makeup, it is skipped (a test checks the frames bit
  for bit); asleep on silence once its release has let go, as every effect
  does (ADR-0340).
- **Memory.** A compressor holds 16 values in the song (128 bytes, writing
  only those off their defaults to song.json). In the player its processor
  is about 2.2 KiB (the oversampling's histories, its detectors and filters,
  the 576-byte crossfade of every effect) and two delay lines for the longest
  lookahead at twice the rate, 7.7 KiB at 48 kHz, allocated when the chain is
  built, never on the audio thread.

### The compressor's colour and its side chain heard

**2026-12-10, the compressor's colour from the saturation's core and its
side chain heard (ADR-0412).** Reference machine, `release` preset, loaded
by other work: main's build and this one's "compressor benchmarks" in
turns, three rounds of 40 samples; the median and the lowest of the rounds'
means, in ms.

| Benchmark | main | this |
|---|---|---|
| 1 s of a compressor over stereo noise, compressing throughout | 1.29 / 1.28 | 1.28 / 1.27 |
| the same, glue, its side chain high-passed | 1.40 / 1.40 | 1.37 / 1.37 |
| the same, its sides half linked, its release following the music | 2.23 / 2.13 | 2.17 / 2.14 |
| the same, looking ahead 5 ms, oversampled 2x | 4.89 / 4.73 | 4.72 / 4.71 |
| 1 s of a compressor over stereo frames below its threshold | 0.23 / 0.23 | 0.22 / 0.21 |
| 1 s of the large song playing, a compressor on each track, bus and the master | 31.9 / 31.6 | 31.4 / 31.3 |
| render 10 s of the large song, those compressors, on every core | 60.2 / 60.0 | 59.8 / 59.7 |
| 1 s of a compressor coloured tube after it, over stereo noise | | 2.57 / 2.55 |
| 1 s of a compressor taking nothing off, coloured tape, over stereo noise | | 2.48 / 2.42 |
| 1 s of a compressor's side chain heard through its high-pass | | 1.39 / 1.39 |

- **Off, it costs nothing**: with no colour and its side chain not heard, a
  compressor runs as it did (every row of main within noise; the colour is
  one comparison a block, the listening a template parameter).
- **A colour costs about 1.3 ms per second of stereo frames** (tube after a
  compressor: 2.57 against 1.28 ms), the saturation core at 2x; tape, with
  its emphasis, high loss and head bump, about 2.4 ms alone (the compressor
  taking nothing off is skipped, so the row is the colour's).
- **Listening costs what compressing does**: the detector runs, the gain is
  not applied.
- **Memory.** Five more values in the song (40 bytes); in the player, the
  colour's core made with each compressor, about 3 KiB at 48 kHz.

### The equaliser's warmth

**2026-12-10, the equaliser's warmth from the saturation's core (ADR-0412).**
Reference machine, `release` preset, loaded by another session's build:
main's build and this one's "equaliser benchmarks" in turns, three rounds of
40 samples; the median and the lowest of the rounds' means, in ms.

| Benchmark | main | this |
|---|---|---|
| 1 s of an eq of 24 bells over sounding stereo frames | 2.99 / 2.98 | 3.15 / 2.99 |
| 1 s of an eq of 24 cuts of 48 dB/oct (96 sections) | 11.90 / 11.44 | 12.30 / 11.26 |
| 1 s of an eq of 6 bands | 1.08 / 1.02 | 1.02 / 1.02 |
| 1 s of an eq of 24 bells, every band retuned each block | 6.03 / 6.00 | 6.07 / 6.06 |
| 1 s of the large song playing, an eq of 6 bands on each of its 20 tracks | 29.9 / 28.6 | 29.0 / 28.8 |
| render 10 s of the large song, those eqs, on every core | 34.8 / 33.3 | 34.2 / 33.2 |
| 1 s of an eq of 6 bands warmed at 40 % | | 2.91 / 2.91 |

- **Off, it costs nothing**: every row of main is within noise (the lowest
  rounds agree; the medians move with the other build's load). Off, the
  warmth is one comparison a block.
- **On, it costs about 1.9 ms per second of stereo frames** (2.91 against
  1.02 ms for the same 6 bands), the saturation core at 2x with the warm
  style's emphasis and its dry share mixed at the high rate: a little more
  than the compressor's tube colour.
- **Memory.** One more value in the song (8 bytes); in the player, the
  colour's core made with each equaliser, about 3 KiB at 48 kHz.

### The transient shaper's clip and lows

**2026-12-10, the transient shaper's clip from the saturation's core and its
lows left alone (ADR-0412).** Reference machine, `release` preset: main's
build and this one's "transient shaper benchmarks" in turns, three rounds
of 40 samples; the median and the lowest of the rounds' means, in ms.

| Benchmark | main | this |
|---|---|---|
| 1 s of a transient shaper over stereo plucks, shaping throughout | 0.558 / 0.557 | 0.548 / 0.547 |
| the same, its sides 40 % linked and clipping | 1.04 / 1.04 | 2.16 / 2.15 |
| the same, its lows left alone below 150 Hz | | 1.72 / 1.71 |
| 1 s of a transient shaper over a steady stereo sine (nothing to shape) | 0.198 / 0.194 | 0.185 / 0.182 |
| 1 s of a transient shaper over silence once its tail has run (asleep) | 0.034 / 0.033 | 0.033 / 0.033 |
| 1 s of the large song playing, a transient shaper on each of its 20 tracks | 27.0 / 26.8 | 27.0 / 26.7 |
| render 10 s of the large song, those shapers, on every core | 35.5 / 35.4 | 35.3 / 35.2 |
| make a transient shaper at 48 kHz | 0.000 / 0.000 | 0.006 / 0.004 |

- **Shaping alone costs what it did**: every row without the clip or the
  lows is within noise.
- **The clip costs about 1.1 ms per second of stereo frames** more than the
  soft knee did (2.16 against 1.04 ms): the saturation core at 2x, where the
  knee was one comparison a sample.
- **The lows left alone cost about 1.2 ms per second** (1.72 against 0.55):
  a Linkwitz-Riley crossover of three state-variable filters on each side.
- **Memory and making.** One more value in the song (8 bytes); in the
  player, the clip's core made with each shaper, about 3 KiB at 48 kHz, so
  that making one takes about 6 µs instead of a few hundred ns.

### The delay's character, wow and glide

**2026-12-10, the delay's warm or tape repeats, wow and a time that glides
(ADR-0412, section 7).** Reference machine, `release` preset: main's build
and this one's "delay benchmarks" in turns, three rounds of 40 samples; the
median and the lowest of the rounds' means, in ms. Each delay is at its
defaults (a dotted eighth, 35 % feedback, cuts at 200 Hz and 6 kHz) over a
stereo sine in 512-frame blocks at 48 kHz.

| Benchmark | main | this |
|---|---|---|
| 1 s of a stereo delay over a sounding stereo sine | 0.530 / 0.521 | 0.520 / 0.516 |
| 1 s of a ping-pong delay | 0.546 / 0.543 | 0.530 / 0.529 |
| 1 s of a stereo delay whose time always glides (always crossfading) | 0.768 / 0.734 | 0.736 / 0.733 |
| the same slid to (glide 200 ms), the read head always between samples | | 1.370 / 1.364 |
| 1 s of a stereo delay, its repeats through tape | | 2.765 / 2.751 |
| 1 s of a stereo delay, its repeats wobbling (wow 50 %) | | 1.353 / 1.341 |
| 1 s of a stereo delay, its repeats through tape and wobbling | | 3.480 / 3.465 |
| 1 s of a stereo delay over silence once its tail has run (asleep) | 0.036 / 0.035 | 0.036 / 0.036 |
| 1 s of the large song playing, every track sent to a delay on the delay bus | 12.50 / 12.04 | 12.30 / 11.99 |
| render 10 s of the large song, that delay, on every core | 30.03 / 29.57 | 28.94 / 28.94 |
| make a stereo delay at 48 kHz (its lines allocated) | 0.011 / 0.011 | 0.016 / 0.016 |

- **Clean, it costs what it did**: with no character, no wow and no slide
  the delay runs its old loop, and every row main has is within noise.
- **Tape costs about 2.2 ms per second of stereo frames** more (2.77
  against 0.52): the saturation's core at 2x in the loop, what a tape
  saturation at 2x costs on its own (2.97 ms, below); coloured in pieces of
  up to 256 frames, the pieces themselves cost nothing to see. The
  memoryless curve with no oversampling the plan held in reserve would have
  been cheaper, but it is not the saturation's core, and at 0.3 % of a core
  for a bus effect the core stays.
- **Reading between samples costs about 0.8 ms per second**: four points
  and a cubic a side, while the wow moves or a slide runs (1.35 and 1.37
  against 0.52); a slide that has landed and no wow go back to whole
  samples.
- **Memory and making.** Four more values in the song (32 bytes); in the
  player the core (about 3 KiB) and the pieces (2 KiB) made with each
  delay, which now takes 16 µs to make instead of 11, and its lines 78
  frames longer each for the wow's swing.

### The delay's ducking

**2026-12-10, the delay's echoes ducked while its input plays (ADR-0412,
section 8).** Reference machine, `release` preset: main's build (with the
character, wow and glide) and this one's "delay benchmarks" in turns, three
rounds of 40 samples; the median and the lowest of the rounds' means, in
ms, as above.

| Benchmark | main | this |
|---|---|---|
| 1 s of a stereo delay over a sounding stereo sine | 0.526 / 0.493 | 0.506 / 0.506 |
| 1 s of a ping-pong delay | 0.541 / 0.507 | 0.539 / 0.526 |
| 1 s of a stereo delay, its echoes ducked (duck 12 dB) | | 0.662 / 0.609 |
| 1 s of a stereo delay, its repeats through tape | 2.840 / 2.667 | 2.821 / 2.753 |
| 1 s of a stereo delay, its repeats wobbling (wow 50 %) | 1.392 / 1.312 | 1.423 / 1.332 |
| 1 s of a stereo delay, its repeats through tape and wobbling | 3.327 / 3.282 | 3.450 / 3.427 |
| 1 s of a stereo delay whose time always glides, slid to | 1.350 / 1.307 | 1.327 / 1.317 |
| 1 s of a stereo delay over silence once its tail has run (asleep) | 0.034 / 0.034 | 0.034 / 0.034 |
| 1 s of the large song playing, every track sent to a delay on the delay bus | 11.80 / 11.72 | 13.12 / 11.52 |
| render 10 s of the large song, that delay, on every core | 28.64 / 27.90 | 29.43 / 28.28 |
| make a stereo delay at 48 kHz | 0.018 / 0.016 | 0.017 / 0.016 |

- **A duck costs about 0.15 ms per second of stereo frames** (0.66 against
  0.51): a level follower and a gain a frame, on the delay's whole-sample
  path with no character.
- **Off, nothing**: a duck of 0 is not run; the rows without one are within
  the machine's noise (the tape-and-wow row 4 % apart, the large song's
  medians 11 % apart while their lowest are 2 % the other way).
- **Memory**: two more values in the song (16 bytes), five floats in the
  player.

### The saturation

**2026-12-08, the saturation (ADR-0344).** Reference machine, `release`
preset, under load from other work: the "saturation benchmarks" and the
player's and the render's plain rows, four rounds of 100 samples; the median
and the lowest of the rounds' means. Each saturation is driven by 18 dB over
a stereo sine of 220 Hz at -6 dBFS, worked out beforehand, in 512-frame
blocks at 48 kHz; the large song's tracks take the four styles in turn. The
comparison with JUCE's oversampling is in ADR-0344.

| Benchmark | Median | Lowest |
|---|---|---|
| 1 s of a tube saturation at 2x | 1.48 ms | 1.23 ms |
| 1 s of a clip saturation at 2x | 1.68 ms | 1.36 ms |
| 1 s of a tape saturation at 2x | 2.97 ms | 2.37 ms |
| 1 s of a tube saturation at 4x | 3.01 ms | 2.90 ms |
| 1 s of a tape saturation at 4x | 5.85 ms | 4.22 ms |
| 1 s of a tube saturation at 2x, mixed at 50 % | 1.49 ms | 1.30 ms |
| 1 s of a tube saturation mixed at 0 % (the direct path) | 4.4 µs | 3.5 µs |
| 1 s of a tube saturation at 2x over silence (asleep) | 53 µs | 43 µs |
| 1 s of the large song playing, all 20 tracks heard (no effects) | 14.56 ms | 11.26 ms |
| the same with a saturation at 2x on each of its 20 tracks | 34.95 ms | 34.27 ms |
| render 10 s of the large song on every core (no effects) | 19.54 ms | |
| the same with a saturation at 2x on each track | 46.2 ms | 41.6 ms |

- **A saturation at 2x takes about 0.15 % of a core** per second of stereo
  frames, half of it the oversampling (0.73 ms a second up and down at
  44.1 kHz) and half the shaper and the filters around it at 96 kHz: about
  3.5 ns a frame on each side, one square root and one division a frame. The
  tape style costs twice the tube's: its emphasis and its inverse at the
  rate, two high-loss poles and the head bump's bell at twice the rate, in
  double precision. 4x costs twice 2x. The mix costs nothing more; a mix of
  0 skips the core, and silence puts it to sleep.
- **On the large song**, a saturation on each of the 20 tracks adds about
  20 ms a second of playing (2 % of a core), as the usual equaliser does;
  the render pays about 25 ms per 10 s on every core. Exports run every
  saturation at 4x (ADR-0344), so an export with saturations takes about
  twice what the same render at 2x does for them.
- **Not done yet**: the two sides run one after the other in the shaper's
  loop, each waiting on its own chain of filters; run in two lanes of one
  vector register, as the oversampler's four allpass chains are, they would
  take about half. It is left for when saturations are many.
- **Memory.** A saturation holds its 8 values in the song. In the player it
  adds about 6 KiB, 4 KiB of them the buffers its frames are raised into
  (sized for 4x, so that moving it to 4x while playing allocates nothing),
  allocated when the chain is built, never on the audio thread.

**2026-12-10, the fuzz, fold and crush styles (ADR-0425).** Reference
machine, `release` preset, the "saturation benchmarks" of main and of the
change run in turn, four rounds of 100 samples each; the median and the
lowest of the rounds' means, driven as above.

| Benchmark | Before | After |
|---|---|---|
| 1 s of a tube saturation at 2x | 1.23 ms (lowest 1.23) | 1.26 ms (1.25) |
| 1 s of a clip saturation at 2x | 1.22 ms (1.21) | 1.22 ms (1.22) |
| 1 s of a tape saturation at 2x | 2.34 ms (2.33) | 2.27 ms (2.27) |
| 1 s of a fuzz saturation at 2x | | 1.57 ms (1.56) |
| 1 s of a fold saturation at 2x | | 3.79 ms (3.77) |
| 1 s of a crush saturation at 2x | | 1.99 ms (1.98) |
| 1 s of a tube saturation at 4x | 2.57 ms (2.53) | 2.59 ms (2.58) |
| 1 s of the large song playing, a saturation at 2x on each track | 30.53 ms (30.43) | 30.77 ms (30.66) |
| render 10 s of the large song, a saturation at 2x on each track | 59.79 ms (59.52) | 60.57 ms (60.17) |

- **The old styles cost what they did**: the shaper picks its curve once a
  piece, outside the loop; the rows are within 3 % either way.
- **A fuzz costs a quarter more than a clip**: its lows cut and its top
  rolled off, the drive pedal's voicing.
- **A fold costs three times a tube** (about 0.4 % of a core): its
  antialiased step takes two sines a frame (`fastSin()`, a polynomial after
  the turn is taken off in double precision), about 6 ns each. A sine and a
  cosine from one reduction would take less; it is left for when folds are
  many.
- **A crush costs 60 % more than a tube**: a rounding and, across a step's
  edge, a division.
- **Memory**: nothing more; the styles are values of the core.

**2026-12-10, the cuts and the dynamics (ADR-0425).** Measured as above,
against the styles' change.

| Benchmark | Before | After |
|---|---|---|
| 1 s of a tube saturation at 2x | 1.27 ms (lowest 1.25) | 1.27 ms (1.26) |
| 1 s of a clip saturation at 2x | 1.28 ms (1.26) | 1.33 ms (1.32) |
| 1 s of a tape saturation at 4x | 4.01 ms (3.98) | 4.08 ms (4.02) |
| 1 s of a tube saturation at 2x, its low and high cuts on | | 2.38 ms (2.36) |
| 1 s of a tube saturation at 2x, its drive following the level | | 2.31 ms (2.28) |
| 1 s of a tube saturation at 2x, both | | 3.69 ms (3.36) |
| 1 s of the large song playing, a saturation at 2x on each track | 31.04 ms (30.99) | 31.25 ms (30.77) |
| render 10 s of the large song, a saturation at 2x on each track | 61.95 ms (61.10) | 64.25 ms (61.11) |

- **Off, nothing**: with no cut and no dynamics the core runs the loop it
  ran before (a template parameter); the rows without them are within the
  machine's noise (0 to 5 %, the lowest of the large song's equal).
- **The cuts cost about 1.1 ms a second** at 2x: two state-variable filters
  a side at the high rate, in double precision.
- **The dynamics cost about 1 ms a second**: the follower at the high rate,
  and at each 64-frame grid point a makeup estimated from 16 points of the
  curve and a power; both together 2.4 ms more, about 0.25 % of a core.
- **Memory**: three more values in the song (24 bytes); in the player two
  filter states a side and a dozen numbers, under 200 bytes.

**2026-12-10, the bands (ADR-0425).** Measured as above, against the cuts'
change, with the machine busier (both sides' rows 10 % slower than above).

| Benchmark | Before | After |
|---|---|---|
| 1 s of a tube saturation at 2x | 1.43 ms (lowest 1.34) | 1.42 ms (1.29) |
| 1 s of a clip saturation at 2x | 1.49 ms (1.38) | 1.43 ms (1.34) |
| 1 s of a tube saturation at 4x | 2.89 ms (2.72) | 3.09 ms (2.77) |
| 1 s of a tube saturation at 2x in two bands | | 3.89 ms (3.42) |
| 1 s of a tube saturation at 2x in three bands | | 6.39 ms (6.06) |
| 1 s of the large song playing, a saturation at 2x on each track | 34.40 ms (32.78) | 34.35 ms (33.31) |
| render 10 s of the large song, a saturation at 2x on each track | 64.72 ms (63.85) | 63.38 ms (62.95) |

- **One band, nothing**: the single core runs as before, with no split; the
  rows are within the machine's noise.
- **Two bands cost about 2.7 times one, three about 4.5 times**: a core a
  band, and before them the crossovers in double precision at the base rate
  (one for two bands; for three, two and the lows' allpass), each 0.3 to
  0.5 ms a second. Three bands at 2x take about 0.6 % of a core.
- **Memory**: eleven more values in the song (88 bytes). In the player a
  saturation now holds two more cores for the low and high bands, made with
  the effect so that the bands can change while it plays without allocating
  (about 6 KiB each, most of it the buffers sized for 4x), and four 128-frame
  buffers for the bands (2 KiB): about 14 KiB more a saturation, 280 KiB for
  one on each of 20 tracks. The drive pedals and the colours do not make them.

### The drive pedals

**2026-12-10, the drive pedals (ADR-0411).** Reference machine, `release`
preset, under load from other work: the "drive pedal benchmarks", 100 samples,
the mean. A stereo sine of 220 Hz at -6 dBFS at 48 kHz in 512-frame blocks,
each pedal at its default values.

| Benchmark | Mean |
|---|---|
| 1 s of an overdrive at 2x | 2.04 ms |
| 1 s of a distortion at 2x | 1.73 ms |
| 1 s of a fuzz at 2x | 2.04 ms |
| 1 s of an overdrive at 4x (an export) | 5.24 ms |
| 1 s of a fuzz at 4x (an export) | 2.92 ms |

- A pedal at 2x takes about 0.2 % of a core, as the saturation's tube style
  does with the low cut and the bell added; the 4x rows are the export's cost
  (the overdrive's was measured while other work ran, so its 4x figure is
  high). A pedal adds about 6 KiB in the player, as the saturation does, all of
  it allocated when the chain is built.

### The amp

**2026-12-11, the amp (ADR-0416).** Reference machine, `release` preset, under
load from other work: the "amp benchmarks", 100 samples, the mean. A 220 Hz sine
at -6 dBFS at 48 kHz in 512-frame blocks, gain 70 %, the other knobs at their
defaults.

| Benchmark | Mean |
|---|---|
| 1 s of a mono clean amp at 4x | 2.53 ms |
| 1 s of a mono crunch amp at 4x | 2.45 ms |
| 1 s of a mono lead amp at 4x (three stages) | 3.03 ms |
| 1 s of a stereo crunch amp at 4x | 4.19 ms |
| 1 s of a mono lead amp at 8x (an export) | 6.53 ms |

- A mono amp takes 0.25 to 0.3 % of a core at 4x, a third of ADR-0410's
  budget of 1 % for the amp and a cabinet together; a stereo one twice that.
  The cost is the oversampling and the shaper's square root and division at
  four times the rate for each stage; the tone stack is a third-order filter
  and a biquad at the base rate. Exports run eight times and cost a little
  over twice that.
- **Memory.** An amp holds its 7 values in the song; in the player it adds
  the oversampler's buffers (sized for 8x) and a few hundred bytes of filter
  state, allocated when the chain is built.

### The modulation effects

**2026-12-11, chorus, flanger, phaser and tremolo (ADR-0426).** Reference
machine, `release` preset, under load from other work: the "modulation
benchmarks", 100 samples, the mean. A 220 Hz sine at -6 dBFS at 48 kHz in
512-frame blocks, every knob at its default (the flanger's feedback at 80 %).

| Benchmark | Mean |
|---|---|
| 1 s of a stereo chorus | 1.42 ms |
| 1 s of a mono chorus | 0.80 ms |
| 1 s of a stereo flanger, feedback 80 % | 1.42 ms |
| 1 s of a stereo phaser, four stages | 1.02 ms |
| 1 s of a mono phaser, four stages | 0.66 ms |
| 1 s of a stereo tremolo | 0.84 ms |

- Each takes 0.1 to 0.15 % of a core. The cost is a sine per side per frame
  (double precision, so that the wave's place never drifts) and, for the delays,
  the cubic read; the phaser's tangents are worked out every 8 frames.
- **Memory.** A chorus or a flanger holds two delay lines of 70 ms rounded up
  to a power of two (8192 floats each at 48 kHz); a phaser 16 floats of state;
  a tremolo none. Nothing is allocated while playing.

### The rotary speaker

**2026-12-11, the rotary speaker (ADR-0428).** Reference machine, `release`
preset, under load from other work: the "modulation benchmarks", 100 samples,
the mean. A 220 Hz sine at -6 dBFS at 48 kHz in 512-frame blocks, every knob
at its default.

| Benchmark | Mean |
|---|---|
| 1 s of a stereo rotary speaker | 3.12 ms |
| 1 s of a mono rotary speaker | 1.93 ms |

- A stereo rotary takes 0.3 % of a core, twice a stereo chorus: a
  fourth-order crossover, two rotors and, per mic, two delay reads and two
  sines. A mono one has one mic.
- **Memory.** Two delay lines of 4 ms (256 floats each at 48 kHz, rounded up
  to a power of two) and a few dozen floats of state. Nothing is allocated
  while playing.

### The wah

**2026-12-11, the wah (ADR-0431).** Reference machine, `release` preset,
under load from other work: the "modulation benchmarks", 100 samples, the
mean, a 220 Hz sine at -6 dBFS at 48 kHz in 512-frame blocks, every knob at
its default (pedal mode).

| Benchmark | Mean |
|---|---|
| 1 s of a stereo wah | 0.43 ms |
| 1 s of a mono wah | 0.39 ms |

- A stereo wah takes 0.04 % of a core, less than a phaser: one state-variable
  filter a side, and a `pow` and a `tan` every 16 frames for the centre. The
  envelope mode adds a one-pole follower a sample.
- **Memory.** A few dozen floats of state. Nothing is allocated while playing.

### The volume pedal

**2026-12-11, the volume pedal (ADR-0430).** Reference machine, `release`
preset, under load from other work: the "modulation benchmarks", 100 samples,
the mean. A 220 Hz sine at -6 dBFS at 48 kHz in 512-frame blocks, the pedal at
50 %.

| Benchmark | Mean |
|---|---|
| 1 s of a stereo volume pedal at 50 % | 58 us |

- A pedal standing still is a multiply a frame and takes 0.006 % of a core;
  the taper (a power) is worked out only while the position glides and once
  after it stops (the first version worked it out every frame: 0.83 ms).
- **Memory.** Its two values and a gain; nothing is allocated.

### The reverb

**2026-12-09, the reverb (ADR-0345).** Reference machine, `release` preset:
the "reverb benchmarks" and the player's and the render's plain rows, three
rounds of 60 samples, the machine quiet; the median and the lowest of the
rounds' means. Each reverb is at its defaults over a stereo sine of 220 Hz at
-6 dBFS in 512-frame blocks at 48 kHz; on the large song, every track sends
0.3 to the reverb bus, which holds a hall of 2.5 s. The comparisons of SIMD
lanes with plain code, of the early taps, and of the chain's sleep are in
ADR-0345, section 7.

| Benchmark | Median | Lowest |
|---|---|---|
| 1 s of a room reverb | 5.35 ms | 5.35 ms |
| 1 s of a hall reverb | 5.36 ms | 5.34 ms |
| 1 s of a plate reverb | 5.38 ms | 5.34 ms |
| 1 s of a hall reverb over silence once its tail has run (asleep) | 37 µs | 37 µs |
| make a hall reverb at 48 kHz, its buffers allocated | 26 µs | 25 µs |
| 1 s of the large song playing, all 20 tracks heard (no effects) | 11.59 ms | 11.57 ms |
| the same, every track sent to a hall on the reverb bus | 17.51 ms | 17.32 ms |
| render 10 s of the large song on every core (no effects) | 23.6 ms | 22.3 ms |
| the same, every track sent to a hall on the reverb bus | 82.1 ms | 81.3 ms |

- **A reverb takes about 0.5 % of a core**, 110 ns a frame of stereo, the
  same for the three types: the path they share (the cuts, the pre-delay,
  twenty early taps, eight diffusers, the glides) is what the time goes on,
  the sixteen lines in SIMD lanes or Dattorro's tank beside it costing about
  the same. Asleep it only looks for sound.
- **On the large song**, a reverb on the bus adds about 6 ms a second of
  playing, its own 5.4 ms and the sends. The render pays more than that
  share: the tracks run side by side on every core, but the reverb bus runs
  after them on one, so 10 s rendered take 58 ms more, 5.8 ms a second of
  audio, about 120 times faster than it plays.
- **Making one** allocates its one block of floats and designs its filters:
  26 µs, on the control thread when a chain is built.
- **Memory.** A reverb holds about 848 KiB in the player at 48 kHz (the
  network's rows, 512 KiB; two pre-delay lines of 32768 frames, 256 KiB; the
  early lines, 64 KiB; the diffusers, 16 KiB), twice that at 96 kHz, all of
  it allocated with the chain; in the song, its sixteen values.
- **Not done yet**: the shared path runs one frame at a time on two sides in
  plain code; the early taps and the diffusers of both sides in two lanes,
  or several frames of the early part at once (it reads only what was
  written at least a frame before), could take much of it off; not measured.
  It is left for when reverbs on every track are usual.

### The delay

**2026-12-09, the delay (ADR-0346).** Reference machine, `release` preset:
the "delay benchmarks" and the player's and the render's plain rows, three
rounds of 60 samples, under load from other work; the median and the lowest
of the rounds' means. Each delay is at its defaults (a dotted eighth, 35 %
feedback, cuts at 200 Hz and 6 kHz) over a stereo sine of 220 Hz at -6 dBFS
in 512-frame blocks at 48 kHz; on the large song, every track sends 0.3 to
the delay bus, which holds a ping-pong delay.

| Benchmark | Median | Lowest |
|---|---|---|
| 1 s of a stereo delay | 0.85 ms | 0.69 ms |
| 1 s of a ping-pong delay | 0.91 ms | 0.83 ms |
| 1 s of a stereo delay whose time always glides (always crossfading) | 1.24 ms | 1.22 ms |
| 1 s of a stereo delay over silence once its tail has run (asleep) | 66 µs | 51 µs |
| make a stereo delay at 48 kHz, its lines allocated | 15 µs | 14 µs |
| 1 s of the large song playing, all 20 tracks heard (no effects) | 15.79 ms | 14.21 ms |
| the same, every track sent to a delay on the delay bus | 16.99 ms | 16.71 ms |
| render 10 s of the large song on every core (no effects) | 27.65 ms | 27.05 ms |
| the same, every track sent to a delay on the delay bus | 38.01 ms | 37.02 ms |

- **A delay takes under a tenth of a percent of a core**, about 18 ns a
  frame of stereo, a sixth of a reverb: two reads, four cuts and the glides.
  While it crossfades it reads twice as much; a time that glides on every
  grid block, so that it is always crossfading, costs about a third more.
  Asleep it only looks for sound.
- **On the large song**, a delay on the bus adds about 1.2 ms a second of
  playing, its own and the sends; the render pays 1 ms a second of audio,
  as the bus runs after the tracks on one core.
- **Keeping its state in locals** for a run, as the compressor does
  (ADR-0343), measured no faster in seven rounds against the members (stereo
  0.84 against 0.79 ms, the noise of the machine wider than either), so it
  stays in members.
- **Memory.** Each side's line holds the longest of 2 s and a whole note at
  the song's slowest tempo, up to 4 s: 750 KiB at 48 kHz for a song at 120
  quarter notes a minute (two lines of 96001 floats), 1.5 MiB at 60 or
  slower, twice that at 96 kHz; allocated with the chain, never on the audio
  thread; in the song, its eight values.

### The transient shaper

**2026-12-09, the transient shaper (ADR-0349).** Reference machine, `release`
preset: the "transient shaper benchmarks" (rounds of 100 and 40 samples, run
alternately with the player's and the render's plain rows, under load from
other work), the lowest and highest of the rounds' means. Each shaper is at
attack and sustain +9 dB unless it says otherwise, over a stereo
signal at 48 kHz in 512-frame blocks: plucks (a 196 Hz burst every 125 ms
falling 40 dB a second, the level always moving), or a steady sine of 220 Hz at -6 dBFS. On the
large song, every track holds a shaper.

| Benchmark | Mean |
|---|---|
| 1 s of a shaper over stereo plucks, shaping throughout | 0.61 to 0.97 ms |
| the same, its sides 40 % linked, clipping | 1.07 to 1.99 ms |
| 1 s of a shaper over a steady stereo sine (nothing to shape) | 0.22 to 0.55 ms |
| 1 s of a shaper over silence once its tail has run (asleep) | 34 to 67 µs |
| make a shaper at 48 kHz | 0.18 to 0.22 µs |
| 1 s of the large song playing, all 20 tracks heard (no effects) | 15.2 ms |
| the same, a shaper on each track | 38.5 to 41.0 ms |
| render 10 s of the large song on every core (no effects) | 28.6 ms |
| the same, a shaper on each track | 52.4 to 57.5 ms |

- **A shaper takes under a tenth of a percent of a core**: about 18 ns a
  frame of stereo over plucks, where both followers move and the gain is
  worked out every frame, and a quarter of that over a steady sound, which
  stays in the dead zone and never takes a logarithm. With the sides
  partly linked each follows its own blend, twice the followers, and the
  clip adds a `tanh` past the knee.
- **On the large song** a shaper on each of the 20 tracks adds about 25 ms a
  second of playing (2.5 % of a core: the tracks are plucked all the time,
  so every shaper works as over plucks) and 2.8 ms a second of audio to the
  render, which runs the tracks on every core. The effect chain's parts
  that the shaper shares (the fast log and exponential moved from the
  compressor, the glides) cost nothing more.
- **Followers in locals.** The state of a block is read once into locals and
  written back at the end, as in the compressor (ADR-0343), for MSVC would
  otherwise read every member again after each store to the frames.
- **Memory.** Two followers of two doubles a side, four glides and the
  values: a few hundred bytes a processor, allocated with the chain, no
  buffer and nothing on the audio thread; in the song, its seven values.

### The limiter

**2026-12-09, the limiter, the true peak and the loudness on export
(ADR-0348).** Reference machine, `release` preset: the "limiter benchmarks"
and the player's and the render's plain rows, three rounds of 60 samples;
the median and the lowest of the rounds' means. Each limiter is driven 12 dB
into its ceiling of -1 dB by a stereo sine of 220 Hz at -6 dBFS, so it
limits by 7 dB throughout, in 512-frame blocks at 48 kHz; on the large song
it is the master's only effect, at the same settings.

| Benchmark | Median | Lowest |
|---|---|---|
| 1 s of a limiter on the true peak | 1.18 ms | 1.17 ms |
| 1 s of a limiter on the samples' peak | 0.65 ms | 0.65 ms |
| 1 s of a limiter over silence once its lookahead has run (asleep) | 34 µs | 34 µs |
| make a limiter at 48 kHz, its lines allocated | 0.5 µs | 0.5 µs |
| 1 s of stereo frames through the loudness meter | 0.31 ms | 0.30 ms |
| 1 s of a steady stereo sine through a new true-peak meter | 0.32 ms | 0.32 ms |
| the same with the sine rising throughout | 0.32 ms | 0.32 ms |
| 1 s of the large song playing, all 20 tracks heard (no effects) | 11.39 ms | 10.57 ms |
| the same through a limiter on the master | 14.83 ms | 11.98 ms |
| render 10 s of the large song on every core (no effects) | 18.60 ms | 17.92 ms |
| the same through a limiter on the master | 34.48 ms | 34.42 ms |

- **A limiter takes about a tenth of a percent of a core**, 25 ns a frame
  of stereo: the true peak's two interpolators (12 rows of four lanes a
  side) are 0.53 ms of its 1.18, the moving minimum, the two moving means,
  the release and the glides the rest. Playback keeps the true peak on
  (ADR-0348, section 3), since the render must give what was heard. Asleep
  it only looks for sound.
- **Playing the large song**, the limiter adds what it costs alone, about
  1.4 ms a second at the lowest (the medians are as far apart as the
  rounds' noise).
- **The render pays it on one core**: the master's chain runs after the
  tracks' pieces have been mixed, so the limiter's 1.2 ms a second of
  audio, and the master's pass over the block, are not spread over the
  cores; 1.6 ms a second of audio in all, a 4-minute song 0.38 s longer.
  Overlapping the master with the next block's tracks is where to look if
  it matters.
- **Every export now measures its loudness and true peak**, 0.63 ms a
  second of audio for both, on the writer thread, which encodes while the
  next block renders (ADR-0251): hidden behind the render, which takes 1.9
  ms a second of audio for the large song without effects. Counted
  instructions (`callgrind-linux`, `tests/cli/instruction_counts.json`)
  see all threads, so the baseline of the two renders was recorded again:
  `render-audio-synth` (8.2 s of audio) from 266.9 to 328.6 M, of which
  the true-peak meter is 35.2 M and the loudness meter 26.4 M;
  `render-audio-soundfont` from 1028.5 to 1082.5 M. The true-peak meter
  first ran the limiter's interpolator a frame at a time (0.38 ms, 70.2 M
  instructions there, 178 a frame); it now works out four frames of a phase
  at once, each tap times four samples in a row, both channels side by
  side, its six sums named so that a build that does not unroll the loop
  (GCC at -O2) keeps them in registers (0.32 ms, 35.2 M); the loudness
  meter keeps its filters in locals for a run (0.33 to 0.31 ms). Each reads
  the same to the bit. Skipping stretches whose points could not pass the
  peak found so far was tried and dropped: a point may reach 1.92 times the
  loudest sample it is made of, so only audio 5.7 dB under its peak
  skipped.
- **Memory.** A limiter at 48 kHz holds two lines of 256 floats, a queue of
  256 values and stamps, two moving means of 121 floats and the true peak's
  histories: about 5 KiB, twice that at 96 kHz, allocated with the chain.
  When the master has a chain, the clicks' delay line holds 100 ms a side,
  8192 floats at 48 kHz: 64 KiB. The loudness meter, now on for every
  export, holds a number every 100 ms: 80 KiB for the 1000 s of the large
  song; the true-peak meter, about 130 bytes.

### The utility's lows and the meters

**2026-12-09, the utility's swap, the lows in mono and the meters
(ADR-0386).** Reference machine, `release` preset: the "meter benchmarks"
and "utility lows benchmarks" (`tests/bench/bench_meters.cpp`), three
rounds of 60 samples; the median and the lowest of the rounds' means. The
song is the large song with every track sent to both buses, in 512-frame
blocks at 48 kHz; the four metered points are the master, both buses and a
track.

| Benchmark | Median | Lowest |
|---|---|---|
| 1 s of the large song playing, its tracks sent to both buses, no meter | 11.39 ms | 11.33 ms |
| the same, four points metered and each read every 100 ms (the reading included) | 14.51 ms | 14.34 ms |
| the same, four points metered that nobody reads (their rings full) | 11.42 ms | 11.29 ms |
| 1 s of stereo frames through a meter's analysis (loudness, true peak, correlation) | 0.70 ms | 0.70 ms |
| a spectrum of a meter's last frames (8192-point FFT, 31 bands) | 72 µs | 70 µs |
| make a meter's analysis at 48 kHz | 0.53 µs | 0.47 µs |
| 1 s of a utility keeping the lows mono below 120 Hz, with the copying | 382 µs | 363 µs |
| 1 s of a utility swapping left and right, with the copying | 48 µs | 45 µs |
| 1 s of copying the sine into the blocks (in the two rows above) | 31 µs | 31 µs |

- **No meter, no cost**: the audio thread loads the taps' mask once a
  block, 94 loads a second; the points' calls then test a register, too
  little to tell from the rounds' noise.
- **Four meters read every 100 ms add 3.1 ms a second**, almost all of it the
  reading: four analyses of a second each, 2.8 ms, run on the reader's thread
  in the app (here, the same thread). The audio thread's part, copying four
  points' frames into their rings, is the remaining 0.3 ms a second, about
  1.6 ns a frame and a point. Rings nobody empties cost nothing more: once
  full, each block's frames are counted as dropped, not copied.
- **The analysis** takes 15 ns a stereo frame: the export's loudness meter
  (0.31 ms a second) and true-peak meter (0.32 ms), and the correlation's
  sums. A spectrum costs 72 µs, about 0.4 % of a core for a spectrum drawn
  60 times a second.
- **The lows in mono** cost 0.35 ms a second once the copying is taken off:
  three state-variable filters a frame and the mid/side matrices, 7 ns a
  frame. The swap is a term of the utility's matrix, 17 µs a second.
- **Memory.** A tap's ring holds 8192 stereo frames at 48 kHz (64 KiB),
  allocated at its first meter and kept for the player's life; 16 taps at
  most, 1 MiB if every one is used. A player with no meter allocates no
  ring, only the taps' table (16 pointers and flags). A meter's analysis
  holds a number every 100 ms for the integrated loudness (8 bytes, 281 KiB
  an hour), 32 KiB of frames for the spectrum, and the spectrum's tables
  and work, about 370 KiB, made at its first spectrum.

### Multiband dynamics

**2026-12-09, multiband dynamics (ADR-0389).** Reference machine, `release`
preset, under load from other work: the "multiband benchmarks", the
player's and the render's plain rows and the "compressor benchmarks" in
turns, three rounds of 40 samples (20 for the render); the median and the
lowest of the rounds' means. Every band's threshold is at -36 dB, depth
100 %, against noise peaking at -6 dBFS, so all three compress all the time;
on the large song, each of the 20 tracks and the master holds one.

| Benchmark | Median | Lowest |
|---|---|---|
| 1 s of three-band dynamics over stereo noise, every band compressing | 6.36 ms | 5.65 ms |
| the same, two bands | 4.56 ms | 4.42 ms |
| the same, three bands over mono noise | 5.41 ms | 4.92 ms |
| the same, three bands, both crossovers always gliding | 5.68 ms | 5.64 ms |
| 1 s of three-band dynamics over silence once its tail has run (asleep) | 38 µs | 36 µs |
| make three-band dynamics at 48 kHz | 0.27 µs | 0.25 µs |
| 1 s of a compressor over stereo noise, compressing throughout (for scale) | 1.59 ms | 1.41 ms |
| 1 s of the large song playing, all 20 tracks heard (no effects) | 14.23 ms | 11.68 ms |
| the same, three-band dynamics on each track and the master | 110.17 ms | 96.21 ms |
| render 10 s of the large song on every core (no effects) | 25.52 ms | 23.18 ms |
| the same, three-band dynamics on each track and the master | 165.87 ms | 142.38 ms |

- **Three bands cost about four compressors**: some 110 ns a stereo frame,
  half a percent of a core. Most of it is the three detectors (a logarithm,
  the detector's step and a power of two a band and a frame), which is why
  a mono chain, half the filters, saves little, and two bands, which copy
  the middle detector instead of running the high one, save a fifth. The
  split, two crossovers and an allpass a side, is the rest: 14
  state-variable steps a stereo frame.
- **A crossover that glides** costs its coefficients each frame, a division
  and a few products from the gliding tangent (no `tan()` a frame): under
  10 % more.
- **On the large song** 21 of them add about 85 ms to every second played (4
  ms each, 0.4 % of a core: the song's tracks are mono) and 12 ms to every
  second rendered on every core. A mix that needs a multiband on every
  track is not what it is for (the study calls it a last resort): one on the
  master or a bus is the case it is sized for.
- **The parts it shares cost nothing**: with the crossover and the
  compressor's curve and detector moved to shared headers, the compressor
  and the utility's lows run as before, against the build of `main` they
  came from, alternated, three rounds: the compressor over noise 1.32 ms
  against 1.31 ms, the lows in mono 0.37 ms against 0.38 ms.
- **Memory.** Two sides' filters (seven sections of two floats each), three
  detectors, the curves and a few gliding values: a few hundred bytes a
  processor, made with the chain, no buffer and nothing on the audio
  thread; in the song, its sixteen values. A meter's tap holds three floats
  an effect more for the bands and their count (256 bytes a tap).

### MIDI and Guitar Pro, the sends

**2026-12-09, the reverb send in MIDI and Guitar Pro (ADR-0347).** Reference
machine, `release` preset: the io benchmarks of the large song built from
`origin/main` and from this change, run alternately in rounds of 15 samples
(three rounds; five for Guitar Pro), the median of the rounds' means, under
load from other work. The large song has no sends and no effects.

| Benchmark | Before | After |
|---|---|---|
| import the large song from MIDI | 44.95 ms | 44.98 ms |
| import the large song from MIDI on one thread | 221.8 ms | 211.6 ms |
| export the large song as MIDI | 32.39 ms | 32.19 ms |
| export the large song as MIDI, a channel a string | 28.74 ms | 27.11 ms |
| import the large song from GPIF | 127.2 ms | 128.7 ms |
| import the large song from GPIF on one thread | 266.6 ms | 253.6 ms |
| import 2 tracks x 500 measures from GPIF | 20.15 ms | 19.72 ms |

Every row is within the noise of the machine (the rows the change does not
touch moved as much). A file without sends costs one comparison per MIDI
controller event, four bytes read instead of skipped per Guitar Pro 3-5
channel, four comparisons per mix table, one pass over the tracks and, for
Guitar Pro 6-8, a look at the master chain's four effects. Memory: a track
gains nothing (its `TrackSends` exists since ADR-0340); a source gains three
small fields while a MIDI file is read.

### The effects' strip and displays

**2026-12-10, the Effects tab and how the displays will be painted
(ADR-0413).** Reference machine, the `dev` preset (Debug, which slows QML
and painting alike; a release build is several times faster), offscreen. The
strip is made in a window of 1280 by 260 pixels, as the lower panel shows
it: the median of 15 runs after three to warm up; its memory is the private
bytes ten strips kept add, divided by ten. The displays are a frame of 960 by
240 pixels holding a grid, a spectrum filled and an EQ curve of 481 points
stroked two pixels wide with the area under it, made anew each frame; Catch2
benchmarks of 50 samples, the mean.

| Measured | Time | Memory |
|---|---|---|
| the strip made, an empty chain | 9.1 ms (11.9 ms drawn too) | 228 KiB |
| the strip made, 4 effects | 30.7 ms (37.2 ms drawn too) | 838 KiB |
| the strip made, 16 effects (about nine cards in view) | 48.5 ms (72.7 ms drawn too) | 1451 KiB |
| a card turned off with 16 shown: the edit, the model and the frame | 2.3 ms | |
| a display painted by QPainter into an image, 1x | 3.0 ms a frame | 900 KiB of texture a frame |
| the same at 1.5x | 5.0 ms a frame | 2 MiB of texture a frame |
| the same at 2x | 6.0 ms a frame | 3.5 MiB of texture a frame |
| the same display as scene-graph geometry, any scale | 38 µs a frame | 51 KiB of vertices a frame |
| the display's points worked out (both ways above) | 54 µs a frame | |

- **The strip costs nothing while its tab is hidden.** Its `Loader`, the
  tab row's chain picker and the strip's two menus are made only when shown
  or first opened; before the menus waited, an empty strip took 51.5 ms and
  1.2 MiB, most of it their thirteen items. With the tab shown, the editor
  keeps one row per effect (kind, name and two flags) and reads the chain
  again on an edit, a caret on another track or a chain picked.
- **A card costs about 5 ms and 150 KiB** in this build, most of it its two
  icon buttons; the list makes only the cards in view and a few around them,
  so a full chain costs no more than nine cards.
- **An edit is one frame away**: turning an effect off, with the strip of 16
  shown, takes 2.3 ms from the command to the drawn frame.
- **The displays will be scene-graph geometry** (ADR-0413): eighty times
  cheaper a frame than a QPainter image, the same on any screen, with no
  texture to upload; a QPainter image doubles its cost and quadruples its
  upload on a screen of twice the density.

**2026-12-10, the frame: knobs and a full view of every effect (ADR-0413,
PR 2).** The view's figures are from the `dev` preset (Debug), offscreen, in
the smoke run's window: the median of 15 opens after three to warm up, each
timed from the view opened to a frame of the whole window drawn by the
software renderer, its memory the private bytes that open added. The audio
figures are the `release` preset's `"mixing effects benchmarks"` rows in
`tests/bench/bench_audio.cpp`, 60 samples, the mean.

| Measured | Time | Memory |
|---|---|---|
| the multiband's full view opened (its main knobs; bands folded) | 76.5 ms | 1260 KiB |
| the EQ's full view opened (its main knobs; 24 bands folded) | 74.1 ms | 1108 KiB |
| the compressor's full view opened | 74.3 ms | 1264 KiB |
| the utility's full view opened | 44.6 ms | 600 KiB |
| a knob turned, to the frame that shows it | 1.7 to 2.5 ms | |
| 1 s of a chain of 16 utilities over sounding frames | 184 µs | |
| the same, a knob dragged: a value previewed before every block | 230 µs | |
| `Player::previewEffect()` on the large song playing (control thread) | 12 ns | |

- **A drag costs the audio thread under half a microsecond a block**: the
  value is one atomic store and a version bumped; the chain reads it at the
  start of the next block and glides to it over 256 frames, as a lane does.
  The 46 µs a second above is that glide, every block, on one effect of
  sixteen. Nothing is allocated, locked or searched there (the realtime test
  previews every parameter of every kind under RTSan's rules).
- **The effect is found on the control thread** in a table of at most 16
  identifiers a chain, made when the song is prepared: 12 ns, no song copied.
- **A full view costs what its open knobs cost.** Expert sections are made
  only when unfolded, so the multiband and the EQ open in the time of the
  compressor; each knob is one scene-graph node of under two hundred
  vertices, made again only when its value or size changes.
- **A view open while hidden costs nothing**: the strip's `Loader` holds it,
  and the tab's `Loader` holds the strip.

**2026-12-10, the faces: macros on the cards (ADR-0413, ADR-0417, PR 3).**
The `dev` preset (Debug), offscreen, the strip made in a window of 1280 pixels
wide as above and 260 high (a card has its face from a strip 150 high, so 260
and the panel's 300 alike) or 140 high (no faces); the median of 15 runs after
three to warm up, the memory the private bytes ten strips kept add, divided by
ten. The machine was shared with other builds: the figures compare the same
run, one after the other (three runs, the middle one shown; the times moved
under 3 % between them, the memory under 10 %). "Without macros" is the same
code with the editor handing every card an empty list.

| Measured | Time | Memory |
|---|---|---|
| the strip made, an empty chain | 9.6 ms (9.1 before, the strip of PR 1) | 0.9 to 1.3 MiB |
| 4 effects, cards without faces (140 high) | 54 ms | 1.9 MiB |
| 4 effects, faces without macros | 53 ms | 2.3 MiB |
| 4 effects, faces with their 16 macro knobs | 125 ms | 4.0 MiB |
| 16 effects (cards too many for faces), with or without macros | 108 to 109 ms | 2.7 to 3.5 MiB |

- **The empty strip costs what it did**: the macros are made only for a card
  with a face, and the faces of an empty chain are none.
- **A face costs about 18 ms and 430 KiB a card** here, four compact knobs
  each (4.5 ms a knob in Debug, each a dial, a label and three handlers). It
  is paid once, when the tab shows the strip or the chain changes length; a
  knob turned costs a frame as in the full view.
- **A long chain pays nothing for them**: past the cards the strip's width
  holds with faces (four effects at 1280 pixels), or with the strip shorter than 150
  pixels, the cards fall back to their small size and make no macro knob; the
  editor still builds the up to four small maps of each row (a name, a place
  and a position), and 16 effects measure the same with and without them.
- **A macro dragged allocates nothing**: its values are a fixed array of eight
  that goes through `Player::previewEffect()` as a knob's does. The position
  of a macro is read from the one parameter that leads it, so the rows hold
  four floats and a face follows an edit in the full view in the same frame.
- **Not measured**: the full view now opens with its macros as a first
  section (four more knobs; the 600 to 1260 KiB and 45 to 77 ms of the rows
  above grow by about a face's share); a screen of a real density and a
  release build.

**2026-12-10, the meters (ADR-0413, PR 4).** The tick is the `"Meter hub
benchmarks"` case in `tests/app/bench_meter_hub.cpp`: a song plays through
a device of the benchmark's own, a thirtieth of a second of sound between
ticks, and each of 240 ticks reading 1, 2 or 4 points (the master, a track,
both buses) is timed on its own with `MeterHub::lastTick()`. The audio
figures are the `release` preset's `"meter benchmarks"` rows
(`tests/bench/bench_meters.cpp`), 100 samples, the mean, from the same run.
The strip is made in the smoke run's window, offscreen, `dev` preset: its
panel 972 by 260 pixels, the tab switched from the piano roll to Effects and
the events that follow processed, 15 times after three to warm up, with and
without the meters one after the other in the same run (three runs).

| Measured | `dev` (Debug) | `release` |
|---|---|---|
| a tick reading 1 point (median; 95th) | 1.16 ms; 1.21 ms | 24 µs; 27 µs |
| a tick reading 2 points | 2.34 ms; 3.34 ms | 48 µs; 55 µs |
| a tick reading 4 points | 4.67 ms; 6.98 ms | 91 µs; 97 µs |
| 1 s of the large song, no meter | | 11.09 ms |
| the same, four points metered and read every 100 ms | | 14.35 ms |
| the same, four points metered that nobody reads | | 11.57 ms |
| 1 s of frames through a meter's analysis | | 0.68 ms |

| The strip made (median of the three runs' medians) | With its meters | Without |
|---|---|---|
| an empty chain | 42.3 ms | 42.5 ms |
| 4 compressors, each with its gain reduction | 90.1 ms | 88.8 ms |

- **A tick stays on the interface thread.** In the build a player runs, a
  tick of the two points the Effects tab reads (the chain's and the
  master's; the cards' reductions come from the chain's) takes 48 µs, 30
  times a second: 1.4 ms a second, 0.14 % of the thread. Four points take
  under 0.1 ms, twenty times under the 2 ms past which ADR-0413 moves the
  analysis to a worker. A tick is almost all `Meter::read()`'s analysis (24
  µs a point is the 0.68 ms a second of analysis above, divided by 30);
  the hub's own work, the effects' identifiers copied and a signal, is lost
  in it. In the Debug build the same analysis is fifty times slower, 1.2 ms a
  point: a Debug tick of two points takes 2.3 ms, 7 % of the thread while
  playing with the tab shown. That is the price of an unoptimised build, not
  of a player's.
- **The audio thread's part is unchanged by this pull request**: it copies a
  point's frames into its ring as before (ADR-0386). Same run: four points
  read cost 3.26 ms a second over none, of which 2.72 ms is their four
  analyses on the reading thread; the rest, 0.54 ms a second, is the audio
  thread's copying, about 2.8 ns a frame and a point (1.6 ns in the
  measurement of 2026-12-09; the machine was busier). Rings nobody reads
  cost 0.48 ms a second more than none here, within this run's noise (1 ms
  of standard deviation).
- **Nothing while hidden or silent**: a display asks for its point only while
  it shows, so the hub holds no meter and runs no timer for a hidden tab, a
  closed panel or a minimised window; paused, it reads the tail until every
  point is under -100 dBFS, then lets every meter go. The tests count the
  meters held (`tests/app/test_meter_hub.cpp`).
- **The meters add about 1 ms to a strip made** (0 to 3 ms in the pairs; the
  empty chain's difference is within the noise): two `LevelMeter`s, a scale
  with its labels and a few words, and one `ReductionMeter` a dynamics card.
  Each meter is one scene-graph node of 72 coloured vertices (864 bytes),
  allocated once and rewritten each tick; its words change five times a
  second, not thirty.
- **Not measured**: the private bytes of a strip with meters (one node of
  under a kilobyte a meter; a tap's ring is the player's, 64 KiB a point at
  48 kHz, ADR-0386), a frame drawn on a real screen, and the release build's
  strip.
**2026-12-10, a cheaper knob (ADR-0413).** Each figure is made, then drawn
once by `grabWindow()`, in a window of its own, offscreen (the software
renderer): 16 knobs of a compressor's view in a row, 16 macro knobs (four
faces' worth), the strip of four effects with faces (1280 by 260), and the
EQ's and the multiband's full views (1280 by 300; the EQ's 24 bands folded).
The median of 15 runs after three to warm up; the memory the private bytes
ten kept add, divided by ten. Before and after are two builds run one after
the other, three times each, the middle run shown; the Debug runs (`dev`)
moved under 4 % between runs, the release ones under 5 % (one release
"before" run of the 16 knobs at 6.9 ms left aside). "A turn" is 100 calls of
the knob's `turn()` (a value previewed and its words written again) less
the knobs alone, divided by 100. These windows are not the smoke run's, so
the figures differ from the tables above; only the pairs compare.

| Measured | Debug before | Debug after | Release before | Release after |
|---|---|---|---|---|
| 16 knobs made and drawn | 66.4 ms, 1.5 MiB | 38.2 ms, 0.7 MiB | 4.8 ms, 1.2 MiB | 2.7 ms, 0.6 MiB |
| a knob | 4.2 ms, 96 KiB | 2.4 ms, 46 KiB | 0.30 ms, 74 KiB | 0.17 ms, 40 KiB |
| 16 macro knobs | 69.4 ms, 1.2 MiB | 38.7 ms, 0.6 MiB | 4.8 ms | 2.7 ms |
| the strip, 4 effects with faces | 120.6 ms, 1.8 MiB | 91.5 ms, 1.5 MiB | 8.8 ms | 6.8 ms |
| the EQ's full view | 200.9 ms, 3.8 MiB | 141.6 ms, 2.8 MiB | 14.8 ms | 10.2 ms |
| the multiband's full view | 83.4 ms, 0.7 MiB | 58.4 ms, 0.4 MiB | 6.3 ms | 4.3 ms |
| a turn, before its frame | 0.32 ms | 0.26 ms | 16 µs | 12 µs |

- **A knob is now five objects where it was thirteen**: the knob, its dial,
  its two words and a timer. The dial (`KnobDial`, `knob_dial_item.cpp`)
  draws its track, its arc, its pointer, the disc under the pointer and the
  edge of the keyboard's focus as one node of coloured triangles, and takes
  the drag, the wheel, the double click and the hover itself; before, an
  item held two rectangles, the arc and four pointer handlers. Its words are
  plain `Text` with one font of tabular figures shared from `Theme` (a
  Material `Label` and its features set on each text cost a third of a
  knob), and the field a value is typed in is made on the double click
  (`KnobField.qml`), not held by a `Loader` in every knob.
- **What a knob still costs, in Debug**: its two words about 1.1 ms (most
  of it laying the text out, in Qt's Debug libraries), the dial about
  0.5 ms, the knob itself and its bindings about 1 ms. A release build
  makes one in under 0.2 ms.
- **The EQ's view was its sections, not its knobs**: two knobs and four
  macros, then 24 folded bands, each with two icon buttons. A section now
  makes its reset button only while it is off its defaults: about 40 ms of the
  59 ms the EQ's view gained in Debug. The fold button is the most of what
  is left (about 2 ms a section in Debug).
- **A turn is cheaper too**: the pointer is drawn with the arc, so its two
  bindings (two calls into the editor a turn) are gone; the dial's mesh is
  made in one buffer a render thread shares, so a view of many knobs keeps
  only their nodes.
- **Not measured**: a screen of a real density; the frame of a knob dragged
  in the smoke run's window, measured at 1.7 to 2.5 ms before.

**2026-12-10, a cheaper icon button (ADR-0413).** Measured as the cheaper
knob above: each figure made, then drawn once by `grabWindow()` in a window of
its own, offscreen (the software renderer), the median of 15 runs after three
to warm up, the memory the private bytes ten kept add, divided by ten; before
and after are two builds run one after the other, three times each, the
middle run shown. The cases are one `IconButton`, 24 of them in a row (an
EQ's fold buttons), the strip of four effects with faces, and the EQ's and
the multiband's full views. In the release pair "before" is the same build
with the old `IconButton.qml`.

| Measured | Debug before | Debug after | Release before | Release after |
|---|---|---|---|---|
| one icon button | 2.5 ms | 0.8 ms | 0.2 ms | 0.1 ms |
| 24 icon buttons made and drawn | 49.0 ms, 742 KiB | 27.6 ms, 740 KiB | 3.7 ms, 578 KiB | 3.6 ms, 654 KiB |
| the strip, 4 effects with faces | 102.7 ms, 1.6 MiB | 92.1 ms, 1.6 MiB | 7.0 ms, 1.0 MiB | 7.1 ms, 1.1 MiB |
| the EQ's full view | 154.9 ms, 2.8 MiB | 131.8 ms, 2.7 MiB | 10.8 ms, 1.3 MiB | 10.9 ms, 1.5 MiB |
| the multiband's full view | 60.5 ms, 309 KiB | 56.6 ms, 229 KiB | 4.6 ms, 154 KiB | 4.8 ms, 140 KiB |

- **Where an icon button's 1.8 ms went, in Debug** (24 made, JIT copies of
  the component with one part removed, medians of runs that moved by 10 to
  20 %): a bare `ToolButton` 0.55 ms (Material's template and its
  attached properties), the icon (`Shape`, `ShapePath` and `PathSvg`) 0.5 ms,
  the background `Rectangle` and its bindings 0.25 ms, the tooltip's attached
  object 0.15 ms, the accessible name 0.1 ms. A bare `AbstractButton` is 0.45 ms
  and a bare `Item` 0.2.
- **It is now an `AbstractButton` and one object that draws it**: the
  `IconSurface` (`icon_surface_item.cpp`) is its `background`, and paints the
  fill of hover, press and check, the focus ring and the icon in one
  `QQuickPaintedItem`. It reads its button (`hovered`, `down`, `checked`,
  `visualFocus`, `enabled`, `iconPath`, `nightBar`, `danger` and the paddings)
  and the colours of `Themes`, and draws again when one of them changes, so
  nothing is bound: the button costs 0.9 ms in Debug, 0.45 of it the
  `AbstractButton` itself. The icon's SVG paths are read once into a
  `QPainterPath` each. The tooltip is made the first time the pointer rests on
  the button, not with it. Next to the old button the screenshot of the window
  differs in under 210 pixels of 2.3 million (three views), by the antialiasing of a few lines.
- **A release build gains nothing in time, and a little costs memory**: it made
  an icon button in 0.13 ms before and does now too; the painted item keeps
  an image of the button's size (3 to 5 KiB) where the `Shape` kept its
  geometry. The EQ's view, with the most buttons, holds 250 KiB more.
  Debug's memory is level, since the old `Shape` was larger there.
- **Not measured**: a screen of a real density, where the painted image is
  larger (two or four times the pixels); the window drawn by the GPU.
**2026-12-10, the equaliser's own view (ADR-0424, ADR-0413 PR 5).** The
view's figures are from the `dev` preset (Debug), offscreen, in the smoke
run's window: two builds of the same branch, one with the view's `Loader`
off (the EQ's full view as it was, knobs only) and one as it ships, run in
turn four times each; each run is the median of 15 opens after three to warm
up, timed from the view opened to a frame of the whole window drawn by the
software renderer, and the private bytes that open added. A frame while
dragging is a node moved, its value previewed, the curve worked out again
and the window drawn: the median of 60 moves after 10. The audio figures are
the `release` preset's `"eq view benchmarks"` rows in
`tests/bench/bench_meters.cpp`, 100 samples, the mean; the hub's is
`"Meter hub benchmarks: an equaliser's spectra"`, 240 ticks.

| Measured | Without the view | With it |
|---|---|---|
| the EQ's full view opened (median of the four runs) | 171 ms, 2.7 MiB | 190 ms, 3.1 MiB |
| a frame while a node is dragged (95th in brackets) | 0.93 ms idle (1.3 ms) | 0.97 ms (1.4 to 2.2 ms) |
| the curve worked out again for one band moved (481 points) | | 11 µs |
| the auto gain's estimate (61 points, two bands) | | 4 µs |
| a hub tick: the chain's point and the master | 49 µs | |
| the same and the spectra before and after the eq | | 248 µs |
| 1 s of the large song, an eq on track 0, no meter | 11.62 ms | |
| the same, before and after the eq tapped, nobody reading | | 11.66 ms |
| the same, the track's point and the master metered | 13.12 ms | |
| the same, and before and after the eq metered (four points) | | 14.72 ms |
| the same, band 4 of the eq heard alone | | 11.75 ms |

- **Opening the view costs about 19 ms and 420 KiB in Debug**: the curve,
  two spectra, the piano and the gain and frequency labels. The nodes are
  made only for the bands that sound.
- **A drag is one frame away**: the curve is worked out again only for the
  band that moved (11 µs; the 481 points of the others are kept) and drawn
  as one scene-graph strip, so a frame while dragging costs no more than an
  idle one within the noise.
- **A tap costs the audio thread nothing while nobody reads it**: the point
  is resolved by the effect's identifier at the start of each block and
  copies frames only while a meter asks (11.66 against 11.62 ms a second,
  within the noise). Metered, two points more cost 1.6 ms a second, as the
  chain's own points do. The solo is a band-pass and a crossfade on one
  effect: 0.13 ms a second.
- **The spectra are the hub's cost**: two spectra add about 200 µs a tick
  (ten ticks a second) on the control thread, and are worked out only while
  the view shows and the song plays; hidden, nobody asks (`test_meter_hub`).
- **Not measured**: against a separate build of main (the A build above is
  this branch with the view's loader off, which is what main shows); a
  release build of the app; a screen of a real density.

**2026-12-15, the compressor's own view (ADR-0442, ADR-0413 PR 6).** The
view's figures are from the `dev` preset (Debug), offscreen, in the smoke run's
window, by the method of the equaliser's view above: two runs of one build, one
with the view's `Loader` off (the compressor's full view as it was, knobs only)
and one as it ships, run in turn four times each; each run is the first open of
a compressor's full view in that window, timed from the view opened to a frame
of the whole window drawn, with the private bytes that open added. The hub and
node figures are the hidden `"Meter hub benchmarks: a compressor's view"` case
in `tests/app/bench_meter_hub.cpp` (Debug as well), median of its samples.

| Measured | Without the view | With it |
|---|---|---|
| the compressor's full view opened (median of the four runs) | 62.4 ms, 0.5 MiB | 88.8 ms, 1.1 MiB |
| a hub tick: the chain's point and the master | 2.23 ms | |
| the same and the levels before and after the compressor | | 4.43 ms |
| the history's four nodes written (240 samples each) | | 427 µs |
| the level dot and its guides moved | | 17 µs |
| the transfer curve's strip written again | | 117 µs |
| the curve worked out again for one value moved (121 points) | | 6.4 µs |
| a value the curve does not depend on | | 0.2 µs |

- **Opening the view costs about 26 ms and 0.6 MiB in Debug**, a first open that
  includes making the component: the grid, the curve and the legend are built
  once, the history's nodes are made with their 240 samples and then only
  rewritten. The figures are noisy to a few hundred KiB between runs.
- **A tick costs the hub, not the audio thread**: the two levels the view asks
  add the cost of one more point each to the tick (about 1.1 ms a point in
  Debug; the release figure of two points is in the meters' paragraph above).
  The audio thread's tap is the one the equaliser's view added: it copies frames
  only while a meter asks, and the compressor's gain reduction is the value the
  chain's meter already reads; nothing new allocates, locks or logs there.
- **A frame is the nodes moved**: 427 µs of history on a tick, 17 µs for the dot
  and the guides, and the 117 µs strip only when a value changed; the curve
  itself is worked out in the core when one of its eight values changes, in
  6 µs, and not at all for the others.
- **Not measured**: the `release` preset (the hub's and the nodes' figures above
  are Debug's, many times a release build's), against a separate build of
  `main` (the first column is this branch with the view's loader off, which is
  what `main` shows), and a screen of a real density.

**2026-12-16, the saturation's own view (ADR-0444, ADR-0413 PR 7).** The figures are
from the `dev` preset (Debug), offscreen, in the smoke run's window, by the method
of the compressor's view above: two builds of one tree, one with the view's `Loader`
off (the saturation's full view as it was, knobs only) and one as it ships, each run
five times; each run is the first open of a saturation's full view in that window,
timed from the view opened to a frame of the whole window drawn, with the private
bytes that open added. The hub and node figures are the hidden `"Meter hub benchmarks:
a saturation's view"` case in `tests/app/bench_meter_hub.cpp` (Debug as well), median
of its samples, taken while other builds shared the machine.

| Measured | Without the view | With it |
|---|---|---|
| the saturation's full view opened (median of the five runs) | 81.5 ms, 1.4 MiB | 132.1 ms, 2.0 MiB |
| a hub tick: the chain's point and the master | 3.86 ms | |
| the same and the level before the saturation | | 3.51 ms |
| the level dots and their guides moved | | 64 µs |
| the transfer curve's strip written again (513 points) | | 893 µs |
| the harmonics' eight bars written | | 10 µs |
| the curve worked out again for one value moved | | 21.7 µs |
| the harmonics worked out again (256 points of a sine) | | 29.3 µs |
| a value the curve does not depend on | | 0.3 µs |

- **Opening the view costs about 50 ms and 0.6 MiB in Debug**, a first open that
  includes making the component and its two display items (runs went from 124 to
  167 ms with it, from 70 to 105 ms without, and the bytes from 0.8 to 2.2 MiB with
  it: the figures are noisy to a MiB between runs). The grid, the curve and the
  eight bars are built once; the nodes are made once and only rewritten.
- **A tick costs the hub, not the audio thread**: the view asks one point more, the
  level before the saturation, which is the tap the equaliser's and the compressor's
  views already read; it copies frames only while a meter asks. The tick's two medians
  are within the noise of the shared machine (the one with the extra point came out
  lower); no tick was measured above 6 ms.
- **A frame is the nodes moved**: 64 µs for the dots and their guides on a tick and 10 µs
  for the bars, and the 893 µs strip, the dearest, only when a value changed (a drag);
  the curve itself is worked out in core in 22 µs, the harmonics in 29 µs and only
  when the shape or the level (rounded to half a dB) changes, and not at all (0.3 µs
  of comparisons) for a value neither depends on. The strip is 7 times the compressor's
  for 4 times the points, in Debug.
- **The processor is the same**: `saturationSettings()` takes its numbers from core's
  `saturationShape()` and the per-sample shaper is untouched, so the audio tests of
  the saturation pass unchanged and `audio.saturation` holds the shaper's curve to
  core's exactly and the harmonics of a processed sine to core's within 1 dB.
- **Not measured**: the `release` preset (the nodes' and the hub's figures are
  Debug's), against a separate build of `main` (the first column is this branch
  with the view's loader off, which is what `main` shows), and a screen of a real
  density.


**2026-12-16, the reverb's and the delay's own views (ADR-0446, ADR-0413 PR 8).** The
figures are from the `dev` preset (Debug), offscreen, in the smoke run's window, by
the method of the saturation's view above: two runs of one tree, one with the two views'
`Loader`s switched off (the full views as they were, knobs only) and one as it
ships, each run five times, alternating; each run opens a reverb and then a delay in
the Effects tab and times each from the view opened to the first frame of the whole
window swapped, with the private bytes that open added. The per-change figures are the
hidden `"Reverb and delay view benchmarks"` case in `tests/app/bench_meter_hub.cpp`
(Debug as well), median of 2000 samples, taken while other builds shared the machine.

| Measured | Without the view | With it |
|---|---|---|
| a reverb's full view opened (median of the five runs) | 78.9 ms, 0.67 MiB | 137.8 ms, 1.52 MiB |
| a delay's full view opened (second open of the run) | 139.6 ms, 0.36 MiB | 150.3 ms, 0.81 MiB |
| the decay curve worked out again for one value moved (99 frequencies) | | 1.03 ms |
| the same for one frequency (what `reverbDecay()` did, once for each point) | | 124 us |
| the curve's strip written again (96 points) | | 272 us |
| the crossovers' lines | | 1.6 us |
| the tail's grid and pre-delay | | 5.1 us |
| the delay's repeats worked out again for one value moved (30 repeats) | | 1.5 us |
| a value neither depends on | | 0.3 us |
| the repeats' bars, both sides | | 26 us |
| the repeats' ticks | | 21 us |
| the repeats' grid | | 31 us |

- **Opening the reverb's view costs about 60 ms and 0.85 MiB in Debug**, the first open
  of its component and its two display items; the delay's costs about 10 ms and 0.45 MiB
  (its own component, the shared machinery already loaded by the first open). The runs
  spread by 30 ms and by up to a MiB either way, so the figures are the orders, not
  the digits.
- **Nothing is made while the view is closed and nothing runs on a timer.** Neither view
  asks the meter hub for a point: a reverb's tail and a delay's repeats are what the
  values make of one sound, so the views add no copy of the audio and no tick, and a
  frame paints again only when a value, the tempo or the window's size changes.
- **A reverb's curve costs a millisecond a move while a handle is dragged**, in Debug,
  on the interface's thread; it is `reverbDecayCurve()`, which designs each line's
  filters once for all the frequencies instead of once for each (99 times 124 us would
  be 12 ms). `reverbDecay()` is the same code at one frequency and costs what it did.
  The curve is worked out again only when the type, the space, the decay, the lows' and
  highs' shares or the crossovers change (the mix, the width and the pre-delay are a
  comparison); the pre-delay at the tempo is arithmetic.
- **A delay's repeats cost core 1.5 us to work out again** and are held, 30 of them, in
  a fixed array of the view's editor; the bars are rewritten in 26 us only when they
  change, which is while a handle is dragged or a value moved.
- **The processors are the same**: the audio tests of the reverb and the delay pass
  unchanged, and the audio tests in `test_reverb_curve.cpp` and `test_delay_repeats.cpp` hold what
  the views draw to what the processors do (the curve to `reverbDecay()` point by point, the
  repeats to an impulse's own echoes, and the cuts' loss to a sine through the loop).
- **Not measured**: the `release` preset (all the figures are Debug's), against a
  separate build of `main` (the first column is this branch with the loaders off,
  which is what `main` shows), and a screen of another density than the one pictured
  (1.5 times, in Spanish and the dark theme).

**2026-12-16, the limiter's, the transient shaper's and the utility's own views (ADR-0449,
ADR-0413 PR 9).** The figures are the `dev` preset's (Debug), median of 240 hub ticks and of
2000 timed frames, from the hidden `"Meter hub benchmarks: a transient shaper's view and the
limiter's numbers"` case in `tests/app/bench_meter_hub.cpp`, with other builds sharing the machine.

| Measured | Figure |
|---|---|
| one hub tick, the chain's point and the master | 2.32 ms |
| the same and the point before the shaper | 5.71 ms |
| the same with the followers run over that point | 5.96 ms (0.25 ms more) |
| the shaper's history, seven nodes (240 samples) | 782 us |
| the shaper's response curve (161 points) | 145 us |

- **The followers cost the interface thread, never the audio thread.** `MeterAnalysis::follow()`
  runs core's two followers over the frames the meter already reads for the point before the
  shaper, and only while a view has set it (`MeterHub::listen()`); with no view open nothing is
  set and the meters do what they did. The audio thread publishes nothing new, so the real-time
  tests are unchanged, and a block inside a rig reads the same way through its own point.
- **A point read for a view costs about 3.4 ms a tick in Debug** (the second row against the
  first), which is the meters' own analysis of one more stereo point (loudness, true peak,
  correlation); the followers add about 0.25 ms to that. All of it ends when the view closes.
- **The limiter and the utility add no analysis of their own**: the limiter reads the
  points and the gain reduction the compressor's history reads, and its numbers are the
  momentary, integrated and true-peak values of the reading already made; the utility reads
  the correlation of the points before and after.
- **The processor is the same arithmetic**: `audio.Transient shaper` holds the gain it
  applies to core's within 0.05 dB for two speeds, and `audio.Meters` holds the followers
  to core's run over the same frames.
- **Not measured**: the first open of each view with and without it (time and private
  bytes), the `release` preset, and a picture of each at a real window's size, which the
  smoke run's offscreen window does not give.

**2026-12-16, the frame of the effects over any list of effects (ADR-0441, slice
12).** `EffectEditor` is the base of `EffectChainEditor` and `EffectCard.qml` is the
card, taken out of the strip. The figures are from the `dev` preset (Debug),
offscreen, in the smoke run's window, by the method of the compressor's view
above: the first open of a compressor's full view in that window, timed from the
view opened to a frame of the whole window drawn, with the private bytes that
open added. `main` (before) and this branch (after) were built in turn and each
run 12 times; the median of the 12.

| Measured | Before | After |
|---|---|---|
| the compressor's full view opened | 94.2 ms, 0.9 MiB | 94.8 ms, 0.9 MiB |

- **Opening an effect costs what it did**: the difference is inside the noise of
  the runs (93 to 127 ms in both; a run of each added a few hundred KiB more or
  less). The rows, the open view and the knobs are the same code run through one
  virtual call to the chain for each write or preview, which a knob drag or an
  edit does once, not once a frame.
- **A card is the same item as before**: `EffectCard.qml` holds the delegate as it
  was, with the strip's own state passed in as properties; the cards are made
  and changed one by one as they were.
- **Not measured**: the `release` preset, and a rig's strip, which does not exist yet.

**2026-12-16, the track card (ADR-0451, ADR-0413 PR 11), and the first open of the six views
since the reverb's.** The figures are the `dev` preset's (Debug: the `release` preset was not built,
for want of disk), in a real window of 1200 by 800 with the smoke run's song, timed from the
change that opens the view or the panel to a frame of the whole window grabbed, with the private
bytes that added; the median of five runs of an executable with the card and of one without it (the
card taken out of `SongPane.qml`). The hub, knob and size figures are the hidden `"Track card
benchmarks: the hub with the card in sight and a knob held"` case in `tests/app/bench_meter_hub.cpp`.

| Measured | Without the card | With it |
|---|---|---|
| the song panel's Track tab opened, 19 tracks added, an equaliser, a compressor and a send on the shown one | 10.1 ms, 0.01 MiB | 9.9 ms, 0.01 MiB (one run) |
| a hub tick, the master alone | 1.38 ms | |
| the same and the card's point | | 3.00 ms |
| a knob held on one of two equalisers, each value (core's curve of the band, the sum, the display told) | 1.1 us (the preview alone) | 14.0 us (95th: 17.3 us) |
| the card's size | | 216 bytes, and 5.2 KiB for each equaliser's curve |

First open of a view (Debug, ms and MiB, median of five; the "synchronous" part is the call that opens it):

| View | First open | Of it, creating the view | Private bytes |
|---|---|---|---|
| reverb | 142 | 116 | +0.9 |
| delay | 111 | 87 | +0.5 |
| limiter | 100 | 87 | +0.5 |
| transient shaper | 111 | 102 | +0.5 |
| utility | 96 | 79 | +0.1 |
| multiband | 175 | 165 | +0.9 |

- **The card costs the song panel nothing measurable to open**: one card follows the track
  shown, whatever the number of tracks, and a track with nothing to show makes no read of its
  own chain beyond a comparison.
- **A card in sight costs the hub one more point** (about 1.6 ms a tick in Debug, which is the
  point's analysis; the Effects strip asks for the same point and shares it, so with both
  showing there is one), and none while the panel is closed, the tab is another or the track
  has no dynamics: the meter asks only while it shows (`test_track_card.cpp`).
- **A knob held moves the curve in 14 us a value in Debug**, which is core's one band worked
  out again and added up (48 points); no value changes the curve of an equaliser it does not
  touch, and an edit that touches none works nothing out (the tests count it).
- **No view opens in under 16 ms in Debug**; all of the time is the synchronous creation of
  the view's QML items (80 to 165 ms of 96 to 175), not painting nor data, and Debug runs QML
  and C++ several times slower than `release`. The multiband takes the most for the most items
  (three columns, five handles, the knobs of the band picked, the chips). What this build
  cannot say is how much of it `release` keeps; it is not measured.
- **Not measured**: the `release` preset, a hub tick with a real signal reducing, and the
  card with the song panel detached into a window of its own.

**2026-12-19, the six effect views opened for the first time, and the track card's point, in the
`release` preset.** The Debug figures above made every view look slow (96 to 175 ms); this is
the same open in the `release` preset (MSVC, the `ghostnote` executable with the Qt offscreen
platform, so Qt's software renderer, in a window 1200 by 900 with the smoke song, a chain
holding the one effect), timed from the change that opens the view to a frame of the whole
window grabbed. Each run is a fresh process, so each is a first open (11 runs each, the median
and the range; the longer runs are another process taking the processor, not the view).

| View | Debug before (ms) | Release, median (ms) | Release, lowest to highest (ms) |
|---|---|---|---|
| reverb | 142 | 11 | 6 to 28 |
| delay | 111 | 9 | 7 to 26 |
| limiter | 100 | 9 | 7 to 26 |
| transient shaper | 111 | 9 | 7 to 26 |
| utility | 96 | 9 | 6 to 21 |
| multiband | 175 | 10 | 6 to 28 |

- **No view is over 16 ms in `release`**, the budget of one frame at 60 Hz: all of them open
  in 9 to 11 ms with the window's frame included, so none of their parts is made on demand or
  ahead of time; the Debug figures were Debug's cost of running QML and C++ unoptimised, as the
  note under them said. The runs over 16 ms (one in five) are the same view with another
  process on the machine; a quiet machine's runs are 6 to 12 ms.
- **One more point on a hub tick is 0.024 ms in `release`** (the card's point beside the master:
  22 to 25 us for the master alone, 46 to 51 us with the card's point, the median of 240
  ticks, run three times through the hidden case `"Track card benchmarks: the hub with the card
  in sight and a knob held"` of `tests/app/bench_meter_hub.cpp`), against 1.6 ms in Debug. At the
  hub's 30 Hz that is 0.07 % of one core, and only while the card is in sight and the song
  plays. A knob held on one of two equalisers moves the card's curve in 1.7 us a value.
- **Not measured**: the private bytes of each open in `release`, and a real window on a real
  graphics device (the offscreen run draws with Qt's software renderer, so the time to a frame
  is a ceiling for the scene graph's work, not the device's).

### Recording time-stretching

**2026-12-09, recording time-stretching (ADR-0382).** Reference machine
(`AMD Ryzen 9 5900X`, `32 GB RAM`, Windows, MSVC 19.44, `release` preset):
the `"recording stretcher benchmarks"` and `"recording stretcher memory
footprint"` rows in `tests/bench/bench_audio.cpp`, three rounds of 60 samples;
the median and lowest of the rounds' means. Each stretch run processes 1 s
(94 blocks of 512 frames) of a stereo 240 Hz sine at 48 kHz using
Signalsmith Stretch `1.4.0` + Signalsmith Linear `0.6.4` (`presetDefault`,
portable built-in FFTs).

| Benchmark | Median | Lowest |
|---|---|---|
| 1 s of stereo recording stretcher at 0.75x (48 kHz, 512-frame blocks) | 12.52 ms | 12.35 ms |
| 1 s of stereo recording stretcher at 1.0x (48 kHz, 512-frame blocks) | 10.42 ms | 10.38 ms |
| 1 s of stereo recording stretcher at 1.5x (48 kHz, 512-frame blocks) | 12.39 ms | 12.35 ms |
| 1 s of stereo recording stretcher at 1.0x, +2 semitones | 11.63 ms | 11.61 ms |
| make a stereo recording stretcher at 48 kHz (buffers allocated) | 354 µs | 316 µs |

- **Real-time CPU budget.** Pitch-preserving stereo stretching at 48 kHz costs
  about `1.0 %` to `1.25 %` of one core (`10.4–12.5 ms` per second of audio,
  well under a `10.67 ms` 512-frame callback budget at `~110–133 µs` average
  per 512-frame block). Enabling fine-tuning pitch transposition (`+2` semitones)
  adds spectral peak detection and frequency-map interpolation (~`1.2 ms/s`,
  ~`0.12 %` of a core).
- **Making one** allocates STFT windows, FFT twiddles, and scratch planar
  buffers once on the control thread (`354 µs` median).
- **Memory.** One stereo `RecordingStretcher` preallocates `1,080,664 B`
  (`1,055.3 KiB`, `~1.03 MiB`) at 48 kHz (`2880` input + `2880` output
  latency frames; `1,052,116 B` / `1,027.5 KiB` at 44.1 kHz, `2646` + `2646`
  latency frames), including `160 KiB` of planar scratch buffers (`16384` input
  frames, `4096` output frames per side), with zero allocations during
  `process()`, `seek()`, `reset()`, or `setSemitones()`. Compared with Rubber
  Band (`GPL-2.0-or-later`, compiled external library with external FFT/resampler
  dependencies), Signalsmith Stretch (`MIT`, header-only) keeps build and
  licensing footprint minimal while staying within ~1.25 % of one core.

### Recording streaming, analysis, and sync

**2026-12-09, recording streaming, peaks, attack detection, and sync map (ADR-0380, ADR-0381).**
Reference machine (`AMD Ryzen 9 5900X`, `32 GB RAM`, Windows, MSVC 19.44, `release` preset):
the `"recording stream and analysis benchmarks"` and `"recording stream memory footprint"`
rows in `tests/bench/bench_audio.cpp`, three rounds of 60 samples; the median and lowest of
the rounds' means. `readStereo()` drains 1 s (`94 x 512` frames) from a prefilled lock-free
stereo `RecordingStream` ring fed by an in-memory 48 kHz reader; `computeRecordingPeaks`,
`writeRecordingPeaks`, and `detectRecordingAttacks` stream a 30 s 16-bit stereo 48 kHz WAV
file on disk via `libsndfile`; `RecordingSyncMap::at()` evaluates 10,000 sequential
positions across 12 measure anchors.

| Benchmark | Median | Lowest |
|---|---|---|
| read 1 s of stereo `RecordingStream` ring (48 kHz, 512-frame blocks) | 18.1 µs | 17.4 µs |
| `computeRecordingPeaks` (30 s stereo at 48 kHz, 256 frames/bucket) | 9.91 ms | 9.61 ms |
| `writeRecordingPeaks` (30 s stereo `.gnpk` sidecar) | 707 µs | 689 µs |
| `detectRecordingAttacks` (30 s stereo at 48 kHz) | 13.57 ms | 13.37 ms |
| `RecordingSyncMap::at()` for 10k sequential queries (12 anchors) | 166.0 µs | 161.8 µs |

- **Audio-thread ring reads take under 0.002 % of one core**: `18.1 µs` per second of stereo
  audio (`~0.19 µs` per 512-frame block, zero underruns, zero allocations, zero locks).
- **Streaming waveform analysis** runs off the audio thread at roughly `3,000x` real time
  for `computeRecordingPeaks` (`9.91 ms` for 30 s) and `2,200x` real time for
  `detectRecordingAttacks` (`13.57 ms` for 30 s), while writing the atomic `.gnpk` sidecar
  cache takes `707 µs`.
- **Sync lookup** via `RecordingSyncMap::at()` takes `~16.6 ns` per query (`166.0 µs` for
  10,000 queries), `noexcept` and allocation-free on the audio thread.
- **Memory.** A default `RecordingStream` (`65,536` frames, `1.37 s` at 48 kHz) preallocates
  `1,606,400 B` (`1.53 MiB`) in total: `1,572,864 B` (`1,536.0 KiB`) across its 3-slot
  stereo ring buffers, `32,768 B` (`32.0 KiB`) for its worker chunk scratch buffer, plus
  `768 B` for `sizeof(RecordingStream)` — compared with `92,160,000 B` (`87.89 MiB`) for
  decoding a 4-minute stereo 48 kHz recording whole into floats (`57.4x` less memory,
  independent of recording duration). A 4-minute 48 kHz waveform overview at `256`
  frames/bucket holds `45,000` `PeakPair` buckets (`90,000 B` / `87.89 KiB` in memory) and
  writes a `90,068 B` (`87.96 KiB`) `.gnpk` sidecar file (`68 B` `GNPK0001` header plus
  payload).

## The guitar rig

### The engine in a row

**2026-12-10, a track's rig in a row (ADR-0410, task 2).** Reference
machine, `release` preset, under load from other work: the player and
render benchmarks built from this change and from its base on `main`, run
alternately in rounds of 30 samples (four rounds each), the median of the
rounds' means; the rig benchmarks in four rounds of this change alone.

| Benchmark | Before | After |
|---|---|---|
| 1 s of the large song playing, all 20 tracks heard | 10.70 ms | 10.87 ms |
| 1 s of the large song playing, 19 of its 20 tracks muted | 612 us | 636 us |
| 1 s of a paused player of the large song, nothing ringing | 45.4 us | 47.8 us |
| 1 s of a built-in synthesizer with no voice sounding (code not changed) | 7.1 us | 8.0 us |
| load the large song's sequence into a player, its sounds kept | 2.85 ms | 2.56 ms |
| render 10 s of the large song on one thread | 111.9 ms | 110.6 ms |
| render 10 s of the large song on every core | 19.5 ms | 20.3 ms |

| Benchmark | Rig | Chain |
|---|---|---|
| 1 s of the large song, 3 effects on each of its 20 tracks (compressor, eq, utility) | 29.8 ms | 28.4 ms |
| 1 s of those 3 effects over sounding mono frames, 512-frame blocks | 1.17 ms | 1.16 ms |
| 1 s of a rig of the 3 and a reverb, mono widened before the reverb | 6.25 ms | |

A song without rigs plays and renders as before: every row moved by no more
than the benchmark of the synthesizer, which the change does not touch. A
track pays one test of its rig a block, and reaches its chain through a
pointer, the chain now shared so that a reload keeps it; loading the song
again keeps every chain instead of making it anew, and is faster. A rig in
a row costs what its blocks cost in a chain (its sections are chains, run in
place in the track's frames); on the large song the rigs and the chains
differ by less than their rounds spread (rigs 28.4 to 31.1 ms, chains 27.9
to 44.1 ms).
Widening a mono rig before a reverb is one pass over the block. Memory: a
track's engine holds two shared pointers where it held a chain, its chain
and rig one allocation each with their control block; a kept sound holds the
same two pointers and a flag.

### Latency made up at the source

**2026-12-11, a late track played early (ADR-0410, task 3).** Reference
machine, `release` preset, under load from other work: the player, render and
rig benchmarks built from this change and from its base on `main`, one round
of 30 samples each, the means.

| Benchmark | Before | After |
|---|---|---|
| 1 s of the large song playing, all 20 tracks heard | 11.19 ms | 11.35 ms |
| 1 s of the large song playing, 19 of its 20 tracks muted | 660 us | 661 us |
| 1 s of a paused player of the large song, nothing ringing | 46.9 us | 46.8 us |
| load the large song's sequence into a player, its sounds kept | 2.53 ms | 2.34 ms |
| render 10 s of the large song on one thread | 116.4 ms | 118.1 ms |
| render 10 s of the large song on every core | 22.9 ms | 22.6 ms |
| take one value's change, no effect on any track | 478 ns | 547 ns |
| take one value's change, a rig of 3 blocks on each of the 20 tracks | 2.8 us | 12.3 us |

A song with no latency plays, loads and renders as before (every row within
its spread): a track's events are played `early` frames ahead, one addition
a block. Taking a value's change now asks whether a track's latency moved:
the player keeps each effect's values and latency as it last found them, so
a step works out only the effect it changed, by making that effect anew
(about 10 us for a compressor); working all 60 out each step cost 284 us.
The base's 2.8 us took the same song at each step, as no change was checked.
Memory: a track's engine holds one more integer; the player's tracks keep a
copy of their rig's and chain's effects once a change is taken.

### Paths side by side

**2026-12-11, a rig whose paths run side by side (ADR-0410, task 4).**
Reference machine, `release` preset, under load from other work: the rig
benchmarks built from this change, one round of 30 samples, the mean.

| Benchmark | Time |
|---|---|
| 1 s of a rig of 3 blocks over sounding mono frames (512-frame blocks), in a row | 1.21 ms |
| 1 s of the same 3 effects as a chain over the same frames | 1.24 ms |
| 1 s of the same 3 blocks on two paths, split and mixed onto two sides | 1.43 ms |
| 1 s of the large song, a rig of 3 blocks on each of its 20 tracks | 29.1 ms |
| 1 s of the large song, the same 3 effects in each track's chain | 29.0 ms |
| take one value's change, a rig of 3 blocks on each of the 20 tracks | 15.5 us |

A rig in a row is still run in place as one chain: it costs what the chain
does, and the large song plays as it did with the second task's engine.
Putting the same blocks on two paths (a split giving both the whole frames,
the compressor and eq on one, the utility on the other, a mix onto two
sides) costs 0.22 ms more a second of sound, 18 %: the split's copy, the
mix's four gliding gains a frame and the frames run in pieces of 256. Its
memory is one buffer of 2 x 256 floats (2 KiB) made with the rig, and no
delay line, neither path being late; a line holds the frames a path is put
back by, one side or two. Taking a value's change checks each block's
latency against the one its paths were put in step by, which keeps a knob's
step near the third task's 12.3 us.

### Saturating blocks in a row

**2026-12-11, one oversampled section shared by neighbouring drives and the
amp, measured (ADR-0410, task 8).** Reference machine, `release` preset,
48 kHz, under load from other work: `shared section benchmarks`, one round
of 30 samples, the mean. Shared means the blocks made at the raised rate in
one oversampler, as `tests/audio/stages_in_a_row.hpp` builds them, which
also raises the amp's tone stack and a drive's cut before its curve: the
second table gives the two terms that decide it without them.

| 1 s of a mono sine at −12 dBFS | Apart | Shared |
|---|---|---|
| an overdrive into the amp (2x, 4x / 4x) | 3.51 ms | 5.80 ms |
| an overdrive and a distortion into the amp (2x, 2x, 4x / 4x) | 4.79 ms | 8.62 ms |
| a saturation set to 4x into the amp (4x, 4x / 4x) | 4.05 ms | 4.67 ms |
| an overdrive into the amp exported (4x, 8x / 8x) | 7.91 ms | 11.44 ms |

| 1 s of | Time |
|---|---|
| filters up to 2x and down, nothing between | 0.31 to 0.48 ms |
| filters up to 4x and down, nothing between | 0.76 ms |
| an overdrive's stages at 2x, already raised | 1.00 ms |
| an overdrive's stages at 4x, already raised | 2.03 ms |
| an overdrive's stages at 8x, already raised | 4.23 ms |

Sharing saves each drive its own section's filters (0.3 to 0.5 ms a second)
but runs its stages at 4x rather than 2x (1.0 ms more), so it costs more for
every drive; exporting, 0.76 ms saved against 2.2 ms added. Its aliasing
(ADR-0344's table extended to stages in a row: a sine swept from 1 to
15 kHz, what folds back below 20 kHz against the harmonics, the worst of the
sweep):

| At 44.1 kHz, the worst of the sweep | Apart | Shared |
|---|---|---|
| overdrive 12 dB into the amp at 50 %, −6 dBFS | −45.2 dB | −67.2 dB |
| overdrive 30 dB into the amp at 80 %, −6 dBFS | −36.5 dB | −45.3 dB |
| overdrive and distortion 30 dB into the amp at 80 %, −6 dBFS | −31.4 dB | −38.1 dB |
| fuzz 30 dB into the amp at 80 %, −6 dBFS | −37.5 dB | −36.9 dB |
| saturation 30 dB set to 4x into the amp at 80 %, −20 dBFS | −52.6 dB | −30.1 dB |
| saturation 30 dB set to 4x into the amp at 80 %, −6 dBFS | −34.9 dB | −27.2 dB |

Drives alias less shared only because they then run at 4x, which costs the
same apart; a block already at the section's factor aliases more shared, the
next stage shaping the harmonics above the band that its own section's
filter down would have taken off. Sharing wins on neither count at once, so
each block keeps its own section (ADR-0410, section 4, settled by the eighth
task).

### The score's lanes and the gate

**2026-12-11, the notes lane and the gate, measured (ADR-0427, ADR-0410
task 5).** Reference machine, `release` preset, 48 kHz, under load from other
work: `score lane benchmarks`, 30 samples, the mean. The song is the large one
with a rest after every note (20 tracks, 4000 notes each).

| Per prepared song | Time | Memory |
|---|---|---|
| sequencing the 20 tracks, no rig holding a gate | 15.4 ms | none |
| the same, a gate in the rig of each track (the notes lane built) | 16.3 ms | 96 KB a track |
| one track's spans, made again when a rig is made | 14.1 us | 32 KB |
| a rig's spans checked against the lane (what `carries()` does) | 11.6 us | none |
| a rig of one gate keyed by that lane, made | 15.8 us | the spans' share |

The lane is built only for the tracks whose rigs hold a gate or a followed
parameter, so a song without them pays nothing. A rig kept across songs
(`carries()`) pays the 12 us check and keeps its spans.

| 1 s of a mono sound, on the song's frames | Time |
|---|---|
| a utility (the baseline) | 209 us |
| a gate keyed by the notes (a note every other eighth) | 242 us |
| a gate keyed by the notes, its range at 0 dB (does nothing, skipped) | 212 us |
| a gate on a threshold | 423 us |

The keyed gate's gain is found a chunk of 256 frames at a time from the
spans, and skipped where it is fully open, so it costs 16 % more than a
utility and nothing where it does nothing; the threshold gate follows the
level a sample at a time and costs twice as much.

### Rig changes

**2026-12-11, several rigs on a track, measured (ADR-0432, ADR-0410 task
17).** Reference machine, `release` preset, 48 kHz in blocks of 512, under
load from other work: `rig change benchmarks`, 100 samples, the mean. Eight
guitars of 200 measures (eight eighth notes a measure), each with four rigs
of an overdrive, an amp and a reverb, alike but for their level. One song
plays each track's first rig throughout; the other changes between the
first three every eight measures (24 changes a track, each track a
sixteenth after the one before); the fourth rig is named by no change.

| Per prepared song | One rig each | Changing between three | Difference |
|---|---|---|---|
| sequenced (the rig lanes built) | 5.7 ms | 5.0 ms | none measured |
| loaded into a player | 1.8 ms | 3.1 ms | the two more rigs a track made |
| private memory of the loaded player | 10.3 MB | 27.0 MB | 1.0 MB a rig, its reverb's lines most |
| 1 s played | 86.4 ms | 92.3 ms | +7 % (+11 % in a second run, 79.4 against 88.2 ms) |

A track prepares only the rigs it plays: the fourth costs nothing. A rig
asleep holds its memory and costs no time; the time added is the rig before
a change ringing on until its reverb's tail ends (the spread of the changing
song's seconds, 17 ms against 7, is that tail landing in some seconds and not
others), and the 64 frames in which both rigs are fed. The predicted cost
counts a track's two dearest rigs, which bounds this.

**2026-12-16, a rig heard before it is chosen (ADR-0441, slice 9).** Same
machine, song and `release` preset, `rig audition benchmarks`, 100 samples, the
mean: the song with a rig on one of the eight guitars, as `songWithRig()` makes
it, then that song prepared as the controller does for an audition.

| Per audition asked | Time | Where |
|---|---|---|
| `songWithRig()` of the song of 200 measures and eight guitars | 33 us | interface thread; a copy of the song's handles, the measures shared |
| sequence that song | 6.7 ms (5.7 ms in the figures above, a run apart, with the load of the day) | the worker |
| load it into a player | 1.5 ms (1.8 to 3.1 ms the figures above) | the worker, then published |

The audition costs what one edit of the song costs, once, after the 120 ms a
request waits for a newer one; requests that are replaced meanwhile cost
nothing. The song made for an audition is kept for the next load of the same
song (two are kept), so an edit made while it plays is sequenced and loaded,
not copied again. With no audition on nothing is paid: each load, effect
hand-over and knob hold looks at an empty pointer, and the audio thread is
untouched.

### Rigs that come with Ghostnote

**2026-12-12, the six built-in rigs (ADR-0437, ADR-0410 task 20).** Levels:
the same guitar rendered through each rig with its macros at 0.5
(`render-audio`, RMS). Two songs of four notes: the rigs come out within 0.1
dB of each other on the first and 0.75 dB on the second, and 2.9 dB on the
test's low-and-high part (the clean and the acoustic rigs lead, the metal the
rest), against the 2 dB either way the plan asked for. The input level the
track is brought to (ADR-0410, section 12) is the same for all. Since
2026-12-27 their levels are set by loudness, to that of the track without a rig
(ADR-0506).

Cost, predicted from `rig-probe` on the `dev` (unoptimised) build, so an upper
bound a few times the `release` figure, 48 kHz in blocks of 128, one core being
1: clean 0.27, crunch 0.27, lead 0.28, metal 0.28, bass 0.27, acoustic 0.27;
the cabinet's convolution (0.13) and the reverb (0.09) are most of each, an
amp 0.05 to 0.06. All sit well inside the 0.5 budget; `rig-probe` on a
`release` build gives the real figure on any machine.

### Macros and snapshots

**2026-12-11, macros and snapshot changes, measured (ADR-0434, ADR-0410 task
18).** Reference machine, `release` preset, 48 kHz in blocks of 512, under
load from other work: `rig macro benchmarks`, 100 samples, the mean. Eight
guitars of 200 measures, each with one rig of an overdrive, an amp, a reverb
and a utility. One song leaves the rig standing; the other gives it a macro
driving the overdrive's drive and the utility's gain, moved by a lane of a
change every two measures (half of them gradual), a snapshot of the reverb's
mix with the amp switched off and one that sets the macro, and a change of
snapshot every four measures on each track (49 a track, each a sixteenth
after the one before).

| Per prepared song | Standing rig | Macros and snapshots | Difference |
|---|---|---|---|
| sequenced (the lanes worked out) | 5.6 ms | 5.2 ms | none measured |
| loaded into a player | 2.4 ms | 2.2 ms | none measured |
| private memory of the loaded player | 11.3 MB | 12.0 MB | the lanes' points, 0.7 MB for eight tracks |
| 1 s played | 76.6 ms | 88.8 ms | +16 % (a spread of 9 ms against 2) |

The sequencer works the macros and snapshots out once, into the same lanes a
block's own changes make; nothing is held beyond their points. The time added
per second is the lanes' evaluation on the grid of 256 frames for the blocks
that move (a lane costs one lookup a grid block) and the blocks the moving
values keep from sleeping at unity: a utility whose gain moves is not a
pass-through, and the amp's switch crossfades for 64 frames at each flip.

### Block costs measured on the audio thread

**2026-12-12, what timing a rig's blocks costs (ADR-0410 section 12, task
22).** Reference machine, `release` preset, 48 kHz in blocks of 128:
`rig blocks measured`, the best of seven runs of 10 s of sound through one
rig, its blocks not timed, timed, and not timed again.

| Rig | Off | On | Off again |
|---|---|---|---|
| heavy: overdrive, amp, equaliser, delay, reverb | 95.86 ms | 96.40 ms (+0.6 %) | 95.85 ms |
| light: utility, volume, utility | 0.59 ms | 0.62 ms (+5.9 %) | 0.59 ms |

On, the cost is two readings of the steady clock a block it runs and a
reading through the ring every 50 ms: about 0.03 ms for 10 s of sound,
whatever the blocks, so it weighs only on a rig that costs almost nothing.
Off, a rig pays one relaxed atomic load a block and its chains a pointer's
test an effect run: not measurable. The same run of the eight-guitar
benchmarks on the branch (kept block state and the timing both in) plays as
recorded above: 1 s of eight guitars through a standing rig each in
76.3 ms (76.6 ms recorded), through one rig each in 76.5 ms, with macros
and snapshots in 87.8 ms (88.8 ms). Songs without macros did not get
slower; the 15 % those benchmarks show is what the macros' lanes and the
blocks they keep awake cost.

## MIDI export as it sounds

**2026-12-16, the notes playback plays, written as a file (ADR-0440).**
Reference machine, `release` preset, `ghostnote_benchmarks "MIDI benchmarks"`
(30 samples, mean ± standard deviation) on the large song (20 guitars x 500
measures, eight beats of two notes: 160 000 notes, a 1.2 MB file), and the
CLI on the large and the huge song (1500 measures, 360 000 notes) measured
with `scripts/usage.py`'s `measure()`: median of three runs, wall s, CPU s,
peak working set / peak private MiB.

| What | As written | As it sounds |
|---|---|---|
| Export the large song, its notes made | 27.3 ms ± 2.1 (50.8 ms on one thread) | 10.4 ms ± 3.6 (27.4 ms on one thread) |
| Make its notes: sequence the song, copy the notes | none | 24.6 ms ± 1.1 |
| Export, sequence included | 27.3 ms | 36.3 ms ± 2.3 |
| CLI: export the large song (121k notes) | 0.13, 0.20; 68 / 71 | 0.15, 0.39; 73 / 71 |
| CLI: export the huge song | 0.30, 0.66; 168 / 190 | 0.33, 0.94; 195 / 191 |

As written, the export first builds the song's sounding notes (10 ms) and
places each in the played measures with exact fractions; as it sounds, it
takes the notes the sequence has already placed, in seconds, and finds each
one's tick by one binary search over the played measures and one inverse of
the tempo map (`TempoMap::wholesInto()`), so the file's own part is a third of
the time. The sequence is what costs: it is the work playback and the audio
render do anyway, 24.6 ms here, and the export through the CLI or the app
makes it once, before the file, and lets it go first. The copy of the notes is
24 bytes each (3.8 MB for the large song, 8.6 MB for the huge one) and an
index of 4 bytes each is made to hand each track its notes; peak private
memory of the huge song's export is within a MiB of the export as written
(191 against 190: the sequence is gone before the file's buffers are made),
the working set 27 MiB higher, the sequence's pages not yet given back.
The export as written is unchanged: the hashes of sixteen files made before
this change are held by a test, and the sequencer's code is as it was, so
rendered audio and its benchmarks are the same.

## MIDI export as it sounds, a channel a string

**2026-12-16, each string's pitch bend from playback's own pitch events
(ADR-0443).** Reference machine, `release` preset, `ghostnote_benchmarks
"MIDI benchmarks\, a channel a string"` (30 samples, mean) and the CLI measured
with `scripts/usage.py`'s `measure()` (median of three runs: wall s, CPU s, peak
private MiB). The song is the two-guitar one of that benchmark: 2 guitars x 5000
measures, 160 000 notes, and in every measure a whole-tone bend, a wide vibrato
and a slide off the strings, 160 000 pitch events: far more bending than a song
has, so the costs below are an upper bound.

| What | As written, strings | As it sounds, strings |
|---|---|---|
| Export, its notes (and pitch events) made | 89.1 ms (112.0 on one thread) | 110.6 ms (146.7 on one thread) |
| Make the notes and pitch events | none | 66.7 ms (sequence keeping the pitch events, copy them) |
| Export, sequence included | 89.1 ms | 177.3 ms |
| File | 4 230 472 bytes | 7 430 320 bytes |
| CLI: wall, CPU, peak private | 0.19 s, 0.25 s, 110 MiB | 0.27 s, 0.39 s, 176 MiB |
| CLI without strings, for reference | 0.15 s, 0.17 s, 82 MiB (as written) | 0.19 s, 0.27 s, 104 MiB |

- **The file is 1.75 times larger.** The export as written steps a bend each
  128th note; as it sounds, a move is written at most 10 cents a step and no
  step nearer than 5 ms to the next, which for this song is about 12 bends for
  each pitch event (a vibrato quarter-cycle 4 to 5, a slide off the strings 40).
  Those steps are what the ear needs: a bend heard as a step would be one over
  10 cents or one a straight line cannot take in 5 ms, which is the MIDI
  controller rate. A line is written exactly at its ends, a bend equal to the
  one before is not written, and each string sets the narrowest range its
  bends need (RPN 0, 2 to 24 semitones), which is also the finest.
- **Time and memory grow with the events written, not with the song**: the
  extra 66 MiB of the CLI go with the file's extra million or so events, at 48
  bytes each in `MidiEvent` (a 32-byte `std::string` payload that a channel
  message never uses) and 16 bytes each in the edges that are sorted first. A
  song that bends as songs do, a few bends a measure, writes far fewer.
  Shrinking `MidiEvent` would help the three MIDI exports alike: left for a
  change of its own.
- **The pitch events are kept only when asked** (`SequenceOptions::keepPitch`):
  24 bytes for each (3.8 MB here), copied once for `performedPitch()` and let
  go with the sequence before the file is made, in the CLI and the app. A sequence
  made without the option is made as before, so playback and its benchmarks do
  not change.
- **Nothing else moved**: the large song's export as written and as it sounds
  (26.3 ms, 33.8 ms with its sequence) are as in the section above, and the
  hashes of sixteen files made as written and fourteen made as it sounds
  before this change are held by tests.

## MIDI export as it sounds, techniques

**2026-12-16, palm mutes, dead notes and harmonics as the keyswitches of a
library or General MIDI's programs (ADR-0445).** Reference machine, `release`
preset, `ghostnote_benchmarks "MIDI benchmarks\, a channel a string"` (100
samples, mean) on the two-guitar song of that section with, besides its bends,
vibratos and slides, a palm mute on the second beat of every measure, a harmonic
on the fifth and a dead note on the sixth: 60 000 of its 160 000 notes carry a
technique, and every one of them changes the sound (an upper bound: songs have
runs of the same technique, which write one switch). Each guitar played through
a library with the four switches, or none (programs).

| What (performance made) | Time | File |
|---|---|---|
| One channel, programs | 35.4 ms | 1 320 156 bytes |
| One channel, keyswitches | 38.7 ms | 1 500 156 bytes |
| A channel a string, programs | 132.9 ms | 7 670 320 bytes |
| A channel a string, keyswitches | 137.8 ms | 8 130 320 bytes |
| The same song with no technique, a channel a string | 112.4 ms | 7 430 320 bytes |

- **A switch costs a note's two events and the walk past them**: against
  programs, the 60 000 keyswitches add 180 000 bytes to the one-channel file and
  460 000 to the string one (a chord's strings each on a channel of their own
  each need the switch); against no technique at all, the programs add 240 000
  bytes to the string file. A song with no technique does what it did: the hash
  tests of the files written as written (16) and as it sounds (14) are held,
  but for the three corpus files that have palm mutes, harmonics or dead notes,
  whose as-it-sounds hashes were made again.
- **The cost is the events, not the song**: a channel a string takes 20 ms more
  than the same song with no technique (112.4 to 132.9 ms) with programs and 25
  ms more with keyswitches, a technique on 3 notes in 8. A song with no
  technique spends none of it: the articulator is made only for a track whose
  notes carry one the file writes, and the walk over its edges gains one branch.
- **Memory**: `PerformedNote` is 24 bytes as before (the technique takes the
  byte the touch flag had), `PlayedNote` stays 64 bytes (`bass` fits its
  padding), `StringEdge` stays 16 bytes. The extra memory is the switch events,
  48 bytes each in `MidiEvent`: about 5.8 MB for the 120 000 events of the
  one-channel file, let go with the file's buffers. Peak memory of the CLI and
  the app was not measured apart.
- **Nothing else moved**: the sequence made for it (71.1 ms against 66.7 ms
  above, and the written export 93.8 ms against 89.1 ms, so the machine ran
  about 5 % slower in this run) and the export with no technique (112.4 ms
  against 110.6 ms) are within the run's noise.
- **`MidiEvent` is left at 48 bytes** (32 of them a `std::string` that a
  channel message never uses): the payload is read by the SMF reader and writer,
  the importer and the tests, so a smaller event is a change of its own with its
  own measurement, and is not part of this one.

## A rig's knob held while it is dragged

**2026-12-16, a hold over the lanes (ADR-0441, pull request 5).** Reference
machine, `release` preset, `ghostnote_benchmarks "rig macro benchmarks"`,
before and after the change run in turns: the median of eight runs of 30
samples each.

| What | Before | After |
|---|---|---|
| 1 s of 8 guitars through a standing rig each | 75.6 ms | 76.0 ms |
| 1 s of them with macros and a snapshot change every 4 measures | 89.3 ms | 89.5 ms |
| the same, the macro of one guitar held by a hand | | 87.2 ms |
| the same, that macro dragged, a step every block of 512 frames | | 86.2 ms |
| `Player::previewRig()`, a macro of two parameters (control thread) | | 140 ns |

- **Nothing measurable while no hand is there**: the runs of one build differ
  by more than the two builds do. A block reads the holds only when its
  version moved, and a step of a lane asks one flag of the audio thread's own.
- **A hold costs no more than the lane it covers**: it is one atomic read at
  that step in place of the lane's value.
- **Memory**: eight bytes a parameter of each block prepared.

## The Rig tab

**2026-12-16, the tab, its strip and an open block (ADR-0441, pull request
13).** Reference machine, the `dev` preset (Debug, which slows QML and
painting alike; a release build is several times faster), offscreen, in the
smoke run's window: 15 runs of the smoke test on a new song, each timing the
first opening in a fresh process, the median of the 15; memory is the change
in private bytes over the same span, which a collector elsewhere in the
process moves by a few MiB either way, so it is only an order of magnitude.

| Measured | Time | Memory |
|---|---|---|
| the tab opened with the Crunch rig chosen: the rig loaded, the strip made and a frame drawn | 302 ms (259 to 406) | about 0.7 MiB |
| a block's full view opened under the strip (the cabinet's) | 60 ms (40 to 86) | about 0.8 MiB |

- **The 302 ms are mostly the rig, not the tab**: choosing the rig loads
  Crunch's cabinets and prepares the song again; the strip and its four cards
  in view are made in the rest. A card costs what one of the Effects tab's
  does (the same `EffectCard`).
- **Nothing is paid while the tab is closed.** The panel's `Loader`, the
  strip, its menus and the open view are made only when the tab shows or a
  menu opens, and the five section models only when the strip first asks for
  them. What the window keeps is the editor's rows, one per block of the rig in
  force (kind, name and two flags, as the Effects tab keeps one per effect),
  read again on an edit, a caret on another track or a measure of another rig;
  with no strip made, the strip is not laid out.
- **A knob dragged costs the document one call and the audio thread what the
  hold costs** (the section above): the editor hands `previewRig()` a store
  and keeps the knobs held in a vector of at most a few entries, which it lets
  go of after the edit, on Escape, when the view closes, when the rig shown
  changes and when it goes.

**2026-12-16, the macros and the snapshots (ADR-0441, pull request 14).** The
same machine, preset and window as above; 12 runs of the smoke test, the time
from choosing the Crunch rig to the row of snapshots, the four macro knobs and
the trim knob being on screen and the step seeing them (its polling is part of
it), and the change in private bytes over the same span.

| Measured | Time | Memory |
|---|---|---|
| the tab opened with the Crunch rig chosen, now with the row of snapshots, four macro knobs and the trim knob | 495 ms (420 to 559) | within plus or minus 3 MiB of noise in either direction, about 0.3 MiB expected |

- **The 190 ms over the 302 ms of the first slice are not all this slice's**:
  the two measure to different points (the first, the strip drawn; this, the
  strip, the row and the macros found by a step that polls), and the machine
  was shared with other builds. What the slice adds when the tab opens is one
  `RigSnapshots` (a row of chips, a `Flow`), one `RigMacros` (four compact
  knobs) and a knob in the Input section where a card stood: some twenty items.
- **Nothing is made while the tab is closed.** The row and the macros are
  `Loader`s that are active only while the track has a rig, inside the tab's
  own `Loader`; the snapshot's menu and its rename box, and a knob's menu, are
  made when first asked for. The smoke test's closed-panel step still sees no
  meter asking for a point.
- **The editor keeps one more copy of the rig shown**, `view_`: the rig with
  the values of the snapshot and of the macros substituted, which the cards and
  knobs read. It is a copy of one rig (a few KiB: at most 24 blocks and 8
  snapshots), made again on a caret move, an edit or a change of the pick, as
  the rows were; no pass over the song is added. A knob dragged while a
  snapshot is heard in place asks the audio for a rig again at most every 120 ms
  (the audition's own wait), and a rig that is the one already heard asks for
  nothing.

**2026-12-16, the board's layout and cables (ADR-0441, pull request 19).**
Reference machine, the `release` preset, `ghostnote.py bench -- "[rigview]"`
(`tests/app/bench_rig_board.cpp`; Catch2, 100 samples, mean): a rig of 8
blocks (a split into two paths and their mix, a gate, a drive, the amp and
a cabinet; 10 cables) and the largest the model allows, 24 blocks in four
paths (28 cables), over a mono sound so that some cables are stereo and one
narrows.

| Measured | 8 blocks | 24 blocks | Budget (24) |
|---|---|---|---|
| lay out and route the cables (`rigBoardLayout()`, `routeCables()`) | 3.4 µs | 11.4 µs | 50 µs |
| write the cables' vertices (`writeCableVertices()`) | 5.8 µs | 10.8 µs | |
| a frame of a drag: the same vertices again, one cable following the pointer | 6.3 µs | 11.2 µs | 2 ms with the frame |
| what is under a point (`boardHit()`) | 0.5 µs | 1.4 µs | |
| the cables' vertices | 496, 5.8 KiB | 1480, 17.3 KiB | |

- **The layout and the routes fit a fifth of the budget**: a handful of small
  vectors (nodes, cables, neighbours, links, widths from `rigWidths()`), no
  search over the song, a cell compared by a linear scan of at most 26 nodes.
- **A drag allocates nothing once the buffer has its size**: the vertices are
  written into the caller's vector, cleared and refilled in place; the test
  `a drag changes the vertices and allocates nothing` checks that its data
  pointer and capacity stand through 50 frames. A cable that is level is two
  points, one that changes row 10 to 18; a line is 6 vertices a point and 4
  to join its three strips, stereo cables two lines, `cableVertexBound()` is
  the most for a buffer to reserve (5040 for the largest rig, 59 KiB).
- **Memory**: a board of 24 blocks is about 5 KiB of nodes, cables, neighbours and
  links (counted from the sizes of the structures, not measured), the routes
  1 KiB and the vertices 17 KiB, all freed with the tab.


**2026-12-16, the board (ADR-0441, section 6, slice 20).** The `release`
preset on the reference machine, offscreen, in the smoke run's window: the
Rig tab closed and opened again 20 times with the rig on the face measured
(the first opening, then the median of the 17 after three to warm the caches),
from the opening to the first frame drawn, with the items under the face and
the change in private bytes over the same span (a collector elsewhere in the
process moves it by a fraction of a MiB either way).

| Measured | Budget | First | Median (range) | Items | Memory |
|---|---|---|---|---|---|
| the board, 8 blocks (a split and two paths) | 12 ms, 2 MiB | 7.6 ms | 6.9 ms (6.0 to 8.3) | 103 | +0.08 MiB |
| the board, 24 blocks | 30 ms, 4 MiB | 7.3 ms | 7.0 ms (6.5 to 8.0) | 247 | +0.13 MiB |
| the strip, the same 8 blocks | 16 ms, 3 MiB | 11.2 ms | 11.7 ms (8.0 to 15.2) | 475 | +0.27 MiB |
| the strip, 24 blocks (not budgeted) | | 53.8 ms | 56.8 ms (36.1 to 67.2) | 1790 | +1.42 MiB |

- **The board costs about ten items a card, the strip about sixty**: a board
  card is a rectangle, an icon, a name, a state line and a switch; the strip's
  is the Effects tab's card with its knobs. The board's cost is flat from 8 to
  24 blocks within the noise; the strip's grows with the blocks.
- **Both are inside their budgets**, the strip's too, so the macros, the row
  of snapshots and the menus did not need to be made on demand: they were
  already behind `Loader`s and menus made when first asked for. The Debug
  figures of the earlier slices (302 to 495 ms) are the preset's, not the
  tab's.
- **An edit that keeps a block moves nothing but its row**: the model keys its
  rows by block, the layout and the routes are made again only after the rig is
  read again, and the cables' one geometry node is made once and only its
  vertices are written over (allocated again only when their number changes).
  Nothing of the board exists while the tab is closed or the strip is shown.

**2026-12-20, the board while it is closed and while it plays (ADR-0441,
section 6).** The question was whether a rig's board costs anything while the
Rig tab is closed and playback runs, or while it is open and nothing changes.
Counted in the smoke run's real window (`app.smoke`, offscreen, the built-in
"crunch" rig on the first track, the board opened, left for 500 ms, then the
tab closed), not timed: these are counts of what exists and what is asked,
the same in any build preset; no audio device opens in that run, so playback
itself was not running, and what playback could touch was read from the code
instead (below).

| State | Items | Board models, drags, cable items | Cable vertices written in 500 ms | Meter points asked |
|---|---|---|---|---|
| the board open, nothing changing | 363 | not counted | 0 | 0 |
| the Rig tab closed (another tab shown) | 0 | 0, 0, 0 | | 0 |

- **Closed, nothing is made**: the Rig tab's loader is inactive unless the tab
  shows, and the board's loader inside it only in board mode, so the items, the
  board's model, its drag and its cables are made on opening and freed on
  closing; the smoke step fails if any survives.
- **Playback has nothing to touch**: no file of the board (`RigBoard.qml`, its
  cards, `RigBoardModel`, `RigBoardDrag`, `RigCablesItem`) reads the player's
  position, the transport or the meter hub; the board shows the rig's blocks
  and cables, which change only when the rig is edited. The one place that
  named the meters, an unused `meters` property of `RigBoard.qml` and the
  binding that filled it, is removed, so the board no longer implies it
  shows a meter. Its only timer runs while a card is dragged to the edge.
- **Open and idle, it writes nothing**: the cables' node is made once and its
  vertices are written only when the rig is read again or a drag moves; 0
  writes in 500 ms, and no meter point asked.
- **Not measured**: the time of a frame with the board open or closed under
  playback (nothing there to time: no repaint is requested), and the release
  preset.

## Loading a capture and a response (ADR-0441, section 7)

A file the player gives is read, hashed (SHA-256), checked and described on one
worker; the interface thread receives the ready asset and makes the edit. Dev
build (Debug, offscreen), the largest file each kind may be (8 MiB), five runs,
`ghostnote_app_tests "[files]"`:

| | On the worker | On the interface thread |
|---|---|---|
| An 8 MiB response (mono float WAV): read, hash, check | 0.85 to 1.2 s | 1.7 ms (the edit and the view's refresh) |
| Describing it again for its curve (46 points) | 0.9 s | none |
| An 8 MiB capture: read, hash, check it can play, describe | 2.2 to 3.0 s | 4.5 to 8 ms |

These are Debug figures; the release preset was not measured. The size a
capture plays costs a pass over the song's rigs, which reads a cabinet's
response again when no player holds it (about 0.4 s in this build, with no
player); the window works it out again only when what it reads changes, and
the player's cache answers it in the app. Nothing is made, read or kept while
no capture or cabinet block is open.

## The browser of rigs

Reference machine, the `release` preset, `ghostnote.py bench -- "[rigbrowser]"`
(`tests/app/bench_rig_browser.cpp`, hidden from the default run): the browser
made on a folder of 200 rigs of the player's, its list filled (the six of
Ghostnote and the player's own, joined), without a window. ADR-0441, section 9,
gives it 16 ms to open with 200 rigs, no rig file opened and 2 MiB.

What took the time at first (the 126 ms and 101 ms recorded with the browser):
the rows came only when the library's worker had looked at the 200 files in the
folder (20 ms, the folder read and 200 stats, after the worker started), and
the costs came after a second worker opened every one of the 200 rig files to
work out its cost (about 85 ms, 0.4 ms a file) at each opening. The interface's
thread was held 5.9 ms at the longest.

| 200 rigs of the player's | rows shown | library listed | costs worked out | longest hold of the interface | held | rig files opened to cost |
|---|---:|---:|---:|---:|---:|---:|
| before, index and keys not kept | 47.8 ms | 47.8 ms | 134.1 ms | 5.9 ms | 220 KiB | 200 |
| before, index kept | 20.9 ms | 20.9 ms | 106.1 ms | 5.5 ms | 364 KiB | 200 |
| after, nothing kept | 42.1 ms | 42.1 ms | 127.3 ms | 4.6 ms | 400 KiB | 200 |
| after, index and keys kept | 8.4 ms | 20.1 ms | 20.1 ms | 8.4 ms | 340 KiB | 0 |

- The index the folder kept is shown at once, read on the interface's thread
  (a few KiB for 200 rigs), and the worker corrects it after: the rows are there in 8 ms,
  within the 16 ms, and what holds the thread longest is that one turn
  (reading the index, 206 rows, the filters).
- The cost of a rig is the sum of its blocks' timings, found by the keys of the
  blocks that cost enough to be timed (a capture, a cabinet, an amp, a reverb,
  a rotary speaker, a multiband, an oversampled compressor). The keys of each
  file are kept in `cost_keys.json` of the library's folder with the file's size
  and date, so that a file is opened to cost it once, on a worker, and never
  while it stays as it is: the costs come back at once at the next opening and
  at each new timing of the app (`AudioController::rigTimings()`), with no file
  opened. A rig with a block not timed yet says so and is never guessed. Another
  sample rate makes other keys and costs the files again.
- Where a part cannot fit: the first listing of a folder with no index (47 ms)
  opens all 200 files to read their names and tags, and the first costing opens
  them again for their blocks (127 ms in all, on workers, the list answering
  meanwhile). It happens once for a file in its life.
- Not measured here: the delegates the view makes for the rows in sight, and
  the window.
- The browser is made when it first opens and gone when it closes; nothing is
  read or kept while it is closed. Reading one rig to hear it takes 0.16 ms.

- The browser is made when it first opens and listed on the library's worker:
  the 100 ms of 200 rigs is the folder read and the index of their files off
  the interface thread; the Rig tab answers while it fills. Nothing is read or
  kept while it is closed: closing frees the model and the rows.
- The player's rigs cost 1.3 KiB each held (name, tags, file, cost and the
  reason a file cannot be read); a rig's blocks are read only to hear it
  (0.15 ms) and to measure its cost once per file size.
- The cost of each rig comes from the timings kept by `rig_costs.txt`, read once
  on opening; a rig with a block not timed yet says so and is never guessed.

**2026-12-16, the multiband's own view (ADR-0450).** Reference machine, `release`
preset, the "[multiband]" benchmarks, one run, a hub with the chain's point
and the master asked, a stereo song playing through the test device.

| Benchmark | Median | Mean | 95th |
|---|---|---|---|
| one hub tick, the chain's point and the master | 40.3 µs | 43.2 µs | 51.4 µs |
| the same and the points before and after the multiband (what the open view asks) | 88.9 µs | 89.6 µs | 103.8 µs |
| the display's four geometry nodes (columns, reductions, gain lines, crossovers) | 0.8 µs | | |

The view costs one more pair of points on the hub while it is open (about
49 µs a tick, a tick every 33 ms) and nothing once it is closed: its Loader is
inactive and its items ask for nothing while hidden. The first open of the
multiband's, the limiter's, the transient shaper's and the utility's views was
not timed or weighed.

**2026-12-16, the board edited with the pointer (ADR-0441, section 6, slice 21).**
The `release` preset on the reference machine, `ghostnote.py bench --
"[rigview]"` (Catch2, 100 samples, mean), the rigs of the layout's table above.
The new row is a whole frame of a block dragged in from the bar: the place it
would take (`dropPlace()`, the nearest cable) and the cables' vertices written
again with that cable lit.

| Measured | 8 blocks | 24 blocks | Budget (24) |
|---|---|---|---|
| a frame of a drag: the same vertices again, one cable following the pointer | 6.6 us | 17.8 us | 2 ms with the frame |
| a frame of a block dragged over the cables: place, lit cable, vertices | 6.7 us | 19.2 us | 2 ms with the frame |
| what is under a point (`boardHit()`) | 0.8 us | 2.4 us | |

- **A frame of a drag is under a hundredth of the budget**: the board's work
  is a hit test and the vertices written over the same buffer; the node, the
  buffer and the cards are not made again (the tests `the cables in a drag's
  hand are written over the same node` and `a block dragged in from the bar
  goes into the cable it is over` count nodes made, vertex writes and the
  changes the model tells its views: none for a frame).
- **The song is asked only when the target changes**: the edit is built as
  the drop would build it and thrown away (one copy of the rig, at most 24
  blocks), once for each cable or card the pointer reaches, never for each
  frame. The bar's chips are made for what it holds (about 40 kinds at most,
  fewer for a category) and its tab is kept as a string of kinds with the
  settings.

**2026-12-17, uncompressed bundled font resources (START-3).** `release` preset
packages (`python scripts/ghostnote.py package`) and `scripts/usage.py` (`--runs 3`,
medians) on the reference machine before and after adding `OPTIONS --no-compress`
to `qt_add_resources(ghostnote_app_qml "fonts" ...)` in `src/app/CMakeLists.txt`:

| Measure | Before | After | Change |
|---|---|---|---|
| `ghostnote.exe` | 25,549,312 B (24.366 MiB) | 26,717,696 B (25.480 MiB) | +1,168,384 B (+1.114 MiB) |
| Stage install (125 files) | 139,568,932 B (133.103 MiB) | 140,737,316 B (134.218 MiB) | +1,168,384 B (+1.114 MiB) |
| Zip (`Ghostnote-0.1.0-windows-x64.zip`) | 76,534,968 B (72.990 MiB) | 76,541,895 B (72.997 MiB) | +6,927 B (+6.8 KiB) |
| `app: large song open and idle` (held private) | 224.2 MiB | 221.5 MiB | -2.7 MiB |
| `app: large song open and idle, lower panel open` (held private) | 234.3 MiB | 227.5 MiB | -6.8 MiB |
| `app: welcome pane, idle` (held private) | 125.4 MiB | 125.7 MiB | +0.3 MiB |

Storing the five font resources (`3,671,559` B raw) uncompressed lets
`ScoreFonts::fromDirectory(":/fonts")` map `Bravura.otf` and the three
`Arimo*.ttf` faces (`2,414,564` B) directly from static binary storage via
`QResource::NoCompression` + `QByteArray::fromRawData()` instead of inflating
private heap copies when painting a score, while adding 6.8 KiB to the
compressed distribution archive.

## Track volume meter comparison (UX-06)

**2026-12-17, separate thin bar vs. meter behind the volume slider.** Measured in
`tests/app/test_ux06_meter_comparison.cpp` (`dev` preset, Windows offscreen Qt
Quick window, real `AudioController` + `MeterHub` + `TrackPeak`) across the four
UX-06 scenarios: minimum UX-04 row height (`rowHeight = 30` px), silence
(`stored = 0.75`), quiet signal at high gain (`stored = 0.85`, `-24 dB` utility
gain yielding `-41.3 dBFS`), and loud clipping signal at low gain (`stored = 0.20`,
`+24 dB` utility gain yielding `+2.8 dBFS` live / `+10.0 dBFS` held peak).

### Visual contrast (WCAG 2.1 luminance ratio)

In the combined `TrackMeterFader`, the stationary `10 × 26` px thumb (`Theme.ink`)
protrudes `2` px above and below the `22` px frame, carries a `2` px
`Theme.surface` halo and `2` px vertical centre slit, and pairs with a separate
`3` px bottom value rail below the `14` px `TrackPeak` track so neither value nor
signal relies on colour alone.

| Theme | Thumb / Halo (`ink` / `surface`) | Unhaloed `ink` / `success` | Unhaloed `ink` / `solo` | Halo / `success` | Halo / `solo` | Halo / `danger` | Clip badge (`tintText` / `danger`) |
|---|---:|---:|---:|---:|---:|---:|---:|
| Ghost Daylight (`ghostnote-light`) | 15.53 | 4.65 | 7.87 | 3.34 | 1.97 | 3.78 | 4.68 |
| Sepia (`sepia`) | 13.92 | 3.02 | 6.46 | 4.62 | 2.15 | 3.52 | 4.59 |
| Ghost Midnight (`ghostnote-dark`) | 11.97 | 1.59 | 1.73 | 7.54 | 6.93 | 3.61 | 4.68 |
| High contrast (`high-contrast`) | 18.42 | 1.74 | 2.05 | 10.57 | 8.97 | 6.09 | 6.94 |

### Pointer precision and geometry

| Variant & Row Height | Width (`volumeWidth`) | Slider hit height | Horizontal travel | Sensitivity | `TrackPeak` height (inner bar) | Clip/reset target |
|---|---:|---:|---:|---:|---:|---:|
| Separate (`TrackFader` + `TrackMeter`), `row = 30` | 70 / 110 / 166 px | 18 px | 60 / 100 / 156 px | 1.67 / 1.00 / 0.64 %/px | 8 px (4 px) | 0 px² (hidden below 36 px) |
| Combined (`TrackMeterFader`), `row = 30` | 70 / 110 / 166 px | 26 px | 40 / 80 / 136 px | 2.50 / 1.25 / 0.74 %/px | 14 px (10 px) | 384 px² (`16 × 24` px) |
| Separate (`TrackFader` + `TrackMeter`), `row = 44` | 70 / 110 / 166 px | 23 px | 60 / 100 / 156 px | 1.67 / 1.00 / 0.64 %/px | 10 px (6 px) | 224 px² (`16 × 14` px) |
| Combined (`TrackMeterFader`), `row = 44` | 70 / 110 / 166 px | 34 px | 40 / 80 / 136 px | 2.50 / 1.25 / 0.74 %/px | 22 px (18 px) | 512 px² (`16 × 32` px) |

### Screen reader output (`AccessibleControls`, `rowHeight = 30`)

- **Separate (`2` Tab stops)**: slider `"Volume 35 %"`, meter `"Level 2.8 dBFS, peak 10.0 dBFS"`. Below `rowHeight = 36`, the reset button is hidden and clipping is not announced in text.
- **Combined (`2` Tab stops)**: slider `"Volume 35 %, level 2.8 dBFS, peak 10.0 dBFS, clipped"`, reset button `"Clipped at 10.0 dBFS, reset peak"`. Zero `AccessibleControls` issues across all tested configurations.

### Frame and update cost (16 visible rows × 300 ticks at 30 Hz, `dev` preset)

| Variant | `QQuickItem`s / row | Instantiate (16 rows) | 300 live ticks (16 rows) | Mean per tick | Hub asks when `active: false` |
|---|---:|---:|---:|---:|---:|
| Separate (`TrackFader` + `TrackMeter`) | 18 | 139.09 ms | 589.34 ms | 1964.5 µs | 0 |
| Combined (`TrackMeterFader`) | 13 | 116.05 ms | 663.70 ms | 2212.3 µs | 0 |

Pure `ChannelPeak` rectangle generation (`MeterShapes`): `4.07 ms` for 10,000 updates (`406.5 ns` per bar).

### Verdict

**Adopt `TrackMeterFader` (meter behind the volume slider) for UX-07.** At the
UX-04 minimum row height (`30` px), it gives a 2.5× taller live bar (`10` px vs
`4` px), a +44% taller slider hit target (`26` px vs `18` px), `11.97:1`–`18.42:1`
thumb-to-halo contrast across all themes, 28% fewer `QQuickItem`s per row, and
preserves an explicit, clickable `"!"` clip indicator and screen-reader clip
announcement that the separate thin bar drops below `36` px. Its `-20` px
horizontal travel cost for the inline `16` px clip badge (`0.74 %/px` vs
`0.64 %/px` at default `166` px width) is minor and covered by `1%` keyboard
stepping and single-click exact `%` entry. UX-07 will preserve `MixerStyle`
stereo L/R and luminous-dot modes when applying this control to `TracksPane` and
`SongPane`.

## Pool contention under 4-core affinity (DESIGN-3)

**2026-12-18, `release` preset (`d937e226`) on Windows 11 10.0.26300 (AMD Ryzen 9 5900X, Direct3D 11 (`windows`)).**
Measured `ghostnote.exe <large.ghost> --size 1280x860 [--track all] [--play] --type-notes 40`
(20 tracks × 500 measures, 120,624 notes; 40 notes typed at 200 ms pace; 3 runs
per scenario, medians reported) unpinned (`0xFFFFFF`), pinned to 4 physical cores
(`0x55`), and pinned to 4 logical CPUs / 2 physical cores (`0xF`) via
`SetProcessAffinityMask`, with live OS thread counts sampled every 10 ms via
`NtQuerySystemInformation`:

| Affinity | Scenario | Peak threads | Notes shown | Key to frame (med / p95 / worst ms) | Key to layout (med / p95 / worst ms) | Audio blocks (med / p99 / worst µs, overruns) |
|---|---|---|---|---|---|---|
| `0xFFFFFF` (24 threads) | one track, idle | 68 | 40 / 40 | 11.5 / 16.6 / 31.9 | 4.6 / 6.9 / 15.4 | - |
| `0xFFFFFF` (24 threads) | one track, playing | 70 | 40 / 40 | 10.9 / 19.5 / 35.2 | 4.3 / 6.9 / 26.9 | 23.2 / 209.1 / 283.0 (2.8 %), 0 |
| `0xFFFFFF` (24 threads) | all tracks, idle | 67 | 40 / 40 | 35.4 / 38.3 / 39.0 | 10.1 / 11.1 / 16.6 | - |
| `0xFFFFFF` (24 threads) | all tracks, playing | 68 | 40 / 40 | 37.4 / 39.4 / 43.7 | 10.4 / 11.7 / 17.4 | 23.2 / 227.2 / 309.0 (3.1 %), 0 |
| `0x55` (4 physical cores) | one track, idle | 68 | 40 / 40 | 17.1 / 22.0 / 86.8 | 4.1 / 9.0 / 69.5 | - |
| `0x55` (4 physical cores) | one track, playing | 70 | 40 / 40 | 18.0 / 23.7 / 88.5 | 4.4 / 9.6 / 72.5 | 22.3 / 159.3 / 193.5 (1.9 %), 0 |
| `0x55` (4 physical cores) | all tracks, idle | 67 | 40 / 40 | 32.6 / 38.3 / 41.6 | 8.3 / 11.0 / 12.7 | - |
| `0x55` (4 physical cores) | all tracks, playing | 68 | 40 / 40 | 32.1 / 39.2 / 44.1 | 8.5 / 9.9 / 19.8 | 23.2 / 163.8 / 214.1 (2.1 %), 0 |
| `0xF` (4 logical CPUs) | one track, idle | 68 | 40 / 40 | 20.6 / 29.6 / 97.3 | 4.0 / 10.5 / 79.1 | - |
| `0xF` (4 logical CPUs) | one track, playing | 70 | 40 / 40 | 20.9 / 29.6 / 93.1 | 4.0 / 10.8 / 80.9 | 22.7 / 207.5 / 275.8 (2.8 %), 0 |
| `0xF` (4 logical CPUs) | all tracks, idle | 67 | 40 / 40 | 41.9 / 46.4 / 50.2 | 10.1 / 11.7 / 16.0 | - |
| `0xF` (4 logical CPUs) | all tracks, playing | 68 | 40 / 40 | 43.7 / 49.7 / 54.7 | 10.3 / 12.6 / 19.0 | 26.8 / 210.2 / 319.1 (3.2 %), 0 |

Audio device in all playing runs: 44,100 Hz, 441 frames (10,000.0 µs budget,
721–745 blocks per run). Unpinned `scripts/usage.py --bin build/release/bin
--only "type 40 notes"` gave the same profile (`10.8 / 18.8 / 34.6 ms` one track
playing, `37.4 / 39.8 / 43.5 ms` all tracks playing, 0 overruns). Across all 36
runs, `layouts` ran 41–42/41–42 (0 skipped, 0 stale) and `sequences` ran 40/40
(0 skipped, 0 stale). `DESIGN-3` is closed with no code change.

## Chat requests (ADR-0452)

Measured on 2026-12-16 by the six offline replays in
`tests/chat/tasks/reply_bytes.json`. Count the UTF-8 bytes of the context
tool's header and song summary once, then the compact replies to the
listed calls. Exclude fixture setup, player text, the fixed instructions
and definitions, transport framing and provider-specific history.
The test rejects a larger reply budget or a different number of calls.

| Task | Calls | Bytes |
|---|---:|---:|
| Write four measures | 1 | 248 |
| Drum fill | 1 | 226 |
| Transpose a section | 2 | 335 |
| Change a tuning | 1 | 256 |
| Explain a passage | 1 | 213 |
| Clear a validation issue | 2 | 424 |

On Windows, the release build of `bench -- "[chat]"` took **293 µs** on
average to return the first page of four measures across all 20 tracks
of the 500-measure song (100 samples, 2026-12-16). The limit is 5 ms.

| Operation | Original | Skip unchanged staves |
|---|---:|---:|
| Read four measures | 296 µs | 293 µs |
| Write one measure and undo directly | 2.08 µs | 2.27 µs |
| Write one measure and undo through the tool | 8.89 ms | 0.59 ms |
| Lay out eight visible measures | 64.1 µs | 60.6 µs |

The original reply validated all 160,000 notes twice. When the meter and
measure count agree, the comparison now skips matching staves in the two
songs. It checks every measure of a changed staff because a tuning or tie
can affect later measures. The edit benchmark includes parsing, staging,
the change summary and handover of the steps. It excludes the window,
transport and network. Preparing a reply still costs more than making the
edit directly.

## SFZ libraries in the release build

**2026-12-18, `release` preset (`RelWithDebInfo`, MSVC 19.44, Windows 11, AMD Ryzen 9 5900X).**
Replaces the 2026-11-26 debug-build measurement (`310 ms`, `177 MB` peak working set on a WAV-only library). Two 64-sample libraries (`16` mono 16-bit WAV, `16` stereo 16-bit WAV, `16` mono 16-bit FLAC, `16` stereo 16-bit FLAC; `10 s` each at `44.1 kHz`) were built with `libsndfile`: Library A (`43.14 MiB` on disk, `112,896,000 B` / `107.7 MiB` decoded mono float32) and Library B (`43.31 MiB` on disk, `1.25x` pitch scale).

### Standalone CLI processes (`ghostnote-cli.exe`, `GetProcessMemoryInfo`)

Each row ran in a fresh OS process (warm OS file cache; medians of 5 runs for `sfz`, 3 runs for `render-audio` on a 4-measure guitar song with `--no-dither`). Peak working set (`PeakWorkingSetSize`) and peak committed bytes (`PeakPagefileUsage`) are recorded separately:

| Scenario | Load time (`loadSeconds`) | Wall / CPU time | Peak working set | Peak committed | Output / diagnostics |
|---|---:|---:|---:|---:|---|
| `sfz` Library A (64 mixed samples) | 49.3 ms (47.9–50.8 ms) | 159.3 / 640.6 ms | 144.0 MiB | 167.2 MiB | `64` samples, `112,896,000 B`, `missing: []` |
| `sfz` Library A + 1 missing sample | 47.8 ms (46.9–57.5 ms) | 155.8 / 625.0 ms | 144.2 MiB | 167.3 MiB | `64` samples, `missing: ["missing_sample.flac"]` |
| `render-audio` 1 track (Library A) | - | 171.1 / 656.2 ms | 148.4 MiB | 169.4 MiB | - |
| `render-audio` 4 tracks sharing Library A | - | 185.3 / 671.9 ms | 147.0 MiB | 169.4 MiB | SHA-256 `6721ef35...5521` (repeat identical) |
| `render-audio` 4 tracks (Library B) | - | 205.9 / 781.2 ms | 133.7 MiB | 140.4 MiB | SHA-256 `82ab3f85...82c8` (distinct audio) |
| `render-audio` 4 tracks (Library A after) | - | 281.9 / 578.1 ms | 143.1 MiB | 168.0 MiB | SHA-256 `6721ef35...5521` (byte-identical) |

### In-process multi-track sharing and library change (`ghostnote_benchmarks`)

Measured via `ghostnote_benchmarks.exe "realistic SFZ library footprint and switching"` (3 rounds, medians reported) using `PROCESS_MEMORY_COUNTERS_EX` (`WorkingSetSize`, `PrivateUsage`, `PeakWorkingSetSize`, `PeakPagefileUsage`):

| Step | Load time | Working set | Peak working set | Committed (`PrivateUsage`) | Peak committed |
|---|---:|---:|---:|---:|---:|
| Baseline process | - | 7.4 MiB | - | 2.5 MiB | - |
| Open Library A (`43.2 MiB` files, `107.7 MiB` mono floats) | 46.7 ms (42.8–65.1 ms) | 116.4 MiB | 143.8 MiB | 115.3 MiB | 162.5 MiB |
| Attach `Player` to 1 guitar track | - | 116.9 MiB | - | 115.4 MiB | - |
| Attach `Player` to 4 guitar tracks sharing Library A | - | 117.0 MiB | - | 115.5 MiB | - |
| Switch `Player` to Library B and release Library A (`tidy()`) | 51.2 ms (43.3–67.9 ms) | 118.7 MiB | - | 116.9 MiB | - |
| Switch `Player` back to Library A and release Library B (`tidy()`) | 50.8 ms (42.9–70.5 ms) | 120.3 MiB | 255.5 MiB | 118.7 MiB | 283.4 MiB |
| Open Library A with 1 missing sample (`missing_sample.flac`) | 47.7 ms (42.4–52.7 ms) | - | - | - | - |

- **Multi-track sharing**: scaling from `1` track to `4` tracks sharing `SfzBank` adds `+0.1 MiB` working set / `+0.1 MiB` committed in `Player`, and `0.0 MiB` peak committed in `ghostnote-cli render-audio` (`169.4 MiB` for both), confirming `SfzData` is shared rather than duplicated per track.
- **Missing sample handling**: adding an absent region (`missing_sample.flac`) preserves load time (`47.7–47.8 ms`) and memory footprint (`144.2 / 167.3 MiB`), loads all `64` valid samples, and lists only the missing path in `missingSamples()`.
- **Library change and render determinism**: opening the replacement bank before retiring the old one briefly holds both banks during the swap (`255.5 MiB` peak working set, `283.4 MiB` peak committed) and settles back to a single-library footprint (`118.7`–`120.3 MiB` working set, `116.9`–`118.7 MiB` committed) once `Player::tidy()` retires the previous `Loaded` state and `weak_ptr<const SfzBank>` expires. `OfflineRenderer` output before and after switching (`Library A -> Library B -> Library A`) is sample-for-sample identical in `bench_audio.cpp` (`REQUIRE(renderAfter == renderBefore)`) and byte-for-byte identical in `ghostnote-cli render-audio --no-dither`.

## `threadsFor` threshold scaling (CORE-4)

**2026-12-18, `release` preset on Windows 11 (AMD Ryzen 9 5900X, 24 threads).**
Measured `ghostnote_benchmarks.exe "[core4]"` (5 rounds per scenario, medians of
wall time via `std::chrono::steady_clock` and process CPU time across all
threads via `GetProcessTimes`) at `1x`, `2x`, and `8x` of each call site's
`parallelFrom` threshold, comparing baseline `threadsFor` against the proposed
`std::min(cores, 1 + work / parallelFrom)` scaling:

| Scenario | Baseline wall / CPU (ms) | Scaled wall / CPU (ms) | Wall change |
|---|---:|---:|---:|
| Empty jobs: `page_layout` `1x`/`2x`/`8x` (`48`/`96`/`384`) | 0.033 / 0.155, 0.033 / 0.158, 0.042 / 0.319 | 0.003 / 0.009, 0.004 / 0.016, 0.016 / 0.108 | -91 %, -88 %, -62 % |
| Empty jobs: `perf` `1x`/`2x`/`8x` (`4096`/`8192`/`32768`, 80 jobs) | 0.033 / 0.166, 0.033 / 0.166, 0.033 / 0.181 | 0.003 / 0.009, 0.004 / 0.017, 0.008 / 0.083 | -91 %, -88 %, -76 % |
| Empty jobs: `seq/io` `1x`/`2x`/`8x` (`20k`/`40k`/`160k`, 20 jobs) | 0.010 / 0.131, 0.011 / 0.133, 0.010 / 0.133 | 0.002 / 0.008, 0.004 / 0.019, 0.007 / 0.066 | -80 %, -64 %, -30 % |
| `soundingNotes` `1x`/`2x`/`8x`/`500m` (`20×52`/`103`/`410`/`500`) | 1.341 / 5.78, 2.974 / 15.37, 11.293 / 50.00, 12.420 / 60.94 | 1.445 / 2.03, 3.830 / 6.51, 13.414 / 40.63, 15.706 / 47.66 | +8 %, +29 %, +19 %, +26 % |
| `Sequence` `1x`/`2x`/`8x` (`20×63`/`125`/`500` measures) | 4.473 / 18.75, 7.535 / 23.83, 27.296 / 169.79 | 5.471 / 8.59, 10.851 / 22.66, 31.360 / 106.25 | +22 %, +44 %, +15 % |
| `layoutPages` 1 track `1x`/`2x`/`8x`/`500m` (`48`/`96`/`384`/`500`) | 0.707 / 2.58, 1.009 / 5.86, 2.341 / 31.25, 2.815 / 28.91 | 1.037 / 1.88, 1.444 / 3.65, 2.925 / 19.06, 3.549 / 28.91 | +47 %, +43 %, +25 %, +26 % |
| `layoutPages` 20 tracks `1x`/`2x`/`8x`/`500m` (`48`/`96`/`384`/`500`) | 7.050 / 30.47, 11.582 / 70.63, 22.352 / 290.63, 26.613 / 378.91 | 13.039 / 24.22, 17.918 / 47.50, 33.342 / 245.31, 34.612 / 330.08 | +85 %, +55 %, +49 %, +30 % |
| `exportMusicXml` `1x`/`2x`/`8x`/`500m` (`20×42`/`84`/`334`/`500`) | 8.151 / 109.90, 14.559 / 165.63, 70.988 / 653.13, 112.882 / 1062.50 | 15.919 / 41.67, 28.881 / 110.42, 78.394 / 593.75, 114.917 / 1093.75 | +95 %, +98 %, +10 %, +2 % |
| `exportMidi` `1x`/`2x`/`8x` (`20×63`/`125`/`500`) | 3.116 / 9.38, 6.110 / 34.38, 24.049 / 158.20 | 5.364 / 8.98, 9.284 / 21.25, 31.524 / 126.95 | +72 %, +52 %, +31 % |
| `importMidi` `1x`/`2x`/`8x` (`20×63`/`125`/`500`) | 5.621 / 44.14, 11.737 / 93.13, 46.529 / 326.17 | 19.934 / 35.55, 31.190 / 78.13, 71.315 / 320.31 | +255 %, +166 %, +53 % |
| `toPdf` compressed (21 pages, `parallelFrom = 2`, `work == jobs`) | 5.537 / 72.66 | 7.087 / 65.63 | +28 % |
| `OfflineRenderer` 2 s (`48000`-frame blocks) | 5.643 / 45.63 | 6.234 / 43.75 | +10 % |
| `OfflineRenderer` 1 s (`512`-frame blocks) | 7.446 / 41.02 | 13.695 / 23.05 | +84 % |

`"run 64 empty jobs on every core"` baseline in the same run: `39.1 µs` mean
(`17.0 µs` std dev). Because existing `parallelFrom` thresholds already keep
parallel calls well above the `11–39 µs` pool dispatch cost, scaling threads
with `1 + work / parallelFrom` trades away parallelism on real work and slows
down all 27 measured call-site scenarios in wall time (`+2 %` to `+255 %`),
including `work == jobs` sites (`toPdf`, audio stems, SFZ loading) where
`1 + work / 2` halves available threads. `threadsFor` is kept unchanged and
`CORE-4` is closed.

## Real-device playback

**2026-12-18, `release` preset (base `33a2d41b`, MSVC 19.44, Windows 11 10.0.26300, AMD Ryzen 9 5900X).**
Measured on the real default output device `Windows Audio / OUT 1-2 (2- BEHRINGER UMC 404HD 192k) @ 44100 Hz, 441 samples` (`10,000.0 µs` block budget, driver-reported output latency `441` frames / `10.0 ms`).
Runs executed sequentially through the shared machine slot so no concurrent compilation competed with the audio callback.

Workload: a 20-track × 500-measure guitar song (`120,624` notes, `338,895 B` `.ghost`, derived from `scripts/usage.py`'s `write_song()` with GM program 26 / 0-based `25` Steel String Guitar set on every track so all 20 tracks route through the selected engine). Sound banks:

- **Built-in synthesizer**
- **SoundFont**: `MuseScore_General.sf3` (`309` presets; verified via `--smoke-test` printing `sound: MuseScore_General`)
- **SFZ library**: `FreePats Clean Guitar.sfz` (`13` regions, `13` FLAC samples, `21,704,972 B` decoded mono, `0` missing, `17.3 ms` load; verified via `--smoke-test` printing `sfz: guitars FreePats Clean Guitar, basses none` and `FreePats Clean Guitar` on all 20 tracks)

### Time from first Play to first sample out (`ghostnote-cli play --seconds 8 --json`, 3 runs each)

`firstSample` measures steady-clock elapsed time from `SystemAudio::markPlayRequested()` (immediately before `player.play()` and `system.setSource(&player)`) until the real audio callback writes the first non-zero sample into the device output buffer:

| Engine | First Play → first sample (med, range) | Wait frames | Device latency | Blocks / run | Median / p99 / worst callback (µs) | Max worst (% budget) | Overruns | Peak WS / commit (MiB) |
|---|---|---:|---|---:|---|---:|---:|---:|
| Built-in synth | `6.46 ms` (`6.28–8.67 ms`) | `0` | `441` fr (`10.0 ms`) | `814–816` | `89.9 / 186.6 / 245.8` (`228.8–286.1`) | `286.1 µs` (`2.9 %`) | `0` (all 3) | `73.5 / 71.3` |
| SoundFont (`MuseScore_General.sf3`) | `4.12 ms` (`1.12–5.10 ms`) | `1` | `441` fr (`10.0 ms`) | `850–852` | `326.2 / 567.4 / 635.6` (`614.9–7471.3`) | `7471.3 µs` (`74.7 %`) | `0` (all 3) | `109.5 / 104.9` |
| SFZ (`FreePats Clean Guitar.sfz`) | `7.30 ms` (`7.26–7.33 ms`) | `0` | `441` fr (`10.0 ms`) | `850–851` | `1193.2 / 1446.0 / 1540.6` (`1443.4–8459.2`) | `8459.2 µs` (`84.6 %`) | `0` (all 3) | `94.6 / 88.9` |

Two single-run spikes occurred on run 1 of SoundFont (`7471.3 µs`, `74.7 %`) and run 1 of SFZ (`8459.2 µs`, `84.6 %`); runs 2 and 3 stayed at `614.9–635.6 µs` (`6.1–6.4 %`) and `1443.4–1540.6 µs` (`14.4–15.4 %`). Every callback across all 9 runs finished inside the `10,000.0 µs` budget with `0` overruns.

### Desktop app idle and while editing (`ghostnote.exe --size 1280x860 --play`, 3 runs each)

Idle runs used `--hold 10`; editing runs used `--type-notes 40` (40 notes typed at 200 ms pace; every run reported `40 / 40` notes shown, `layouts: 41 asked, 41 run`, `sequences: 40 asked, 40 run`, `0` skipped, `0` stale):

| Engine | Mode | Blocks / run | Median / p99 / worst callback (µs, range) | Max worst (% budget) | Overruns | Peak WS / commit (MiB) |
|---|---|---:|---|---:|---:|---:|
| Built-in synth | Idle (`--hold 10`) | `940–950` | `89.3 / 196.0 / 269.4` (`261.9–325.7`) | `325.7 µs` (`3.3 %`) | `0` (all 3) | `292.1 / 268.0` |
| Built-in synth | Editing (`--type-notes 40`) | `733–750` | `20.4 / 154.7 / 245.1` (`172.8–317.2`) | `317.2 µs` (`3.2 %`) | `0` (all 3) | `336.0 / 331.1` |
| SoundFont (`MuseScore_General.sf3`) | Idle (`--hold 10`) | `940–942` | `328.5 / 595.2 / 641.2` (`633.6–677.6`) | `677.6 µs` (`6.8 %`) | `0` (all 3) | `303.3 / 299.4` |
| SoundFont (`MuseScore_General.sf3`) | Editing (`--type-notes 40`) | `737–740` | `58.8 / 345.7 / 683.7` (`620.3–935.0`) | `935.0 µs` (`9.3 %`) | `0` (all 3) | `384.7 / 385.5` |
| SFZ (`FreePats Clean Guitar.sfz`) | Idle (`--hold 10`) | `944–948` | `1127.9 / 1393.4 / 1446.8` (`1428.3–1542.4`) | `1542.4 µs` (`15.4 %`) | `0` (all 3) | `312.4 / 289.8` |
| SFZ (`FreePats Clean Guitar.sfz`) | Editing (`--type-notes 40`) | `720–737` | `20.8 / 364.0 / 506.5` (`443.0–536.9`) | `536.9 µs` (`5.4 %`) | `0` (all 3) | `351.3 / 347.9` |

Notes and limits:

- **Key-to-frame / key-to-layout during editing**: medians were `10.3–11.4 ms` / `4.1–4.4 ms` (built-in), `10.6–12.7 ms` / `4.1–4.3 ms` (SoundFont), and `10.7–12.3 ms` / `4.5 ms` (SFZ); worst key-to-frame was `37.3 ms` (built-in), `86.7 ms` (SoundFont), and `89.6 ms` (SFZ).
- **Sustained vs editing medians**: median callback times were lower under `--type-notes 40` than under `--hold 10` while `sequences: 40 asked, 40 run` replaced the playing sequence every ~200 ms; sustained-polyphony cost is captured by the idle rows and edit-reload contention by the editing rows.
- **Grand Piano SoundFont reference**: in a preliminary pass on the unmodified `usage.py` song (which omits `<midi-program>` and imports all 20 tracks as Grand Piano), `MuseScore_General.sf3` stayed heavier (`1452.7–1479.3 µs` median, `2515.5–3363.7 µs` worst, `25.2–33.6 %`, `0` overruns in app idle; `1.43–8.84 ms` first sample in CLI play), confirming headroom even with denser SoundFont voices.
- **Not measured**: acoustic speaker/microphone round-trip latency beyond callback entry and driver-reported output latency (`441` frames / `10.0 ms`), `firstSample` directly inside `ghostnote.exe` (reported by `ghostnote-cli play`), and hardware/driver glitches occurring outside callback execution time.

## Retired song and bank tidy while paused (`AUDIO-3`)

**2026-12-18, `release` preset (`RelWithDebInfo`, MSVC 19.44, Windows 11, AMD Ryzen 9 5900X).**
Measured on the 20-track 500-measure song (`160,000` notes) in `ghostnote_app_tests` (`std::chrono::steady_clock` medians over 5 rounds for `Player::publish()` / `Player::tidy()`, and `PROCESS_MEMORY_COUNTERS_EX` in `AudioController` while paused before vs after the 100 ms single-shot `tidyTimer_`):

| Scenario | `publish()` | `tidy()` median / max | Before tidy (WS / Private) | After tidy (WS / Private) | Released |
|---|---:|---:|---|---|---|
| 20-track `FluidR3Mono_GM.sf3` (`14.5 MB` SF3) -> built-in | 0.046 ms | 6.654 / 7.098 ms | 189.09 / 182.65 MiB | 144.00 / 129.71 MiB | -45.09 / -52.94 MiB |
| 20-track built-in song replacement | 0.035 ms | 0.605 / 0.671 ms | - | - | - |
| 20-track `128 MiB` `SoundBank` -> built-in | - | - | 284.57 / 269.75 MiB | 145.23 / 130.71 MiB | -139.34 / -139.04 MiB |

Because `Player::tidy()` stays under `7.1 ms` even when tearing down 20 FluidSynth instances and a shared SoundFont on a 20-track song, deletion stays on the interface thread via the 100 ms single-shot `tidyTimer_` in `AudioController`.

## Preset files (ADR-0457)

**2026-12-19, `release` preset (`RelWithDebInfo`, MSVC 19.44, Windows 11, AMD Ryzen 9 5900X).**
The `"preset files benchmarks"` rows of `tests/bench/bench_io.cpp`
(`bench -- "[presets]"`), 100 samples, the mean.

| Measured | Time |
|---|---|
| every preset file of Ghostnote's read (25 files, 5014 bytes) | 60 µs |
| a player's folder of 100 presets listed (each file opened and read) | 10.3 ms |
| a compressor preset's values, and those that differ from the playing ones | 12 ns |

- **Ghostnote's files cost nothing after the first list**: they are read once
  in a run, the first time any list asks, and kept (about 25 effects).
- **The player's folder is read when its list first opens**, then kept until
  a save or a deletion changes it: 10 ms for 100 files, almost all of it
  opening the files, so a folder of a thousand would make that first open
  felt (about 0.1 s). An index would be the remedy if folders grow that large.
- **A preset heard before it is chosen costs the control thread well under a
  microsecond**: its values compared with the playing ones (12 ns), then one
  `Player::previewEffect()` (12 ns, above) for each value that differs; the
  audio thread does what it does for a dragged knob.
- Not measured: the popup's own QML (made on each open, a search field and a
  list of at most a few dozen rows) and its first frame.

## Sampled libraries played as written (ADR-0473)

The reference set of ADR-0473, swept on 2026-12-21 with
`scripts/library_sweep.py` (text only, `ghostnote-cli sfz --no-samples`, dev
build): 452 instruments in about a minute. A region is *played whole* when every opcode
that reaches it is played, idle at the standing controller values (SL-24) or
left out on purpose. The libraries stay on the
machine that swept them; only these counts are kept.

| Library (licence, commit) | Instruments (failed) | Regions | Played whole | Opcodes not played that reach the most regions |
|---|---|---|---|---|
| Karoryfer Black and Green Guitars (CC0, b3b3249) | 11 (0) | 28 544 | 4 136 (14.5 %) | LFOs on pitch (`lfoN_*`), pitch envelope on a controller (`pitcheg_*_onccN`), `pan_onccN`, `ampeg_decay_curveccN` |
| Karoryfer Shinyguitar (CC0, 57243cc) | 2 (0) | 7 070 | 272 (3.8 %) | controller curves (`ampeg_*_curveccN`), `cutoff`, `fil_type`, pitch LFO, `offset_onccN` |
| Karoryfer Black and Blue Basses (CC0, 6e7d674) | 11 (0) | 30 912 | 0 | the filter, its envelope and its LFO (`cutoff`, `fileg_*`, `fil_keytrack`, `lfoN_cutoff`) |
| Salamander Grand Piano V3 (CC BY 3.0, 3382bf9) | 1 (0) | 161 | 0 | `amplitude_curveccN`, `pan_onccN`, `pan_curveccN`, `off_time`, `set_hdccN`, `note_polyphony` |
| VSCO 2 Community Edition, SFZ branch (CC0, 6dd651d) | 75 (0) | 3 163 | 0 | `ampeg_dynamic` only |
| Virtual Playing Orchestra 3.3 standard (mixed, see its site) | 299 (0) | 19 840 | 15 (0.1 %) | `pitch_random`, `amp_random`, `delay_random`, key crossfades (`xfin_`, `xfout_`), `pan`, `eqN_*`, `pitchlfo_depth` |
| Karoryfer Big Rusty Drums (CC0, f07ce00) | 29 (14) | 18 261 | 89 (0.5 %) | `eqN_*`, `tune_curveccN`, `pan_curveccN`, `pan_ccN`, envelope curves, `polyphony` |
| Virtuosity Drums (CC0, 9f04cf9) | 24 (1) | 19 520 | 40 (0.2 %) | `note_polyphony`, `tune_curveccN`, `width`, `width_onccN`, controller crossfades |
| **All** | **452 (15)** | **127 471** | **4 552 (3.6 %)** | `pan_onccN` 46 447, `ampeg_sustain_curveccN` 41 842, `cutoff` 38 892, `tune_curveccN` 37 652, `ampeg_decay_curveccN` 36 506, `off_time` 31 073, the filter and its envelope 30 912 |

What the sweep shows:

- The measure is strict: one opcode not played spoils a region, and most
  libraries write a modulation into every region. Before SL-24 counted idle
  opcodes apart, 416 regions (0.3 %) were played whole. The idle ones that
  reach the most regions are LFOs on a wheel at rest (`lfoN_pitch_onccN`
  and the speed, delay and phase of the same LFOs, 66 254) and
  `resonance=0` (37 710). What still holds regions back is mostly real: pan
  and curves on controllers the libraries set away from 0 (`set_cc108=127`,
  `set_cc90=63.5`), curves a library draws itself (`<curve>`), and the
  filter.
- Seven opcode families reach most of the set: the filter and its envelope,
  LFOs, controller curves (`_curveccN`), pan and width, chance
  (`_random`), crossfades and polyphony. All are tasks of ADR-0473 before
  1.0: SL-05 to SL-10, and SL-25 for LFOs and curves at the standing
  controller values. Only controllers that move during a note wait until
  after 1.0 (SL-20, SL-21).
- 15 instruments do not open. 11 are copies of Big Rusty Drums' programs
  under `Programs/default/` and `Programs/ekit/`, which name their maps and
  samples from the folder above them: they are meant to be moved there. The
  4 others are mapping files that other programs include through a
  `#define`, which the sweep takes for instruments. The two full drum kits
  (`01-full.sfz`, `02-full-kit.sfz`) went past the include budget until
  SL-27 counted the files they reach (309 and 388) apart from the lines that
  include them (528 and 677).
