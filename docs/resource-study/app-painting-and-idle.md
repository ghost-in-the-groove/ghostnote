# The app: painting, textures and the idle processor

Part of the resource study of 2026-12-01 (see `README.md` in this folder); a static reading of `main` at `c4a5b88`; numbers quoted from `docs/performance.md` are marked recorded, the rest are estimates.

## How this area uses the machine today

Processor. A page is painted on the thread pool into a 32-bit premultiplied `QImage` (`score_painter.cpp:304`) and handed to the scene graph as one texture. The interface thread does not paint. An edit repaints the whole of each loaded page whose display list changed; a loaded page that did not change costs one comparison (`score_page.cpp:142`). Recorded for one A4 page: 5.3 ms at 100 %, 8.2 to 8.5 ms at high density, 19 to 20 ms at 200 %, 11 to 12 ms for the 20-staff page. A zoom or a fitted resize costs one paint per loaded page, 120 ms after the size settles, with the old texture stretched meanwhile. A page that has not shown its first image yet paints on every size change instead. Each paint builds its fonts from the font bytes again.

Idle is clean. Recorded: 0.0 % of a core on the welcome pane and with the large song open. The transport timer (16 ms, precise) stops itself when playback ends (`audio_controller.cpp:422`), the playback poll (50 ms) and the tuner poll (30 ms) run only while in use. While playing, the 16 ms timer runs on the interface thread whether or not the window can be seen; recorded 9.0 % of a core playing the large song with the built-in synthesizer, audio included, so the timer's own share is a small part of it (estimate).

Memory. The image is dropped as soon as its texture is made (`score_page.cpp:187-188`), so the two exist together only during the upload. Only pages near the view are loaded: the view plus `min(page height, view height)` either side (`ScoreView.qml:797`, `878`). Bytes per A4 page (794 x 1123 logical pixels, estimate): 3.6 MB at 100 %, 14.3 MB at 200 % or at 100 % on a 2x screen, 57 MB at 200 % on a 2x screen, capped at 32 megapixels (128 MiB) from about 300 % on a 2x screen. Recorded: about 8 MB per page in a 2880 x 1935 window, and about 120 MiB more working set with the large song open than on the welcome pane, part of which is layout geometry, not textures. At a high zoom the view is shorter than a page, so fewer pages are loaded: one to three, not three or four.

Every page of the song has a small QML delegate (an `Item`, a `Loader`, two `var` properties) whether it is loaded or not.

Disk. Nothing in this area writes to disk. The fonts are read from the app's resources: Bravura once as an application font for QML and once as bytes for the painter, the three Arimo faces as bytes.

## Findings

| Id | Finding | Axis | Impact | Effort | Verdict | Where |
|---|---|---|---|---|---|---|
| PAINT-1 | A page is one texture of up to 128 MiB, painted and held whole | memory | medium | L | done | `src/app/src/score_page.cpp:24` |
| PAINT-2 | One changed note repaints and uploads the whole page | cpu | medium | L | done | `src/app/src/score_page.cpp:142` |
| PAINT-4 | A page not yet painted paints on every size change, and stale paints run to the end | cpu | low | S | done | `src/app/src/score_page.cpp:115` |
| PAINT-3 | The playback cursor is driven by a 16 ms precise timer, not by the screen | cpu | low | M | partial | `src/app/src/audio_controller.cpp:36` |
| PAINT-5 | Fonts and glyph outlines are rebuilt for every page paint, and font bytes are held twice | cpu | low | S | done | `src/app/src/score_painter.cpp:138` |
| PAINT-6 | Every page of the song has a live delegate whose bindings run on each scroll and zoom frame | design | low | S | done | `src/app/qml/ScoreView.qml:845` |

### PAINT-1 · A page is one texture of up to 128 MiB, painted and held whole

Where: `src/app/src/score_page.cpp:24` (the cap), `src/app/src/score_page.cpp:135-139` (how it is applied), `src/app/qml/ScoreView.qml:797` (the loaded range).

Axis, impact, effort, verdict: memory, medium, L, done.

DESIGN-2 in `design-and-measurement-gaps.md` is the same cap, seen as a total that is missing.

Evidence:

```cpp
// The largest texture painted, in device pixels: past it a page is painted at
// a lower resolution and stretched (tiles would lift this limit).
constexpr double kMaxSide = 8192.0;
constexpr double kMaxPixels = 32.0 * 1024 * 1024;
```

Why it matters: texture memory follows page area times zoom squared times pixel ratio squared, not the window. Estimate for A4: 3.6 MB at 100 %, 14.3 MB at 200 % or on a 2x screen, 57 MB at 200 % on a 2x screen, 128 MiB from about 300 % on a 2x screen. While a page repaints, the old texture, the new image and the new texture exist together for a moment. Past the cap the page is painted at a lower resolution and stretched, so the score gets soft exactly where a person zoomed in to see it sharp. Recorded only at small sizes: about 8 MB per page in a 2880 x 1935 window.

Proposal: bound texture memory by the window. Split a page into horizontal bands (one per system, or tiles of a fixed height), each its own painted node, and load only the bands that meet the view plus a small margin, as the `Loader` already does for whole pages. The cap and the stretched fallback then go away. This is the structure PAINT-2 needs, so the two are one change. An 8-bit coverage image is a second step only if a measurement at 200 % on a 2x screen still asks for it; `docs/performance.md` declined it at 8 MB a page.

How to measure it: the app held open with `--hold` on the large song at 100 %, 200 % and 400 %, with a device pixel ratio of 1 and of 2, recording working set, private bytes and the graphics memory of the process; again after the change. The existing rows cover one window size at fit-to-page only.

Second reading: the constants and the comment are at lines 22 to 25 as quoted, and the comment at `ScoreView.qml:794-796` already names the 128 MiB. `docs/adr/0015-score-view.md:73` records tiles as the known way to lift the cap, so the proposal does not go against a decision. The impact is lowered from high to medium for two reasons. The large figures are estimates that need both a high zoom and a 2x screen; the only recorded figure is 8 MB a page. And the first reading's total of 384 to 512 MiB assumed three or four loaded pages at the cap, but the buffer is `min(page height, view height)`: at a zoom where a page reaches the cap the view is shorter than a page, so one to three pages are loaded (estimate: 128 to 384 MiB, near double for a moment while all repaint).

Done on 2026-12-02 (ADR-0248), with PAINT-2: a page is painted in bands, one a system, and only the bands within the view's height above or below it are loaded and hold a texture. Measured first, as this item asked, at 200 % on the second screen of the reference machine (2880 x 1800 at 225 %, 2.25 device pixels per pixel): the window held 315 MiB of private bytes, 131 MiB of them dedicated on the graphics card. With bands: 281 MiB and 90 MiB; at 400 %, 439 to 302 MiB and 193 to 128 MiB. No band reaches the 8192-pixel cap at the zooms measured; a band is still a page wide, so cutting bands across is the next step only if a zoom far wider than the window asks for it. The figures are in `docs/performance.md`.

### PAINT-2 · One changed note repaints and uploads the whole page

Where: `src/app/src/score_page.cpp:142-168`.

Axis, impact, effort, verdict: cpu, medium, L, done.

Also reported as UI-6 in `app-interface-thread.md`, which rates it low at ordinary sizes.

Evidence:

```cpp
    if (shown_ && scale == shownScale_ && ratio == shownRatio_ && colours_ == shownColours_ &&
        *page == *shown_) {
        shown_ = std::move(page); // lets the previous layout go
        ++kept;
        return;
    }
```

Why it matters: the comparison is per page, so the page under the caret is painted in full on every keystroke: recorded 5.3 ms at 100 %, 8.2 to 8.5 ms at high density, 19 to 20 ms at 200 %, 11 to 12 ms for the 20-staff page. Then the render thread uploads the whole image (about 8 MB at the recorded window size; the upload time is an estimate of 1 ms to tens of ms). When an edit moves a system break, every loaded page after it repaints too. The paint is on a worker, so it does not block the interface; what a person can feel is the delay before the typed note appears, which grows with zoom and pixel ratio (estimate: 60 ms or more for a 57 MB page at 200 % on a 2x screen, scaled from the recorded 200 % figure).

Proposal: make the system, or a band of the page, the unit of painting, with its own display list, comparison, image and texture. An edit then paints and uploads one band (estimate: a fifth to a tenth of the page on a page of 5 to 10 systems), and a band that only moved down keeps its texture. The same painter draws the same items, so the output does not change. PDF and PNG export keep the page path. Do it together with PAINT-1.

How to measure it: `ScorePage::paintCount()` and `keptCount()` exist; record paints and painted pixels per keystroke in the app checks, add a benchmark row "paint one system" beside "paint an A4 page", and read the texture upload time of the frame after a keystroke at 100 % and 200 % with the QML profiler.

Second reading: the code is as quoted and the recorded times are in `docs/performance.md` (the paint rows; the first reading's "8 to 9" and "18 to 21" are the range of the rows over time). Two qualifications. The cost is on a worker and on the render thread, never on the interface thread, and at 100 % it is a third of a frame: at the recorded sizes a person does not notice it, so the case rests on high zoom with a 2x screen, which is an estimate. And the first reading says incremental relayout already knows which systems changed; that was not checked here, and the display list is per page today, so splitting it is part of the effort. Worth doing only as one change with PAINT-1.

Done on 2026-12-02 (ADR-0248), with PAINT-1: a typed note paints and uploads the band of its system, and a system that only moved down the page keeps its texture. Painting one band of an A4 page at 200 % on a high-density screen takes 3.3 ms against 21.0 ms for the page, and cutting the page into bands 0.04 ms. Measured on the large song: from a key to the frame showing its note, at 200 % on the 2.25 screen, 54.5 to 21.1 ms (median), 61.1 to 28.1 ms (95th percentile); at 100 % on a plain screen, 19.6 to 13.7 ms. Each note painted one band.

### PAINT-4 · A page not yet painted paints on every size change, and stale paints run to the end

Where: `src/app/src/score_page.cpp:115-121`, `src/app/src/score_page.cpp:152-168`.

Axis, impact, effort, verdict: cpu, low, S, done.

Evidence:

```cpp
void ScorePage::schedule() {
    if (painted_) {
        settle_.start();
    } else {
        repaint();
    }
}
```

Why it matters: `painted_` becomes true only when the first image arrives. Until then every size change starts another full paint on a worker; the ticket drops the stale images, but each job still allocates its image and paints to the end. This happens to pages that come into the buffer while the zoom animates or a panel slides (estimate: 2 to 4 wasted paints per new page, 5 to 20 ms and 4 to 57 MB of short-lived memory each). The same holds for typing faster than a page paints at a high zoom.

Proposal: keep one paint running and at most one waiting per page. While one runs and the size is still changing, restart the settle timer instead of starting another; when the running one returns with inputs out of date, start the next. Optionally let `render()` test a shared atomic ticket between its six passes and return early; the result is thrown away anyway, so what is shown does not change.

How to measure it: `ScorePage::paintCount()` against the number of pages shown, in an app check that opens the large song fitted to the width and in one that zooms with Ctrl and the wheel across a page boundary.

Second reading: the code is as quoted. One mitigation the first reading did not count: `shown_`, `shownScale_` and the rest are set when a paint is started (lines 148 to 151), not when it arrives, so a second call with the same size and the same page is kept, not painted; only a size that really changed paints again. The waste is on workers, in short bursts, during an animation. The link to the recorded "about 12 % of a core for 5 s" after the large song opens is not supported: `docs/performance.md` gives that figure to painting the pages around the view and nothing shows it is repeated paints. Impact lowered from medium to low. `paintCount()` would also show whether a new `ScorePage` paints more than once as its properties are set one by one (`ScoreView.qml:910-916`); that could not be decided by reading, and the counter would not show it, since it counts only the paints that arrive for the page as it still is. A later reading of the code did: the page was painted as soon as its index was set, and again for each colour set after it that differs from its default (in the light theme the staff's, on a dark page all three), each paint but the last thrown away. Since ADR-0248 a `ScorePage` made by QML paints once its properties are all set.

Done on 2026-12-02 for size changes. A page or band whose first paint is on its way now waits for its size to settle, as a painted one does, and shows that first paint, drawn in its own shape, when it comes. It was found tracing the slowest key of a run at 400 %. As a window opened, it put back the zoom it had with a 180 ms motion. Each band not yet painted started a paint at every frame of that motion and threw each away for the next. Nothing was shown, nor the first note typed, until the zoom stopped. That zoom now shows at once. With both changes, in two runs of each build, the slowest key of a run at 400 % on the screens of ratio 1.5 and 2.25 took 39 to 77 ms instead of 58 to 244 ms, and 12 to 42 MiB less is held once the window has opened (`docs/performance.md`, "the slowest key at 400 %"). Still open: a stale paint runs to the end, and typing faster than a page paints starts a paint per key.

Done on 2026-12-18 for coalescing and early cancellation (`score_page.cpp`, `score_painter.cpp`). Each `ScorePage` now keeps at most one worker paint running (`ScorePage::activePaintCount()`) and at most one waiting (`ScorePage::paintingCount()` counts active + pending, at most 2 per page), coalescing rapid edits and invalidations into the single pending slot and launching the latest request once the active worker returns. `ScorePage` shares a `std::atomic<std::uint64_t>` ticket with `ScorePainter::render()`, bumping it when superseded or destroyed; `ScorePainter::render()` tests the ticket before allocating the `QImage`, between its six passes, and every 64 items inside each pass, returning a null image early instead of completing stale work. Measured on `Painting benchmarks` (`release` preset, mean of 100 samples): A4 page at 200 % on a 2x screen `19.8331 ms` uncancelled vs `17.494 ns` when superseded before start; in `app.paint4_settle`, 12 rapid invalidations while painting ran 1 active worker at a time (`activePaintCount() == 1`, `paintingCount() == 2`) and completed 1 paint (`paintCount` +1).

### PAINT-3 · The playback cursor is driven by a 16 ms precise timer, not by the screen

Where: `src/app/src/audio_controller.cpp:36-38`, `src/app/src/audio_controller.cpp:400-425`, `src/app/qml/ScoreView.qml:87-89`, `src/app/qml/ScoreView.qml:723`.

Axis, impact, effort, verdict: cpu, low, M, partial.

UI-5 in `app-interface-thread.md` looks at the same tick from the interface thread's side.

Evidence:

```cpp
    // About one screen refresh: the cursor follows the position.
    transportTimer_.setInterval(16ms);
    transportTimer_.setTimerType(Qt::PreciseTimer);
    connect(&transportTimer_, &QTimer::timeout, this, &AudioController::pollTransport);
```

Why it matters: the interface thread wakes 62 times a second for the whole of playback, also when the window is minimised or covered. Each tick that finds a new position emits `positionChanged`, which evaluates `document.cursorAt()` again (a new `QVariantMap` turned into a JavaScript object) and runs `follow()`, which builds a string with `toFixed` every tick. Estimate: 20 to 60 microseconds a tick, 0.1 to 0.4 % of a core, small beside the recorded 9.0 % while playing. Because the timer is not tied to the screen, the cursor does not move once per frame: uneven at 60 Hz and under half the rate of a 144 Hz screen.

Proposal: split the two jobs of `pollTransport()`. The cursor reads the position once per drawn frame while playing (for example from a `FrameAnimation` in the view, which does not run while the window is not shown). The housekeeping (`followDeviceRate()`, `tidy()`, `followTrainer()`, noticing that playback ended) stays on a coarser timer; check first how often `tidy()` must run. Give the cursor separate numeric properties instead of a map and compare page and system as numbers in `follow()`. The audio thread is not touched.

How to measure it: the existing row "playing it, built-in synthesizer" (`--hold` 10 s, share of a core over the last 4.5 s), once with the window shown and once minimised, before and after.

Second reading: the code is as quoted, and the timer does stop itself when playback ends (line 422), so nothing here costs while idle. The same point is already in `docs/performance-study.md` (rows `app-pintado-qml/P6` and `app-documento/A7`), judged low there both times; this reading agrees and lowers the impact from medium to low. The claims about the system timer resolution and processor wake-ups are estimates with no recorded figure, and the measured share of the timer inside the 9.0 % is not known. The gain a person would see is a smoother cursor, not a cooler machine.

### PAINT-5 · Fonts and glyph outlines are rebuilt for every page paint, and font bytes are held twice

Where: `src/app/src/score_painter.cpp:138` (music font), `src/app/src/score_painter.cpp:45` and `167-181` (text faces), `src/app/src/score_painter.cpp:267-272` and `src/app/src/main.cpp:414` (the bytes).

Axis, impact, effort, verdict: cpu, low, S, done.

Evidence:

```cpp
    Outlines outlines(QRawFont(musicFont, kStaffSpacesPerEm * scale, QFont::PreferNoHinting));
    if (!outlines.font().isValid()) {
        return;
    }
```

Why it matters: every page paint builds a `QRawFont` from the whole Bravura file, up to three more from the Arimo files, and fills an outline cache that dies with the call, although the size is the same from one keystroke to the next and across the pages of a view. Estimate: 0.3 to 1 ms of a 5.3 ms paint, on a worker. Separately, Bravura is loaded as an application font for QML and also copied out of the resources with `readAll()`, with the three Arimo files: an estimated 2 to 3 MB of heap for the life of the app.

Proposal: keep the glyph paths between paints, keyed by face and pixel size in 1/64, bounded to the last few sizes so that a zoom sweep does not grow it. Share the paths, not the fonts: Qt treats a `QRawFont` as belonging to the thread that made it, so each worker keeps its own font objects (a per-thread cache) and only the `QPainterPath` values, which are plain shared data, may sit behind a mutex. Outlines depend only on font and size, so results stay the same on any number of threads. Read the font bytes without a copy only if the resource is stored uncompressed.

How to measure it: the benchmark "paint an A4 page" with a second variant that paints the same page twice and reports the second paint; private bytes of the row "welcome pane, idle" for the duplicate bytes.

Second reading: the code is as quoted; within one paint, outlines are already made once per glyph and size and each text face is read only when a text needs it. Three qualifications. The first reading's proposal shared `QRawFont` objects among workers under a lock, which goes against Qt's threading rule for that class; the proposal above is corrected. The recorded 0.68 ms is the benchmark "read the glyph outlines of `Bravura.otf`", which looks like the outline reader used for PDF (`score_document.cpp:199-209`), not `QRawFont`; it does not measure this cost, so the share of a paint is an estimate with nothing recorded behind it. And the cost is under a millisecond on a worker: impact lowered from medium to low. A third reader of the same file exists (`score_document.cpp:204`), but it runs once, on the first PDF export, and lets its bytes go.

Done on 2026-12-16 (`score_painter.cpp`). Each thread now keeps a bounded LRU cache (`QThreadStorage`, up to 32 `(painter, face, pixelSize * 64)` entries and 12 base text fonts, cleared on the main thread before Qt tears down via `qAddPostRoutine`) of its own `QRawFont` objects and glyph `QPainterPath` outlines, avoiding cross-thread `QRawFont` sharing and locking while reusing fonts and outlines across paints and edits. All four bundled font files (`Bravura.otf` 889,228 B, `Arimo.ttf` 496,268 B, `Arimo-Italic.ttf` 543,196 B, `Arimo-Bold.ttf` 485,872 B; 2,414,564 B total) are already stored uncompressed in the compiled resource table, so `ScoreFonts::fromDirectory(":/fonts")` now views them with `QByteArray::fromRawData` without copying 2.30 MiB to the heap; `main.cpp` still registers `:/fonts/Bravura.otf` as an application font for QML so the welcome pane does not eagerly load the three Arimo faces. Measured on `Painting benchmarks` (before -> after, mean of 100 samples): A4 page at 100 % `5.708 ms` -> `5.293 ms` (-7.3 %); high-density 2x `9.448 ms` -> `8.573 ms` (-9.3 %); 200 % high-density `21.855 ms` -> `20.790 ms` (-4.9 %); one system band at 200 % high-density `3.474 ms` -> `2.942 ms` (-15.3 %); 20-staff A4 page at 100 % high-density `12.665 ms` -> `12.011 ms` (-5.2 %).

### PAINT-6 · Every page of the song has a live delegate whose bindings run on each scroll and zoom frame

Where: `src/app/qml/ScoreView.qml:857-881`.

Axis, impact, effort, verdict: design, low, S, done.

Evidence:

```qml
                Loader {
                    anchors.fill: parent
                    active: sheet.y + sheet.height >= list.contentY - list.buffer
                            && sheet.y <= list.contentY + list.height + list.buffer
                    sourceComponent: sheetContent
                }
```

Why it matters: the `Repeater` makes an `Item`, a `Loader` and two `var` properties for every page, and each `active` binding reads `list.contentY`, so one scroll frame evaluates as many bindings as the song has pages; a zoom frame also evaluates `y` and `height` for each. Estimate: under 0.1 ms a frame for the recorded 72-page and 126-page views, about 1 ms a zoom frame at 500 pages, a few KB of objects a page. It grows with the song where the rest of the view is bounded by the window.

Proposal: compute the loaded range once in the view (first and last loaded page, by binary search over the page tops, as `pagesAt()` already does) and let each `Loader` compare its index with the two numbers. A scroll frame then evaluates two bindings, and the delegates only when the range changes. Nothing changes for the user.

How to measure it: `qmlprofiler` on a scroll and on a zoom with Ctrl and the wheel in the 72-page "All tracks" view of the "Switching tracks" section and in the 126-page large song: binding evaluations and time per frame, before and after.

Second reading: the code is as quoted (the block is QML, so the quote is fenced as such). `pageY()` and `pageExtent()` are constant-time lookups in `tops` (`ScoreView.qml:175-186`), so the cost is linear in pages, not worse. At the recorded page counts the cost is an estimate below what a person would notice; it is kept as a low finding because it is the one cost in the view that grows with the song, and marked partial because nothing measured asks for the change yet. Do it only if the profile at several hundred pages shows it.

Done on 2026-12-20 (`ScoreView.qml`): `firstPageEndingAtOrAfter()` and `lastPageStartingAtOrBefore()` binary-search `tops` once in `list.loadedRange` (`Qt.point`), and `syncLoadedSheets()` updates `sheet.loaded` only on the pages entering or leaving `[firstLoadedPage, lastLoadedPage]` (while `sheet.arriving || sheet.loaded` gates `sheet.y`, `sheet.width`, `sheet.height` and `sheetLoader.active`). Scroll and zoom no longer evaluate per-delegate `active`, `y`, `width` or `height` bindings on unloaded pages. Measured on `tests/app/test_score_view_paint6.cpp` (`dev` build, offscreen `ScoreView` across 126-page and 501-page 10-track songs: 200 small scrolls, 200 full-song sweep scrolls, 60 synchronous `putZoom` steps): `qmlprofiler` `sheetLoader.active` binding evaluations dropped from `414,325` to `1,965` (-99.5 %), total QML bindings from `657,835` to `145,595` (-77.9 %), and total JS evaluations from `1,015,014` to `300,210` (-70.4 %); per-step wall time went from `2,885.5 us` / `8,002.2 us` small scroll and `156.8 ms` / `223.5 ms` zoom (126 / 501 pages) to `2,517.3 us` / `3,238.6 us` small scroll and `23.7 ms` / `25.8 ms` zoom (6.6x to 8.7x faster zoom).

## Already solved

- Idle processor: recorded 0.0 % of a core on the welcome pane and with the large song open; the transport timer stops when playback ends, the playback and tuner polls run only while in use.
- The image does not stay beside its texture: `ScorePage` clears `image_` right after `createTextureFromImage` (`score_page.cpp:187-188`), and the node owns and deletes the texture it replaces.
- Only pages near the view hold a texture: the `Loader` keeps the view plus `min(page height, view height)` either side (`ScoreView.qml:797`, `878`).
- An edit elsewhere in the song does not repaint a loaded page: the display list, scale, ratio and colours are compared first and the texture kept (`score_page.cpp:142-147`).
- Zoom and fitted resize: a page already painted waits 120 ms for its size to settle and stretches its old texture meanwhile, so it paints once per zoom, not once per frame.
- Painting is off the interface thread (the thread pool) and stale results are dropped by ticket; a page out of any window does not paint (`score_page.cpp:128`).
- Opaque paper goes to the scene graph's opaque pass (`TextureIsOpaque`), so pages are drawn without blending.
- Glyphs are filled one path each, with outlines made once per glyph within a paint (recorded: 22 ms to 2.8 ms for the glyphs alone); a text face is read only when a text needs it.
- The first page's texture after a track switch: recorded 72 ms to 32 ms.
- Page shadows are `RectangularShadow`, drawn on the GPU without a layer or an offscreen texture.
