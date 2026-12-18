# Start-up, program size and the install folder

Part of the resource study of 2026-12-01 (see `README.md` in this folder); a static reading of `main` at `c4a5b88`; numbers quoted from `docs/performance.md` are marked recorded, the rest are estimates.

## How this area uses the machine today

Processor. `main()` in `src/app/src/main.cpp` makes the `QGuiApplication`, sets the window icon (PNG sizes added by name, read when a size is asked for), installs the translators, parses the command line, registers `Bravura.otf` from the resources on the interface thread, and loads `Ghostnote.App/Main` in one `QQmlApplicationEngine`. `src/app/qml/Main.qml` (about 2370 lines) builds everything at once: the document set, `AudioController`, `PedalController`, `Updates`, 7 `FileDialog`, 7 `AppDialog`, `PedalDialog`, `CommandPalette`, `RecoveryDialog`, `LayoutSettingsDialog`, `KeysDialog`, `KeyboardGuide`, `UpdatesDialog`, the six menus, `WelcomePane`, `ScoreView`, `EffectsPalette`, `SongPane` and `TunerPane`. `Main.qml` has no `Loader`; nine inner files use one each for small parts.

Recorded (2026-11-27, Windows package): start, show the welcome pane, quit takes 1.63 s wall and 0.72 s of processor time over all threads. Idle on the welcome pane uses 0.0 % of a core. About 0.9 s of the wall time, or more, is not processor time; nothing recorded says where it goes.

A real start does more than the recorded one. The checks (`--smoke-test`, `--screenshot`, `--hold`) set `rememberSettings` to false, so they skip `audio.restoreSound()`, the update timer and the settings reads. A real start calls `restoreSound()`, which opens the saved or the included SoundFont on a worker thread (`QtConcurrent::run` in `AudioController::setSoundFont`).

Well deferred already: the audio device (first play, on a worker), the network manager (first update check, 3 s after the window), the music font metrics and the painter's fonts (function statics, first layout or paint), SoundFont samples (dynamic sample loading).

Memory. Recorded: 159 MiB peak working set and 150 MiB peak private for start, welcome pane, quit; 132 MiB working set idle on the welcome pane. How this splits between Qt, the graphics device and Ghostnote's own objects is not recorded. The fonts are read from compressed resources into heap copies on first use.

Disk. Recorded: install folder 112.7 MiB in 120 files, zip 68.4 MiB of which the SoundFont is 38.1 MiB; `ghostnote.exe` 8.7 MiB, `ghostnote-cli.exe` 3.1 MiB. What ships is built `RelWithDebInfo` with the flags of ADR-0144; debug information is not installed; Qt's deployment is trimmed (ADR-0145). The vcpkg `bin` folder is installed whole on Windows, and the five font files ship twice (in `ghostnote.exe` and beside `ghostnote-cli`). The staged install folder was not on disk for either reading, so what is said about deployed files comes from the build scripts.

## Findings

| Id | Finding | Axis | Impact | Effort | Verdict | Where |
|---|---|---|---|---|---|---|
| START-5 | Start-up has one whole-process number and no breakdown | startup | medium | S | done | `src/app/src/main.cpp:463` |
| START-2 | The recorded start is not the start a person gets | design | medium | S | done | `src/app/src/main.cpp:462` |
| START-1 | The whole window is built before the first frame | startup | medium | M | done | `src/app/qml/Main.qml:2132` |
| START-4 | Every DLL vcpkg built is installed | disk | low | S | done | `cmake/GhostnotePackaging.cmake:38` |
| START-3 | The fonts ship twice | disk | low | S | done | `cmake/GhostnotePackaging.cmake:20` |

### START-5 · Start-up has one whole-process number and no breakdown

Where: `src/app/src/main.cpp:463`

Axis, impact, effort, verdict: startup, medium, S, done.

Evidence:

```cpp
    engine.loadFromModule("Ghostnote.App", "Main");

    auto* window = engine.rootObjects().isEmpty()
                       ? nullptr
                       : qobject_cast<QQuickWindow*>(engine.rootObjects().front());
```

Why it matters: Recorded: 1.63 s wall against 0.72 s of processor time for start, welcome pane, quit. The rest is not attributed anywhere in `docs/performance.md`. It can be DLL loading (Qt Quick, Controls, Dialogs, Network, FluidSynth and its codecs are all imported by `ghostnote.exe`), the graphics device, the first frame, or the quit path, which the scenario includes. Without the split, any start-up work, START-1 included, is aimed blind.

Proposal: Under the checks only, print the milliseconds since process start at four points: `QGuiApplication` made, engine about to load, `loadFromModule` returned, first `frameSwapped`. One `QElapsedTimer` and four `printf` lines in `main.cpp` and `startup.cpp`; nothing in a normal run. Record the four numbers warm and cold. Only then decide what to try: delay-loading DLLs the welcome pane does not need if the time is before `main`, the pipeline cache if it is in the first frame.

How to measure it: The four timestamps, warm and after a restart, on the reference machine with the package; the same after each start-up change.

Second reading: The code is at the cited line. The checks in `startup.cpp` keep a clock for the time limits of their steps (`src/app/src/startup.hpp:136`), started when the checks start and not with the process; nothing in `src` stamps the start or listens to `frameSwapped`, and `docs/performance.md` has no start-up breakdown. One qualification: the 0.72 s is processor time over all threads, so the time spent waiting is 0.9 s at least, not exactly. Do this before START-1.

Done on 2026-12-02 (ADR-0246, PR #401): the app stamps six start-up moments through the first `frameSwapped`, measured warm and cold under "Measured on 2026-12-02: the start, moment by moment" below (loading the window accounts for `63`–`74 %` of start-up).

### START-2 · The recorded start is not the start a person gets

Where: `src/app/src/main.cpp:462`; `src/app/qml/Main.qml:134`; `src/app/src/audio_controller.cpp:876`

Axis, impact, effort, verdict: design, medium, S, done.

Evidence:

```cpp
         // Checks leave the settings of the person using the app alone.
         {QStringLiteral("rememberSettings"), !checking}});
```

Why it matters: `checking` is true for `--smoke-test`, `--screenshot` and `--hold` (`src/app/src/main.cpp:406`), so the recorded start (1.63 s, 0.72 s CPU, 132 MiB idle) runs with `rememberSettings` false. In `Main.qml` that skips `audio.restoreSound()`, the update timer and the settings reads. A real start from a package calls `restoreSound()`, which falls back to the included SoundFont (`startingSoundFont`, `audio_controller.cpp:885`) and opens the 38.1 MiB file on a worker thread to read its presets, although no song is open. The cost is not recorded. Estimate: 50 to 300 ms on a worker thread and some MiB of preset tables kept for the session.

Proposal: First measure the real start: a recorded row for `--included-soundfont --hold` (the option exists, `src/app/src/main.cpp:223`), or a check that keeps `rememberSettings` on against a settings file of its own, as `--window-state` does for the window. Only if that row shows a cost worth it, keep the remembered path at start and open the SoundFont when the first song opens or on the first play, still on the worker.

How to measure it: A new row in the package scenarios of `docs/performance.md`: start with the included SoundFont, held 10 s: wall, CPU, peak and idle working set, against the present welcome-pane row (132 MiB idle).

Second reading: All three places are as quoted. `setSoundFont` does run `SoundFont::open` through `QtConcurrent::run`, so the interface thread does not pay; the cost is a worker and memory. The measuring half is certain and cheap. The deferring half is conditional: the sound menu and the instrument pickers list the font's presets, so a deferred open must not leave them empty, and the first play must not become slower than it is today.

Done on 2026-12-02 (ADR-0246, PR #401): `--settings` measures a real start with the included SoundFont restored, recorded under "Measured on 2026-12-02" below. Deferring the SoundFont open is not needed for start-up latency because `restoreSound()` runs on a worker after window load (finishing `14`–`23 ms` later), costing `~10 MiB` and `14`–`20 ms` over the checks' start (`docs/performance.md`).

### START-1 · The whole window is built before the first frame

Where: `src/app/qml/Main.qml:2132` (and the direct children from line 560 to 1061)

Axis, impact, effort, verdict: startup, medium, M, done.

Evidence:

```qml
            SongPane {
                id: songPane

                anchors.top: parent.top
                anchors.bottom: parent.bottom
                anchors.right: parent.right
                width: fullWidth
                visible: rightDock.held === "song"
```

Why it matters: Interface thread, once per start. `Main.qml` declares 7 `FileDialog`, 7 `AppDialog`, `PedalDialog`, `CommandPalette`, `RecoveryDialog`, `LayoutSettingsDialog`, `KeysDialog`, `KeyboardGuide`, `UpdatesDialog`, and in the content `ScoreView`, `EffectsPalette`, `SongPane` and `TunerPane`, all created for a welcome pane that shows none of them. Recorded for the empty window: 0.72 s of CPU, 132 MiB idle. The share that belongs to these objects is not recorded.

Proposal: After START-5 has shown how much time is inside `loadFromModule`, put what the welcome pane does not show behind `Loader`s that become active on first use and then stay: `SongPane`, `TunerPane`, `EffectsPalette` and the larger dialogs first. Keep the menu bar eager, since `Component.onCompleted` reads the commands from it (`commandsOf(menuBar)`). Do it in steps, largest first, and keep only the steps that measure.

How to measure it: The recorded scenario "App: start, show the welcome pane, quit" and the `--hold` idle working set, before and after each step; the time between "engine about to load" and "`loadFromModule` returned" from START-5.

Second reading: The code is as quoted and `Main.qml` has no `Loader`. Impact lowered from high to medium: the size of the saving is a guess, the whole start is 0.72 s of CPU including Qt's own start, and the larger part of the wall time is not processor time at all. Three qualifications. The `FileDialog` items are thin: the platform dialog is made when one opens, so they are the last step, not the first. `ScoreView` has to stay, since opening a song must not wait on it. The start options (`showTuner`, `showSongPane`, `showEffects`, `showLayoutSettings`, `showCommands`, `showMenu`) and the checks in `startup.cpp` reach these items by id and object name, so every step has to keep them reachable and keep the checks passing.

Done on 2026-12-02 (ADR-0247): the song panel, thirteen dialogs and the seven popups over the score are made on first use, each step kept only where the interleaved warm starts showed it. The window loads in 130 ms less (399 to 253 ms, medians) and a held window keeps 16 to 22 MiB less; the command palette and the tuner pane measured within the noise and stay. The figures are at the end of this file and in `docs/performance.md`.

### START-4 · Every DLL vcpkg built is installed

Where: `cmake/GhostnotePackaging.cmake:38`

Axis, impact, effort, verdict: disk, low, S, done.

Evidence:

```cmake
  file(GLOB _ghostnote_vcpkg_dlls "${_ghostnote_vcpkg_dir}/bin/*.dll")
  install(FILES ${_ghostnote_vcpkg_dlls} DESTINATION "${CMAKE_INSTALL_BINDIR}")
```

Why it matters: Disk, once per install. The glob takes the whole vcpkg `bin` folder because FluidSynth loads libsndfile, which loads its codecs. It also takes what the manifest builds only for tests: `vcpkg.json` lists `catch2`, which no shipped program uses. The size is part of the recorded 112.7 MiB in 120 files and is not recorded on its own. Estimate: 1 to 3 MiB removable.

Proposal: List the staged `bin` folder by size and by who imports each DLL, as ADR-0145 did for Qt. If the list shows DLLs nothing shipped imports, replace the glob with `$<TARGET_RUNTIME_DLLS>` plus a short named list of what FluidSynth and libsndfile bring, checked by the package smoke tests that already play through the included SoundFont and SFZ.

How to measure it: Install folder MiB, file count and zip size (recorded 112.7 MiB, 120 files, 68.4 MiB); the package smoke tests of the app and the CLI must still pass.

Second reading: The code is as quoted and ADR-0145 does not cover this folder. The first reading's estimate is lowered. The overlay port in `cmake/vcpkg-ports/fluidsynth/vcpkg.json` depends only on `gcem` and `libsndfile`, so there is no glib to drop. The codecs behind libsndfile are imported by its DLL and are needed for SF3 fonts, so they stay. What is left is the test framework's DLLs and whatever the listing shows. The claim about fewer DLLs mapped at start does not hold: a DLL nothing imports is never loaded.

Done on 2026-12-16: `cmake/GhostnotePackaging.cmake` no longer globs vcpkg's `bin` folder; `$<TARGET_RUNTIME_DLLS>` installs the five direct imports (`libfluidsynth-3.dll`, `miniz.dll`, `pugixml.dll`, `sndfile.dll`, `yyjson.dll`) and `GhostnotePackaging.cmake` installs only the seven named transitive codec DLLs imported by `sndfile.dll` (`FLAC.dll`, `libmp3lame.dll`, `mpg123.dll`, `ogg.dll`, `opus.dll`, `vorbis.dll`, `vorbisenc.dll`). Catch2 builds statically (`x64-windows`) and produces no DLL; the listing showed two unused vcpkg DLLs (`FLAC++.dll`, 88,576 B; `vorbisfile.dll`, 37,376 B) that nothing shipped imports. The staged install drops from 127 files (138,488,948 B / 132.073 MiB) to 125 files (138,362,996 B / 131.953 MiB), and the zip from 76,190,833 B (72.661 MiB) to 76,146,491 B (72.619 MiB). The figures are at the end of this file.

### START-3 · The fonts ship twice

Where: `cmake/GhostnotePackaging.cmake:20`; `src/app/CMakeLists.txt:161`

Axis, impact, effort, verdict: disk, low, S, done.

Evidence:

```cmake
install(DIRECTORY "${GHOSTNOTE_FONT_DIR}/" DESTINATION "${GHOSTNOTE_INSTALL_TOOLS_DIR}/fonts")
```

Why it matters: `src/app/CMakeLists.txt:161-169` builds `Bravura.otf`, `Bravura.json`, `Arimo.ttf`, `Arimo-Italic.ttf` and `Arimo-Bold.ttf` into the executable, and the package installs the same folder beside `ghostnote-cli`. Disk: the five files twice (estimate 2 to 4 MiB each time; sizes not read). Memory: a compressed resource is inflated to the heap on each read, so the metrics (`score_document.cpp:188`), the music font read again for outlines (`score_document.cpp:208`) and the painter's four fonts (`score_painter.cpp:268`, kept for the session) are private copies.

Proposal: Measure before choosing. Either store these five resources uncompressed, so that reads use the executable's pages, or have the app read the installed `fonts` folder and keep the resources only as a fallback for the build tree.

How to measure it: Size of `ghostnote.exe` and of the install folder as recorded in `docs/performance.md`; private bytes of the app with the large song open (recorded 250 MiB working set idle) before and after.

Second reading: Both places are as quoted. The comment above the resources says why they are built in: "so that it finds them wherever it is installed". Reading the installed folder gives that up and adds a way to fail at start, for a few MiB of a 112.7 MiB folder; the uncompressed-resource variant is the safer one, and it makes `ghostnote.exe` larger on disk. The saving is small either way, so this stays low and last.

Done on 2026-12-17: `src/app/CMakeLists.txt` passes `OPTIONS --no-compress` to `qt_add_resources(ghostnote_app_qml "fonts" ...)`, so `Bravura.otf`, `Bravura.json`, `Arimo.ttf`, `Arimo-Italic.ttf` and `Arimo-Bold.ttf` (3,671,559 B raw) are stored uncompressed in `ghostnote.exe` (`QResource::NoCompression`) and `ScoreFonts::fromDirectory(":/fonts")` maps the four font faces (`2,414,564` B) directly from static storage via `QByteArray::fromRawData()` without inflating private heap copies (`tests/app/test_score_painter.cpp` asserts `QResource::NoCompression` and pointer equality). `ghostnote.exe` grows by 1,168,384 B (+1.114 MiB) and the archive (`Ghostnote-0.1.0-windows-x64.zip`) by 6,927 B (+6.8 KiB); held private commit on the large song drops from 224.2 to 221.5 MiB (-2.7 MiB). The figures are at the end of this file and in `docs/performance.md`.

## Already solved

- Audio device: not opened at start; it opens on a worker on first play (ADR-0122).
- Update check: the network manager is made on the first check, which waits 3 s after the window and runs only when settings are remembered (`Main.qml:115`).
- Music font metrics and the painter's fonts are function statics read on first layout or paint (`score_document.cpp:184`, `1073`).
- SoundFont samples: dynamic sample loading, and one loaded copy shared by the tracks (ADR-0146).
- Build flags of what ships (ADR-0144): recorded `ghostnote.exe` 16.7 to 8.4 MiB, `ghostnote-cli.exe` 9.1 to 3.1 MiB.
- Link-time optimisation: measured and left off as the `GHOSTNOTE_IPO` option. Reopen only with a measurement on another toolchain.
- Debug information does not ship: no `.pdb` files on Windows, stripped on Linux (`CPACK_STRIP_FILES`), ADR-0145.
- Qt deployment trimmed (ADR-0145): recorded 162.2 MiB in 172 files to 112.4 MiB in 120.
- QML goes through `qt_add_qml_module`, which compiles it at build time; nothing turns that off.
- Translations: two small catalogs built into the executable under `:/i18n`, loaded once.
- Window icon: PNG sizes added by name, read only when a size is asked for.
- The compiler runtime ships as DLLs beside the programs (`InstallRequiredSystemLibraries`), not as an installer.

## Measured on 2026-12-02: the start, moment by moment

START-5 and START-2 are measured now. The app stamps six moments of its start and `--hold` prints them; `--settings` lets a check start as a person does (ADR-0246).

### How it was taken

- Machine: the reference machine of `docs/performance.md`.
  - AMD Ryzen 9 5900X, 24 threads, 32 GB, Radeon RX 6800 XT, two NVMe SSDs.
  - The main screen 1920 x 1080 at 165 Hz, where the window opens.
  - Windows 11 Home 10.0.26300.
- Build: the release package (`release` preset, 114.5 MiB in 121 files) of the branch at e2ae60a4, whose code is `main` at 7888dfc2 with the stamps.
- Command lines, each under the measurement lock once no build or test of other work was running:

```
python scripts/ghostnote.py usage --no-package -- --only "start" --runs 5
python scripts/ghostnote.py usage --no-package -- --only "welcome pane, idle" --runs 5
```

- Five runs of each scenario, medians. The start scenarios from 02:18 to 02:20 UTC, the welcome pane from 02:22 to 02:24 UTC.
- Load: no keyboard or mouse input. Other work ran meanwhile: the whole machine was 20 % busy on average, with peaks of 66 % and 68 %.
- Settings:
  - The start scenarios hold 3 s, the welcome pane 10 s, in a 1280 x 860 window.
  - A person's start, warm, keeps its settings in a folder of its own from run to run, none at the first run. With no sound chosen there, each start restores the included SoundFont (38.1 MiB).
  - Cold: each run starts from a fresh copy of the package, written unbuffered (`robocopy /J`) so that the file cache holds none of it. A person's cold start has new settings of its own each run, so it reads the copy's SoundFont: a first start after installing.
  - The checks' start keeps the settings off: no sound restored, no window state.

### The six moments

Milliseconds from the creation of the process:

| Start | main entered | Application made | Engine about to load | Window loaded | First frame | Sound restored (read on its worker) |
|---|---|---|---|---|---|---|
| a person's, warm | 20 | 54 | 77 | 532 | 618 | 546 |
| a person's, cold | 164 | 212 | 254 | 848 | 926 | 871 |
| the checks', cold | 133 | 178 | 205 | 705 | 793 | - |
| the checks', warm (welcome pane held) | 19 | 48 | 57 | 438 | 516 | - |

- **Loading the window is most of the start.** From the engine to the window loaded takes 380 to 594 ms: 63 % to 74 % of the time to the first frame. That is START-1's ground.
- **A cold start costs about 114 to 145 ms before main** (133 and 164 ms against 19 and 20 ms warm), the program and its libraries loaded from a copy just written: reading them from disk and the system's scan of new files, which this measurement does not separate. **Cold, loading the window takes 120 to 140 ms longer** (500 against 380 ms for the checks' start, 594 against 455 ms for a person's).
- **From main to the engine: 38 to 90 ms**, the application made in 29 to 48 of them.
- **The first frame comes 78 to 88 ms after the window loads.**
- **The sound of the last session is read between the window loaded and its first frame.** The window asks for it last as it completes, and the worker had read the SoundFont 14 ms after the window loaded warm and 23 ms after cold.
- **A person's cold start loaded its window more slowly than the checks' start, and these stamps do not say why.** In the same part of the pass it took 94 ms longer from the engine to the window loaded (594 against 500 ms), and its first frame came 133 ms later (926 against 793 ms).
  - It is not the SoundFont: that is asked for only at the end of the load.
  - The person's start also reads and writes its settings, new for each cold run here, which the checks' start does not.
  - A second pass at 02:25 UTC gave 183 ms more, but under heavier load (48 % on average, with stretches near 100 %), which the two scenarios did not share evenly.
  - Three passes earlier that night, on the build before this one, gave a person's cold start the warm runs' settings instead of new ones, and the difference was 3, -56 and 4 ms.
- **A person's start keeps about 10 MiB more.** Held, 133.1 MiB private warm and 134.6 MiB cold, against the checks' 123.8 and 124.1 MiB.
- **These times move with the machine's load.** Over five passes that night, the warm person's first frame came between 593 and 1203 ms, and the checks' cold first frame between 726 and 929 ms. Compare only within one pass.

## Measured on 2026-12-02: START-1, and the 94 ms

START-1 is done (ADR-0247). The release packages of `main` at eec66e1d and of the branch with the steps kept, in turns in one session, 04:52 to 05:25 UTC, with no build or test of other work running. The window opened on the main screen, at a pixel ratio of 1.5.

- **Loading the window: 130 ms less.** Warm starts holding the welcome pane, 20 of each interleaved: from the engine to the window loaded 398.9 to 252.5 ms (paired median -129.6 ms), the first frame 583.4 to 415.8 ms (-129.3 ms).
- **A person's warm start**, `usage.py`, two passes of five runs each: the first frame 499 and 592 ms before, 367 and 447 ms after.
- **Cold starts gain less evenly**: 20 to 266 ms to the first frame over the same passes, where reading the program from a copy just written weighs more.
- **Memory**: held, 16 to 22 MiB less private bytes and about 600 fewer handles; the welcome pane held 10 s, 137.3 to 116.2 MiB of working set.
- **Each step against the one before**: the song panel -66.9 ms, six dialogs -26.4 ms, the popups over the score -32.7 ms, seven small dialogs -11.7 ms; not kept, within the noise: the command palette -4.2 ms, the tuner pane -1.3 ms.

The 94 ms a person's cold start took more than the checks' to load its window does not come back:
- In the four `usage.py` passes above, a person's cold start loaded its window 19, -30, -1 and -26 ms against the checks' cold start of the same pass.
- A build with marks printed around the window's completion (not kept) started warm, 15 rounds of three interleaved, with two rounds dropped while the machine was over 22 % busy: the checks' start, a person's with settings kept from run to run, and a person's with new settings each run. Medians from the engine about to load:

| Moment | The checks' | A person's, settings kept | A person's, new settings |
|---|---|---|---|
| the window's completion begins | 249 ms | 248 ms | 252 ms |
| the window loaded | 252 ms | 256 ms | 258 ms |
| the engine, from the process | 54.2 ms | 67.4 ms | 68.0 ms |
| the first frame, from the process | 382.5 ms | 396.6 ms | 403.0 ms |

- A person's start costs 14 to 20 ms to the first frame: 13 to 14 ms before the engine, and 4 to 6 ms as the window completes (its keys, window state, recent songs and the sound restored), which take 3 ms in the checks' start. New settings cost 2 to 6 ms more than kept ones.
- Before the engine, `main` points the settings at their folder and, in a check with settings of its own, writes one of them to the file (the update check at start turned off, ADR-0246), which a person's own start does not do. These marks do not separate the two, so the measured person's start may cost up to those 13 ms more than a real one.
- So the 94 ms of the earlier pass was the load of that pass, not the person's start: that pass ran beside other work (20 % busy on average, with peaks of 66 %), these with none.

## Measured on 2026-12-16: START-4, vcpkg DLLs in the package

Release packages (`python scripts/ghostnote.py package`, `release` preset with the included SoundFont and guitar SFZ) before and after replacing the vcpkg `bin/*.dll` glob in `cmake/GhostnotePackaging.cmake`:

| Measure | Before | After | Change |
|---|---|---|---|
| Stage file count | 127 | 125 | -2 |
| Stage install size | 138,488,948 B (132.073 MiB) | 138,362,996 B (131.953 MiB) | -125,952 B (-123.0 KiB) |
| Zip size (`Ghostnote-0.1.0-windows-x64.zip`) | 76,190,833 B (72.661 MiB) | 76,146,491 B (72.619 MiB) | -44,342 B (-43.3 KiB) |
| Staged vcpkg DLLs | 14 | 12 | -2 |

PE import graph of all 19 DLLs built in `build/release/vcpkg_installed/x64-windows/bin`:

| DLL | Size (bytes) | Imported by | Before | After |
|---|---|---|---|---|
| `libfluidsynth-3.dll` | 604,160 | `ghostnote.exe`, `ghostnote-cli.exe` (`$<TARGET_RUNTIME_DLLS>`) | kept | kept |
| `miniz.dll` | 91,136 | `ghostnote.exe`, `ghostnote-cli.exe` (`$<TARGET_RUNTIME_DLLS>`) | kept | kept |
| `pugixml.dll` | 203,776 | `ghostnote.exe`, `ghostnote-cli.exe` (`$<TARGET_RUNTIME_DLLS>`) | kept | kept |
| `sndfile.dll` | 559,104 | `ghostnote.exe`, `ghostnote-cli.exe`, `libfluidsynth-3.dll` (`$<TARGET_RUNTIME_DLLS>`) | kept | kept |
| `yyjson.dll` | 247,296 | `ghostnote.exe`, `ghostnote-cli.exe` (`$<TARGET_RUNTIME_DLLS>`) | kept | kept |
| `FLAC.dll` | 262,656 | `sndfile.dll` (and `FLAC++.dll`) | kept | kept |
| `libmp3lame.dll` | 372,736 | `sndfile.dll` | kept | kept |
| `mpg123.dll` | 308,224 | `sndfile.dll` | kept | kept |
| `ogg.dll` | 31,232 | `sndfile.dll`, `FLAC.dll`, `vorbis.dll`, `vorbisfile.dll` | kept | kept |
| `opus.dll` | 460,800 | `sndfile.dll` | kept | kept |
| `vorbis.dll` | 721,920 | `sndfile.dll`, `vorbisenc.dll`, `vorbisfile.dll` | kept | kept |
| `vorbisenc.dll` | 565,248 | `sndfile.dll` | kept | kept |
| `FLAC++.dll` | 88,576 | nothing | kept | dropped |
| `vorbisfile.dll` | 37,376 | nothing | kept | dropped |
| `out123.dll` | 45,568 | nothing | excluded | dropped |
| `pkgconf-8.dll` | 89,600 | nothing | excluded | dropped |
| `syn123.dll` | 118,784 | nothing | excluded | dropped |
| `yasm.dll` | 157,184 | nothing (`yasmstd.dll`) | excluded | dropped |
| `yasmstd.dll` | 530,432 | nothing | excluded | dropped |

All package smoke tests (`ghostnote.exe --smoke-test`, `--included-soundfont`, `--included-guitar-sfz`, and `ghostnote-cli.exe` SVG render) passed without Qt or vcpkg on `PATH`, and `ghostnote-cli.exe render-audio` succeeded for `.flac`, `.mp3`, and `.ogg` from the staged install.

## Measured on 2026-12-17: START-3, uncompressed font resources

Release packages (`python scripts/ghostnote.py package`, `release` preset with the included SoundFont and guitar SFZ) before and after adding `OPTIONS --no-compress` to `qt_add_resources(ghostnote_app_qml "fonts" ...)` in `src/app/CMakeLists.txt`:

| Measure | Before | After | Change |
|---|---|---|---|
| `ghostnote.exe` | 25,549,312 B (24.366 MiB) | 26,717,696 B (25.480 MiB) | +1,168,384 B (+1.114 MiB) |
| `ghostnote-cli.exe` | 7,157,248 B (6.826 MiB) | 7,157,248 B (6.826 MiB) | 0 B |
| Stage install (125 files) | 139,568,932 B (133.103 MiB) | 140,737,316 B (134.218 MiB) | +1,168,384 B (+1.114 MiB) |
| Zip (`Ghostnote-0.1.0-windows-x64.zip`) | 76,534,968 B (72.990 MiB) | 76,541,895 B (72.997 MiB) | +6,927 B (+6.8 KiB) |

The five bundled font files on disk (`bin/fonts/` for `ghostnote-cli`, plus 8,804 B for `OFL.txt` and `Arimo-OFL.txt`) total 3,671,559 B (3.501 MiB): `Bravura.otf` (889,228 B), `Bravura.json` (1,256,995 B), `Arimo.ttf` (496,268 B), `Arimo-Italic.ttf` (543,196 B), and `Arimo-Bold.ttf` (485,872 B).

`scripts/usage.py` on the staged release packages (`--runs 3`, medians, default 10 s hold, large song of 20 tracks x 500 measures):

| Scenario | Before (held WS / private; peak WS / commit) | After (held WS / private; peak WS / commit) | Held private change |
|---|---|---|---|
| `app: welcome pane, idle` | 145.8 / 125.4 MiB; 153.2 / 134.4 MiB | 148.1 / 125.7 MiB; 156.1 / 135.2 MiB | +0.3 MiB (noise; painter fonts not loaded) |
| `app: large song open and idle` | 222.1 / 224.2 MiB; 268.7 / 249.0 MiB | 224.5 / 221.5 MiB; 291.8 / 268.0 MiB | -2.7 MiB |
| `app: large song open and idle, lower panel open` | 242.1 / 234.3 MiB; 279.2 / 263.9 MiB | 239.2 / 227.5 MiB; 283.6 / 267.7 MiB | -6.8 MiB |
| `app: start, show the welcome pane, quit` | -; 162.2 / 144.3 MiB (0.70 s CPU) | -; 162.8 / 144.1 MiB (0.66 s CPU) | -0.2 MiB peak commit |

- **Zero-copy font mapping**: `ScoreFonts::fromDirectory(":/fonts")` holds `Bravura.otf` and the three `Arimo*.ttf` faces (`2,414,564` B / 2.303 MiB) for the process lifetime via `QResource::NoCompression` + `QByteArray::fromRawData()` directly against static storage rather than inflating private heap copies on first paint.
- **Package smoke tests**: `stage-smoke-test` (`ghostnote.exe --smoke-test`, `--included-soundfont`, `--included-guitar-sfz`, and `ghostnote-cli.exe` SVG render without Qt on `PATH`) passed on the after-package.

