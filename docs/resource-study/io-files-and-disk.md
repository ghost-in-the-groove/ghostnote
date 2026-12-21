# Files: disk and memory when opening, saving, importing and exporting

Part of the resource study of 2026-12-01 (see `README.md` in this folder); a static reading of `main` at `c4a5b88`; numbers quoted from `docs/performance.md` are marked recorded, the rest are estimates.

## How this area uses the machine today

Processor. Opening a file (read, import, sequence, first layout) runs on a worker. Saving `.ghost` runs on `saveQueue_`, a pool of one thread. PDF export runs on `exportQueue_`, also one thread. MusicXML and MIDI export run on the interface thread, from the export itself to the flush to disk. Recorded for the benchmark song: save as `.ghost` 70.4 ms, `.mxl` export 391 ms. Recorded for the huge song with `ghostnote-cli`, opening included: 0.56 s wall for 274 MiB of MusicXML, 1.56 s for `.mxl`, 0.40 s for MIDI.

Memory. Every file is read whole (`detail::readFile`, `src/io/src/archive.cpp:292`) and written whole from memory; nothing streams. Native `.ghost` is well bounded: the zip bytes are freed before `song.json` is parsed in place, and a save builds one JSON text and one archive (recorded: open and save of the huge song 157 MiB working set, 180 MiB private). MusicXML is the heavy path. Import holds the 73 MiB text, the whole pugixml tree and one reader per part until the song is built (recorded 412 / 407 MiB). `.mxl` export holds every part's text and the archive (recorded 224 MiB working set, 373 MiB private); the 149 MiB between the two is memory reserved and never touched. Plain `.musicxml` export holds every part's text until the file is written (recorded 337 / 334 MiB).

Disk. Files written by `src/io` go to a temporary `<name>.saving`, are flushed (`FlushFileBuffers`, `fsync`, `F_FULLFSYNC`) and are then renamed over the target (`MoveFileExW` with `MOVEFILE_WRITE_THROUGH`; a folder `fsync` on POSIX). A process that dies in between leaves the old file whole and a stray `.saving` file that nothing sweeps. The recovery copy is a full native save, at most once every 5 s while edits continue, on a pool thread, plus a small description file that is not flushed. The app writes MIDI and PDF with `QSaveFile`, not with `writeFileAtomically`. Other writes are small and follow a user action: window state (through a settle timer and on quit), recent scores, key map, command history, update check state. `src/update/src/check.cpp` was not opened in either reading.

Compression. Archive entries use the default deflate level. Recorded: level 1 saved only 40 ms on `.mxl` and gave 5.5 MB instead of 566 KB.

## Findings

| Id | Finding | Axis | Impact | Effort | Verdict | Where |
|---|---|---|---|---|---|---|
| IO-1 | MusicXML and MIDI export run on the interface thread, flush included | latency | medium | S | done | `src/app/src/score_document.cpp:2636` |
| IO-4 | MusicXML import keeps the whole tree and the text until the last part is read | memory | medium | M | done | `src/io/src/musicxml.cpp:3297` |
| IO-2 | `.mxl` export reserves about twice the text it writes | memory | low | S | done | `src/io/src/musicxml_export.cpp:2442` |
| IO-5 | The recovery copy is a full, flushed save every 5 s of editing | disk | low | S | partial | `src/app/src/score_document.hpp:233` |
| IO-3 | `.mxl` export holds every part's text and the archive before the first byte is written | memory | low | L | closed | `src/io/src/musicxml_export.cpp:2509` |
| IO-6 | An interrupted write leaves `<name>.saving` behind; the temporary name is fixed | design | low | S | done | `src/io/src/archive.cpp:277` |

### IO-1 · MusicXML and MIDI export run on the interface thread, including the forced flush to disk

Where: `src/app/src/score_document.cpp:2636` (`exportMusicXml`), `:2655` (`exportMidi`), `:2669` (`writeExport`); called from `src/app/qml/Main.qml:678` and `:688`.

Axis, impact, effort, verdict: latency, medium, S, done.

Also reported as UI-1 in `app-interface-thread.md`, from the interface thread's side.

Evidence:

```cpp
bool ScoreDocument::exportMusicXml(const QUrl& file) {
    if (!song_) {
        return false;
    }
    ...
        reportExport(local,
                     io::exportMusicXmlFile(*song_, std::filesystem::path(local.toStdU16String())),
                     tr("MusicXML"));
```

```cpp
bool ScoreDocument::exportMidi(const QUrl& file) {
    ...
        return writeExport(local, io::exportMidi(*song_), tr("MIDI"));
```

Why it matters: both are `Q_INVOKABLE bool` and run to the end on the interface thread, once per export. The window does not paint or answer until the text is written, deflated and flushed. Recorded for the benchmark song: `.mxl` 391 ms (no disk flush in that figure). Recorded for the huge song with `ghostnote-cli`, opening included: 0.56 s for 274 MiB of MusicXML, 1.56 s for `.mxl`, 0.40 s for MIDI. Estimate: a freeze of 0.1 to 0.4 s on the reference song and 0.3 to 1.3 s on the huge one, plus the flush, which for 274 MiB on a slow disk is seconds. Save and PDF export already run on workers (`score_document.cpp:2563`, `:2714`).

Proposal: run both on `exportQueue_` as `exportPdf` does: capture `song_` (shared, not changed), return through `whenDone`, emit `exportFinished` and the report. Make the two functions `void`; the QML handlers already ignore the result. For MIDI, call `io::exportMidiFile` so that one write path serves the `src/io` formats. The bytes written do not change, so results stay the same on any number of threads.

How to measure it: a timer around the export call, or the QML profiler, in the release app on the large and huge songs: longest stall of the interface thread during export, before and after (target: under one frame). `python scripts/usage.py --only export` to confirm that the CLI figures do not move.

Second reading: the code is as quoted at the cited lines and nothing moves the work off the thread; `Main.qml:678` and `:688` call the functions and drop the result. Two qualifications. The impact is lowered from high to medium: the freeze happens once per export, on an action the person asked for, and is under half a second on the reference song. The claim of two durability behaviours is weaker than stated: `QSaveFile::commit` also syncs the file before its rename, so the difference is one of code path (a different temporary name, no write-through rename), not of safety. Unifying the path is tidy, not urgent.

Done on 2026-12-02 (ADR-0238, PR #395): MusicXML and MIDI export run on `exportQueue_` with the shared `const` song, matching `exportPdf`, and MIDI uses `io::exportMidiFile`'s atomic write. Measured on the large song (`docs/performance.md`): interface-thread time drops to `0.014`–`0.032 ms` median (`0.069 ms` max).

### IO-4 · MusicXML import keeps the whole pugixml tree and the 73 MiB text alive until the last part is read

Where: `src/io/src/musicxml.cpp:3297` (`importInPlace`), `:3199` to `:3214` (the parts are read), `:50` (`kParseOptions`).

Axis, impact, effort, verdict: memory, medium, M, done.

Evidence:

```cpp
std::expected<ImportResult, FormatError> importInPlace(std::span<char> xml,
                                                       const MusicXmlOptions& options) {
    pugi::xml_document document;
    const pugi::xml_parse_result parsed =
        document.load_buffer_inplace(xml.data(), xml.size(), kParseOptions);
    return importDocument(document, parsed, xml.size(), options);
}
```

```cpp
    std::vector<std::optional<PartReader>> readers(parts.size());
    ...
        detail::forEachIndex(
            1, parts.size(),
            detail::threadsFor(options.threads, bytes, kParallelBytes, parts.size() - 1), readPart);
```

Why it matters: worker thread, once per import. Recorded: 412 MiB working set, 407 MiB private for 73.3 MiB of XML, against 157 MiB to open the same song as `.ghost`. `docs/performance.md` names it as a next step: "pugixml holds the whole document as a tree while the song is built from it". Estimate: about 250 MiB is the text, the tree and the per-part readers, all alive until the song is assembled. It is the highest peak of any file path.

Proposal: split the buffer at the top-level `<part>` boundaries with one cheap scan, and parse and read each part as its own in-place document on the worker that reads it. A part's tree is freed when that part is read, so at most `threads` trees live at once. The first part is still read before the others, as today, because it sets the shared score state. Each part writes to its own slot and the warnings are merged in score order, so the song and the warnings stay the same on any number of threads. Building pugixml in its compact mode is a second option, to be tried only after this one and only if still needed (see Second reading).

How to measure it: `scripts/usage.py`, scenario "import the huge MusicXML, save `.ghost`": peak working set and private MiB, wall and CPU seconds, before and after. The io benchmark's "MusicXML import" row guards the time.

Second reading: the code is as quoted; in-place parsing and `parse_embed_pcdata` are already in use (recorded 579 to 412 MiB), and no later decision covers the tree. `PUGIXML_COMPACT` is defined nowhere in the repository. The first reading's first step ("a build flag, no code change") does not hold: pugixml comes prebuilt through vcpkg (`find_package(pugixml CONFIG REQUIRED)` in `src/io/CMakeLists.txt`), and compact mode changes the library's layout, so the library itself must be rebuilt with it (an overlay port or a vendored copy), and it slows parsing and traversal. The order of the two steps is therefore swapped here: the split by part needs no change to the dependency. The per-part `PartReader` objects, also held until the end, were not counted by the first reading and may be a real share of the peak; measure before choosing. Impact stays medium: a short peak, on a worker, on a rare import of a very large file.

Done on 2026-12-02 (ADR-0239, PR #404): MusicXML file import splits at `<part>` boundaries and parses and frees each part's tree on its worker (at most four parts in flight). Measured on the huge song (`docs/performance.md`): peak working set / private drops from `413` / `408 MiB` to `181` / `176 MiB`.

### IO-2 · `.mxl` export reserves about twice the text it writes: one bytes-per-item constant serves both indented and compact XML

Where: `src/io/src/musicxml_export.cpp:2442`, `:2450`, `:2470`; `src/io/src/archive.cpp:234`.

Axis, impact, effort, verdict: memory, low, S, done.

Evidence:

```cpp
    constexpr std::size_t kBytesPerItem = 260;    // measured on the benchmark song
    ...
        detail::forEachIndex(0, parts.size(), threads, [&](std::size_t i) {
            document.parts[i].reserve(partWork[i] * kBytesPerItem);
            XmlWriter partWriter(document.parts[i], 1, !options.compressed);
            parts[i].writePart(partWriter);
        });
```

```cpp
    Bytes bytes;
    bytes.reserve(total / 4 + 4096);
```

Why it matters: once per `.mxl` export. Recorded: the huge song peaks at 224 MiB working set and 373 MiB private. Archives get compact XML (recorded: it halves what deflate reads), yet each part reserves 260 bytes per item, the figure for indented text. Estimate: about half of each part's reservation is never touched, near 137 MiB for the huge song, and `writeZip` reserves a quarter of its input (about 34 MiB) for an archive of about 1 MiB. Together that matches the recorded 149 MiB gap. Untouched memory uses no RAM, but it counts against the commit limit, so an export can fail on a machine with a small page file.

Proposal: measure bytes per item for compact output on the benchmark song and use a second constant when `options.compressed` is set (expected near 130), in both the one-thread and the many-thread branch. In `writeZip`, start the buffer smaller (for example `total / 32`) and let it grow. Both change sizes only; the bytes written stay the same on any number of threads.

How to measure it: `python scripts/usage.py --bin build/release/bin --no-app --only export`: peak private MiB of "export it as `.mxl`" before and after (expected about 373 to about 230), wall time unchanged, the `.mxl` equal byte for byte.

Second reading: the code is as quoted and the constant is shared by the indented and compact writers at `musicxml_export.cpp:2452`, `:2462` and `:2471`. The 224 / 373 figures and the "commits 373 MiB" note are in `docs/performance.md`. The arithmetic of the gap holds. The impact is lowered from medium to low: the cost is commit charge, not RAM, and no person notices it unless the machine is near its commit limit. Note that `writeZip` also serves `.ghost` saves; a smaller first reservation there costs a few regrowths of a small buffer, so check the save time row (70.4 ms recorded) as well.

Done on 2026-12-02 (ADR-0239, PR #404): compact `.mxl` part buffers reserve `150` bytes per item instead of `260`, and `writeZip` starts at `total / 32` instead of `total / 4`. Measured on the huge song (`docs/performance.md`): `.mxl` export committed memory drops from `373 MiB` to `222 MiB` private bytes with identical output (`70`–`72 ms` `.ghost` save unchanged).

### IO-5 · The recovery copy is a full, flushed save every 5 seconds of editing, whatever the song's size

Where: `src/app/src/score_document.hpp:233`, `src/app/src/score_document.cpp:922` and `:927`, `src/app/src/recovery_store.cpp:97` to `:109`.

Axis, impact, effort, verdict: disk, low, S, partial.

Evidence:

```cpp
    static constexpr int kRecoveryMilliseconds = 5000;
```

```cpp
    if (song_ != recoverySong_ && !recoveryTimer_.isActive()) {
        recoveryTimer_.start();
    }
```

```cpp
        io::saveNative(song, pathFrom(songPrepared));
        QFile file(sourcePrepared);
        prepared = file.open(QIODevice::WriteOnly | QIODevice::Truncate) &&
                   file.write(QJsonDocument(about).toJson(QJsonDocument::Compact)) >= 0 &&
                   file.flush();
```

Why it matters: pool thread, at most once per 5 s while edits continue (the timer is single-shot and is not restarted by later edits). Each write is a whole native save: the song as JSON, deflate, a temporary file, a forced flush and a write-through rename, plus the description file. Recorded: 70.4 ms for the benchmark song, so about 1.4 % of one core while editing without a pause. Estimate for the huge song: 0.2 to 0.4 s per write, 4 to 8 % of one core, about 1 MiB written and one forced flush every 5 s. The description file is written every time although source and title rarely change, and it is not synced before its rename (`QFile::flush` only empties Qt's buffer; `renameOver` is a plain `std::filesystem::rename`), so after a power cut a good copy can be left with an empty description.

Proposal: keep the 5 s floor and stretch the wait by what the last write cost: no sooner than the larger of 5 s and about 20 times the last write's duration. That holds the work under about 5 % of a core for any song and changes nothing for small ones. Write the description only when source or title changed, and sync it before the rename. No setting is added. Each write stays a whole save.

How to measure it: a timer around `RecoveryStore::write` on the large and huge songs gives the cost per write. A usage scenario that edits the huge song for 60 s gives bytes written, processor share and number of writes, before and after.

Second reading: the code is as quoted; writes never overlap (`recoveryWriting_`), run off the interface thread and are skipped when the song is unchanged. The impact is lowered from medium to low: the work is on a pool thread, is 1.4 % of a core on the benchmark song by the recorded figure, and the figures for the huge song are estimates with no recording behind them. The power-cut case costs a title and a source path, not the copy: the song file itself goes through `writeFileAtomically`. The claim that a manual save doubles the transient memory is true but small (one more JSON text and archive).

Status (partial, 2026-12-20): `RecoveryStore` now syncs the description preparation file before rename and cleans up partial preparation files on failure (already synced since PR #497 with previous-generation preservation, ADR-0106; kept separate from `io::detail::writeFileAtomically` so `remove()` never blocks on disk I/O), skips rewriting and syncing the description file when its encoded bytes match the last synced description still on disk (for both `write()` and `updateSource()`), and records `lastWriteDuration()` with `RecoveryStore::nextWriteDelay()` (`max(5000 ms, 20 * lastWriteDuration)` with overflow saturation). Wiring `ScoreDocument`'s recovery timer to `RecoveryStore::nextWriteDelay(recovery_->lastWriteDuration())` remains deferred while `src/app/src/score_document.{hpp,cpp}` has active concurrent edits.

### IO-3 · `.mxl` export holds every part's text and the whole archive in memory before the first byte reaches the disk

Where: `src/io/src/musicxml_export.cpp:2488` to `:2519`.

Axis, impact, effort, verdict: memory, low, L, closed.

Evidence:

```cpp
    if (chosen.compressed) {
        ExportResult result = exportMusicXml(song, chosen);
        detail::writeFileAtomically(path, result.data);
        return std::move(result.warnings);
    }
    // The parts go to the disk where they lie: the file is never one text in
    // memory, which for a large song is as big as the song's parts again.
    Document document = writeDocument(song, chosen);
    detail::writeFileAtomically(path, document.pieces());
```

Why it matters: once per export. All parts are written before deflate or the disk write starts, so the peak is the sum of all parts' text on top of the song. Recorded for the huge song: `.mxl` 224 MiB working set, plain `.musicxml` 337 MiB working set, against 157 MiB to open and save the same song. Estimate: the text held is about 70 to 140 MiB for `.mxl` and about 180 to 270 MiB for `.musicxml`.

Proposal: only if a limit in the roadmap is not met after IO-2. Write the parts in windows of `threads` parts: a window is written on all threads, handed on in part order, then freed. For plain `.musicxml` that means appending each window to the temporary file. For `.mxl` it needs a deflate stream fed piece by piece and miniz writing into the temporary file at offsets. Parts are handed on in part order, so the file stays the same on any number of threads.

How to measure it: `scripts/usage.py --only export` on the huge song: peak working set and private MiB and wall time for `.mxl` and `.musicxml`, before and after; compare the files byte for byte with 1 and with N threads.

Second reading: the code is as quoted, and `docs/performance.md` records the cause in the same words. Three qualifications. The working set of `.mxl` export is only 67 MiB above opening the song, so the gain for `.mxl` is small; the larger gain is on plain `.musicxml`, which the first reading mentioned only in passing. The effort is raised from M to L for `.mxl`: `writeZip` feeds miniz through one read callback over all pieces and collects the archive in memory, and both would change. And the window gives up some of the parallel speed-up recorded for export, since writing and deflating would alternate. Impact is lowered to low; keep it as an option, not as planned work.

Closed on 2026-12-18: `IO-2` already cut `.mxl` committed memory from `373 MiB` to `222 MiB` (`224 MiB` working set, `docs/performance.md`, 2026-12-02). Per this finding's proposal ("only if a limit in the roadmap is not met after IO-2; keep it as an option, not as planned work"), streaming `.mxl` parts is closed as not needed.

### IO-6 · An interrupted save leaves `<name>.saving` behind, and two writes to one path share one temporary name

Where: `src/io/src/archive.cpp:277`.

Axis, impact, effort, verdict: design, low, S, done.

Evidence:

```cpp
    std::filesystem::path temporary = path;
    temporary += ".saving";
    if (!writeToDisk(temporary, pieces)) {
        std::error_code ignored;
        std::filesystem::remove(temporary, ignored);
        throw std::runtime_error(std::format("cannot write {}", displayPath(path)));
    }
```

Why it matters: if the process dies between creating the temporary file and the rename, the person's file is whole, but `<name>.saving` stays beside it. It can be as large as the file: 274 MiB for a `.musicxml` export of the huge song. Nothing in `src` removes it except the next successful write to the same path, which overwrites and renames it.

Proposal: when a write to a path starts, nothing more is needed for that path, since `CREATE_ALWAYS` and `O_TRUNC` reuse the stray file. To cover a path that is never written again, remove a stale `<name>.saving` next to a file when that file is opened, if it is older than the file. Keep the flush and the write-through rename as they are.

How to measure it: a test in the io suite that leaves a `<name>.saving` beside a file, opens or saves the file, and asserts that the folder holds only the file.

Second reading: the code is as quoted, and `.saving` appears nowhere else in `src`, so nothing sweeps it. Two parts of the first reading are dropped. The collision of two writers is close to unreachable: saves to one path are serialised by the one-thread `saveQueue_`, exports use other extensions and so other paths, and two running copies writing the same file at the same instant already have a larger problem; a per-process suffix would also defeat the reuse that today cleans a stray file on the next save. The remark on recovery leftovers is not a defect: `RecoveryStore::left()` removes half-written files of a run that left no copy, and `removeFilesOf` removes everything of an id when its copy is discarded. What remains is the stray file after a crash, which costs disk only and only after a crash.

Since (2026-12-06): two processes writing one file, two windows or two `ghostnote-cli edit --out` runs, could still meet, and on Linux and macOS leave a file mixed from both. ADR-0291 keeps the fixed name, and with it the reuse of a stray file, and lets one writer at a time hold it, across processes: the others wait their turn. The stray file after a crash is as above.

Done (2026-12-17): `detail::readFile()` (`src/io/src/archive.cpp`) now sweeps a stale `<path>.saving` sidecar after successfully reading a regular file. When `<path>.saving` does not exist, a single non-blocking attribute/`lstat` check returns immediately; when it exists as a regular file (never a directory or reparse point/symlink) with a write time strictly older than `path`, it is removed only if it is not held by an active writer (opened exclusively with `DELETE` on Windows or non-blocking `flock(LOCK_EX | LOCK_NB)` with device/inode and timestamp re-checks on POSIX), ignoring any cleanup errors so opening never fails. Verified with `tests/io/test_open.cpp` (`io.Open: removes a stale .saving sidecar older than the file, keeps a newer one`) and `tests/io/test_atomic_write.cpp` (`io.Atomic writes: reading a file leaves an active writer's .saving sidecar alone`), with `ghostnote.py test -R "io\."` passing (1287/1287 tests).

## Already solved

- Atomic, durable save: temporary file, `FlushFileBuffers` / `fsync` / `F_FULLFSYNC`, then `MoveFileExW` with `MOVEFILE_WRITE_THROUGH` and a folder `fsync` on POSIX (`src/io/src/archive.cpp:37` to `:109`); a death mid-write never damages the existing file.
- Saving `.ghost` does not block the interface: it runs on the one-thread `saveQueue_` with the song shared, not copied (`score_document.cpp:2563`).
- PDF export runs on `exportQueue_` and is written whole or not at all with `QSaveFile` (`score_document.cpp:2714` to `:2741`).
- Opening `.ghost`: the zip bytes are freed before `song.json` is parsed, and the JSON is parsed in place (ADR-0147).
- Saving `.ghost`: `song.json` is zipped from the writer's own text with no second copy; recorded 206 / 341 to 157 / 180 MiB on the huge song.
- Plain `.musicxml` export writes the parts to disk where they lie, never joined into one text (`musicxml_export.cpp:2514` to `:2517`); recorded private memory 609 to 334 MiB.
- MusicXML and `.mxl` are parsed in place (`load_buffer_inplace`) with element text embedded (`parse_embed_pcdata`, `musicxml.cpp:50`); recorded 579 to 412 MiB.
- Compression level: the default level is kept on evidence; recorded that level 1 saved only 40 ms and gave 5.5 MB instead of 566 KB; the `mimetype` entry is stored uncompressed.
- Zip entries are bounded before inflating (`stat.m_uncomp_size > limit` throws, `archive.cpp:139`), so a crafted archive cannot force a huge allocation.
- Recovery writes run off the interface thread, never overlap each other (`recoveryWriting_`) and are skipped when the song is unchanged; removal never waits for the disk (`recovery_store.cpp:87`).

Not checked in the second reading, and so left out of the list above: that opening runs on a worker at `score_document.cpp:389`, the settle timer of the window state, and when recent scores, key map, command history and update state are written.
