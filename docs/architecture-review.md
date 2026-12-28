# Architecture review: candidates for deepening

- **State:** candidates 1 and 7 are done (ADR-0213, ADR-0218). The others
  were explored on
  2026-12-01: each section ends with what the exploration found and when it
  proposes to take the candidate up, and each is a step of the roadmap task
  that changes its code (see "What is left to do"). The three small items the
  exploration found are done. The tasks are in
  `docs/roadmap.md`, Milestone 7, under "Checks before 1.0".
- **Date of the review:** 2026-12-01; a second pass on 2026-12-02 added
  candidates 8 to 19 (see "Second pass"), a third, on `ScoreDocument`
  alone, candidates 20 to 24 (see "Third pass"), a fourth on 2026-12-03,
  on audio export, the lower panel and mix changes, candidates 25 to 30 (see
  "Fourth pass"), and a fifth on 2026-12-07, on device lifecycle, structural
  commands, tab closing, SFZ bounds and cross-measure rules, candidates 31 to
  37 (see "Fifth pass"), a sixth on 2026-12-08, candidates 38 to 45 (see
  "Sixth pass"), and a seventh on 2026-12-09, on the mixing effects, the
  recording and played timing, candidates 46 to 54 (see "Seventh pass").
- **Scope:** the hot spots of the last 150 commits (the files changed most
  often), read at `main`, commit c4a5b88.
- **How far to trust it:** the figures were counted once, area by area. The
  same day the file sizes, the counts that a search repeats, the line
  references and the commit history were counted again against c4a5b88, and
  the few that differed are corrected here. The other counts stand as first
  taken, and what is said of how the code behaves was read once: check a
  candidate again before acting on it.
- **Vocabulary:** module, interface, implementation, depth (deep, shallow),
  seam, adapter, leverage, locality. A module is deep when a small interface
  hides a lot of implementation and shallow when its interface is nearly as
  large as what it hides; a seam is a place where behaviour can be replaced
  without editing the callers, and an adapter is what stands behind one. The
  domain's words are those of `docs/glossary.md`.

## Summary

| # | Candidate | Strength | Dependencies |
|---|---|---|---|
| 1 | A deep module for the `ghostnote-cli` cases, out of CMake | Strong | local-substitutable |
| 2 | The caret's measure, a module of its own beside `ScoreDocument` | Worth exploring | in-process |
| 3 | A track's mix changes: from a raw vector to a deep module in core | Worth exploring | in-process |
| 4 | One module to settle imported mix changes | Worth exploring | in-process |
| 5 | One entry to lay out a view of the song on pages or strips | Worth exploring | in-process |
| 6 | One editing interface: the swap commands become implementation | Worth exploring | in-process |
| 7 | Each step of `ghostnote-cli edit` declared in one place | Worth exploring | in-process |
| 8 | Test sources found by their names, our sources' warnings from their targets | Strong | local-substitutable |
| 9 | The app's command line read in one module | Strong | in-process |
| 10 | The layout job behind `LayoutMemories` | Worth doing | in-process |
| 11 | A text tab's reading options, a module of their own | Worth doing | in-process |
| 12 | The CLI's song file: one argument, one opening, its warnings kept | Worth doing | in-process |
| 13 | Values read from words once, and one convention for ranges | Worth doing | in-process |
| 14 | The READMEs checked against what the code declares | Worth doing | local-substitutable |
| 15 | Paged replies in one module | Later | in-process |
| 16 | The app's CTest cases through one function | Later | local-substitutable |
| 17 | The start-up scenarios, each with its own state | Later | in-process |
| 18 | One module for the music font | Later | in-process |
| 19 | The page bands kept apart from `ScoreDocument` | Rejected | in-process |
| 20 | Which state of the song each follower holds | Strong | in-process |
| 21 | The song replaced in one place, its state built whole | Worth exploring | in-process |
| 22 | What playback plays, in one module | Worth exploring | in-process |
| 23 | The recovery copy's schedule, with tests of its own | Worth exploring | local-substitutable |
| 24 | The layout adjustments and the dragging of grips | Speculative | in-process |
| 25 | The lower panel's time axis, one module | Strong | in-process |
| 26 | One track engine behind the player and the offline renderer | Strong | in-process |
| 27 | One export request, one report | Worth exploring | local-substitutable |
| 28 | A track's mix changes in core: candidates 3 and 4, counted again | Strong | in-process |
| 29 | The kinds of lane declared once | Worth exploring | in-process |
| 30 | The warnings and curves both Guitar Pro readers share | Speculative | in-process |
| 31 | Output device session behind `AudioController` | Strong | ports & adapters |
| 32 | Reversible measure slicing inside `Song` | Strong | in-process |
| 33 | Deferred tab-close orchestration inside `DocumentSet` | Strong | in-process |
| 34 | Unified SFZ region bounds and loading budget | Worth exploring | in-process |
| 35 | Barline tie adjacency and measure-repeat fretting in `core` | Worth exploring | in-process |
| 36 | Shared JUCE device helpers and warnings across output and `Tuner` input | Worth exploring | ports & adapters |
| 37 | Shared bounded regular-file reader across `io` and `audio` | Speculative | local-substitutable |

## Main recommendation

Start with candidate 1, the only one judged **Strong**: the `ghostnote-cli` cases
written by hand in `tests/cli/CMakeLists.txt`. It keeps `ghostnote-cli` as the
seam (ADR-0003). Then, in production code, candidate 2. Candidates 3 and 4
both deal with mix changes (core and the importers) and are best decided
together.

## What is left to do

- Small, worth doing whatever is chosen, and done on 2026-12-01:
  - the song's tempo set through `changeTempo` at measure 0 in the app and
    the CLI, with a test of the masked tempo (candidate 6);
  - characterization tests of the edit steps through `runStep` and
    `stepForms` (candidate 7), in `tests/cli/test_edit_steps.cpp`;
  - a test that the PDF export writes the very pages the view shows, byte for
    byte, at the fitted staff space and after a partial relayout (candidate 5,
    `app.exporting: a PDF holds the very pages the score shows`).
- Each other candidate when what its section names comes, written in
  `docs/roadmap.md` as the first step of that task: 3 and 4, folded into one,
  and 6 with volume and pan in the lower panel (the first task that touches
  mix changes). 3 and 4 (with 28) are done: core answers the questions of a
  track's mix changes and settles what the importers read by one rule, the three
  accidental differences decided as that rule (ADR-0297). 6 is done for its
  checked edits and callers: core adds checked functions for track names,
  sounds, mixes and inserting/removing measures and tracks, `changeTempo()`
  accepts an optional beat unit so measure-0 `beat` edits do not go behind an
  offset-0 tempo change, and `ScoreDocument` and `ghostnote-cli edit` go through
  checked core edits with zero no-op undo steps (the swap classes stay public in
  `commands.hpp` so existing core unit tests stay untouched). 5 is done, before
  LAYOUT-3: `layoutView()` and
  `ViewLayout::layout()` take the song's layout settings and a
  `ViewOptions`, and the app's view, its PDF export, `render` and
  `edit lock-breaks` lay out through them (ADR-0243); `lock-breaks` did lay
  out without the fit, as section 5 deduced. 2 has no task: it waits until a measure
  header attribute is added or QML is to receive named values. 7 is done:
  moved to the foundations of the roadmap's order of work, since the piano
  roll's gestures and the effects' steps build on it as well as the chat.
- Before taking one up: check its figures again and walk its decisions
  (constraints, the shape of the module, what stays behind the seam, which
  tests survive) before proposing interfaces.

## Second pass (2026-12-02)

- **Scope:** the files changed most often in the 46 commits from c4a5b88 to
  `main` at 1903ff5b: `tests/CMakeLists.txt` (22 of them), `src/cli/README.md`
  and `src/app/README.md` (16 each), `score_document.cpp` (12) and its header
  (11), `edit_steps.cpp` (9), `src/app/CMakeLists.txt` (9), `startup.cpp` and
  its header (7 each), and the CLI's subcommands. Four areas were read apart,
  then each figure used below was counted again by hand at `main`.
- **Left to other tasks:** audio export and libsndfile (#417, #421, #423), the
  piano roll with its lower panel, volume and pan (the core part of candidates
  3, 4 and 6), and the Guitar Pro and MusicXML import. What this pass found
  there is under "Noted for other tasks" and was not touched.
- **Decided:** 8 to 14 are taken up now, each in a change of its own with its
  tests and its figures; 15 to 18 wait for what their sections name; 19 is
  rejected. Candidate 2 is unchanged: no member of the caret's measure was
  added, and the range guard is still written 14 times.
- **Stopped (2026-12-02):** at the owner's request the pass ended once 8 to
  14 were done; 15 to 18 are not started.

### Noted for other tasks

- The extensions of each format are written three times
  (`src/io/src/open.cpp`, `ScoreDocument::nameFilters`, the CLI's
  `kImportTypes` and `foreignFormat` in `file_commands.cpp`), and the CLI picks
  an importer by extension apart from `io::openFile`: for the import task.
- Edit commands are now checked in core and used by the app and the CLI
  (candidate 6, done); the app keeps its translated UI refusal message for
  percussion track program changes and its UI bounds/clamping preconditions.
- `startup.cpp`'s audio export, SoundFont, SFZ and track-row scenarios: for
  the audio export and piano roll tasks (candidate 17).

## Third pass: `ScoreDocument` (2026-12-02)

- **Scope:** `ScoreDocument` alone, read at `main` f404c96 after an outside
  list of risks put its many responsibilities first: 232 members of its
  interface (87 `Q_PROPERTY`, 109 `Q_INVOKABLE`, 36 signals), 3830 lines of
  implementation, 207 definitions and 62 fields. What holds the song and what
  the tests reach were read apart; the fault of candidate 20 was deduced from
  the code, and a test showed it before it was fixed.
- **Decided (2026-12-03):** 20 done; 23 done in its lighter form; 21 and 22
  wait for what their sections name; 24 rejected for now.
- **Looked at and not taken:** one entry for every edit (`execute()` called
  in 42 places of 39 functions) fails the deletion test: each body is 5 to 15
  lines that read a `QVariant` and call `execute()`, so a module of them
  would be shallow, and what costs is what follows `execute()`, which is
  candidate 20; candidates 2 and 6 cover the rest. The mix and the tuning at
  the caret may already move to `CaretEditor` (candidate 2's smaller step).
  The caret held on screen after a layout (`anchor_`, `placeCaretBox()`) is a
  small pure function, checked only by the smoke test. Writing files, a save
  and four exports, is crossed by 14 tests and reads well.
- **Cleanup, not deepening:** `layoutMilliseconds` was read by nothing; it is
  gone, with the clock the layout worker kept for it (2026-12-03). Left as
  they are: `relayout()`, invocable though only C++ and the tests call it;
  `navigationAt()`, `repeatsAt()` and `tripletFeelAt()`, which only tests
  read; `setTempo()` beside `setTempoFrom(0, ...)`, which refuse different
  things; each failure of a save or an export told through its own
  `failLater()` call, and the `.ghost` and `.pdf` extensions added by hand.

## Fourth pass (2026-12-03)

- **Scope:** the 41 commits from 1903ff5 to `main` at dd1455e, after what the
  second pass left to other tasks had come: audio export (#417, #421, #423,
  #425, #444), the lower panel (#438), mix changes and the Guitar Pro import
  (#426 to #440). Candidates 1 to 24 are not proposed again. The figures were
  read or counted at dd1455e; a fault called deduced was read from the code,
  not run.
- **Decided (2026-12-03):** 25 and 26 done, each in a change of its own; 28
  is already the first step of "Volume and pan in the lower panel"; 27 and
  29 wait for what their sections name; 30 waits until after 1.0.
- **Small, not deepened:**
  - The rest of candidate 8: the sources of the audio tests (23) and of the
    app's are still listed by hand in `tests/CMakeLists.txt`. The condition it
    set, #417, #421 and #425 merged, is met.
  - Audio interface with no caller: `normalisationGain`,
    `kExportBlockFrames` and `OfflineRenderer::options()` are not used outside
    their file, and `renderInto` and `stemPath` only by tests.
    `TrackPlayer::included` looks always true since #423 and #444 (deduced).
  - The lower panel's first height, 300, is written twice (`Main.qml` and
    `kLowerPanelHeight`), and its least height is 120 in C++ and 130 in QML.
  - Candidate 22: `writeSongAudio` builds a third `Sequence`
    (`audio_file_export.cpp`), of the song as written, not of what plays.
    Whether it is the "third place" that candidate's condition names is for
    the owner to say.
- **Looked at and not taken:** `AudioSink`, a real seam with four adapters or
  more; `loudness.hpp`, deep and tested with the signals of EBU Tech 3341;
  stems rendered in parallel, already behind `exportAudio` and a matter of
  speed (ADR-0253); `timeMarks()`, `LowerLanes` and their keeping in
  `WindowState`, each written once and tested; the song string as a second
  caller of `timeMarks()`, whose rules differ on purpose; the shape of the
  GPIF reader and `generate.py`; the app's sources compiled again in its
  tests, the pattern for QML types that a test cannot link.

## Fifth pass (2026-12-07)

- **Scope:** the 36 commits from dd1455e to `main` at 4fb02e5 (#463–#501),
  excluding candidates 1–30.
- **Decided (2026-12-07):** 31 done (ADR-0304); 32 and 33 planned next in
  changes of their own; 34–37 explored and deferred as recorded below.

### 31. Output device session behind `AudioController`

**Strength:** Strong · **Dependencies:** ports & adapters · **Status:** done
(2026-12-07, ADR-0304)

**Files:** `src/app/src/output_device_session.hpp`,
`src/app/src/output_device_session.cpp`, `src/app/src/audio_controller.hpp`,
`src/app/src/audio_controller.cpp`, `tests/app/test_output_device_session.cpp`

**Done.** `OutputDeviceSession` owns the `audio::OutputDevice` seam,
serializes open and enumeration worker jobs with `whenDone()` settling,
tracks device choice and queued test-tone playback, detects disconnect and
sample-rate changes, and shuts down cleanly before `Player` destruction. Four
tests exercise serialization, superseding choices, exception settling, and
disconnect recovery directly against a fake `OutputDevice` without
`ScoreDocument` or `QTimer`.

### 32. Reversible measure slicing inside `Song`

**Strength:** Strong · **Dependencies:** in-process · **Status:** planned

**Files:** `src/core/include/ghostnote/core/song.hpp`,
`src/core/src/song.cpp`, `src/core/include/ghostnote/core/commands.hpp`,
`src/core/src/commands.cpp`

**Problem.** `RemoveMeasures` (127 lines, 6 snapshot vectors) is a `friend`
of both `Song` and `Track`, repeating ADR-0201 `TuningChange` carryover
scans (`removesTuningChange`) and restoring `layouts_`, `mixChanges_` and
`loops_` via private field access after #481. Move atomic slice capture and
restore into `Song::takeMeasures` / `Song::restoreMeasures` (symmetric with
`takeTrack` / `insertTrack`).

### 33. Deferred tab-close orchestration inside `DocumentSet`

**Strength:** Strong · **Dependencies:** in-process · **Status:** planned

**Files:** `src/app/qml/Main.qml`, `src/app/src/document_set.hpp`,
`src/app/src/document_set.cpp`, `tests/app/test_document_set.cpp`

**Problem.** Multi-tab close and quit orchestration after #493 spans ~95
lines of untyped QML JavaScript (`savedActions` `WeakMap`, `pendingAction`,
`closeUnsaved`, `closeSongAt`, `whenSaved`, `saveThen`, `saveDialog.afterSave`)
with zero Catch2 coverage in `test_document_set.cpp`. Consolidate close,
quit, and save-before-close state transitions in `DocumentSet`.

### 34. Unified SFZ region bounds and loading budget

**Strength:** Worth exploring · **Dependencies:** in-process · **Status:**
done (2026-12-18)

**Files:** `src/audio/include/ghostnote/audio/sfz.hpp`,
`src/audio/src/sfz.cpp`, `src/audio/src/sfz_bank.cpp`,
`src/audio/src/audio_budgets.hpp`

**Done.** Unified `SfzRegion` bounds and `SfzTarget` clamping via
`sfzTargetRange()`, `sfzTargetDepthRange()`, `clampTargetValue()`,
`clampTargetDepth()`, and `clampRegionBounds()` in `sfz.hpp`/`sfz.cpp`,
replacing the duplicated clamping in `sfz.cpp`, `sanitizeRegion()`, and
`SfzSound::start()`. Unified `SfzParseBudget` and `SfzBankBudget` into
`SfzBudget` so `loadSfzBankBounded()` honors `budget.maxRegions`, and
added `readSfzWithRoot()`/`openSfzBankBounded()` so `SfzBank::open()`
opens and canonicalizes `SfzRoot` once.

### 35. Barline tie adjacency and measure-repeat fretting in `core`

**Strength:** Worth exploring · **Dependencies:** in-process · **Status:**
explored: wait for repeat/tie work

**Files:** `src/core/src/entry.cpp`, `src/core/src/validation.cpp`,
`src/core/src/performance.cpp`, `src/io/src/musicxml_export.cpp`

**Explored (2026-12-07).** After #482, cross-barline tie adjacency is
computed in three places that already diverge on measure repeats:
`performance.cpp:116` resolves `repeatSource()`, whereas
`validation.cpp:336` and `entry.cpp:288` inspect the raw (empty) repeated
measure. `writtenOut()` (`entry.cpp:1558-1568`) and `writtenOut()`
(`musicxml_export.cpp:2365-2414`) also both expand `repeatSource()` and run
`placeWrittenFrets()` across `TuningChange` boundaries, with
`musicxml_export.cpp` adding a 50-line `TuningMark` binary-search loop and
`dropInconsistentFrets()`. Take up when measure-repeat or tie semantics are
next modified.

### 36. Shared JUCE device helpers and warnings across output and `Tuner` input

**Strength:** Worth exploring · **Dependencies:** ports & adapters · **Status:**
done for cached description and strict warnings (2026-12-09); shared JUCE helper waits for a third JUCE audio adapter

**Files:** `src/audio/backend_juce/src/system_audio.cpp`,
`src/audio/backend_juce/src/microphone_input.cpp`,
`src/audio/CMakeLists.txt`

**Done.** `InputCallback` now caches `description_` under `deviceMutex_` in
`audioDeviceAboutToStart` before publishing `activeRate_` (matching
`ToneCallback::description()`, ADR-0122), `MicrophoneInput::deviceDescription()`
reads the cached description without querying
`AudioDeviceManager::getCurrentAudioDevice()`, and
`backend_juce/src/microphone_input.cpp` is included in
`ghostnote_source_warnings()`. Shared JUCE device enumeration stays separate
until a third JUCE audio adapter or shared hotplug policy arrives.

### 37. Shared bounded regular-file reader across `io` and `audio`

**Strength:** Speculative · **Dependencies:** local-substitutable ·
**Status:** explored: wait / speculative

**Files:** `src/io/src/archive.cpp`, `src/audio/src/sfz_path.cpp`,
`src/audio/backend_fluid/src/sound_font.cpp`,
`scripts/verify_architecture.py`

**Explored (2026-12-07).** Commits #487 and #490 wrote two ~130-line copies
of Win32 (`CreateFileW`, `FILE_TYPE_DISK`, 1 MiB chunked `ReadFile`) and
POSIX (`O_RDONLY | O_NONBLOCK | O_CLOEXEC`, `fstat`/`S_ISREG`) bounded
regular-file readers (`archive.cpp:574-712`, `sfz_path.cpp:72-199`), while
`SoundFont::open()` (`sound_font.cpp:391`) checks only
`std::filesystem::is_regular_file()`. Per `scripts/verify_architecture.py`,
`io` and `audio` depend only on `core`, and `src/core/README.md` scopes
`core` to the musical model; keep separate unless the project introduces a
shared OS-utility target or places low-level file helpers beside `parallel.hpp`
in `core`.

## 1. A deep module for the `ghostnote-cli` cases, out of CMake

**Strength:** Strong · **Dependencies:** local-substitutable

**Files**

- `tests/cli/CMakeLists.txt`
- `tests/CMakeLists.txt`
- `tests/cli/check_snapshot.py`
- `tests/cli/check_render_snapshot.py`
- `tests/cli/test_edit_steps.cpp`
- `src/cli/src/edit_steps.cpp`
- `docs/adr/0003-headless-verification.md`

**Problem.** The end-to-end cases of `ghostnote-cli` do cross the same seam as
its real callers (the executable), but the module "test case" is shallow:
each of the 483 is written by hand in `tests/cli/CMakeLists.txt` as an
`add_test` and a `set_tests_properties`, with an escaped regular expression
over a part of the one-line JSON and CTest fixtures to chain files. The
interface of a case is the whole of CTest's mechanism (escapes, order,
`FIXTURES_SETUP` and `FIXTURES_REQUIRED`, `WILL_FAIL`), the file has no
function to hide any of it, and ADR-0003 has every feature add a subcommand
and its tests: that is why nearly every commit touches the file.
`tests/CMakeLists.txt` is touched as well, because the sources of each
Catch2 executable and the `app.smoke` cases are listed by hand. The failure
this hides: a regular expression with `.*` between fields checks that
fragments are present and in order, not the JSON; and the 187 cases of
`ghostnote-cli edit` repeat in CMake what only 10 `TEST_CASE`s test in process
against `edit_steps` (1412 lines).

**Solution.** Gather in a single runner of cases (a deep module registered
once with CTest) finding the cases, running `ghostnote-cli`, chaining the files
one case leaves to another, telling the exit codes apart and comparing the
output with a reviewed file field by field. A case becomes data only
(arguments and expected output) beside the corpus, and adding one no longer
touches the CMakeLists. It keeps today's seam (the real executable in a
temporary folder) and extends to the 417 regular-expression cases the
snapshot mechanism ADR-0003 already decides on and only 3 cases use today.

**Measured**

- `tests/cli/CMakeLists.txt`: 2716 lines, 483 `add_test`, 483
  `set_tests_properties`, no `function` or `macro`
- `tests/cli/CMakeLists.txt`: 417 `PASS_REGULAR_EXPRESSION`, 14
  `FAIL_REGULAR_EXPRESSION`, 44 `WILL_FAIL`
- `tests/cli/CMakeLists.txt`: 667 double-backslash escapes; 67 lines of more
  than 200 characters, 12 of more than 400, the longest 820; the average line
  with a regular expression is 130 characters
- `tests/cli/CMakeLists.txt`: 80 `FIXTURES_SETUP` (80 different names), 147
  `FIXTURES_REQUIRED`, 69 uses of `--out` to pass files between cases
- 470 cases run `ghostnote-cli`, over 30 subcommands; 187 are `edit`, 73
  `render`, 52 `dump`, 29 `sequence`
- Snapshots against a reviewed file (ADR-0003, point 2): `check_snapshot.py`
  used once and `check_render_snapshot.py` twice, against 417 regular
  expressions
- Helpers shared in `tests/cli`: 245 lines in all (`check_snapshot.py` 72,
  `check_render_snapshot.py` 141, `check_file_size.cmake` 9, `newer_ghostnote.py`
  23)
- `tests/cli/test_edit_steps.cpp`: 235 lines and 10 `TEST_CASE`s in process
  against `src/cli/src/edit_steps.cpp` (1412 lines); `test_json_writer.cpp`
  6 `TEST_CASE`s
- `tests/CMakeLists.txt`: 499 lines, 40 `add_test` (39 of them `app.*`, 29
  named `app.smoke*` and run with `--smoke-test` flags), and the sources of
  each Catch2 executable listed by hand (39 files in `tests/app`, 37 in
  `tests/notation`)
- `tests/app`: 8152 lines and 236 `TEST_CASE`s; `tests/notation`: 12832 lines
  and 286 `TEST_CASE`s: both enter through the classes the app uses
  (`score_document`, `caret_editor`) and are not the problem
- How often it changes: of the last 150 commits at c4a5b88, 67 touch
  `tests/CMakeLists.txt` and 46 `tests/cli/CMakeLists.txt`; only
  `docs/roadmap.md` (77) is touched more often than the first
- `src/cli/src`: 6519 lines; `main.cpp` 78, `audio_commands.cpp` 1436,
  `edit_steps.cpp` 1412, `render_commands.cpp` 1002

**ADRs.** ADR-0003 (headless verification) is not contradicted: the
candidate keeps `ghostnote-cli` as the seam and applies its point 2 (snapshot
tests against reviewed files) to the cases that are regular expressions in
CMake today. ADR-0181 (the smoke test checks the window) and ADR-0192 (the
update check) stand as they are; the `app.smoke_*` cases are not touched by
this proposal.

**Priority.** Take it early, because it is the file nearly a third of the
commits touch and every new feature makes it fatter, although it does not
deepen any production code and may come after a candidate that does.

**Done (2026-12-01, ADR-0213).** The 495 cases that ran `ghostnote-cli`, read a
file another case wrote or ran `newer_ghostnote.py` are `[[case]]` tables in
`tests/cli/cases/*.toml`, read by `tests/cli/cli_cases.py`, which writes one
CTest test per case. `tests/cli/CMakeLists.txt` went from 2817 lines to about
100 and keeps only what is not a case: the programs that write the test
instruments, the corpus snapshots, the usage script and the files written when
CMake configures. Each case was run once before it was converted, and every
old expression matched its output. 126 expressions became JSON compared field
by field, and 305 stay expressions (text output, or values that vary). 101
cases now check their exit code too. Three expressions that CMake had split at
`;` are whole again: `edit_fretting_text`, `edit_input_follows_the_caret` and
`render_svg_content`. Left out on purpose: `tests/CMakeLists.txt` (the Catch2
sources and the `app.smoke` cases listed by hand), and turning the remaining
expressions into JSON, which can be done case by case.

## 2. The caret's measure, a module of its own beside `ScoreDocument`

**Strength:** Worth exploring · **Dependencies:** in-process

**Files**

- `src/app/src/score_document.hpp`
- `src/app/src/score_document.cpp`
- `src/app/src/caret_editor.hpp`
- `src/app/src/caret_editor.cpp`
- `src/app/qml/MeasurePopup.qml`
- `src/app/qml/Main.qml`
- `src/app/qml/ScoreView.qml`
- `src/app/src/startup.cpp`
- `docs/adr/0128-the-caret-editor.md`

**Problem.** `ScoreDocument` has deep parts (loading, layout and sequencing
in lanes, saving, recovery), but its interface towards QML is nearly as wide
as its implementation: 186 visible members (81 `Q_PROPERTY` and 105
`Q_INVOKABLE`) against about 190 functions in 3620 lines. ADR-0128 left it
at 66 and 61 when it took `CaretEditor` out, and it has grown past its size
before that, because every attribute of the caret's measure adds three
members: a property `caretX`, a method `xAt(measure)` and a
`setX(measure, ...)`. That family (time and key signature, tempo, triplet
feel, section, jumps, repeats, tuning, mix and the measure's layout
adjustments) is 42 functions and 609 lines. It also leaks core up to QML:
the fields of `core::MeasureHeader`, `RepeatMarks` and `NavigationMarks`
travel as `QVariantMap`s with text keys that QML and the smoke test in
`startup.cpp` must know, and `MeasurePopup.qml` has to pass
`document.caretMeasure` by hand in every call.

**Solution.** Take everything read and edited of the caret's measure to a
module of its own beside the document, following the precedent of
`CaretEditor` and entering through the same five methods ADR-0128 opened.
That module would know by itself which measure it is, check that it is valid
in one place, and hand QML named values instead of maps with text keys.
`MeasurePopup.qml` would talk only to it, and `ScoreDocument` would be left
with about 144 members on the song, the file, the pages, playback and the
session. Open: whether `SymbolCard.qml` (ADR-0130), which edits measures
that are not the caret's, uses the same module or keeps the methods by
measure index.

**Measured**

- `score_document.hpp`: 1091 lines, 81 `Q_PROPERTY`, 105 `Q_INVOKABLE`, 25
  `*Changed` signals; the public section runs from line 204 to 889
- `score_document.cpp`: 3620 lines, about 190 definitions of
  `ScoreDocument::`; the section "Editing" (lines 1372 to 3114) has 111
  functions and 1772 lines
- ADR-0128 (2026-11-26) left `ScoreDocument` at about 2150 lines, 66
  properties and 61 invokables; today they are 3620, 81 and 105
- The family of the caret's measure: 42 functions, 609 lines (14 `caretX`
  properties and 28 methods), that is 42 of the 186 visible members
- The guard `measure >= static_cast<int>(document_->song().measureCount())`
  appears 14 times: `score_document.cpp:2059`, 2072, 2084, 2099, 2122, 2143,
  2188, 2292, 2317, 2328, 2338, 2349, 2367, 2376; `if (!document_` appears 72
  times in the file
- 64 different `QStringLiteral` keys in the section "Editing"; `start`,
  `times`, `endings` and `doubleBar` are written in `repeatsAt`
  (`score_document.cpp:2134-2137`) and read back in `setRepeats` (2148-2150,
  2179); `jump` and `jumpThen` likewise at 2092-2093 and 2114-2115
- `MeasurePopup.qml`: 35 uses of the document; 15 calls pass
  `root.document.caretMeasure` as an argument (lines 117 to 517), and it
  reads the maps `caretNavigation`, `caretRepeats`, `caretTempo` and
  `caretTuning` (lines 18 to 22)
- `startup.cpp:1295-1312` repeats the keys `start` and `times` for the smoke
  test; `tests/app/test_score_editing.cpp` uses `QVariantMap` or `toMap` 15
  times
- 18 QML files use the document: `Main.qml` 133 uses, `ScoreView.qml` 93,
  `SongPane.qml` 37, `MeasurePopup.qml` 35, `CommandPalette.qml` 34; about
  102 different methods are called from QML
- `ScoreView.qml` uses mostly the geometry of pages and the caret
  (`pageCount` 14, `caretPage` 12, `caretRect` 6, `placeCaret` 4, `moveCaret`
  4): that part is not a candidate
- `CaretEditor`, the precedent: `caret_editor.hpp` 341 lines and
  `caret_editor.cpp` 1135
- How often it changes: of the last 150 commits at c4a5b88, 44 touch
  `score_document.cpp` and 39 `score_document.hpp`

**ADRs.** It contradicts none. It continues ADR-0128 (`CaretEditor`: "what
reads the song at the caret, or makes a core edit at a caret, is the
editor's"), whose rule has not been applied to the measure's header, the
tuning, the mix or the layout adjustments, which are still in the document.
It respects ADR-0127 (the session belongs to the document and to
`core::EditSession`), ADR-0111 (`ScoreDocument::edited` decides what to make
again), ADR-0160 (one `ScoreDocument` per song) and ADR-0180 (refusals are
told through the document's `editFailed`). It touches ADR-0130 (symbols
edited where they are drawn), which uses the methods by measure index:
whether those callers move to the new module has to be decided.

**Priority.** Not first if there are candidates with real failures, because
part of it is moving small adapters, but it is cheap and of low risk: the
seam exists already, with `CaretEditor` as its first adapter, and it stops
the measured growth of the file changed most.

**Explored (2026-12-01): wait.** ADR-0128's last consequence keeps the
caret's time signature, key, signs, tempo and section in the document, beside
the same reader by measure number, so this candidate contradicts it (the
review said it did not). The growth since ADR-0128 does not come from the
measure header: 15 properties and 44 invokables came in since then, mostly
layout adjustments (21), mix and sound (7) and tuning (3), and no commit added
a header attribute. The "trio" of property, reader and setter does not exist
as such: QML never calls `navigationAt`, `repeatsAt` or `tripletFeelAt`. A
header module would be shallow (adapters from `QVariantMap` to core), and its
interface would save only the 15 `caretMeasure` arguments of `MeasurePopup`.
Corrected: 194 definitions; the whole family is 47 functions and about 715
lines (header 265, tuning 79, mix at the caret 111, layout adjustments 260).
A smaller step ADR-0128 already allows: move the tuning and the mix at the
caret (9 members) to `CaretEditor`, and give the repeated range guard a
private helper. Take the header module up, with an ADR replacing ADR-0128's
last consequence, when a header attribute is added or QML is to receive named
values; `SymbolCard.qml` would then use the same module, by measure number.

## 3. A track's mix changes: from a raw vector to a deep module in core

**Strength:** Worth exploring · **Dependencies:** in-process

**Files**

- `src/core/include/ghostnote/core/song.hpp`
- `src/core/src/song.cpp`
- `src/core/src/commands.cpp`
- `src/app/src/mix_changes.cpp`
- `src/app/src/mix_changes.hpp`
- `src/audio/src/sequence.cpp`
- `src/io/src/midi_export.cpp`
- `src/io/src/native_format.cpp`
- `src/io/src/musicxml_export.cpp`
- `src/notation/src/layout_common.cpp`
- `src/notation/src/page_layout.cpp`

**Problem.** The interface of the mix changes (ADR-0191, with the sound
change as a third parameter by ADR-0208) is a raw vector:
`Track::mixChanges()` returns a `vector<MixChange>` with volume, pan and
program mixed, plus a comparison and a setter. It is shallow: every caller
has to know that the list is sorted by measure, filter by parameter, search
by measure with `equal_range` or `lower_bound` and, if it plays, expand by
the order in which measures are played. Those mechanics are repeated in 16
files of 6 modules (app, audio, cli, core, io, notation). The domain's
question "the value in force of a parameter at a place" (with gradual
changes interpolated and the starting value taken from the track's mix or
the instrument) exists only in `src/app/src/mix_changes.cpp`, a file that
includes Qt headers, while its equivalent for the tuning change does live in
core (`Staff::tuningAt`). Adding the sound change meant touching all those
places with a filter "is the program, is not the program".

**Solution.** Gather in core, beside the track, a deep module that answers
the questions every caller answers for itself today: the changes of one
parameter, the sound changes of a measure, the value in force at a place,
the changes expanded in play order, and the difference in sound changes
between two versions of a track. The single sorted list ADR-0191 and
ADR-0208 fix stays as implementation; what changes is that callers stop
seeing the vector. app, audio, io and notation would keep only what belongs
to their format (seconds, ticks, JSON keys, MusicXML marks, drawn labels).
No new seam or adapter is proposed: it is a deepening in process.

**Measured**

- The sound change from end to end: 6 commits (0c5b178 36 files and 893
  lines added, aeb162e 18 and 604, aaddfbc 11 and 272, 17a4af3 23 and 744,
  63b76b5 20 and 1173, a60c5f2 13 and 247), 3933 lines added; the first
  commit touches 5 modules of `src` (app, audio, cli, core, io), and 17a4af3
  adds notation
- Compared with the tuning change: 3 commits (f6f28c3 29 files and 925 lines
  added, 3920142 17 and 703, a14f849 10 and 306), 1934 lines added
- `Track::mixChanges()` or `Song::setMixChanges()` are used in 16 `.cpp`
  files of `src` (42 uses)
- `MixParameter::Program` appears in 18 files of `src` (33 times), nearly
  always as a filter "is the program, is not the program"
- The expansion by played measure with `equal_range` over
  `MixChange::measure` is written 3 times: `src/audio/src/sequence.cpp:765-774`,
  `src/io/src/midi_export.cpp:722-733` and `src/io/src/midi_export.cpp:765-774`
- The split of program against volume and pan is repeated in
  `src/io/src/native_format.cpp:296-318`,
  `src/io/src/musicxml_export.cpp:1296-1316`,
  `src/notation/src/layout_common.cpp:1048-1058`,
  `src/notation/src/page_layout.cpp:606-622` and
  `src/core/src/commands.cpp:299-303`
- The value in force at a place (`mixValueAt`,
  `src/app/src/mix_changes.cpp:135-160`) and the working out of the song's
  places (class `Places`, `src/app/src/mix_changes.cpp:25`) live in app; that
  file includes `QPointF`, `QString` and `QVariantList`
- In contrast, the tuning change answers in core with `Staff::tuningAt`
  (`src/core/src/song.cpp:182`) and the tempo with `Song::tempoAt`
  (`src/core/src/song.cpp:859`)
- Today's interface in `src/core/include/ghostnote/core/song.hpp` (654 lines):
  `struct MixChange` (147), `mixChangeBefore` (159), `Track::mixChanges()`
  (193), `Song::setMixChanges` (526); no question by parameter, by measure or
  of the value in force
- Not measured: how many lines would go; the duplication is judged from the
  excerpts read, and no build or test was run

**ADRs.** Related: ADR-0191 (volume and pan changing during the song),
ADR-0208 (a track's sound changing during the song), ADR-0206 (a track's
sound by General MIDI program) and, in contrast, ADR-0201 (tuning changes).
It contradicts none: ADR-0208 decides that the program change is a third
parameter of the same list of mix changes, and the candidate keeps that list
as implementation; only what callers see changes.

**Priority.** Not first: the friction is real and measurable (16 files read
the raw vector), but each repetition is short, and importers and exporters
will still be touched for their formats, so it is best done just before the
next parameter of mix change is added.

**Explored (2026-12-01), with candidate 4: one candidate, in core, when mix
changes are next touched.** Candidate 4 folds into this one: the same
settling rules are applied outside `src/io` too (core's `fitToHeaders` and
`changeMix`, the app's `withSoundAt`), and notation cannot use io. Corrected:
outside core, 15 files (36 uses) read the raw list, and the expansion in play
order is written 3 times; a duplication was missed, the difference of sound
changes between two versions of a track (`commands.cpp:299-303` and
`page_layout.cpp:606-630`). See candidate 4 for the settling. Plan:
characterization snapshots of a MIDI and a MusicXML file with mix changes; a
reading module in core, the callers moved one by one without changing what
they do; the three accidental differences decided in an ADR; then the
settling in core, the importers as adapters.

## 4. One module to settle imported mix changes

**Strength:** Worth exploring · **Dependencies:** in-process

**Files**

- `src/io/src/musicxml.cpp`
- `src/io/src/midi_import.cpp`
- `src/io/src/guitar_pro.cpp`
- `src/io/src/guitar_pro_binary.cpp`
- `src/core/src/song.cpp`

**Problem.** There is no seam between formats for mix changes (a track's
volume, pan and sound change, ADR-0191 and ADR-0208): every importer
translates its format and also implements again the same rules of settling
before it calls `Song::setMixChanges`, which only sorts and validates. The
repeated rules are: at one place the last change wins, a change that repeats
the value in force is none, the one at the start goes to `TrackMix` or to
the instrument's program, and a percussion track drops sound changes with a
warning. That is about 265 lines over four files, and they already differ:
the warning's text is different for MIDI, and in the excerpts read the two
Guitar Pro readers do not filter a volume or pan that repeats the one in
force, while MIDI and MusicXML do. The deletion test: if those blocks were
deleted, the same complexity would come back in all four callers, so a
module there would earn its keep. The rest of the area repeats itself for
good reasons: `native_format.cpp` (writer and reader as mirrors), and the
reader and writer pairs already share tables in `musicxml_shared.hpp` and
`midi_shared.hpp`.

**Solution.** Let each importer only translate its format into raw mix
events with place and value, in reading order, and gather the settling rules
and the warnings in one internal module of `src/io`; that module also takes
the track's starting state (mix, program, kind of instrument) and hands back
the list ready for the song. The four importers become four adapters of a
real seam. What belongs to a format stays in its adapter (for example the
gradual transitions of Guitar Pro 3 to 5, ADR-0194). `native_format.cpp`
stays out, because it reads strictly and fails with the JSON path, and the
writers go on reading the settled song. Before unifying, decide whether
today's differences are meant.

**Measured**

- Sizes: `musicxml.cpp` 3384 lines, `musicxml_export.cpp` 2521,
  `guitar_pro.cpp` 1904, `native_format.cpp` 1861, `midi_import.cpp` 1753,
  `guitar_pro_binary.cpp` 1727, `midi_export.cpp` 913; `src/io/src` adds up
  to 15978 lines and `src/io/include/ghostnote/io` to only 286 in 7 headers
- The rule "the last one at a place wins" is written 4 times:
  `guitar_pro.cpp:1550-1558`, `guitar_pro.cpp:1630-1633`,
  `midi_import.cpp:1465-1471`, `musicxml.cpp:1795-1805`; the loops of
  `midi_import` and `musicxml` are nearly the same line by line (`rbegin`,
  the same measure and offset, another parameter)
- The rule "one that repeats the value in force is none" is written 4 times:
  `musicxml.cpp:1148-1156` and `midi_import.cpp:1445-1476` (both with an
  array of 3 values in force indexed by parameter), `guitar_pro.cpp:1638` and
  `guitar_pro_binary.cpp:1491` (for the program only)
- The difference seen: `guitar_pro.cpp:1523-1561` and
  `guitar_pro_binary.cpp:1446` add a volume or pan although it repeats the
  one in force; `midi_import.cpp:1472` and `musicxml.cpp:1152` drop it
- The percussion warning is in 4 places with 2 texts: "instrument changes
  dropped" in `guitar_pro.cpp:1635`, `guitar_pro_binary.cpp:1487` and
  `musicxml.cpp:1781`; "program changes dropped" in `midi_import.cpp:1460`
- Blocks of rules by importer: `musicxml.cpp` 1146-1158 and 1770-1807 (about
  51 lines), `midi_import.cpp` 1441-1481 (41), `guitar_pro.cpp` 1523-1564 and
  1597-1643 (about 89), `guitar_pro_binary.cpp` 1416-1500 (85); about 265 in
  all
- `Song::setMixChanges` (`src/core/src/song.cpp:337`) sorts with
  `mixChangeBefore` and throws `std::invalid_argument` on a range; it neither
  removes repeats nor filters, so it is no seam for these rules
- Shared headers there are, none of which covers mix changes:
  `midi_shared.hpp` 37 lines, `musicxml_shared.hpp` 268, `general_midi.hpp`
  147, `warnings.hpp` 139
- Mentions of `MixChange` in the tests: `test_midi.cpp` 22,
  `test_musicxml_export.cpp` 15, `test_native_format.cpp` 15,
  `test_guitar_pro.cpp` 12, `test_musicxml.cpp` 9,
  `test_guitar_pro_binary.cpp` 7; the rules are checked format by format
  today
- The tuning change (ADR-0201) does not show the same repetition: only
  `musicxml.cpp:1445`, `musicxml_export.cpp:1031` and `native_format.cpp:530`
  and 1360 read or write it
- The files the changes behind these rules touched are counted under
  candidate 3

**ADRs.** It contradicts none. ADR-0191 (line 64, "at one place, the last
one") and ADR-0208 (lines 52 and 65, "one that keeps the program in force is
none") state the rules format by format; the candidate would give them one
implementation. ADR-0006 to ADR-0010 (one reader per format in `ghostnote_io`)
and ADR-0194 (gradual transitions of Guitar Pro 3 to 5) stand as they are.
ADR-0191 and ADR-0208 were read only at the lines cited, not whole: check
there whether the different filtering of volume and pan in Guitar Pro is
deliberate.

**Priority.** Not first: it is bounded (about 265 lines, four files) and of
low risk, but whether the differences between formats are deliberate has to
be decided before, and the rest of the area already has reasonable seams by
format.

**Explored (2026-12-01): folded into candidate 3.** "The last one at a place
wins" is written 5 times, not 4 (`guitar_pro_binary.cpp:1025-1033` was
missed), and the rules really shared come to about 80 to 100 lines: the rest
of the 265 is each format's translation and ADR-0194's transitions, which stay
in each importer. Deliberate differences stay there too: Guitar Pro keeps a
sudden change that repeats the current value (ADR-0194), and what "the start"
is depends on the format (ADR-0191, ADR-0208). Three look accidental, with no
ADR or test behind them: MIDI applies "the last wins" after the filter and can
keep a change equal to the value before it (against ADR-0191); the percussion
warning has other conditions in MusicXML than in Guitar Pro and MIDI; and
Guitar Pro 3-5 does not apply ADR-0208's "a program at the very start is the
instrument's". Only Guitar Pro snapshots hold mix changes.

## 5. One entry to lay out a view of the song on pages or strips

**Strength:** Worth exploring · **Dependencies:** in-process

**Files**

- `src/notation/include/ghostnote/notation/staff_size.hpp`
- `src/notation/include/ghostnote/notation/page_layout.hpp`
- `src/notation/src/staff_size.cpp`
- `src/notation/src/page_layout.cpp`
- `src/app/src/score_document.cpp`
- `src/cli/src/render_commands.cpp`
- `src/notation/src/layout_common.hpp`

**Problem.** The public interface of notation does make its callers know the
order of the phases: app and cli chain by hand `selectTracks`,
`pageOptions(settings)`, `paperFit(settings)`, `layoutFitted` or
`ViewLayout::layout` and, for the continuous view, also set the page height
to 0 before laying out, work out `pageOptions` again with the fitted staff
space and call `cutIntoStrips` on the first page. That protocol lives copied
outside the module (twice whole and a third time without strips, in the PDF
export), and `staff_size.hpp` also publishes the steps in between of the
fitting that `layoutFitted` already sequences. As for `layout_common`: it is
a drawer (973 lines of header for three different readers), but what it
shares earns its keep; `StaffWriter` is a real seam with two adapters
(`standard_staff` and `tab_staff`) and only those two use its helpers, so it
is not the best candidate for deepening.

**Solution.** Let the layout module take which staves are shown, the score's
settings and whether pages or strips are wanted, and resolve inside the
paper and the options, the fitting of the staff space, the endless page and
the cut into strips, handing back the display lists with the staff space and
the options used (what the layout issues need). The steps in between of the
fitting would leave the interface; `layoutSystem` stays apart for the single
line of the cli, and the options the cli overrides (first measure, number of
measures, measures per system, credits, width) would still have to be
expressible, which is what lowers the strength to worth exploring.

**Measured**

- The whole recipe in app: `src/app/src/score_document.cpp:354-369`
  (`selectTracks` at 356, `pageOptions` at 359, height 0 at 361, `paperFit`
  and `ViewLayout::layout` at 364, `pageOptions` again at 366,
  `cutIntoStrips` at 369)
- The whole recipe in cli: `src/cli/src/render_commands.cpp:627`
  (`pageOptions`), 633 (height 0 for scroll and strips), 685 (`paperFit`),
  690 (`layoutFitted`), 696 (`pageOptions` again), 697 (`cutIntoStrips`)
- A third copy without strips in the PDF export:
  `src/app/src/score_document.cpp:2720-2724` (`selectTracks`, `paperFit`,
  `pageOptions`, `layoutFitted`)
- The same `core::LayoutSettings` are passed twice at each place, to
  `pageOptions(settings)` and to `paperFit(settings)`; the comment of
  `layoutFitted` (`staff_size.hpp:94-99`) warns that the width, height and
  margin of `rest` are replaced by the paper's and that a height of 0 means
  an endless page
- `staff_size.hpp` (131 lines) publishes 4 steps in between of the fitting
  (`typicalSystemHeight`, `fittedStaffSpace`, `widthOverflow`,
  `narrowedStaffSpace`); outside `src/notation` only `fittedStaffSpace` is
  used, once, at `render_commands.cpp:667`
- `FittedPages` already returns `options` (`staff_size.hpp:91`), but
  `score_document.cpp:366` works the options out again with a local helper
  (`score_document.cpp:160-163`) instead of using them; a search for
  `fitted.options` in the app finds nothing
- `layout_common.hpp`: 973 lines, 18 structs or classes, 72 functions or
  constants at file level, included by 7 `.cpp` files (caret, layout_issues,
  layout_marks, page_layout, standard_staff, system_layout, tab_staff)
- `layout_common.cpp`: 2006 lines; `TechniqueLanes`, `DynamicMarks`,
  `AboveRow` and `LyricsRow` appear only in `standard_staff.cpp` and
  `tab_staff.cpp` (once each), never in `system_layout` or `page_layout`
- `StaffWriter` (`layout_common.hpp:686-857`): 8 virtual members, 2 adapters
  (`makeStandardWriter`, `makeTabWriter`), used only by `system_layout.cpp`
  (5 mentions): a real seam
- The section "Lines of music" of `layout_common.hpp` (lines 868 to 973:
  `Spring`, `MeasureWidth`, `measureWidths`, `LineOptions`, `layoutLine`,
  `nameIndent`, `braceRoom`) is not mentioned in `layout_common.cpp`; it is
  implemented in `system_layout.cpp` and used by `page_layout.cpp`
  (`MeasureWidth` 9 mentions, `measureWidths` 3, `layoutLine` 2)
- Sizes of the area: `standard_staff.cpp` 3057 lines, `layout_common.cpp`
  2006, `system_layout.cpp` 1394, `page_layout.cpp` 1024, `tab_staff.cpp` 774

**ADRs.** Related: ADR-0057 (the continuous view; `cutIntoStrips` cuts the
endless page), ADR-0153 (callers pass paper, staff space and margin to
`layoutFitted` and `ViewLayout`), ADR-0171 and ADR-0176 (fitting the staff
space), ADR-0052 (incremental relayout), ADR-0012 and ADR-0013 (the
engraving constants live in `layout_common.hpp`). The candidate disputes no
layout decision nor where the constants live; it only touches the sentence
of ADR-0153 on who works out paper and options, which the module would do.
Of those ADRs only the lines that cite these symbols were read, not the
whole text: read ADR-0057 and ADR-0153 again before deciding.

**Priority.** Not first: the repetition is real and measured, but it is
three callers and about fifteen lines at each, and the cli needs to override
several options, so the leverage is moderate; worth doing when the
continuous view or the fitting of the staff space is touched again.

**Explored (2026-12-01): as the first commit of LAYOUT-3.** The three copies
of the recipe are where the review says. It changed in 5 pull requests that
touched two or three copies at once (#104, #284, #298, #323, #331), and not
once in the 51 commits after #331. The hard part was made deep in #323
(`layoutFitted`, `ViewLayout`); what is left is about 70 lines of glue.
LAYOUT-3 (systems stacked straight into strips) changes exactly the copied
protocol, so doing this first gives that change locality. The module has to
widen `ViewLayout` and `layoutFitted`, which keep state for the incremental
relayout (ADR-0052, ADR-0175), not add a function without state; no ADR
forbids it, and ADR-0171 makes "fit or not" one of its inputs. Found on the
way, deduced from the code and not run: `edit lock-breaks` lays out without
the staff-space fit (`edit_steps.cpp:441-444`), so with many tracks it could
lock other breaks than the app shows. A test is missing first: the PDF export
lays out the same pages as the view.

## 6. One editing interface: the swap commands become implementation

**Strength:** Worth exploring · **Dependencies:** in-process

**Files**

- `src/core/include/ghostnote/core/commands.hpp`
- `src/core/src/commands.cpp`
- `src/core/include/ghostnote/core/song.hpp`
- `src/core/src/song.cpp`
- `src/cli/src/edit_steps.cpp`
- `src/app/src/score_document.cpp`
- `tests/core/test_document.cpp`

**Problem.** The interface of commands has two levels at once: 17 command
classes that swap (anyone can construct them, without the rule "nothing
changes" and, in `SetMeasureHeader`, without checking the marks) and 19
checked edits (`change*`, `saveLoop`, `fillRests`...) that check, name the
undo step and return null when nothing changes. Eight edits (a track's name,
sound and mix, the starting tempo, the song's information, inserting and
removing measures and tracks) exist only at the low level, so the CLI and
the app still "read, compare, construct" on their own, and differ: the CLI
compares before renaming or changing the sound but not before changing the
mix or the starting tempo. The invariants of `Song` are spread out: those of
size and range in `Song`'s setters (35 `throw` in `song.cpp`), those of the
marks of the measure's header only in the `change*` functions
(`Song::measureHeader` hands out a mutable reference without checking), and
the rule of the named loop written twice. It is the friction ADR-0123
resolved for marks and effects, pending for the rest. The area of
`entry.hpp` and `entry.cpp` is not a candidate: about 59 functions over 1808
lines of one uniform shape (song and cursor to `Entry`).

**Solution.** Complete the direction of ADR-0123: every edit of a song is
asked for as a checked edit (the eight missing ones are added, each with its
check, its step name and its null when nothing changes), and the 17 swap
classes stop being part of the interface the CLI and the app see, staying as
implementation inside core (`entry.cpp`, `clipboard.cpp`, `retune.cpp`,
`transpose.cpp` and `fretting.cpp` go on using them). The swap mechanism of
ADR-0005 does not change. The tests of edits move to exercise the checked
interface; the property test of revert goes on using the classes inside.

**Measured**

- `commands.hpp` 529 lines against `commands.cpp` 1032: the header is 51 %
  of the implementation (it includes the comments of the contract)
- `commands.hpp` declares 17 public command classes and 19 free functions of
  checked edits, plus 1 that reads (`layoutAdjustmentCount`)
- Command classes constructed directly with `make_unique` outside
  `commands.cpp`: `src/app/src/score_document.cpp` 14,
  `src/cli/src/edit_steps.cpp` 11, the rest of core 28 (`entry.cpp` 12,
  `clipboard.cpp` 6, `retune.cpp` 5, `transpose.cpp` 3, `fretting.cpp` 2),
  the tests 108 (77 in `tests/core/test_document.cpp`)
- A comparison written by the caller before the edit:
  `src/cli/src/edit_steps.cpp:1017` (a track's name) and 1026 (its sound);
  `src/app/src/score_document.cpp:1585` and 1594 (title and artist)
- No comparison by the caller: `src/cli/src/edit_steps.cpp:1040`
  (`SetTrackMix`) and 1073 (`SetStartTempo`); whether `Document::execute`
  drops a step that changes nothing was not checked
- `checkRepeatTimes` is called from core only at
  `src/core/src/commands.cpp:763` (`changeRepeats`); `SetMeasureHeader::apply`
  (`commands.cpp:236-276`) swaps the header without checking it, and
  `Song::measureHeader` (`song.cpp:498`) returns a mutable reference
- `SetMeasureHeader` is constructed directly outside `commands.cpp` at
  `src/core/src/clipboard.cpp:83` and `src/core/src/transpose.cpp:249`, and 6
  times in `tests/core/test_document.cpp`
- The rule of the named loop twice: `src/core/src/commands.cpp:669-674`
  (`saveLoop`) and `src/core/src/song.cpp:461-466` (`Song::setLoops`)
- The range check "Song: no such measure" repeated at
  `src/core/src/commands.cpp:800`, 833 and 866 besides `song.cpp:575`
- `throw` statements: `song.cpp` 35, `commands.cpp` 17, `entry.cpp` 9
- `entry.hpp` 462 lines against `entry.cpp` 1808 (26 %), about 59 free
  functions of the same shape

**ADRs.** ADR-0005 (undo with reversible commands): not contradicted; the
swap, the coarse and generic commands and the "all or nothing" stay, and
only who may construct them changes. One nuance: ADR-0005 says that "the UI
and the CLI edit through a command", which is read today as constructing the
classes directly. ADR-0123 (marks and effects are edited in core, "the front
ends parse and bind"): the candidate extends it to the eight edits left out.
ADR-0180 (refusals as a value) and ADR-0129 (the model's value types) are
not affected.

**Priority.** Not first: the area is already fairly deep (coarse commands,
and ADR-0123 applied), the measured difference is small (two edits of the
CLI without a comparison before), and the change means migrating about 108
direct constructions in the tests, so it is best done when the next edit
without a function of its own is touched.

**Explored (2026-12-01): when candidate 3 is decided or the next edit without
a checked function comes; one fix now.** Of the "eight edits without a checked
function", two have one that app and CLI skip (`changeCredit`, and
`changeTempo` at measure 0): the real gaps are 7 (a track's name, sound and
mix; inserting and removing measures; inserting and removing tracks). A bug,
deduced from the code and not run: the app's `setTempo` and the CLI's `tempo`
step build `SetStartTempo` directly, so when measure 0 starts with a tempo
change that change rules, and the edit is neither heard nor drawn but leaves
an undo step and the song marked as changed (`add-track electric-guitar`,
`append-measures 3`, `tempo-from 1 90`, `remove-measures 0`, `tempo 120`
prints 120 and plays at 90). Smaller: six CLI steps leave an undo step when
nothing changes (`mix`, `tempo`, `title`, and the measure steps with a count
of 0), where the app compares first. `SetMeasureHeader` without its checks is
not reached from the app or the CLI. 103 of the 108 direct constructions are
in `tests/core`.

**Done (2026-12-07).** The 7 missing checked edits are now declared in
`commands.hpp` (`changeTrackName()`, `changeTrackProgram()`, `changeTrackMix()`,
`insertMeasures()`, `removeMeasures()`, `insertTrack()`, `removeTrack()`), each
validating bounds and invariants before checking for a no-op or zero count.
`changeTempo()` also accepts an optional `beatUnit` so `ghostnote-cli edit`'s
`tempo <bpm> beat <d>` and `tempo-from 0 <bpm> beat <d>` route through
`changeTempo()` at measure 0 rather than constructing `SetStartTempo` directly
behind an offset-0 tempo change. `ScoreDocument` and `ghostnote-cli edit`
steps (`edit_steps.cpp`) now use the checked core edits (including
`changeCredit()` for `setSongTitle()`, `setArtist()`, and `titleStep()`), and
`editMeasure()` returns null when a measure does not change (`fill` on an
empty or full measure, etc.), leaving zero no-op undo steps in
`ghostnote-cli edit`. The swap command classes remain public in `commands.hpp`
so internal core callers and existing `tests/core/` tests continue working
without churn.

## 7. Each step of `ghostnote-cli edit` declared in one place

**Strength:** Worth exploring · **Dependencies:** in-process

**Files**

- `src/cli/src/edit_steps.cpp`
- `src/cli/src/edit_steps.hpp`
- `src/cli/src/edit_commands.cpp`
- `src/cli/README.md`
- `tests/cli/test_edit_steps.cpp`
- `tests/cli/CMakeLists.txt`

**Problem.** Seen from outside, the module of steps is deep already:
`edit_steps.hpp` (72 lines) shows 2 functions (`runStep`, `stepForms`)
against 1412 lines of implementation. The friction is inside, and one of
locality: every verb lives spread over the table `kStepForms`, one of two
`if`/`else` chains (`runEntryStep` and `runParsedStep`) and, if it reports
something, a field of its own in `StepState` (`cleared`, `restsFilled`,
`fretted`) that `edit_commands.cpp` writes twice, in JSON and in text. A new
step with a result of its own means touching up to 7 places: the table of
forms, the `if`/`else` branch, `StepState` in the header, the JSON writer,
the text writer, the README and the tests' CMakeLists. The second guiding
question is not confirmed: the CLI does not repeat logic of
`score_document.cpp`; both are thin callers of core, and the variation there
is has good reasons (for example, filling rests in the app groups by the
tracks shown and gives a notice; in the CLI it keeps the count).

**Solution.** Let each step be one entry that gathers its form, how its
words are read, what it runs and what it reports; the help and the refusal
of unknown verbs would come from that same table, and a step's result would
travel as a generic report that the `edit` subcommand prints in JSON and in
text without knowing verbs. The outside interface (`runStep`, `stepForms`)
does not change, nor does the seam with core. The README would still be
written by hand unless generating it from the table is decided.

**Measured**

- `src/cli/src/edit_steps.hpp`: 72 lines, 2 public functions (`runStep`,
  `stepForms`) and `StepState` with 6 fields; `src/cli/src/edit_steps.cpp`:
  1412 lines
- `kStepForms` at `edit_steps.cpp:49-147`: 97 forms of 92 different verbs;
  `knownVerb` (`edit_steps.cpp:150`) goes through it apart from the branches
- 88 comparisons `verb == "..."` in `edit_steps.cpp` (85 different verbs): 44
  in `runEntryStep` (lines 537 to 838) and the rest in `runParsedStep` (lines
  946 to 1401, 456 lines in one `if`/`else` chain)
- 92 verbs in the table against 85 in direct comparisons: the other 7 are
  resolved some other way, which was not checked
- `StepState` has 3 result fields tied to one verb each
  (`edit_steps.hpp:43-59`: `cleared`, `restsFilled`, `fretted`); each is
  written twice in `edit_commands.cpp` (JSON at 102-124, text at 145-158)
- `edit_commands.cpp` (346 lines) holds no comparison of a verb: it only
  calls `stepForms` (line 37) and `runStep` (line 219)
- `tests/cli/test_edit_steps.cpp`: 235 lines and 10 `TEST_CASE`s;
  `tests/cli/CMakeLists.txt`: 2716 lines, with 187 cases that run `edit` as a
  process
- `fill-rests`, `reset-layout`, `lock-breaks`, `mix-change`, `feel`,
  `fretting` and `program` appear each in `edit_steps.cpp`,
  `src/cli/README.md` (514 lines) and `tests/cli/CMakeLists.txt`, and none in
  `test_edit_steps.cpp`
- The CLI against the app: of the 17 different `core::` functions
  `edit_steps.cpp` calls, `src/app/src/score_document.cpp` (3620 lines) calls
  16 as well; of 10 kinds of command made with `make_unique` in the CLI, 9
  are made in the app too
- An example of variation with good reason, not repetition: `core::fillRests`
  at `edit_steps.cpp:1236` against `score_document.cpp:1999`
- How often it changes: of the last 150 commits at c4a5b88, 40 touch
  `src/cli/README.md` and 46 `tests/cli/CMakeLists.txt`; the seven places
  come from reading the code, not from the history

**ADRs.** It contradicts none. ADR-0005 (undo with reversible commands) and
ADR-0127 (the `EditSession` shared by the CLI and the app, cited at
`edit_steps.hpp:31-32`) stand as they are; ADR-0152 (layout adjustments)
documents `reset-layout` and `lock-breaks` and is not affected. Of these
ADRs only what the code cites and the index were read, not the whole text.

**Priority.** Not first: the outside interface is deep already and the CLI
does not repeat the app, so the gain is only locality inside when steps are
added, with no risk to correctness that would make it urgent.

**Explored (2026-12-01): when the chat panel's `edit` tool starts (#382), not
now.** Outside, the steps module is already deep. The chat panel would add a
second adapter (MCP in the app), which makes the seam real, and
`scripts/verify_architecture.py` forbids the app including `cli`, so the module
has to move anyway. No bugs: `knownVerb` and the test "the help lists every
step there is, and only those" guard both directions, and the 6 verbs in the
table but never compared are the moves of `kMoves`. "Up to 7 places" is the
most, not the usual: of the 12 commits since #292 that added a verb, 7 touched
4 places. Corrected: 96 forms of 91 verbs, 101 comparisons in three
dispatchers (`runEntryStep`, `markStep`, `runParsedStep`), and `StepState` has
7 fields. To do now: characterization tests through `runStep` and `stepForms`
(the order of the forms, the three reports and how long each lasts).

**Done (2026-12-01, ADR-0218).** Taken up before the chat, among the
foundations of the roadmap's order of work, because the piano roll's gestures
and the mixing effects' steps build on it too. The figures checked again at
`main`, commit e7c9449: `edit_steps.cpp` 1416 lines and `edit_steps.hpp` 72;
96 forms of 91 verbs; 101 comparisons of the verb (85 verbs) in the three
dispatchers, the other 6 verbs the moves of `kMoves`; `StepState` with 7
fields, 3 of them reports; `edit_commands.cpp` 346 lines;
`tests/cli/test_edit_steps.cpp` 462 lines and 14 `TEST_CASE`s, after the
characterization tests; 188 cases in `tests/cli/cases/` run `edit`.
Decided:

- Every step is one row of the table `kSteps` (`edit_steps.cpp`): its verb,
  its forms and the function that reads its words and runs it. The help, the
  refusal of unknown verbs and the dispatch read the table; the three chains,
  `knownVerb` and the list of forms are gone, and a static check refuses a
  verb declared twice or a form of another verb.
- What a step reads is the shape of its function: the song, what the run
  carries, the caret, the session it changes, or the undo history; the
  dispatch gives each kind what it reads.
- It stays in `ghostnote_cli_steps`, on core and notation only: core may not use
  notation, which `lock-breaks` needs, and the library is already the one the
  chat study names. The app links it, and no other part of `src/cli`, when it
  first runs steps; that task adds the guard's rule.
- Left as they were: the outside interface (`runStep`, `stepForms`), the
  three reports as fields of `StepState` written by `edit_commands.cpp` (a
  generic report would cost a variant and its writers for three steps), and
  the README written by hand.
- A new step now touches 2 places in the code, its function and its row, then
  the README and its cases; one that reports, 5.

## 8. Test sources found by their names, our sources' warnings from their targets

**Strength:** Strong · **Dependencies:** local-substitutable

**Files:** `tests/CMakeLists.txt`, `src/app/CMakeLists.txt`,
`cmake/GhostnoteWarnings.cmake`

**Problem.** Every Catch2 source is listed by hand in `tests/CMakeLists.txt`
(one list a module, `ghostnote_add_unit_tests`), so a test file added is a
second change in a shared file. In the app, each of our sources is named twice:
in its target and again in a `ghostnote_source_warnings` call that gives it the
project's warnings and sanitizer flags (ADR-0105), so that moc and qmlcache
output does not get them. The second list has already drifted:
`src/document_set.cpp` is in the app's sources (`src/app/CMakeLists.txt:148`)
and not in the warnings list (`:224-227`) since #273, so the app builds it
without the project's warnings; only `ghostnote_app_tests` compiles it with
them.

**Solution.** `ghostnote_add_unit_tests` finds `<module>/test_*.cpp` itself
(`file(GLOB CONFIGURE_DEPENDS)`, as `tests/cli` already finds its cases,
ADR-0213); a function next to `ghostnote_source_warnings` gives the warnings
to the `.cpp` files of a target that are in the source tree, read from the
target's sources.

**Measured**

- Of the 22 commits since c4a5b88 that touch `tests/CMakeLists.txt`, 14 add a
  test source to a list, and 11 of those change nothing else in the file.
- Of the 9 that touch `src/app/CMakeLists.txt`, 6 add a `.cpp` and name it
  twice.
- No ADR speaks of globbing; `tests/cli/CMakeLists.txt:10` and `:59` glob the
  case files with `CONFIGURE_DEPENDS` already.

**Decision.** Now (ADR-0260). The lists of `audio` and `app` stay as they are
until #417, #421 and #425, which add to them, have landed.

**Done (2026-12-02, ADR-0260).** `ghostnote_add_unit_tests(<module> LIBRARIES ...)`
finds `<module>/test_*.cpp` itself; core, io, notation, cli and update lost
their lists. `ghostnote_own_source_warnings(<target>)` gives the warnings to a
target's own `.cpp` files, so `document_set.cpp` is now built by the app with
them, with no warning to fix. The build checks 39 globs before each build where
it checked 34, in 83 to 91 ms; a build with nothing to do and the tests (2180)
are as before (`docs/performance.md`).

## 9. The app's command line read in one module

**Strength:** Strong · **Dependencies:** in-process

**Files:** `src/app/src/main.cpp`, `src/app/src/startup.hpp`,
`src/app/src/startup.cpp`, `src/app/README.md`, `tests/CMakeLists.txt`

**Problem.** `main()` declares 37 options and reads them over 171 lines
(`main.cpp:322-492`) into the 28 fields of `StartupOptions`, with 14 ways out
through `EXIT_FAILURE`. None of it can be reached from a test: the rules
between options are only met by launching the app, and three of the error
paths have a CTest case. The rule "this run is a check" is written twice
(`main.cpp:483` and `Startup::checking()`, `startup.cpp:284`), and a third,
wider list decides whether `Startup` runs at all (`main.cpp:559-560`). An
option touches up to 9 places in 6 files; `--every-view` (91914bd8) touched
`main.cpp` in four, `startup.hpp`, `startup.cpp`, the Spanish strings, the
README and `scripts/usage.py`.

Read in the code and not run, the rules this spreads lose:
`--stop-after` without `--hold` is ignored (`Startup::tick()` stops before
measuring); `--minimised` alone never starts `Startup`; six smoke modes are
picked by first match with nothing refusing two of them; `--menu layout` is
accepted but `uncoverScore()` does not close the layout menu, its list of
menus being a second copy (`startup.cpp:2826-2831`).

**Solution.** `parseStartup(arguments)` in the app's view library gives
`StartupOptions` or the error to print, with the help, the rules between
options and `checking()` in one place; `main()` only runs what it gives. The
menus the smoke test closes come from the same list `--menu` accepts.

**Decision.** Now (ADR-0261), with tests of every rule in
`ghostnote_app_tests`.

**Done (2026-12-02, ADR-0261).** `src/app/src/command_line.hpp` declares the
options from one table and reads them into a `CommandLine` or the error to
print; `main()` went from 568 lines to 178 and acts on `checking()`,
`drivesWindow()` and `windowProperties()`. The smoke test's own checks are
resolved once into `SmokeCheck`, which `Startup` switches on. 13 test cases in
`tests/app/test_command_line.cpp` reach every rule and all 16 errors; the
error texts the CTest cases expect are unchanged, and the help reads as
before in both languages (lupdate found no new string). Now refused, where they were taken and
left without a word: `--stop-after` or `--minimised` without a check;
`--hold-still`, `--follow`, `--updates-from` or `--crash-after-recovery-copy`
without `--smoke-test`, or with a file; two checks of the smoke test's own at
once; `--crash-after-recovery-copy` without `--recovery-folder`.
`--screenshot=shot.png` now renders on the GUI thread as `--screenshot
shot.png` did. The smoke test closes the layout menu too (`--smoke-test --menu
layout` passed before and passes now). The start is as fast: from the
application made to the engine made, 43.6 ms before and 43.1 ms after (median
of 15, `docs/performance.md`).

## 10. The layout job behind `LayoutMemories`

**Strength:** Worth doing · **Dependencies:** in-process

**Files:** `src/app/src/score_document.cpp:208-331`,
`src/app/src/layout_memories.hpp`, `tests/app/test_layout_memories.cpp`

**Problem.** `LayoutMemories` keeps the views laid out, but each caller runs
the sequence that uses them: find the memory, compare the songs, forget the
song, lay out, find the layout issues of the pages that changed and the
measure issues of the measures that changed, record them, then `trim()`. The
sequence is written in `layOut()` and again, shorter, in the test's helper
(`test_layout_memories.cpp:34-41`), and the rules of reuse (a page's issues
kept when the page is the same object, a measure's issues kept when it is
the same measure) are tested only through `ScoreDocument` and its event loop.
It changed in 4 of the 12 commits that touched `score_document.cpp`.

**Solution.** `LayoutMemories::layOut(song, view, font)` runs the job and
gives the pages, their issues, the staff space and whether the pages were
kept, with no Qt type; `ScoreDocument` only turns errors into its text.

**Decision.** Now, after candidate 9.

**Done (2026-12-02).** `LayoutMemories::layOut(song, view, font)` runs the job
and gives a `ViewLaidOut` (pages, their issues, the measure issues, the staff
space, whether the pages were kept) or the error, with no Qt type;
`ScoreDocument`'s `layOut()` went from 52 lines and two helpers to 30 lines
that add the music font and turn the error into its text. `shownTracks()`
moved with it, and `kAllTracks` is checked against `ScoreDocument`'s. Three
new tests reach the rules of reuse without the window: a view shown again
gives the same pages and lists; after an edit to the last measure the first
page and its list of issues (non-empty, from a measure wider than the page)
are the same objects, the measure issues a new list, and an edit that leaves
every voice as long gives the same list again; a layout that fails says why
and keeps nothing. Making the first page's issues be found again fails the
second test. The job's figures, release build: 74 ns for a view shown again,
34.6 us for an edit to the last of 120 measures, 1.15 ms for a first layout
(`docs/performance.md`). No ADR: nothing is decided anew.

## 11. A text tab's reading options, a module of their own

**Strength:** Worth doing · **Dependencies:** in-process

**Files:** `src/app/src/score_document.cpp:1594-1718`,
`src/app/src/score_document.hpp:1171-1185`,
`src/app/qml/ReadingOptionsDialog.qml`

**Problem.** The text a tab was read from, its options, its string counts,
and the options and warnings recorded with each revision for undo live in
five members and three private functions of `ScoreDocument` (#418). Read in
the code: the dialog builds each request from the options applied, not from
those asked last, while `readAgain` skips options equal to the applied ones,
so two changes made while a read is running can lose the second; and
`newSong()` keeps the reading state of the song before.

**Solution.** The reading state and its rules behind a small interface,
tested without QML; `ScoreDocument` keeps the `QVariantMap` it shows and the
worker lane.

**Decision.** Now: the two faults first, each with its test.

**Done (2026-12-02).** Both faults had a test that failed first: a change
made while a read ran lost the one before (the dialog built it from the
options of the song shown), choosing again the options in use while a read
ran let the read replace the song, and `newSong()` on the same document left
Reading options to read the old text in place of the new song. The rules now
live in `TextReadings` (`src/app/src/text_readings.hpp`): the text, the sizes
of its staves, the options read with and those asked last, which the dialog
shows (ADR-0262), and the options and warnings of each state undo returns to.
`ask()` says whether to read, do nothing or drop the read that runs;
`failed()`, `replaced()` and `returnTo()` keep the rest. `ScoreDocument` lost
five members and a struct and keeps the `QVariantMap`, the worker lane and
the undo step; `newSong()` ends the reading. Three tests reach the rules
without the window. Release build: 10.6 ns to decide about options asked,
88.8 ns to record a reading put in place and return to the one before,
against 17.4 us to read the small tab again; an open song read from text
keeps one more set of options, 32 bytes (`docs/performance.md`).

## 12. The CLI's song file: one argument, one opening, its warnings kept

**Strength:** Worth doing · **Dependencies:** in-process

**Files:** `src/cli/src/common.hpp`, `src/cli/src/common.cpp`, the
subcommands that read a song

**Problem.** The song file is declared in 8 subcommands with 4 help texts;
`openSong` (`common.cpp:77-83`) drops the warnings of the read, among them
"saved by a newer Ghostnote" (ADR-0139), which `edit` and `dump`, opening the
file by hand, do print; a failure names the file in some subcommands and not
in others, and none gives the extensions that can be opened as a hint.

**Solution.** One way to declare the song argument and one `openSong` that
fails with the path and the extensions, and passes the warnings on.

**Decision.** Now.

**Done (2026-12-02).** `addSongFile(command, file)` declares the song file of
7 of the 8 subcommands with one help text (`render-audio` keeps its own line,
which reads the same, for the audio export work to take: #417 changes the line
after it), and `openSong(file)` gives the song or a
`Failure`: a file of another kind names the extensions read (as `hint` and
`valid`, ADR-0230), a missing one says "no such file" whatever its format
(Guitar Pro and MIDI named the path themselves, the others did not), and
every failure starts with the file. What the file could not give goes to
stderr, `warning: <file>: ...` as `edit` writes it, which leaves `--json`'s
reply alone. Five cases failed before the change and pass after; one case
that wanted its error on stderr's first line now looks for it at the start of
a line. Of the 50 songs of the test corpus, 23 now say something, 38 lines in
all, at most 4 (703 bytes) for one; `read band.gp` takes 47.2 ms against 48.3
before (dev build, median of 22 runs).

## 13. Values read from words once, and one convention for ranges

**Strength:** Worth doing · **Dependencies:** in-process

**Files:** `src/cli/src/edit_steps.cpp`, `src/cli/src/common.cpp`,
`src/cli/src/file_commands.cpp`, `src/cli/src/theory_commands.cpp`,
`src/cli/src/edit_commands.cpp`, `src/cli/src/read_commands.cpp`

**Problem.** A time signature is read in 5 places with 3 different failures
(with a hint at `file_commands.cpp:45` and `:233`, without at
`theory_commands.cpp:379` and `:437` and `edit_steps.cpp:448`); a tuning
("a preset, else open strings") inline twice in the steps beside
`tuningFromOption`; a key and a duration fail with texts written twice. The
cause: `common.cpp` is built into the executable, outside the steps library
(`src/cli/CMakeLists.txt`), so the steps cannot use it. And `--measures`
means FIRST LAST in `read` and `find` but FIRST COUNT in `fretting`: the same
words give another range.

**Solution.** The readers of values and their failures in the steps library,
used by the steps and the subcommands; `fretting` takes its range as `read`
does.

**Decision.** Now, after candidate 12.

**Done (2026-12-02).** `src/cli/src/values.hpp`, in the steps library, reads
a time signature, a tuning, a key and a duration from words, and the range of
`--measures`, each giving the value or a `Failure`, which moved there from
`common.hpp`; a step throws it as a `StepSyntaxError` (a new constructor), a
command prints it (ADR-0263). The five readings of a time signature, the
three of a tuning, the three of a key and the two of a duration are one each;
`tuningFromOption()`, `unknownTuning()`, `unknownKey()` and the steps' two
hints are gone. The failures read alike ("unknown tuning: lute" in a command
became "not a tuning: lute", as the step said; `meter`, `rests` and the `time`
step gained the hint). `fretting --measures` is FIRST LAST, from 0, as `read`
and `find` take it. Eight CLI cases failed on the binary before the
change (three new failures, the fretting range, the texts that changed);
`tests/cli/test_values.cpp` reaches the readers without the executable.
Release build: reading a tuning by its strings takes 169 ns against 161 ns
parsed inline as before, a time signature 17 ns, a key 28 ns, a duration
18 ns, and a tuning that is none 643 ns with the presets listed. Left as they
are, for their owners: `render-audio --measures` counts from 1 (audio
export), and the steps `transpose`, `fretting` and `copy` take `<m> <n>` as
the first measure and how many, as their forms say.

## 14. The READMEs checked against what the code declares

**Strength:** Worth doing · **Dependencies:** local-substitutable

**Files:** `src/cli/README.md`, `src/app/README.md`,
`tests/cli/test_edit_steps.cpp`, `src/cli/src/app_commands.cpp`

**Problem.** The READMEs copy what the code declares and nothing checks the
copies: the app's options summary lacks 13 of its 37 options (`--hold-still`
appears nowhere); the CLI's synopsis lacks options of `edit`; the steps column
of `app_commands.cpp` paraphrases three forms wrongly (`pitch`,
`insert-measures`, `mix-change`) and its test checks the verbs only; and
`test_edit_steps.cpp` keeps a third copy of the 98 forms, written while
candidate 7 moved them.

**Solution.** Tests that every step form, every CLI option and every app
option are in their README, and that each command's steps are forms the
steps declare; the copies brought up to date.

**Decision.** Now.

**Done (2026-12-02).** Three checks, each red on the copies as they were
(ADR-0264). `cli.readme_names_what_is_declared` (`tests/cli/readme_names.py`)
wants every subcommand in the CLI's synopsis with every option it takes, and
every form `edit --help` lists written out in backticks: it found six options
and 20 forms missing. A test in `tests/app/test_command_line.cpp` wants every
option `declareOptions()` declares in the summary of the app's command line:
13 were missing, `--hold-still` now has its line. The steps column of
`app-commands` is fitted to the forms, not only its verbs: a word among a
value's choices, a value of its own whose choices are among them, a group left
out or kept, never `...`; four steps of `edit.measure` were written as `...`.
The three steps the review called wrong (`pitch`, `insert-measures`,
`mix-change`) fit their forms with some values given, as the table means
them. The copy of the 98
forms in `test_edit_steps.cpp` is gone, the README holding their words. Tests
only: the README check takes 3.0 s (46 runs of the CLI), the table's 111 steps
13 ms; `app-commands` grew 42 bytes.

## 15. Paged replies in one module

**Strength:** Later · **Dependencies:** in-process · **Status:** not started

The steps of a reply cut into pages (ADR-0234) are written three times
(`read_commands.cpp:113-143` and `:441-483`, `edit_commands.cpp:310-419`),
each with its own rule for the size of an item. A `printPaged` would test the
counting once; with three replies of different shapes it would mostly move
code. **Decision:** when a fourth paged reply comes.

## 16. The app's CTest cases through one function

**Strength:** Later · **Dependencies:** local-substitutable · **Status:** not started

44 `app.*` cases are written as `add_test`, with the offscreen environment
repeated 11 times and a list of 23 names that a new smoke case joins by hand.
Only 5 cases were added in 46 commits, and the list holds `app.smoke_mix`.
**Decision:** with the piano roll's cases, after its task.

## 17. The start-up scenarios, each with its own state

**Strength:** Later · **Dependencies:** in-process · **Status:** not started

`Startup` (3840 lines) queues 142 steps from 32 `queue*` functions that share
66 members, about 40 of them used by one scenario; its tests read 29 printed
lines and 167 QML properties, and no test can link it, `startup.cpp` being
part of the executable's QML module. A step runner tested against a fake
document and scenarios that own their state would pay in locality, but touch
the audio export, SoundFont, SFZ and track-row scenarios of other tasks.
**Decision:** after them; candidate 9 takes the command line out first.

## 18. One module for the music font

**Strength:** Later · **Dependencies:** in-process · **Status:** not started

`Bravura.otf` is read twice (`score_document.cpp:155`, `score_painter.cpp:268`)
and `ScoreDocument::painter()` is on the document's interface for
`score_page.cpp` alone. **Decision:** when the font is next touched.

## 19. The page bands kept apart from `ScoreDocument`

**Strength:** Rejected · **Dependencies:** in-process

The bands of each page (#420) are kept beside the pages and reconciled in two
places of `score_document.cpp`, but they have one caller and are tested
(`test_score_editing.cpp`). Moving them into `page_bands.hpp` would gain
little. **Decision:** rejected.

## 20. Which state of the song each follower holds

**Strength:** Strong · **Dependencies:** in-process · **Status:** done
(2026-12-03, #460, ADR-0284)

**Files:** `src/app/src/score_document.cpp` (`requestLayout`, `resequence`,
`apply`, `save`, `edited`, the recovery copy),
`src/app/src/score_document.hpp`

**Problem.** Seven handles held the song in one state or another: the
document, `song_`, `pagesSong_`, `sequenceSong_`, `sequencing_`,
`recoverySong_` and `tracksOf_`. Four mechanisms said which state each held:
the document's revision, `documentsMade_`, the identity of a `shared_ptr`,
and the lanes' `drop()`. The rule for what arrives late was written twice,
and differently. `resequence()` kept the song; `apply()` put back the one it
had laid out. So a layout that ended after an edit that lays nothing out
(`SetTrackMix`, `SetLoops`, a volume or pan `SetMixChanges`) took that edit
away. A save then wrote the state laid out and marked the newer revision
saved: the file lacked the change, and `modified()` said nothing was left.

**Done.**

- **The fault, shown first.** A test through the document failed first on
  the three platforms: the mix was back at its default after the layout, the
  file saved lacked it, and `modified()` was false.
- **`SongStates`.** It holds the song as its last edit, undo or redo left it,
  and which state the pages, the sequence and the recovery copy hold. The
  pages and the sequence follow the song while no step since changed what
  they are made of (ADR-0111).
- **`ScoreDocument`.** Five of its fields went. `tracksOf_`, a cache of the
  track list, stays.
- **Tests.** Eight run edits and deliveries in any order, without an event
  loop.
- **On the way.** `lockBreaks()` stopped refusing after a change of the mix,
  and the recovery copy is known by the revision it holds.

## 21. The song replaced in one place, its state built whole

**Strength:** Worth exploring · **Dependencies:** in-process · **Status:**
waits

**Files:** `src/app/src/score_document.cpp` (`open`, `openText`, `load`,
`recover`, `newSong`, `apply` for a song opened, `fail`),
`src/app/src/document_set.cpp`

**Problem.** Four entries replace the song: a file, text pasted, a copy
recovered and a new song. They go through two paths, `newSong()` and
`apply()` for a song just opened, and each path resets its own part of what
belongs to a song. Read at 83bfca4:

- Text pasted keeps the file of the song before, which `newSong()` clears.
- Neither path clears the copy a song was recovered from, nor the mix a fader
  previews.
- "Unsaved, `historyChanged()`, write the copy" is written twice.

`newSong()` changed in 7 of 60 commits, one for each new piece of a song's
state, and candidate 11 found a fault of the same kind.

**Explored (2026-12-03): wait.** `DocumentSet` replaces a song only in a
document that holds none (`emptyOrNew()`). None of these differences is
reached from the window; only the smoke test's scenarios call `newSong()` on
a document in use. Take it up, a test first, when a song can replace another
in a document that holds one: going back to the file saved, opening again a
file changed on disk, or the chat replacing the song.

## 22. What playback plays, in one module

**Strength:** Worth exploring · **Dependencies:** in-process · **Status:**
waits

**Files:** `src/app/src/score_document.cpp` (`sequenceFor`,
`takeSequence`, the readings of time), `src/app/src/audio_controller.cpp`
(`prepareNextPass`), `src/app/qml/Main.qml`

**Problem.** Sequences are built in two modules:

- the document builds one for each edit and change of speed;
- `AudioController` builds the speed trainer's next pass, which the document
  then takes through `takeSequence()`.

The speed lives in `practice_` and in each `Sequence`. Nine readings of time
(`cursorAt()`, `measureAt()`, `jumpAt()`, `measureStart()`, `secondsAt()`,
`sectionMarks()` and others) are reached only through the document, five of
them only by the smoke test.

**Explored (2026-12-03): wait.**

- **The readings of time** are adapters of a few lines over `audio::Sequence`
  and `notation`, whose own tests cover what they compute. Made into pure
  functions, they would be tested twice.
- **The handoff of the trainer's pass** is held by the four transport tests
  of speed and the trainer. Moving it touches what plays in real time, with
  no failure seen.

Take it up when a third place builds a sequence (the piano roll's or the
lower panel's playback, a count-in), or when the handoff fails.

## 23. The recovery copy's schedule, with tests of its own

**Strength:** Worth exploring · **Dependencies:** local-substitutable ·
**Status:** done in its lighter form (2026-12-03, #461)

**Files:** `src/app/src/score_document.cpp` (`keepRecovery`,
`writeRecovery`, `setRecoveryFolder`), `tests/app/test_score_saving.cpp`

**Problem.** The rules of ADR-0106 ran only behind a five-second clock that
no test waited for; the one test called `writeRecovery()` itself. The rules:

- write five seconds after the first change, not started again by the next
  ones;
- try a write that failed again;
- discard a copy recovered once this run's copy holds its song;
- remove the copy when the song is saved or the folder changes.

**Done.** The rules stay where they were, two functions side by side: what
they lacked was tests. `recoveryDelay()` can be set, and four tests go
through the document as the window does:

- a change is copied while the edits go on, and a save removes the copy;
- an undo back to the state copied writes nothing;
- another folder moves the copy;
- a copy recovered goes once this run's copy holds its song.

Not covered: a write that fails and is tried again, and a change made while
a write runs. A module with a clock and a store that tests replace, if those
two need tests or the rules grow.

## 24. The layout adjustments and the dragging of grips

**Strength:** Speculative · **Dependencies:** in-process · **Status:**
rejected for now

**Problem.** 20 members (4 properties, 16 invokables) and eleven commands of
5 to 15 lines with a preview of their own: the group that grew most since
ADR-0128.

**Why not now:**

- 71 tests already cross its interface;
- the caret is its only caller;
- the dependency this pass found, `lockBreaks()` needing the pages laid out
  from the very song edited, went with candidate 20.

**Decision:** with the piano roll, its second caller.

## 25. The lower panel's time axis, one module

**Strength:** Strong · **Dependencies:** in-process · **Status:** done
(2026-12-03, #465, ADR-0286)

**Files:** `src/app/qml/LowerPanel.qml`, `src/app/src/time_ruler.cpp`,
`src/app/src/lower_panel.cpp`, `src/app/src/audio_controller.cpp`,
`tests/app/test_lower_panel.cpp`

**Problem.** The window of time the panel shows lived in QML, which wrote its
sums in 8 places. The ruler and the grid each took the document, the start
and the scale, and each worked out the marks of the same window. Following
playback, the pause after a scroll by hand, the zoom's anchor, the view kept
within the song, the seek from a click and ADR-0265's fourth point ("an edit,
a new sequence or another speed leave it where it was") had no test; only the
smoke test crossed the panel, by 6 object names.

A fault, deduced: QML scaled the playback position by the document's speed,
which `setSpeed()` changes at once. The ruler scaled the sequence by its own
speed, and the sequence at the new speed is made on a worker. The position
counts in the sequence the transport plays, which changes later still. Until
then the cursor stood off the ruler's marks.

**Done.**

- **`TimeAxis`** holds the window, the marks, the cursor and the moves of the
  view; the ruler, the grid and the cursor read it, and the lanes to come will
  too. QML keeps the panel's layout and its input. `ScoreTimeAxis` gives the
  axis the score's sequence.
- **The fault.** The transport tells the speed of the sequence its position
  counts in (`positionSpeed`), and the axis converts each side with its own
  speed.
- **Tests.** Five through the axis: the marks worked out once; the cursor on
  its measure's mark at any speed and across another sequence; following
  playback and the hold after a scroll by hand, on a clock the test sets; the
  view left where it was; the zoom about a point and the seek. One through the
  transport, the position's speed before and after the new sequence plays.
  The smoke test zooms through the axis.

## 26. One track engine behind the player and the offline renderer

**Strength:** Strong · **Dependencies:** in-process · **Status:** done
(2026-12-03, #466, ADR-0287)

**Files:** `src/audio/src/player.cpp`, `src/audio/src/offline_renderer.cpp`,
`src/audio/src/playback.hpp` (`detail::`), `src/audio/src/program_set.hpp`,
`tests/audio/test_export_matches_playback.cpp`, `tests/audio/test_player.cpp`

**Problem.** What plays and what is exported go two parallel ways that share
12 pieces of `detail::` and are kept in step by tests of equality. Of the 4
commits that touched the offline renderer, 3 changed the player by the same
rule (#444, #423, #425). Written twice:

- the program in force at a frame, a `find_last` in the renderer and a
  `lower_bound` in the player;
- the release of the notes at the end of a range or of a pause;
- the master's limiter.

The 7 tests of equality all play the built-in synthesizer: none a sound bank,
a program change, a stereo sound or a mute, and none renders a range that
starts after a program change.

**Done.**

- **`detail::makeTracks()`** (`src/audio/src/track_engine.hpp`) makes a
  song's tracks once for both: each track with something to play, then the
  metronome's, with its events in frames, its program changes, its curve of
  volume and pan, buffers for a block and a right channel for a stereo
  sound; the headroom; a stem's track alone, at the mix's headroom.
- **`detail::EngineTrack`** seats itself on the program in force at a frame
  (`ProgramChanges`, one implementation), plays a block letting every note go
  where a range ends, runs what still rings, follows what it skips and gives
  its level at a frame. **`detail::master()`** is the master's chain both mix
  through.
- **The seam for sounds** (`SoundOf`) has three adapters: the player keeps a
  track's sound while it stays the same, the render makes each anew, and the
  tests give sounds of their own.
- **Left in each.** The player keeps what is real-time only: the atomic
  faders, the chase (ADR-0222), the count-in, the loop's handover and the
  sounds kept. The render keeps the range, its threads and its log.
  `TrackPlayer::included`, always true since #423 and #444, went.
- **Tests.** Six through the engine: which tracks get a sound and the
  metronome's place, a stem and its headroom, the program where a seek
  lands, the level along the mix changes, a stereo sound and the release at
  a range's end, and the master. One through the render: a range that
  starts after a program change, on the program in force there.

What it does not share is how each mixes a block: the player's pieces
(count-in, loop, held at a pause, a fader that moves) and the render's
threads differ, and both mix through `mixInto()` and `mixAlong()` already.
Each track's chain of effects (Milestone 8) comes in through the engine,
once. It is not candidate 22, which is about where sequences are built.

## 27. One export request, one report

**Strength:** Worth exploring · **Dependencies:** local-substitutable ·
**Status:** waits; its fault fixed (2026-12-08)

**Files:** `src/audio/include/ghostnote/audio/audio_export.hpp`,
`src/audio/src/audio_export.cpp`, `src/cli/src/audio_commands.cpp`,
`src/app/src/audio_file_export.cpp`, `src/app/src/audio_controller.cpp`

**Problem.** The interface of `audio_export.hpp` asks each caller to follow 9
steps, in an order nothing checks: about 150 lines in the CLI and 80 in the
app. The names of the formats (`wav16` to `ogg`) are in 6 places of 5 files,
and the default targets (-1 dBFS, -14 LUFS) are written twice.
`RenderOptions::track` is overwritten without a word, and `ExportFile` mixes
3 fields given with 5 returned. On quality and dither the CLI refuses what the
app drops in silence; nothing says whether that is meant.

A fault, read and not run: with stems, `exportFiles` returns the stems alone,
and the mix's measure stays in a variable of `exportAudio`. The app and the
CLI report `files.front().rendered`, so they show the loudness and the peak
of the first stem as the export's; the gain is the mix's. No test exports
stems normalised and checks the report.

*Fixed 2026-12-08:* `exportAudio()` returns an `ExportReport`, whether every
file was written and the mix as written, the measured one beside stems
normalised. The CLI and the app report it; a CLI case and an app test export
stems normalised and check the line. The request and the report as one
module still wait.

**Proposed.** A test that shows the fault, and its fix, first. Then one module
takes the request and returns the report, the CLI's and the app's
differences of policy given as parameters. The difference between a format
and an extension (ADR-0251) stays.

## 28. A track's mix changes in core: candidates 3 and 4, counted again

**Strength:** Strong · **Dependencies:** in-process · **Status:** done (ADR-0297), the
first step of "Volume and pan in the lower panel" (`docs/roadmap.md`)

**Problem.** The raw vector is now used in 18 files, 45 times, against 16 and
43: both new uses are in the CLI (`compact_notation.cpp`). The value in force
is copied once more, for the program, in `withSoundAt` (`mix_changes.cpp`),
which the first review missed. The three differences between importers that
look accidental are still there, and the snapshots of MIDI and MusicXML that
the plan starts with do not exist yet. #425 added no caller: `mixAlong` sits
inside audio, under `Sequence::mixPoints`.

**Proposed.** What candidates 3 and 4 proposed: the module of reading in core,
then the settling, the importers its adapters, the three differences decided
in an ADR. It is no new candidate: the condition the review set, mix changes
touched again, is met now, and volume and pan in the lower panel would be the
fourth expansion in play order.

## 29. The kinds of lane declared once

**Strength:** Worth exploring · **Dependencies:** in-process · **Status:**
Settled in ADR-0298: lane specifications (`kLanes`) live once in
`src/app/src/lower_panel.cpp`, `Main.qml` builds the View submenu via
`Instantiator`, and `src/cli/src/app_commands.cpp` lists `panel.lane*`.

**Files:** `src/app/src/lower_panel.cpp`, `src/app/qml/Main.qml`,
`src/app/qml/LowerPanel.qml`, `src/cli/src/app_commands.cpp`

**Problem.** A new lane is written in 4 places of 3 files: its id and its name
in `lower_panel.cpp`, the View menu's items written by hand in `Main.qml`, and
its command in `app_commands.cpp`. The tool row's menu comes from the model.
`LowerLanes` holds 4 lanes by position, and `first()` and `smallest()` look
for index 0. One delegate draws every lane, empty today: a hypothetical seam.

**Proposed.** Each kind of lane declared once (its id, name, heights, order
and what draws it), the model, both menus and the commands made from that.
ADR-0265's fifth point leaves what a lane shows to later tasks; this decides
it with the first of them. Not before: today there is one kind.

## 30. The warnings and curves both Guitar Pro readers share

**Strength:** Speculative · **Dependencies:** in-process · **Status:** after
1.0, if at all

**Problem.** 14 texts of warnings are written twice, in `guitar_pro.cpp` and
`guitar_pro_binary.cpp`, and ADR-0277 treats them as a contract; they were
already told apart from MIDI's. Each feature from #426 to #437 touched one
source file, one test, one function of `generate.py` and one line of
`SOURCES.md`.

**Why not now.** A module "Guitar Pro's effects into core" fails the deletion
test: it would hide 15 to 20 lines behind an interface nearly as large. Look
again when the effects after 1.0 (volume swell, strumming, tempo transitions)
reach both readers. The percussion warning goes with candidate 28.

## Sixth pass (2026-12-08)

- **Scope:** the 58 commits from dd1455e to `main` at 7fe8f7d (#463 to #524),
  read area by area (the app, audio, io and core), after the fifth pass
  (candidates 31 to 37, recorded with #504). Candidates 1 to 37 are not proposed
  again. The figures were counted at 5ad696f; those behind candidate 38 were
  counted again at 7fe8f7d. A fault called deduced was read from the code,
  not run.
- **Decided (2026-12-08):** 38 done (ADR-0360). The others are tied to the
  work that touches their code, which other contributors hold now:
  - 39 and 44 after 38;
  - 40 with the saving and recovery work;
  - 41 after #504 and the dynamics lane;
  - 42 after the translations in progress;
  - 43 when the sound banks' loading is next changed;
  - 45 once a test reaches it by editing.

| # | Candidate | Strength | Dependencies |
|---|---|---|---|
| 38 | Every reader ends in one finish | Strong | in-process |
| 39 | The formats declared once | Worth exploring | in-process |
| 40 | A whole file published one way for io and the app | Worth exploring | local-substitutable |
| 41 | A worker job's failure told one way for each kind of job | Worth exploring | in-process |
| 42 | The names of edits declared once, their translations checked | Worth exploring | in-process |
| 43 | The chain of sound banks stacked in one place | Worth exploring | local-substitutable |
| 44 | One rule for text that is not UTF-8 | Speculative | in-process |
| 45 | The limit on offsets kept when writing as well | Speculative | in-process |

### 38. Every reader ends in one finish

**Done (2026-12-08, ADR-0360).** Each of the six readers wrote its own end:

- `validateImportedSong()` was called in 6 places;
- what the parsing threw became a `FormatError` in 7 places, by 3 rules and
  4 prefixes;
- only MIDI and Guitar Pro named the path in "cannot open", with
  `path::string()`.

On Windows that last one threw `std::system_error` out of the reader for a
name outside the ANSI code page. The test that showed it is in
`tests/io/test_import_finish.cpp`. Now `detail::finishImport()` ends every
public entry once, and `caughtFormatError()` is the one rule. The native
reader's `ReadError` and MusicXML's `readScore()` are gone.

### 39. The formats declared once

**Files:** `src/io/src/open.cpp`, `src/app/src/score_document.cpp`
(`nameFilters`), `src/cli/src/file_commands.cpp` (`foreignFormat`,
`kImportTypes`, `runImport`), `src/cli/src/common.cpp`

**Problem.** The second pass noted it, and it still holds. The extensions
are written in 4 places of 3 modules:

- io's `kExtensions` and 3 `among()` lists;
- 4 groups of the Open dialog's filters;
- the CLI's `foreignFormat`, `kImportTypes` and help.

They are also lowercased in 3 places. `runImport` picks a reader by extension
apart from `io::openFile`, because `openFile` takes no options of a format
(`TextTabOptions`).

**Proposed.** One table of formats in io: the extensions, the name, the reader
and its options. `openFile`, the dialog's filters and the CLI's types are
made from it. This comes after 38: the table names the reader the finish ends.

### 40. A whole file published one way for io and the app

**Files:** `src/io/src/archive.cpp` (`TemporaryFile`,
`writeFileAtomically`, private to io), `src/app/src/recovery_store.cpp`,
`src/app/src/score_document.cpp` (the PDF), `src/audio/src/audio_export.cpp`

**Problem.** "A temporary file, flushed, renamed over the file, tried again,
undone" is written 4 times. io's recipe is private, which leaves two gaps:

- the recovery store copied the flushing (about 80 lines: `syncFile`,
  `syncPath`, `renameOver`) without the retry of #478;
- the PDF goes through `QSaveFile`, without the one writer at a time of
  ADR-0291. Deduced: two exports of one `.pdf`, or a viewer holding it, fail
  where a `.musicxml` export waits.

**Proposed.** Make io's recipe public and able to publish a set of files whole
or not at all; the recovery copy and the PDF use it. Audio keeps its own,
because audio may not use io: the rule that left candidate 37 waiting.
Keeping the previous generation may be the recovery store's own rule. Saving
and recovery are other contributors' work now, so take it up with them.

### 41. A worker job's failure told one way for each kind of job

**Files:** `src/app/src/when_done.hpp`, `job_lane.hpp`, `score_document.cpp`,
`audio_controller.cpp`, `score_page.cpp`

**Problem.** After ADR-0295 the machinery is right, but its interface still
asks each caller for its policy:

- 18 calls in 3 files write their own failure handler;
- "Could not save/export %1" is written 12 times;
- saving, exporting and the PDF have two error paths: a `catch` inside the
  job and the handler outside it.

Deduced: `exportAudio` clears the progress before `exportFailed`; the other
exports do not.

**Proposed.** The failure policy of each kind of job (save, export, layout)
in one place. It waits for #504, which moves the device's jobs out of
`AudioController`, and for the dynamics lane's changes to `ScoreDocument`.

### 42. The names of edits declared once, their translations checked

**Files:** `src/app/src/score_document.cpp` (`kEditNames`, `kTuningNames`),
`src/app/src/tuner_controller.cpp` (`kTuningLabels`), the commands of
`src/core/src` (`commands.cpp`, `entry.cpp`, `retune.cpp`, `fretting.cpp`
and 11 `name()` overrides)

**Problem.** A command's name is a literal where it is made. `ScoreDocument`
translates it from a table of 66 rows, and `translated()` falls back to
English without a word. 15 names were missing; the translations in progress
add them. Two tables translate `Tuning::presetNames()`.

**Proposed.** Core declares the names its commands give, and a test of the
app requires a translation of each. It does not contradict ADR-0218, which
covers the CLI's step verbs. It comes after the translations in progress.

### 43. The chain of sound banks stacked in one place

**Files:** `src/cli/src/audio_commands.cpp` (466-496),
`src/app/src/audio_controller.cpp` (1166-1181), `sfz_bank.hpp`

**Problem.** "Built-in, then a SoundFont, then each SFZ instrument on top" is
stacked in 2 places, in 2 orders:

- the CLI follows its command line, and reads a file named twice once;
- the app puts basses, then guitars, and finds the type of a stored bank
  again with `dynamic_cast<SfzBank>`.

Nothing says what happens when two SFZ instruments claim the same tracks.

**Proposed.** One module of audio that stacks the chain by one rule, for the
CLI and the app, tested with `make_test_sfz` and `make_test_soundfont`.

### 44. One rule for text that is not UTF-8

**Files:** `src/io/src/utf8.hpp`, `midi_import.cpp`, `text_tab.cpp`,
`song_invariants.cpp` (`checkUtf8`), `musicxml.cpp`

**Problem.** MIDI and text tablature repair a bad byte with U+FFFD, in 9
places. MusicXML and GPIF do not, and `checkUtf8` refuses the whole import.
Deduced: one bad byte in a MusicXML track name fails the file, while the same
byte in MIDI imports.

**Proposed.** The rule (repair with a warning, or refuse) decided once, in the
finish of candidate 38.

### 45. The limit on offsets kept when writing as well

**Files:** `src/io/src/song_invariants.hpp` (`kMaxOffsetDenominator`, 2^22),
`src/io/src/native_format.cpp`, `src/core/src/commands.cpp`

**Problem.** The largest denominator of a change's offset (tempo, mix) is
checked when reading only. Deduced: a song edited past it saves, then does not
open again.

**Proposed.** The invariant in core, where an offset is made, once a test
reaches it by editing.

### Waiting candidates, counted again

- **27.** Its fault was still there at 7fe8f7d (with stems normalised, the
  app and the CLI reported the first stem's `rendered` as the export's) and
  is fixed since: `exportAudio()` reports the mix, tested from the CLI and the
  app. The format names appear 26 times in 8 files, where it counted 6
  places in 5. The default targets are in 3 places, where it counted 2.
- **34.** Also: `kMaxSfzSampleBytes` bounds WAV and FLAC reading in general,
  and `readSamples` checks `maxBytes` after decoding. The peak of memory is
  then about the threads times 256 MiB (deduced).
- **17.** `startup.cpp` holds 4713 lines, 167 steps and 36 `queue*`
  functions; its condition has not come.
- **The effects chain (Milestone 8).** Three things are still written in both
  `Player` and `OfflineRenderer`: the quiet track's rule (ADR-0222), the
  choice between `mixInto` and `mixAlong`, and `master()`. A chain that does
  not go through the track engine (ADR-0287) would land in two loops of
  mixing.

### Looked at and not taken

- Recovery after a device is lost, shared by the transport and the tuner:
  there are two recoveries of two devices, and no second adapter.
- `themes.hpp`: a small interface, with 8 tests.
- `archive.cpp`'s growth: depth of implementation.
- `key_index.hpp`, `warnings.hpp` and `block_timer.hpp`: deep and tested.
- `sfz_bank.cpp`, for its size: cutting it would not shrink its interface.
- `BuiltinSound` passing straight to `Synth`, and the decorators of
  `TrackSound`: speculative, with no fault today.
- `ToneRequest`: one uneven block, which the next one corrects.

## Seventh pass (2026-12-09)

- **Scope:** the 47 commits from #525 to #567, up to `main` at a4a87f1:
  Milestone 8's effects, the recording (Milestone 6) and played timing.
  Candidates 1 to 45 are not proposed again. A fault called deduced was read
  from the code, not run.
- **Decided (2026-12-09):**
  - 46 and 48 done (ADR-0387, ADR-0388);
  - 52 done as a test suite, which also settles 51's rule;
  - 47 joins 46's module as Milestone 6 lands;
  - 49 and 50 wait for the work that holds their files;
  - 53 and 54 go to the lanes' work.

| # | Candidate | Strength | Dependencies |
|---|---|---|---|
| 46 | One end of the mix for playback and the render | Strong | in-process |
| 47 | The song's recording held by the song and played by the track engine | Strong | in-process, local-substitutable (files) |
| 48 | Written-measure seconds walked once | Strong | in-process |
| 49 | When and how loud a note sounds, answered in core | Strong | in-process |
| 50 | Note batch edits in core, not in `ScoreDocument` | Strong | in-process |
| 51 | What a mixing effect's kind is, said once | Worth exploring | in-process |
| 52 | The chain's contract as one conformance suite | Worth exploring | in-process |
| 53 | A played note and its written note, found in one place | Worth exploring | in-process |
| 54 | One automation target behind the mix and effect lanes | Worth exploring | in-process |

### 46. One end of the mix for playback and the render

**Done (2026-12-09, ADR-0387).** Candidate 26 (ADR-0287) put the track's
chain in the track engine and left "how each mixes a block" for when the
buses came. They came, and what follows the tracks was written in both
`Player` and `OfflineRenderer`:

- the sends;
- the buses' finish;
- the clicks delayed with the master's lookahead;
- the guard at full scale.

That made seven calls to `detail::Buses` in the same order, twice. Now
`Buses::open()` opens a block and `Buses::end()` ends it.
`mixTrackAlong()` mixes a track along its changes over the block's
`SongPiece`s, which the player and the render both make. The steps between
are private, and the tests cross `open()` and `end()`
(`tests/audio/test_track_engine.cpp`). `audio.export matches playback` still
holds to the sample.

### 47. The song's recording held by the song and played by the track engine

**Files:** `src/audio/include/ghostnote/audio/recording_playback.hpp`,
`recording_sync.hpp`, `recording_stream.hpp`,
`src/app/src/recording_controller.cpp` (`runLoadWorker`),
`src/io/include/ghostnote/io/gp_recording.hpp`, the native format (no
recording)

**Problem.** About 7,670 lines of recording had no path to the sound when
this pass began:

- core and the native format hold nothing of it;
- `RecordingPlayback` had no caller outside its test;
- the controller keeps settings without undo, and the load pipeline lives in
  the app, out of the CLI's reach (ADR-0003);
- the volume has two rules: `RecordingSettings` clamps it to [0, 1], the
  controller and `RecordingPlayback` to [0, 2].

**Decided.** Milestone 6 is wiring playback now (#570). The recording joins
the end of the mix (46) in `end()`'s `mixPast`, beside the clicks. That
keeps it past the master's chain but under its guard, and as late as the
delayed mix. Then playback and the render cannot place it apart.

The rest belongs to that milestone: the song holding the recording as a
value (as ADR-0381 and the roadmap ask), "open a recording and make it
playable" in audio, and one volume rule. ADR-0385 says "callers in app and
cli bridge" the Guitar Pro data, but no caller exists yet; worth reopening
when one comes.

### 48. Written-measure seconds walked once

**Done (2026-12-09, ADR-0388).** The seconds of the written measures were
walked three times:

- `Song::secondsAt()`, from the start for every call;
- the sequence's private `TempoMap`;
- `computeWrittenMeasureBoundaries()`, a 145-line copy of the sequence's
  walk in the recording's sync map.

ADR-0381 said the sync map did not duplicate the sequencer; it did. Now
`core::TempoMap` is the sequence's walk, moved as it was, and the sync map
reads its `measureStarts()`. Its tests in core hold it to
`Song::secondsAt()` through ramps, a meter change, a step inside a measure,
a fermata and another speed.

`Song::secondsAt()` keeps its own walk: `song.cpp` is held by the model
integrity work. It can read a `TempoMap` when that work is done.

### 49. When and how loud a note sounds, answered in core

**Files:** `src/audio/src/sequence.cpp` (`articulationOf`, the played
timing), `src/io/src/midi_export.cpp` (`effectiveVelocity`, `noteTicksOf`),
`src/io/src/musicxml_export.cpp` (`effectiveVelocity`),
`src/app/src/score_document.cpp` (`writtenNoteVelocity`)

**Problem.** `soundingNotes()` in core stops at the written note, and io may
not call audio. So each reader composes a note's played velocity and timing
itself:

- the velocity rule (dynamic, a step of 16 for an accent, 32 for a marcato,
  -32 for a ghost, then the note's own offset or value) is written in 3
  places;
- MIDI export applies only the offset or value.

**Explored (2026-12-09).** The three disagreements the report deduced, read
again:

1. **Triplet feel and played timing.** Playback swings the moved attack
   (written start plus offset). MIDI export swung the written start, then
   added the offset, so a moved note in a swung measure lands elsewhere in
   the file. #552 changes the export to shift first and swing each end, as
   playback does. That closes it.
2. **Accents and ghost notes.** MIDI export drops them with a warning, while
   playback plays them louder or softer. This is a loss the user is told
   about, not a silent disagreement. Exporting them as velocity is a choice
   for the MIDI work (ADR-0009, ADR-0045), not for this candidate.
3. **Hairpins in MusicXML.** A note with a velocity of its own writes
   `dynamics`. With an offset, that velocity starts from the written dynamic
   and ignores a hairpin's ramp, while playback starts from the ramp.
   Deduced, and small.

**Proposed.** One function in core composes a note's played velocity from
its effects and the velocity its dynamic and hairpins give. The sequence,
both exporters and the document read it, and a test ties export velocity to
playback's. Played timing needs nothing more once #552 lands.

The files are held now: `midi_export.cpp` by #552, `musicxml_export.cpp` and
`performance.cpp` by the model integrity work, and `score_document.cpp` by
#552. Take it up when they merge, and claim the exact files, since played
timing is another lane.

### 50. Note batch edits in core, not in `ScoreDocument`

**Files:** `src/app/src/score_document.cpp` (`executeSongBatch`,
`applyRollVelocityTargets`, `applyRollTimingTargets`),
`src/core/src/piano_roll.cpp` (`SongMeasureWorkspace`, private)

**Problem.** `ScoreDocument` grew from 5,936 lines at #524 to 7,469, and its
`Q_INVOKABLE`s from 132 to 149. Each piano-roll lane adds a near-copy of
"copy the song, edit it, compare every measure":

- `core::Song working = song` appears 8 times;
- the velocity and timing batches differ only in their field.

The dedupe and one-undo-step rules are tested only through Qt, and the CLI
cannot reach them.

**Proposed.** Core owns batch note edits by field, on its measure workspace.
The document turns a selection into targets and shows the refusals. Waits for
#552, which holds `score_document.cpp`. The piano roll is another lane, so
agree it there first.

### 51. What a mixing effect's kind is, said once

**Explored (2026-12-09), not taken as proposed.** `core::changesSound()` and
the eight processors' `changes()` state one rule twice: whether an effect's
settings change the sound. But they read different things:

- core reads the model's `Effect`;
- a processor reads the values its audio thread holds.

One predicate would have the audio thread read the model, or core read the
processors. The conformance suite (52) ties the two instead: for every kind,
a sounding setting changes the sound by both rules, and a neutral one leaves
it as it comes.

The kinds' and parameters' display names are another matter: 5 of 8 kinds
and 29 of 55 parameters fall back to English in the Spanish interface. That
is a fix to the mixer's strings, not a deepening.

### 52. The chain's contract as one conformance suite

**Done (2026-12-09), a test module only.** `tests/audio/test_effect_conformance.cpp`
lists every `EffectKind` with a sounding setting and, where one exists, a
neutral one. It checks ADR-0340's promises through `EffectChain` for every
kind, mono and stereo:

- silence in gives silence out, and the chain sleeps;
- the chain falls asleep after its tail;
- the samples do not depend on how the blocks are cut;
- `sleep()` forgets what the chain ran;
- bypassed, the output equals the input;
- a neutral setting leaves the sound as it comes.

A new kind joins by listing itself; the per-kind files keep only their own
sound.

### 53. A played note and its written note, found in one place

**Files:** `src/app/src/dynamics_lane.cpp`, `notes_lane.cpp`,
`instrument_view.cpp`, `src/app/src/score_document.cpp` (the reverse look-ups)

**Problem.** Three copies of the look-up from a played note to its written
note already disagree on whether to follow `repeatSource`. The reverse
look-up scans every played note for each selected one.

**Proposed.** The sequence, or the lanes' shared model, answers the look-up
both ways and keeps each note's written span. These lanes are another
contributor's lane: take it to them.

### 54. One automation target behind the mix and effect lanes

**Files:** `src/app/src/mix_lane_item.cpp`, `mix_lane.cpp`,
`src/app/src/score_document.cpp` (the `Mix` and `Effect` point edits),
`src/app/src/lower_panel.cpp`, `src/app/qml/LowerPanel.qml`

**Problem.** Candidate 29 got worse. The effect lanes came in as a second
store of rows, with an address in a string (`"fx:i:param"`). The document
has twin families of point edits, and the lane view branches on
`effectIndex_` in 7 places. That is two adapters with one shape, so the seam
is real.

**Proposed.** One target type addresses a track's mix or an effect's
parameter, and the lane view, the document and the edits go through it.
ADR-0298 settled how lanes are declared; this concerns only ADR-0375's second
path. The lower panel is another contributor's lane: take it to them.

### Also noted

- The parameter glide is written 5 times (`Glide`, the equaliser, `Moving`,
  the saturation's core, the utility), and `kTiny` 6 times. Each copy is
  correct today.
- Guitar Pro's sync points have 6 fields, `RecordingSyncPoint` 2. Deduced:
  the anchors Guitar Pro gives for each pass of a repeat cannot be held.
- `RecordingStretchDriver` is a 12-line pass-through with one caller.
- Candidate 32, counted again: `RemovedMeasures` holds 7 snapshot fields, not
  6, and `song.cpp` has 6 paired loops over the tracks' chains and then the
  buses'.
- Checked and deep enough:
  - the effect chain's sleep, tail and lanes, and the `EffectProcessor` base;
  - `placed_changes.hpp`, effects in the native format, the CLI's effect
    commands, `import_sends.hpp`;
  - `RecordingReader` (two adapters), `RecordingStream`, `RecordingStretcher`
    and the recording lane's geometry;
  - quantize and humanize in core, and `TimeAxis`.

## Pass of 2026-12-25

A review of the whole project beside a hunt for faults, both repeated until
they gave nothing worth a change. Counted at commit 28002cf. Nearly every
candidate that paid was a rule written in several places of which one had
gone wrong; the ones that only moved code were left.

**Done**

| Candidate | What was in several places | Where it is now |
|---|---|---|
| One step longer or shorter | The caret and the piano roll had a rule each; a triplet eighth went to a 64th | `core::steppedLength()` |
| The clef of a fretted staff | Three readers with three limits; a seven-string guitar read as a bass | `core::frettedClef()` |
| A value by its parameter | Three writers beside the right one; an infinite ratio was written as `null` | `writeValue()` of the CLI's effect commands |
| From `FILE AT ID` to an effect | Each curve command opened its own | One opening in the CLI's effect commands |
| The lists of effect changes of a song | Six walks | One walk in core |
| A held note struck when its tie is cut | Every edit that writes over a measure; seven had forgotten it | The seams of `lost_ties.hpp`, in core |
| A follower forgets the song in one function | `setDocument()` and `songReplaced` forgot different things | `forgetSong()` in each follower, called from both |
| A pin of a recording | Three types with hand-written conversions, which lost the pass and the place inside the measure | `core::RecordingSyncAnchor` |
| A track's number | Two songs open could share one, which three places worked around | One count for every open song |
| A plot's handle | One a view | `PlotHandle.qml`, shared by the effect views |
| How a pan is written | Three ways for one value | One, for the desk, the lanes and the panels |
| What waits while the interface is being made | An exception for the symbols panel alone; the pictures of Settings stayed empty | `StillWatch::making()` |
| What a rig holds, a note's name, a recording's frame as two sides, the tempo a value is read at | Two or three equal copies of each | One of each |

The song template joined the writers' conformance suite, which found at once
an icon, a short name, a cabinet and a playing style it lost. The compact
notation reads the rich song back, and the recipes `app-commands` prints are
run, not only shaped. About 1,900 lines nobody called are gone, most of them
five models of the window whose work the song's document does.

**Weighed and left**

- Guitar Pro 6 to 8 lyrics placed by `core::placeVerse()`: 100 lines fewer,
  but three times slower over a long song with sixteen verses.
- A base class or a helper for what follows a document: sixteen classes would
  use it, and it would hide two lines. The convention above is enough.
- One interface for what an edit of the same song makes stale (a preview, a
  selection, an effect's number given again): each has its own rule.
- `core/chord_write` and the personal tunings are reached only by their tests:
  features ticked in the roadmap that the window has no way to. Joining them to
  it or letting them go is a decision about the product.
- Notes held under others in one voice, with ties of another length, moved,
  copied or pasted together: `placeGroup()` writes them one by one, so they
  are in each other's way and the edit is refused. Nothing is lost; cutting
  each at the others' starts and ends before it is written is the way in.

## Pass of 2026-12-28

A review of what landed since the pass before: the menus, the Song and
instrument panels, writing on the staff, Settings, the lyrics and the levelled
banks. Counted at commit 968fa93b. Again what paid was a rule with several
copies, one of them wrong.

**Done**

| Candidate | What was in several places | Where it is now |
|---|---|---|
| The file a step opens | A table for who may ask and code of its own for who opens; the presets of effects and of chains were in neither, so the chat opened them without asking | One declaration a step, read by both |
| The answer to an edit | What goes round the changes was added after they had filled the reply, so an edit that was applied could say only that it was cut | The seam that fits a range, for an edit too |
| The key of a drum stroke | MIDI and Guitar Pro 3 to 5 read a stroke by the kit's number, not its key | `core::drumNoteOfKey()` and `drumExchangeKey()`, in every reader and writer |
| The bank an analysis hears | The meter, the trainer and the rigs heard the bank before its levels | The levelled bank, for all of them |
| What Settings holds by name | A list beside the table, which had missed a preference: its switch did nothing | The table |
| The text of a filter | Ten filters, half of them blind to a word without its accent | `SearchText.plain()` |
| The name of a note, a tuning and an open string | Four spellings of a note, two ways to know a tuning | `writtenName()` and the catalogue's `tuningId()` |
| The view of an effect's kind | Two lists of the same nine kinds | `EffectGraph.qml` |
| Where the hand is | The piano roll had a hand of its own, which knew nothing of the chord or the other voices | `src/hand_place.hpp`, in core |
| A panel's row in the View menu | Its name, keys, tick and need of a song, once a row | `PanelAct.qml` |
| Whether a tie continues a note | Both staves asked the notes themselves, and neither knew a short measure cuts it | `core::TieChains`, as playback |
| The recording of a Guitar Pro score | A second reader in its controller, with a worker and rules of its own, that only tests called | The importer |
| The beams of a group, and a tuplet's number on them | Once a staff | `StaffWriter::groupBeams()`, `numberOnBeam()` |
| The window of a rig's block | Once a view, one without the theme's colours | `RigDetails.qml` |
| The ink of a symbol on paper | SVG knew the strokes nobody wrote are faint; PDF printed them black | `SymbolColours::onPaper()` |
| The options of `chord` | Two structures and three ways to open the song, one deaf to `--min-fret` and one to `--capo` | `ChordOptions`, `openChordSong()` |
| The picture of a rig's block | Two maps that disagreed on nine kinds; the circuits' names, four times | `RigIcons.skin()` |
| The place of a change in the song | Checked five times over on every save, a rig's change called a mix change | `checkPlace()` in `well_formed.cpp` |
| What the marks over and under a column reach | Three pairs of numbers, and three walks that spaced them | `MarkInk`, `spaceMarks()` |
| What a Guitar Pro effect id says | A list of kinds beside ours, with a case each | `EffectKind`, from one table |
| The timing of a note played by hand | Nudged by the keys and by the mouse, for its start and its length: four loops | `NotesLaneView::shiftPlayed()` |
| The note a tempo counts | The measure's popup knew no sixty-fourth | `beatUnitSymbol()` |
| The wait of the app's tests, and their music font | 61 and 51 copies | `tests/app/settle.hpp`, `tests/common/bravura.hpp` |
| The window of the app's tests | An item by its name 16 times, a key eight, QML's warnings seven | `tests/app/window.hpp` |

The conformance suite binds every kind a song holds down to a rig's block and
a drum's level, and a test holds the layout cache to each part of a track the
staves read.

**Weighed and left**

- A guard of the members in the compact notation's writer: `beat_parts.hpp`
  and the conformance suite already stop a member added, and both name the
  places it has to reach.
- One table of the names of bends, whammies and tremolo speeds for the steps
  and the compact notation: they agree, and it pays only beside another change
  there.
- Steps for quantize and humanize: a feature, not a deepening.
- "m:ss", written seven times: a line or two each, and they agree.
- The window's own seven settings, listed when read and when kept: they agree,
  and the test of the window's state holds them.
