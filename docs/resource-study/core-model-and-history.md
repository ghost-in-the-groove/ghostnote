# Core: the model in memory, the history and the thread pool

Part of the resource study of 2026-12-01 (see `README.md` in this folder); a static reading of `main` at c4a5b88; numbers quoted from `docs/performance.md` are marked recorded, the rest are estimates.

## How this area uses the machine today

Memory. A `Song` holds each measure through `SharedValue<Measure>` (a shared pointer, copied on first write, ADR-0051). A copy of the 20-track song costs 63 to 81 µs (recorded), so the snapshots handed to workers (recovery, save, sequence) share every measure. Sharing breaks only for the measures written. A whole-song transposition replaces every measure, and its undo step keeps all the old ones: 49 to 58 MB per step on the song of 20 tracks, 1500 measures and 240k notes (recorded). The history cap (256 MiB by bytes, 1000 steps, ADR-0121) then keeps 5 such steps, with a peak of 404 MB instead of 1151 MB (recorded).

The cap counts `Command::heldBytes()`, measured when a step is done and again on each undo and redo (`src/core/src/document.cpp:26` and `:44`). It counts by value: a measure that a copy of the song still shares is counted whole. ADR-0121 says so on purpose: the measure is the history's alone once the copy is gone, and the bytes only choose which steps to drop. Commands that hold no measures or tracks count 0.

Processor. Validation after an edit is incremental: 54 µs after an edit against 1.23 ms whole (recorded). What is left on the interface thread in core is in whole-song commands. `ReplaceMeasure::apply` copies beats to decide whether the sound changed, but stops at the first beat that sounds different, so a transposition copies about one pair of beats per measure, not every beat. `Staff::tuningAt` and `Staff::clefAt` scan backwards from the measure asked; a caller that asks once per measure pays the square of the length. Two callers do: `transposeMeasure` in core and `AboveRow::collect` in the layout. The other layout callers already carry the value forward.

Thread pool. One `WorkerPool` of cores minus one threads is kept waiting: a parallel call with 64 empty jobs costs 27 µs against 697 µs before (recorded). The caller works too, nested calls are safe, and the first exception is rethrown after every helper stops. `threadsFor` gives one thread below a threshold and every core above it, but never more threads than jobs. The pool sits beside Qt's global pool (page rasters, device opening, recovery writes) and two one-thread queues for saving and exporting, without a shared budget.

Disk. Nothing in this area reads or writes files.

Not read in the time box: the per-measure path of `retune.cpp`, the merge in `performance.cpp`, how `insertMeasures` makes empty measures, and whether `placeVerse` writes only the measures it changes.

## Findings

| Id | Finding | Axis | Impact | Effort | Verdict | Where |
| --- | --- | --- | --- | --- | --- | --- |
| CORE-2 | Tuning and clef in force are found by a backward scan per call, quadratic when a caller asks once per measure | cpu | low | S | done | `src/core/src/song.cpp:188`, `src/core/src/transpose.cpp:235`, `src/notation/src/layout_common.cpp:1051` |
| CORE-3 | A whole-song transposition is one command per measure and holds 49 to 58 MB per undo step | memory | low | M | done | `src/core/src/transpose.cpp:232` |
| CORE-1 | `ReplaceMeasure::apply` copies beats to decide whether the sound changed | cpu | low | S | done | `src/core/src/commands.cpp:121` |
| CORE-4 | `threadsFor` is all-or-nothing and the pool shares the cores with Qt's pool without a budget | cpu | low | S | done | `src/core/include/ghostnote/core/parallel.hpp:21` |
| CORE-5 | Command objects, headers and song information are not counted by the history cap | memory | low | S | done | `src/core/src/commands.cpp:364`, `src/core/include/ghostnote/core/document.hpp:176` |

### CORE-2 · Tuning and clef in force are found by a backward scan per call

Where: `src/core/src/song.cpp:172` (`clefAt`) and `:182` (`tuningAt`); callers at `src/core/src/transpose.cpp:103` and `src/notation/src/layout_common.cpp:1031`.

Axis, impact, effort, verdict: cpu, low, S, done.

Evidence:

```cpp
const Tuning* Staff::tuningAt(std::size_t m) const {
    checkedAt(measures_, m, "Staff: no such measure");
    if (!tuning_) {
        return nullptr;
    }
    for (std::size_t at = m + 1; at-- > 0;) {
        if (const SharedOptional<Tuning>& tuning = measures_[at].get().tuning) {
            return &*tuning;
        }
    }
    return &*tuning_;
}
```

```cpp
    if (const core::Tuning* before = m > 0 ? staff.tuningAt(m - 1) : nullptr;
        measure.tuning && before != nullptr) {
```

Why it matters: on a fretted staff without tuning changes each call walks back to measure 0, reading one shared measure per step. `transposeMeasure` asks once per measure, on the interface thread, once per transposition. `AboveRow::collect` asks for the tuning before measure `m` before it tests whether measure `m` has a tuning change at all, so every measure it collects pays the scan, on the layout threads. For one fretted staff that is about 125,000 measure reads at 500 measures and 1.1 million at 1500. Estimates: 3 to 5 ms per whole-song transposition on the reference song and 20 to 45 ms on the 1500-measure song with 20 fretted staves; in a whole layout about 0.2 ms per 500-measure staff against 3.6 ms recorded for laying it out, and about 2 ms at 1500 measures. A relayout of 8 measures pays a few thousand reads, which is microseconds. Staves without a tuning return at once.

Proposal: do not add an index to the model. In `AboveRow::collect`, test `measure.tuning` first and ask for the tuning before only when it is set: one line, same result. In `makeTranspose`, carry the tuning forward in the loop that already goes in ascending order (ask `tuningAt` at the first measure, then take a measure's own tuning when it has one), as `fretting.cpp:221` already does. `tuningAt` and `clefAt` stay for single questions. The answers are identical, so results stay deterministic.

How to measure it: benchmark `makeTranspose` alone on the 20-track song and on one four times longer (the quadratic term shows as 16 times instead of 4); run the recorded case "lay out one 500-measure staff" on a fretted staff before and after the change in `collect`.

Second reading: the code is as quoted. Of the callers the first reading listed, `page_layout.cpp:754` asks once per staff and then walks forward, `fretting.cpp:221` asks once per range, `standard_staff.cpp:515` and `tab_staff.cpp:739` keep the last answer; none of these is quadratic. `musicxml_export.cpp:1002` and `:1049` were not followed further; they run on a worker. The layout caller at `layout_common.cpp:1031` is quadratic for a simpler reason than reported: the scan runs before the test that would skip it. Impact lowered from medium to low: a few milliseconds on the reference song, in a command used rarely. Whether `collect` runs for every measure of every staff was inferred from its signature, not followed.

Done (2026-12-17):

- `AboveRow::collect` (`src/notation/src/layout_common.cpp:1051`) had already been moved onto `MeasureContext` (`StaffContext::at` in `src/notation/src/measure_context.cpp:94`, PR #598), which carries `tuning` and `tuningBefore` forward across sequential measures without calling `Staff::tuningAt`.
- `makeTranspose` (`src/core/src/transpose.cpp:235`) now calls `staff.tuningAt(what.first)` once per staff at the start of the range, updates `tuning` from `source.tuning` whenever a measure carries a tuning change, and passes `tuning` and `staff.capo()` to `transposeMeasure`. `Staff::tuningAt` and `Staff::clefAt` stay unchanged for single lookups. Parity across mid-song tuning changes (before, at, and after each change, partial ranges, and undo) is covered in `tests/core/test_transpose.cpp`.

Measured (`release` preset, Windows MSVC x64, 100 samples mean):

| Benchmark | Before | After | Change |
|---|---:|---:|---:|
| `makeTranspose: 20 tracks x 500 measures` (`[transpose]`) | 19.60 ms | 18.51 ms | -1.09 ms (-5.6 %) |
| `makeTranspose: 20 tracks x 2000 measures` (`[transpose]`) | 119.36 ms | 99.34 ms | -20.02 ms (-16.8 %) |
| `lay out one 500-measure staff (4000 two-note chords)` (`Notation benchmarks`) | 4.33 ms | 4.33 ms | — (already via `StaffContext`) |

### CORE-3 · A whole-song transposition is one command per measure and holds 49 to 58 MB per undo step

Where: `src/core/src/transpose.cpp:232`.

Axis, impact, effort, verdict: memory, low, M, done.

Evidence:

```cpp
            for (std::size_t m = what.first; m < last; ++m) {
                Measure content = staff.measure(m);
                transposeMeasure(content, staff, interval, followed, m, chords);
                if (content != staff.measure(m)) {
                    commands.push_back(
                        std::make_unique<ReplaceMeasure>(t, s, m, std::move(content)));
                }
            }
```

Why it matters: interface thread, once per transposition. Recorded: each step keeps every measure it replaced, 49 to 58 MB on the song of 20 tracks and 1500 measures, so the cap keeps 5 steps (peak 404 MB). Most of that cannot be avoided: transposition is not exactly reversible (string placement, spelling), so the old measures must be kept, and compacting the model is decided against (ADR-0129). Two smaller parts can be avoided. First, measures that the song holds as one object in several places (pasted measures are shared, `src/core/src/clipboard.cpp:58` and `:114`) each get a private transposed copy, so the song itself grows after the first transposition. Second, the step is 30,000 separate `ReplaceMeasure` objects, about 120 bytes each with the allocation: an estimate of 3 to 4 MB per step, 6 to 7 % of the step, which `heldBytes()` does not count.

Proposal: measure first. If real songs hold shared measures, then in `makeTranspose` reuse the `SharedValue` already made when the source measure is the same object as one already transposed in this staff and the transposed result compares equal (`ReplaceMeasure` has a constructor that takes a shared value). The comparison is needed because the result also depends on the tuning in force and on the strings followed from the measure before. Replace the group of per-measure commands by one command that swaps a run of measures only if the per-command overhead shows in the measurement: it is a new structure and needs a measured reason.

How to measure it: count distinct measure objects before and after a transposition on real files (a debug counter over `sharedMeasure` addresses) to see whether sharing inside a song exists at all; then the recorded case "transpose 20 times: peak working set; undo steps kept" (404 MB, 5 steps) and `Document::historyBytes()` per step.

Second reading: the code and the recorded numbers are as stated (`docs/performance.md`, row of 2026-11-26; ADR-0121). The clipboard does share measures on paste. What changed: the headline 49 to 58 MB is the price of a decision already taken, not a defect, so the impact is set to low. Only the object overhead (estimate) and the loss of sharing (unknown until counted) are open, and the reuse must compare results, since the same source measure can be placed differently on the strings.

Measured before changing anything:

- **Corpus sharing**: across 59 corpus files (`.gp`, `.gpx`, `.gp5`, `.gp4`, `.gp3`, `.musicxml`, `.mid`, `.kar`, `.txt`), 0 files started with shared measures (`distinctPtrs == totalMeasures` in every file; importers build independent `Measure` objects). Sharing within a song arises from `makePaste` (`src/core/src/clipboard.cpp`) and empty measures from `appendMeasures` / `insertMeasures` (`src/core/src/song.cpp`).
- **20 transpositions on 20 tracks x 1500 measures (`release` preset, Windows MSVC x64)**:
  - Unshared (`240,000` notes, `30,000` distinct `sharedMeasure` pointers): `Document::historyBytes()` is `62.03 MiB` per step (`248.11 MiB` for the `4` steps kept under the `256 MiB` cap), peak working set `432.3 MiB`, private bytes `439.2 MiB` at step 20.
  - Pasted/shared (`50` measures copied and pasted `29` times via `makePaste`, `1,000` distinct `sharedMeasure` pointers): on step 1, distinct `sharedMeasure` pointers exploded from `1,000` to `30,000`, `Document::historyBytes()` reached `62.03 MiB` (`248.11 MiB` across `4` kept steps), and memory grew from `10.1 MiB` working set (`5.7 MiB` private bytes) to `80.4 MiB` (`77.3 MiB` private) at step 1 and `431.9 MiB` peak working set (`441.6 MiB` private) at step 20.
- **Per-command objects**: `sizeof(ReplaceMeasure)` is `88` bytes (`sizeof(CommandGroup)` is `80` bytes). For `30,000` measures, the command structs add `2.64 MB` (`~3.4 MB` with `unique_ptr` entries and heap headers, ~5 % of the `62.03 MiB` step, uncounted by `heldBytes()`), and `apply` / `revert` on `20 tracks x 500 measures` takes `196.3 µs`.

Done (2026-12-18):

- `makeTranspose` (`src/core/src/transpose.cpp`) detects repeated `SharedValue<Measure>` handles per staff (scanning pointers only where `shared.isShared()` is true, so unshared staves without a snapshot pay no extra allocations, and sorting once per staff when a snapshot is alive), caches transposed `SharedValue<Measure>` results per source pointer, and passes the cached `SharedValue<Measure>` to `ReplaceMeasure` whenever `*cached == content` (so tuning changes and string-following divergence stay exact).
- Kept per-measure `ReplaceMeasure` commands rather than adding a `ReplaceMeasureRun` command: the ~5 % per-command overhead does not justify a new command structure. `ReplaceMeasure::heldBytes()` continues to count `content_.get()` by value (`62.03 MiB` per 30,000-measure step).
- Covered across equal pasted measures, tuning-change divergence, string-following divergence, chord-only rests, undo, and redo in `tests/core/test_core3_transpose_sharing.cpp`.

Measured after (`release` preset, Windows MSVC x64):

| Case | Before | After | Change |
|---|---:|---:|---:|
| Pasted `20 x 1500`, distinct `sharedMeasure` pointers (steps 1..20) | `1,000 -> 30,000` | `1,000 -> 1,000` | sharing preserved |
| Pasted `20 x 1500`, 20 transpositions peak working set | `431.9 MiB` | `38.7 MiB` | `-91.0 %` |
| Pasted `20 x 1500`, 20 transpositions private bytes at step 20 | `441.6 MiB` | `32.7 MiB` | `-92.6 %` |
| Pasted `20 x 1500`, `Document::historyBytes()` / kept steps | `248.11 MiB` (`4` steps) | `248.11 MiB` (`4` steps) | — (`heldBytes()` counts by value) |
| `makeTranspose: 20 tracks x 500 measures` (100 samples mean) | `18.32 ms` | `18.21 ms` | within noise |
| `makeTranspose: 20 tracks x 2000 measures` (100 samples mean) | `104.04 ms` | `103.03 ms` | within noise |
| `transpose every track a semitone and undo, a snapshot alive` (100 samples mean) | — | `26.76 ms` | — |

### CORE-1 · `ReplaceMeasure::apply` copies beats to decide whether the sound changed

Where: `src/core/src/commands.cpp:177` (called from `:228`).

Axis, impact, effort, verdict: cpu, low, S, done.

Evidence:

```cpp
bool soundTheSame(const Beat& a, const Beat& b) {
    if (a == b) {
        return true;
    }
    Beat x = a;
    Beat y = b;
    for (Beat* beat : {&x, &y}) {
        beat->room = 0;
        beat->chord.reset();
        beat->text.reset();
        beat->lyrics.reset();
    }
    return x == y;
}
```

Why it matters: interface thread, on every `ReplaceMeasure::apply`, that is on execute and on every redo (undo swaps without comparing). The measure-level function returns at the first beat that sounds different, so a transposition, which changes the pitch of the first struck beat, copies about one pair of beats per measure, not every beat. On the 30,000-measure song that is about 60,000 beat copies and 60,000 to 150,000 allocations per apply: an estimate of 3 to 8 ms of the roughly 80 ms each transposition takes in the recorded run (1.6 s for 20, load included), and 1 to 3 ms on the reference song. Every differing beat is copied only when the change does not sound (lyrics, chord symbols, text), and those edits touch few measures.

Proposal: let a command that already knows the answer say so: `makeTranspose` changes pitches, so its `ReplaceMeasure` steps can be built with the sound marked as changed and skip the comparison. Comparing the sounding members without a copy is the wider fix, but it needs a test that fails when `Beat` gains a member the comparison does not name; do it only if the measurement asks for it.

How to measure it: a core benchmark "apply and redo a whole-song transposition" on the 20-track song, with an allocation count, before and after; the recorded CLI case "transpose the huge song 20 times" (2.0 s) for the end-to-end figure.

Second reading: the code is as quoted, at the line given. The first reading counted two copies for every beat and 200,000 to 250,000 allocations; the early return at `commands.cpp:205` makes it about one pair per measure, so the estimate drops by a factor of three to five and the impact from medium to low.

Done (2026-12-17):

- `ReplaceMeasure` (`src/core/include/ghostnote/core/commands.hpp`) now carries `SoundChange` (`Unknown`, `Changed`, `Unchanged`, defaulting to `Unknown`) instead of a full `Changes` struct, and `ReplaceMeasure::apply()` (`src/core/src/commands.cpp`) skips `soundTheSame()` whenever the sound change is already known while caching the computed result on first `apply()` so `redo()` skips the comparison too.
- `makeTranspose` (`src/core/src/transpose.cpp`) records whether any note or grace pitch moved in `transposeMeasure()` and passes `SoundChange::Changed` when pitches move (leaving rest-only chord-symbol measures as `Unknown` so `sound = false` stays exact); `resetLayout` (`src/core/src/commands.cpp`) and `setVerse` (`src/core/src/entry.cpp`) pass `SoundChange::Unchanged`.
- Covered across `execute`, `undo`, and `redo` in `tests/core/test_document.cpp` and `tests/core/test_transpose.cpp`.

Measured (`release` preset, Windows MSVC x64, 100 samples mean):

| Benchmark | Before | After | Change |
|---|---:|---:|---:|
| `apply and revert makeTranspose: 20 tracks x 500 measures` (`[transpose]`) | 1.87 ms | 180.0 µs | -1.69 ms (-90.4 %) |
| `redo and undo a whole-song transposition: 20 tracks x 500 measures` (`[transpose]`) | 6.19 ms | 3.96 ms | -2.23 ms (-36.0 %) |
| `transpose every track a semitone and undo, a snapshot alive` (`[document]`) | 30.94 ms | 25.98 ms | -4.96 ms (-16.0 %) |

### CORE-4 · `threadsFor` is all-or-nothing and the pool shares the cores with Qt's pool without a budget

Where: `src/core/include/ghostnote/core/parallel.hpp:21`; `src/core/src/parallel.cpp:27` and `:39`.

DESIGN-3 in `design-and-measurement-gaps.md` covers the two pools running together.

Axis, impact, effort, verdict: cpu, low, S, done.

Evidence:

```cpp
[[nodiscard]] inline unsigned threadsFor(unsigned requested, std::size_t work,
                                         std::size_t parallelFrom, std::size_t jobs) {
    unsigned threads = requested;
    if (threads == 0) {
        threads = work < parallelFrom ? 1U : std::max(1U, std::thread::hardware_concurrency());
    }
    return static_cast<unsigned>(
        std::max<std::size_t>(1, std::min<std::size_t>({threads, jobs, std::size_t{64}})));
```

Why it matters: where the work is counted in notes or measures and the jobs are tracks or systems (sequence build at 20,000 notes, system layout at 64 measures), work just above the threshold wakes as many threads as there are jobs, up to every core, for work worth perhaps two. The recorded cost of a call with every core is 27 µs, so the direct cost is small; the open question is waking cores on a laptop for little gain. Separately, `WorkerPool::shared()` has cores minus one threads while Qt's global pool runs page rasters, device opening and recovery writes (`QtConcurrent::run` in `score_page.cpp:153`, `audio_controller.cpp:111`, `score_document.cpp:937`), and jobs on Qt threads call `forEachIndex` themselves. When an edit triggers sequence build, layout and rasters together there can be about twice as many runnable threads as cores. That is an estimate, not recorded. The audio thread is in neither pool but competes for the same cores during playback.

Proposal: scale instead of switching: `threads = min(cores, jobs, 1 + work / parallelFrom)`. Outputs do not depend on the number of threads, so determinism holds. The thresholds were measured on the benchmark song, so each call site needs its measurement repeated. For the two pools, measure first; if rasters and core jobs overlap while editing during playback, lower the maximum of Qt's global pool (one line at startup) rather than adding a scheduler.

How to measure it: extend the benchmark "run 64 empty jobs on every core" with jobs sized at 1, 2 and 8 times each call site's threshold and compare wall time and total processor time before and after. For the pools, the whole-app load measurement planned in "Checks before 1.0": context switches and audio underruns while editing during playback.

Second reading: the code is as quoted. Two corrections. The call at `score_document.cpp:281` passes the number of changed pages as both work and jobs, so two changed pages use two threads, not every core: the limit by jobs already scales that site. The two private pools (`saveQueue_`, `exportQueue_`) are set to one thread each (`score_document.cpp:637`), so they add at most two threads. The oversubscription is unmeasured; impact stays low.

Status note (2026-12-18): the pool-contention half is covered by `DESIGN-3` and closed with measurement in PR #839 (`0` audio overruns and no late frames under 4-core affinity). The `threadsFor` threshold-scaling half is now measured (`release` preset on 24 threads; see `docs/performance.md`, "threadsFor threshold scaling (CORE-4)"): scaling with `1 + work / parallelFrom` cuts idle wakeup CPU on empty jobs (e.g. `155–181 µs` to `9–108 µs`) and trims total CPU at 1x–2x, but regresses real wall-time latency on all 27 measured call-site scenarios across 1x, 2x, and 8x (e.g. `layoutPages` 20 tracks `+85 %` / `+55 %` / `+49 %`, `importMidi` `+255 %` / `+166 %` / `+53 %`, `exportMusicXml` `+95 %` / `+98 %` / `+10 %`, `Sequence` `+22 %` / `+44 %` / `+15 %`, `toPdf` `+28 %`, `OfflineRenderer` 512-frame blocks `+84 %`). Existing `parallelFrom` thresholds are already well above the `11–39 µs` pool dispatch cost, so `threadsFor` is kept as-is and `CORE-4` is closed (`done`).

### CORE-5 · Command objects, headers and song information are not counted by the history cap

Where: `src/core/src/commands.cpp:390`; `src/core/include/ghostnote/core/document.hpp:58`; `src/core/src/document.cpp:42`.

Axis, impact, effort, verdict: memory, low, S, done.

Evidence:

```cpp
std::size_t ReplaceMeasure::heldBytes() const noexcept {
    return approximateBytes(content_.get());
}

std::size_t CommandGroup::heldBytes() const noexcept {
    std::size_t bytes = 0;
    for (const auto& command : commands_) {
        bytes += command->heldBytes();
    }
    return bytes;
}
```

Why it matters: `Command::heldBytes()` is 0 by default, and `SetMeasureHeader`, `SetSongInfo`, `SetStaffTuning` and the command objects inside a `CommandGroup` are not counted: about 3 to 4 MB for a 30,000-measure transposition (estimate) against 49 to 58 MB counted (recorded), so the cap is exceeded by 6 to 7 % on such steps. Each undo or redo of a whole-song step also walks every beat again to measure it (about 1 to 3 ms, estimate). None of this is large.

Proposal: add the size of each command object in `CommandGroup::heldBytes()` and give `SetMeasureHeader` and `SetSongInfo` a `heldBytes()`. Do not count a measure only when the step is its sole owner: the use count changes while a worker holds a snapshot of the song, so the steps dropped would depend on timing, and ADR-0121 chose to count shared measures whole. Do it only if the measurement shows a gap above a few percent.

How to measure it: in the core tests, compare `Document::historyBytes()` with the real growth of the process (an allocation counter) after the recorded 20 transpositions. A gap above about 5 % justifies the change.

Second reading: the code is as quoted. The over-count half of the finding is dropped: ADR-0121 states that a measure still shared is counted whole, and the proposed use-count check would make the history depend on when background jobs finish, which breaks the rule that results are deterministic. Only the under-count remains, and it is small.

Done (2026-12-19):

- Measured `Document::historyBytes()` against live CRT heap allocations (`HeapWalk` busy payload `heapData` and payload + allocator overhead `heapTotal`) and process memory (`GetProcessMemoryInfo`) in `release` (`tests/bench/bench_core.cpp`, `[core5]`):
  - On `20x` whole-song transpositions (`20x1500` unshared, `240k` notes), the uncounted live payload gap before changes was `+4.95 %` (`62.03 MiB` reported vs `65.10 MiB` `heapData` per step, `248.11 MiB` vs `260.39 MiB` across `4` kept steps; `+13.09 %` including allocator overhead at `280.58 MiB` `heapTotal`). On `20x500` (`160k` notes), the gap was `+4.90 %` (`20.68 MiB` vs `21.69 MiB` `heapData`, `248.11 MiB` vs `260.25 MiB` across `12` kept steps).
  - Kept `CommandGroup::heldBytes()` summing child `heldBytes()` (without adding per-command `sizeof` or vector overhead): the live payload gap on transpositions is below the ~5 % threshold, `CORE-3` already decided against a run-level command wrapper, `ADR-0121` excludes allocator/bookkeeping overhead, and `Document::joinNewest()` relies on `CommandGroup::heldBytes()` equalling the sum of its children's `heldBytes()`.
  - By contrast, `SetMeasureHeader`, `SetSongInfo`, and `SetTrackName` previously reported `0 B` even when holding large headers (`tempoChanges`, `section`), credit/note strings, or non-SSO track names, and `ReplaceSong::heldBytes()` omitted `MeasureHeader` heap allocations and `SongInfo` heap strings.
- Added `heldBytes()` overrides for `SetMeasureHeader` (`sizeof(MeasureHeader)` + `heapBytes(tempoChanges)` + `heapBytes(section)`), `SetSongInfo` (`sizeof(SongInfo)` + `heapBytes` of its nine string fields), and `SetTrackName` (`heapBytes(name_)`), and updated `ReplaceSong::heldBytes()` to include `SongInfo` and `MeasureHeader` heap allocations (`src/core/include/ghostnote/core/commands.hpp`, `src/core/src/commands.cpp`). `SetStaffTuning` remains `0` because `Tuning` is fixed-capacity with zero heap allocations.
- Covered across `SetMeasureHeader`, `changeTimeSignature`, `SetSongInfo`, `SetTrackName`, `ReplaceSong`, and shared `ReplaceMeasure` determinism in `tests/core/test_core5_held_bytes.cpp`.

Measured (`release` preset, Windows MSVC x64, `tests/bench/bench_core.cpp [core5]`):

| Case | Before (`history` / `heapData`) | After (`history` / `heapData`) | Notes |
|---|---:|---:|---|
| `20x1500` unshared transpose (step 1) | `62.03` / `65.10 MiB` (`+4.95 %`) | `62.14` / `65.10 MiB` (`+4.76 %`) | `+120,000 B` from `1,500` `SetMeasureHeader`s; `heldBytes()` `6.790 ms` mean |
| `20x1500` unshared transpose (4 kept steps) | `248.11` / `260.39 MiB` (`+4.95 %`) | `248.57` / `260.39 MiB` (`+4.76 %`) | `heapTotal` `280.58 MiB`; `priv` `+366.47 MiB` at step 20 |
| `20x500` unshared transpose (12 kept steps) | `248.11` / `260.25 MiB` (`+4.90 %`) | `248.57` / `260.25 MiB` (`+4.70 %`) | `heapTotal` `280.44 MiB` |
| `20x1500` shared (`1000` unique, 4 kept steps) | `248.11` / `19.67 MiB` | `248.57` / `19.67 MiB` | shared measures counted whole (ADR-0121) |
| `20x changeTimeSignature` (`1500` measures w/ sections & tempo) | `0 B` / `7.27 MiB` | `4.50 MiB` / `7.27 MiB` | `4,720,000 B` counted |
| `200x SetSongInfo` (`4 KiB` notes each) | `0 B` / `0.88 MiB` | `0.86 MiB` / `0.88 MiB` | `898,016 B` vs `918,488 B` |
| `200x SetTrackName` (`512 B` names) | `0 B` / `119.19 KiB` | `102.61 KiB` / `119.19 KiB` | `105,072 B` vs `122,048 B` |

## Looked at and dropped

- CORE-6, `setVerse` compares every measure of the staff by value (`src/core/src/entry.cpp:1666`): the code is as quoted, but it runs once per press of Apply in the lyrics popup (`src/app/qml/LyricsPopup.qml:53` and `:265`), not per keystroke, and costs an estimated 0.1 to 0.5 ms on a 1500-measure staff. No cost a person would notice. Testing `shares()` first and handing over the shared measure remains a fair tidy-up if that code is touched for another reason.

## Already solved

- Copies of a song: measures are shared through `SharedValue` (ADR-0051); a copy of the 20-track song is 63 to 81 µs (recorded), so worker snapshots cost a vector of pointers, not a song.
- Undo history: capped by bytes at 256 MiB and 1000 steps, newest step always kept (ADR-0121); 1151 MB to 404 MB on 20 transpositions (recorded). Commands swap with the song instead of copying.
- `RemoveMeasures` keeps the removed measures as the song shared them, and `InsertTrack` and `RemoveTrack` move the track in and out.
- Validation after an edit: 54 µs against 1.23 ms whole (recorded); the whole `validate()` is not on the keystroke path.
- Thread pool start cost: threads are kept waiting (ADR-0053), 27 µs per parallel call against 697 µs before (recorded); the caller takes jobs too.
- Nested `forEachIndex`: safe; the inner caller always works itself, and helpers that arrive after `finish()` see the run closed and leave.
- Exceptions in a parallel job: caught per thread, no further indices handed out, first exception rethrown after every helper has stopped; `run()` is `noexcept`.
- `SharedValue::edit` copies only when the measure is really shared, so repeated edits of the same measure do not copy again.
- Clef in force during layout: `standard_staff.cpp:509` and `page_layout.cpp:754` carry it forward measure by measure; `fretting.cpp:221` does the same for the tuning.
- Audio thread: nothing in the core paths read here (pool, history, commands) is called from it.
