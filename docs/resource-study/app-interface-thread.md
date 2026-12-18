# The app: what the interface thread pays

Part of the resource study of 2026-12-01 (see `README.md` in this folder); a static reading of `main` at c4a5b88; numbers quoted from `docs/performance.md` are marked recorded, the rest are estimates.

## How this area uses the machine today

Processor, on the interface thread:

- An edit, undo or redo goes through `ScoreDocument::execute()` and `edited()`. It takes one copy of the song (recorded: 63 µs, measures shared, ADR-0051), then emits `caretChanged`, `songChanged` and `historyChanged` every time, then asks for a layout and a sequence only when the edit changed notation or sound (ADR-0111).
- `songChanged` is what is left on this thread. Recorded: 1.1 to 1.8 ms on a plain edit, 2.9 to 4.0 ms when the tracks change. It rebuilds `tracks()` in C++ for the track list model and notifies every property bound to it, changed or not.
- Playback: a 16 ms precise timer, stopped when playback stops, emits `positionChanged`. QML then asks `cursorAt()` (a four-key map) and `measureAt()` on each tick. Estimate: tens of microseconds a tick.
- MusicXML and MIDI export run whole on this thread, once per export. Recorded for the large song: 54 to 100 ms as MusicXML, 335 to 393 ms as `.mxl`, before the write to disk.

Processor, on workers:

- Layout and sequencing each run on a `JobLane` (ADR-0110) on the global pool: one job at a time, a burst runs the first and the last request, a running job is never stopped. Open (parse, layout, sequence) is one job on the layout lane.
- Each visible page whose display list changed is painted whole on the global pool. Recorded: 5.4 ms for an A4 page at 100 %, 8.5 ms on a high-density screen, 19 ms at 200 %, 11.5 ms for a 20-staff page at high density.
- Save, the recovery copy and PDF export run on workers with the shared song, without a copy.

Memory:

- Page geometry: recorded 2.9 MB for one track and 34.7 MB for all staves, held twice with the page cache.
- One texture per page in the view, up to 32 M pixels (`kMaxPixels`). The image a page is painted into is let go once it becomes a texture.

Disk:

- Nothing on the interface thread except the two synchronous exports (the MIDI file through `QSaveFile`, the MusicXML file by `io`).

## Findings

| Id | Finding | Axis | Impact | Effort | Verdict | Where |
|---|---|---|---|---|---|---|
| UI-1 | MusicXML and MIDI export run whole on the interface thread | latency | medium | S | done | `src/app/src/score_document.cpp:2636` |
| UI-2 | `tracks()` is rebuilt on every edit, and once more per song-panel row | cpu | medium | S | done | `src/app/src/score_document.cpp:614` |
| UI-6 | A one-note edit paints and uploads the whole page texture again | memory | low | L | done | `src/app/src/score_page.cpp:153` |
| UI-3 | One `songChanged` and one `caretChanged` notify every bound property on every edit | design | low | M | partial | `src/app/src/score_document.cpp:2780` |
| UI-4 | Stale worker jobs are discarded, never stopped, and the lane is serial | latency | low | M | partial | `src/app/src/job_lane.hpp:92` |
| UI-5 | The playback tick asks for a map and two measure lookups 60 times a second | cpu | low | M | confirmed | `src/app/src/audio_controller.cpp:409` |

### UI-1 · MusicXML and MIDI export run whole on the interface thread

Where: `src/app/src/score_document.cpp:2636` (`exportMusicXml`), `:2655` (`exportMidi`), `:2669` (`writeExport`).

Axis, impact, effort, verdict: latency, medium, S, done.

Also reported as IO-1 in `io-files-and-disk.md`, which adds the flush to disk and the two write paths.

Evidence:

```cpp
    try {
        // Written by io (compressed for .mxl), straight from the parts it
        // writes, without the whole file in memory at once.
        reportExport(local,
                     io::exportMusicXmlFile(*song_, std::filesystem::path(local.toStdU16String())),
                     tr("MusicXML"));
        return true;
```

Why it matters: the window does not answer while the export and the write run. Recorded for the large song (20 tracks, 500 measures, 160k notes): MusicXML export 54 to 100 ms on every core and 148 to 165 ms on one thread; `.mxl` 335 to 393 ms. Recorded for the 1500-measure, 240k-note song with `ghostnote-cli export`: a peak working set of 113 to 114 MB. The write of a file of more than 100 MB of text comes on top and is not recorded. So the stall is about 0.1 s for MusicXML and about 0.4 s for `.mxl` on the large song, once per export. PDF export (`:2714`) and save already run on `exportQueue_` and `saveQueue_` with the shared `const` song.

Proposal: run both on `exportQueue_` as `exportPdf` does: capture `song_` (shared, no copy), do the `io` call and the write in the job, and report with `report()` or `editFailed()` and `exportFinished()` when it is done. The two `Q_INVOKABLE`s become `void`. The bytes written do not change.

How to measure it: a temporary timer around the two calls on the interface thread with the large song, before and after; expected under 1 ms after. The export time itself stays covered by the export benchmarks.

Second reading: the code is as quoted. The callers in `src/app/qml/Main.qml:678` and `:688` do not use the returned `bool`, so the change of contract costs nothing in QML; tests that read it must be checked. The first reading called the impact high and gave 0.2 s and 0.3 s as recorded times: `docs/performance.md` records those figures on the 240k-note row but the benchmark rows for the large song are the ones above. The stall is under half a second, once per export, after a file dialog: lowered to medium.

Done on 2026-12-02 (ADR-0238, PR #395): MusicXML and MIDI export run on `exportQueue_` with the shared `const` song, matching `exportPdf`, and MIDI uses `io::exportMidiFile`'s atomic write. Measured on the large song (`docs/performance.md`): interface-thread time drops from `100`–`155 ms` (MusicXML), `349`–`389 ms` (`.mxl`), and `29`–`32 ms` (MIDI) to `0.014`–`0.032 ms` median (`0.069 ms` max).

### UI-2 · `tracks()` is rebuilt on every edit, and once more per song-panel row

Where: `src/app/src/score_document.cpp:614`, `:1401` (`tracks()`), `:1466` (`presetOf`); `src/app/qml/SongPane.qml:680`.

Axis, impact, effort, verdict: cpu, medium, S, done.

Evidence:

```cpp
    connect(this, &ScoreDocument::songChanged, this, [this] { trackList_.setTracks(tracks()); });
```

```cpp
QString presetOf(const core::Tuning& tuning) {
    for (const std::string_view id : core::Tuning::presetNames()) {
        if (core::Tuning::preset(id) == tuning) {
            return qstring(id);
        }
    }
    return {};
}
```

Why it matters: `edited()` emits `songChanged` on every edit, so every note typed builds 20 maps of 14 keys, and for each fretted track `presetOf` parses every tuning preset from text again (`Tuning::preset` calls `parse`, `src/core/src/tuning.cpp:99`). `TrackList::setTracks` then compares the 20 maps. Recorded: the whole change signal takes 1.1 to 1.8 ms on a plain edit, so this is bounded by that figure. In the song panel, the remove button of each row binds `visible: root.document.tracks.length > 1`; the property notifies with `songChanged`, so with the panel open each of the 20 rows calls `tracks()` again per edit: 21 builds instead of one. `ProgramMenu.qml:22` reads `document.tracks` too.

Proposal: in this order. (1) In `SongPane.qml:680`, ask for the count from something cheap (`document.trackNames.length`, or a count on the track list) instead of `document.tracks`. (2) Make `presetOf` compare against presets parsed once (a static table), not parsed per call. (3) Only if a measurement still shows the rebuild: skip `setTracks` for edits that cannot change a track row, with one flag in `Changes`.

How to measure it: the timers of the 2026-11-24 row "time the song's change signal takes", plain edit and track edit, panel open and closed, on the large song; add a count of `tracks()` calls per edit (expected 21 with the panel open before, 1 or 0 after).

Second reading: both quotes are in place, and the row delegate is inside the `Repeater` over `root.document.trackList` (`SongPane.qml:505` to `:508`). The first reading estimated a further 5 to 20 ms with the panel open. That is not supported: the recorded row says the signal measured the same with the panel open or closed. Either the binding came after that measurement or 20 more builds fit inside 1.8 ms; it was not checked which. The saving is therefore somewhere between a fraction of a millisecond and a few milliseconds per keystroke. Step (3) adds a field to a core structure and waits for a measured need. Impact lowered from high to medium.

Done on 2026-12-02 (PR #402): `tracks()` is built once per song state and shared across `TrackList` and the two sound menus, `SongPane` rows read the panel's track count, and tuning presets are parsed once. Measured on the large song (`docs/performance.md`): track-list builds per edit drop from `23` to `1`, and the change signal drops from `4.3`–`5.9 ms` to `0.65`–`0.93 ms`.

### UI-6 · A one-note edit paints and uploads the whole page texture again

Where: `src/app/src/score_page.cpp:153` (paint), `:187` (upload), `:25` (`kMaxPixels`).

Axis, impact, effort, verdict: memory, low, L, done.

The same subject as PAINT-2 in `app-painting-and-idle.md`, which rates it medium for a high zoom on a high-density screen.

Evidence:

```cpp
    whenDone(QtConcurrent::run([page = std::move(page), scale, ratio, colours = colours_] {
                 return ScoreDocument::painter().render(*page, scale, ratio, colours);
             }),
             this, [this, ticket, opaque = colours_.paper.alpha() == 255](const QImage& image) {
                 if (ticket != ticket_) {
                     return;
                 }
                 image_ = image;
```

Why it matters: the unit of painting is the page. A change inside a page paints a new image of all of it on a worker and uploads all of it. Recorded: 5.4 ms to paint an A4 page at 100 %, 8.5 ms at high density, 19 ms at 200 %, 11.5 ms for a 20-staff page at high density. An A4 page at about 2 M pixels is 8 MB; `kMaxPixels` allows 128 MB for one page. The upload on the render thread is not recorded (estimate: 1 to 3 ms at normal zoom). While the new image waits to become a texture, the old texture is still alive: one extra page image for a frame or two.

Proposal: measure first. If the paint shows in the time from edit to pixels: paint only the systems of the page that differ into the kept image and upload that rectangle, or cut a page into strips, each with its own texture (the comment at `kMaxSide` already names tiles). The decision that pages do not reference systems stands for geometry; this only narrows what is painted.

How to measure it: `ScorePage::paintCount()` and `keptCount()` exist; add milliseconds per paint and bytes per image, then record the time from edit to texture and the peak working set for a one-note edit on the large song at 100 % and 200 %, normal and high density.

Second reading: the code is as quoted, and `image_` is let go right after the upload (`:188`). The first reading said the paint is not recorded: it is, in the 2026-11-23 rows quoted above, and they agree with its estimate of 5 to 15 ms. Pages unchanged by the edit keep their texture (`:142`), and a paint whose page changed again is dropped by ticket. The cost is on a worker, about one page per edit, and reaches a person as one or two frames of delay. The suggestion to cap page paints with their own pool is dropped: no measurement shows them starving the layout. Impact lowered from medium to low.

Done on 2026-12-02 with PAINT-2 (ADR-0248): an edit paints and uploads the band of the system it changed, about a seventh of an A4 page of one track; see `app-painting-and-idle.md`.

### UI-3 · One `songChanged` and one `caretChanged` notify every bound property on every edit

Where: `src/app/src/score_document.cpp:2780`; `src/app/src/score_document.hpp:78`, `:83`, `:149`; `src/app/qml/Main.qml:1603` to `:1634`, `:1922` to `:1926`.

Axis, impact, effort, verdict: design, low, M, partial.

Evidence:

```cpp
    clampCaret();
    emit caretChanged();
    emit songChanged();
    emit historyChanged();
```

Why it matters: `trackNames`, `loops`, `tracks` and the other song properties all notify with `songChanged`, and the caret properties with `caretChanged`. Each one that is bound is read again in QML after every edit, changed or not. `Main.qml:1924` and `:1926` build the track picker's model and its swatches from `trackNames` on every note typed; `Main.qml:1603` to `:1634` read `score.loops`, a new list each time, four times. All of it sits inside the recorded 1.1 to 1.8 ms of the change signal, so the part beyond UI-2 is well under a millisecond (estimate).

Proposal: no split of signals until a measurement names a group. If one does, start with the smallest step: a `tracksChanged` for `trackNames` and `tracks`, emitted only when a track row or the track count differs, and `loopsChanged` likewise. Keep `songChanged` as the one coarse signal for everything else.

How to measure it: the QML profiler, bindings evaluated per keystroke on the large song with the song panel and an effect panel open; or the 2026-11-24 timers around the two emits.

Second reading: the emits and the QML lines are as described. The counts of properties (15 and about 60) and the `DocumentSet` line were not counted again. The recorded total leaves little room: lowered from medium to low, and the proposal narrowed to what a measurement asks for. More signals are more to keep right; they are not worth it for a cost a person does not feel.

### UI-4 · Stale worker jobs are discarded, never stopped, and the lane is serial

Where: `src/app/src/job_lane.hpp:92`; `src/app/src/score_document.cpp:855` (open on the layout lane); `docs/adr/0110-job-lanes.md:28`.

Axis, impact, effort, verdict: latency, low, M, partial.

Evidence:

```cpp
                running_ = false;
                if (waiting_) {
                    ++work_.stale; // a newer request waits: run it instead
                    Request next = std::move(*waiting_);
                    waiting_.reset();
                    start(std::move(next));
                    return;
                }
```

Why it matters: the newest request waits for a job whose result will be thrown away. On the large song in a release build the waits are short. Recorded: 90 to 120 ms to import it from MusicXML, 152 ms to lay out all 20 staves on one thread, 22.3 ms to sequence it, 2.8 to 3.1 ms to lay out one track. So a second request waits at most about 0.15 s, and only when it lands on a full-score layout or an open.

Proposal: keep the lane as it is unless a wait is measured that a person notices. If one is: hand the job a stop flag set when a newer request arrives or `drop()` is called, checked only at coarse boundaries (between the stages of `openAndLayOut` first). A stopped job delivers nothing, as today, so delivered results stay the same on any number of threads. This is not incremental sequencing: a job still builds all or nothing.

How to measure it: `LaneWork` counts asked, run, skipped and stale; add the milliseconds stale jobs ran. On the large song: time from the second request to its result for open A then open B, a spacing drag on all 20 staves, and typing at 10 keys a second.

Second reading: the code is as quoted and ADR-0110 records "a job cannot be stopped once it runs" as an accepted consequence, not an oversight. The first reading's largest figure, 4.4 s, is the import of a 3000-measure file in a debug build; the release figures above are the ones a person meets. Stopping inside layout or sequencing would pass a flag through `notation` and `audio`, which is more than effort M. Lowered from medium to low, and the proposal made conditional on a measurement.

### UI-5 · The playback tick asks for a map and two measure lookups 60 times a second

Where: `src/app/src/audio_controller.cpp:409`, `:36`; `src/app/src/score_document.cpp:696`, `:717`; `src/app/qml/ScoreView.qml:87` to `:93`; `src/app/qml/CommandBar.qml:38`.

Axis, impact, effort, verdict: cpu, low, M, confirmed.

PAINT-3 in `app-painting-and-idle.md` looks at the same timer from the screen's side, and DESIGN-6 in `design-and-measurement-gaps.md` at when it stops.

Evidence:

```cpp
    if (const double position = player_->position(); loaded_ && position != position_) {
        position_ = position;
        emit positionChanged();
    }
```

Why it matters: every 16 ms while playing, QML calls `cursorAt()`, which builds a four-key map that becomes a script object, and `measureAt()` twice. Estimate: 20 to 60 µs a tick, well under 1 % of a core, plus 60 short-lived objects a second for the script heap. The shaded measure and the command bar change once per measure but are asked for on every tick. The timer is not tied to the display's frames.

Proposal: compute the cursor once per tick in C++ and expose plain properties (page, x, y, height, played measure) that notify only when they differ. Tying the tick to the window's frames is a second, separate step, worth it only if judder is seen. The audio thread is untouched: it is still read only through `Player::position()`.

How to measure it: the QML profiler over 10 s of playback of the large song, bindings and allocations per second before and after; the whole-process measurement at the end of `docs/performance.md` with the window shown and minimised.

Second reading: the code, the 16 ms precise timer and the stop when playback stops (`:423`) are as described. The cursor moves on every tick, so its position must be worked out each time; the saving is the map and the two repeated lookups. The cost is small and nothing recorded contradicts the estimate: confirmed at low.

## Already solved

- Song copy per edit (`edited()`, `score_document.cpp:2773`): measures are shared (ADR-0051), recorded 63 µs; undo and redo take the same path.
- The sequence is built off the interface thread on its own lane beside the layout (ADR-0031).
- Layout runs on a worker through a lane that runs the first and the last of a burst (ADR-0110).
- Open: parse, layout and sequence in one worker job (`load()`, `score_document.cpp:855`).
- Save on `saveQueue_` and PDF export on `exportQueue_`, with the shared `const` song and no copy.
- The track list is a list model that changes only the rows that differ (`track_list.cpp`), recorded 26 to 31 ms down to 2.9 to 4.0 ms for track edits.
- Edits that change no sound skip sequencing and edits that change no notation skip layout (ADR-0111, `score_document.cpp:2786`).
- Page textures: a page whose display list is unchanged keeps its texture (`score_page.cpp:142`), a resize waits 120 ms for the size to settle, stale paints are dropped by ticket, a page out of any window does not paint, opaque pages go to the opaque pass.
- The transport timer stops when playback stops (`audio_controller.cpp:423`).
