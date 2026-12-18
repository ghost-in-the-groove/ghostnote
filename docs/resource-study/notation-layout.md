# Notation: layout time and the geometry it keeps

Part of the resource study of 2026-12-01 (see `README.md` in this folder); a static reading of `main` at c4a5b88; numbers quoted from `docs/performance.md` are marked recorded, the rest are estimates.

## How this area uses the machine today

Processor. Layout runs on the layout worker, one job at a time, never on the
interface thread or the audio thread. `PageLayoutCache`
(`src/notation/src/page_layout.cpp`) is incremental for measuring and for
system layout: after a one-note edit it measures only the stale measures and
lays out only the changed systems. Recorded (2026-11-26): 0.48 ms for one
track of the large song (1 of 125 systems laid out) and 3.78 ms for 20 staves
(2 of 126). What is left of that time is mostly not layout. Every edit copies
every system into new pages (`stackPages`), the continuous view copies them
once more into strips (`cutIntoStrips`), and the app then compares every new
page with the one before, item by item, to find the pages to check for layout
issues (recorded 2026-11-27: 1.95 ms for 126 pages). So the cost of an edit
grows with the item count of the whole view, not with what changed. All of it
is on the worker and, on A4 pages, well under one frame: a person does not
feel it today. The copy onto pages runs on several threads above 200,000
items (`kParallelItems`), so the 3.78 ms is wall time on the reference
machine, not processor time. The continuous view has a single page, so its
copy runs on one thread; that case is not recorded.

Memory. Recorded (2026-11-26): the pages hold 2.9 MB for one track (21 pages)
and 34.7 MB for 20 staves (126 pages), and the geometry is held twice: the
cache keeps its systems besides the pages it returns. Since ADR-0175 up to
six views stay laid out (`LayoutMemories::kMost`), each with both copies. The
bound is a count, not bytes. ADR-0175 sizes only the one-track case ("about
2 MiB a view"). Recorded: the app holds about 120 MiB more with the large
song open than on its welcome pane, part of it this geometry.

The items are padded. On MSVC x64, from the declarations (estimate):
`GlyphItem` 48 bytes, `LineItem` 64, `TextItem` 72, `CurveItem` 96. `Glyph`
and `Role` are one byte each and the measure index is a `std::size_t`.

Disk. Nothing in this area is written to disk: geometry is rebuilt on open.

Layout issues are found per changed page after an edit (recorded 0.16 ms a
page) and on every core for a new view (recorded 1.3 ms for 72 pages). Line
breaking is a dynamic program bounded by what fits a line. Nothing was found
that grows faster than linearly with the song.

## Findings

| Id | Finding | Axis | Impact | Effort | Verdict | Where |
|---|---|---|---|---|---|---|
| LAYOUT-1 | Every edit copies every system into new pages, and the geometry is held twice | design | medium | M | done | `src/notation/src/page_layout.cpp:504` |
| LAYOUT-2 | Up to six views stay laid out, bounded by count and not by bytes | memory | medium | S | done | `src/app/src/score_document.cpp:122` |
| LAYOUT-3 | The continuous view builds one page of the whole song on one thread, then copies it again into strips, on every edit | cpu | medium | M | done | `src/notation/src/page_layout.cpp:984` |
| LAYOUT-4 | After each edit every page is compared item by item with the page before | cpu | low | S | done | `src/app/src/score_document.cpp:273` |
| LAYOUT-5 | Display-list items carry 8 to 16 bytes of padding each | memory | low | M | done | `src/notation/include/ghostnote/notation/display_list.hpp:89` |
| LAYOUT-6 | A change of page geometry measures every measure again although widths do not depend on the page | cpu | low | S | done | `src/notation/src/page_layout.cpp:844` |

### LAYOUT-1 · Every edit copies every system into new pages, and the geometry is held twice

Where: `src/notation/src/page_layout.cpp:504` (`stackPages`) and `:790` (`PageLayoutCache::State::System`).

Axis, impact, effort, verdict: design, medium, M, done.

Evidence:

```cpp
            detail::reserveFor(page, lists);
            for (std::size_t k = 0; k < layout[p].placed.size(); ++k) {
                const Placed& each = layout[p].placed[k];
                detail::appendShifted(page, *systems[each.system], options.margin,
                                      each.y + layout[p].extra * static_cast<double>(k));
            }
```

```cpp
    struct System {
        Line line;
        DisplayList list; // where layoutLine() put it, before stacking
    };
```

Why it matters: the layout worker pays it once per edit. Recorded
(2026-11-26): 126 pages hold 34.7 MB, "the page cache keeps its systems
besides the pages it returns, so the geometry is held twice, and an edit
copies every system into new pages"; laying out again takes 3.78 ms for 20
staves with 2 of 126 systems laid out, and 0.48 ms for one track. Estimate:
most of the 3.78 ms is allocating and copying geometry that did not change.
The time is not felt (a worker, a quarter of a frame). The memory is the
gain: one copy of the geometry less per kept view, 2.9 MB for one track and
34.7 MB for 20 staves (recorded sizes of one copy).

Proposal: reuse whole pages instead of whole systems. The cache keeps per
system its `Line` and `SystemBox` and per page a shared list with its
placement (systems, y, extra). A page whose systems, context and placement
are as before is handed back by pointer; a page that changed lays out its own
systems again. `State::System::list` goes, so the geometry is held once. The
result does not depend on the thread count: a page is still built from the
same systems in the same order.

How to measure it: the 2026-11-26 rows "the geometry pages hold" (pages plus
cache, by capacity) and "laying them out again after a one-note edit", for
one track and for 20 staves, before and after. The pages must equal the
output of `layoutPages()` in the cache tests.

Second reading: the code is as quoted at lines 504 to 507 and 790. The cache
itself moves a reused system (`system.list = std::move(old.list)`), so the
only copy is the one in `stackPages`. Three qualifications. The copy already
runs on several threads for 20 staves (above `kParallelItems`), so the
"about 3 ms of copying" is wall time and an estimate, not a recorded split.
The proposal is wider than the first reading says: `stackPages` returns
`std::vector<DisplayList>`, and `ViewLayout`, `widthOverflow`,
`cutIntoStrips`, `layoutIssues` and `findIssues` take pages by value in a
vector, with `ScoreLayout::pages` a shared pointer to the whole vector; only
`ScoreDocument::page()` already hands out one page by shared pointer. A page
also gets its page number and credits after stacking, and an edit that adds
or removes a system moves every later page, so those pages are built again.
The effort stays M but is at its upper end. Impact lowered from high to
medium: no person waits for these milliseconds, and the memory saved matters
only for full scores (the 2026-11-26 row already says so).

Done on 2026-12-02 (ADR-0244, PR #406): `PageLayoutCache` keeps and returns
shared pages directly instead of keeping duplicate system geometry and copying
every system per edit. Measured on the large song (`docs/performance.md`):
the six views of every track drop from `468.6 MB` to `335.6 MB`, and laying out
20 staves after a one-note edit drops from `4.5`–`4.8 ms` to `1.37 ms`.

### LAYOUT-2 · Up to six views stay laid out, bounded by count and not by bytes

Where: `src/app/src/score_document.cpp:122` and `:130`.

Axis, impact, effort, verdict: memory, medium, S, done.

Also reported as DESIGN-1 in `design-and-measurement-gaps.md`, which puts
the effort at M: the kept views are the layout worker's state, so trimming
them has to happen inside a layout job.

Evidence:

```cpp
    static constexpr std::size_t kMost = 6;
```

```cpp
            if (kept_.size() >= kMost) {
                kept_.pop_back();
            }
            kept_.insert(kept_.begin(), Kept{view, std::make_unique<LayoutMemory>()});
```

Why it matters: the memories live as long as the song is open. Each
`LayoutMemory` holds a `ViewLayout` (the cache's systems) and its pages: two
copies of the geometry. Recorded per copy: 2.9 MB for one track, 34.7 MB for
20 staves. Estimate: six one-track views are about 35 MB. "All tracks" as
notation, tablature and both, on pages and continuous, is six views of about
70 MB each or more: about 400 MB at worst for the large song. ADR-0175 sized
only the one-track case.

Proposal: bound the kept views by bytes, as the undo history is (ADR-0121):
sum the pages' size by capacity and let the views used longest ago go once
the total passes a budget, always keeping the view shown. A beginner sees no
change. A large full score falls back to a fresh layout on a switch
(recorded: 32 ms to the first page's texture, 49 ms to the second). With
LAYOUT-1 each view costs half.

How to measure it: the whole-process working set with the large song open
after visiting the six "All tracks" views, before and after, and the times
of the "Switching tracks" section for a kept view.

Second reading: the code is as quoted; `kMost` is at line 122 and the
eviction at lines 130 to 133. The worst case is real but nobody has measured
it: it needs a person to walk through all six "All tracks" views of a very
large song. The ordinary case, six one-track views, is about 35 MB. The only
recorded whole-app figure is "about 120 MiB more with the large song open".
The rule that a structure changes only for a measured need applies: measure
the working set first, then choose the budget from that number, not from the
example of 64 MiB. Impact lowered from high to medium for that reason. A
byte count for a `DisplayList` was not found in `src` by name; the bench
counts it by capacity, so the function may have to move into the library.

Done on 2026-12-02 (ADR-0242, PR #397): `LayoutMemories` bounds kept views by
`128 MiB` as well as `kMost = 6`, always keeping the view shown last. Measured
on the large song (`docs/performance.md`): six all-tracks views idle drop from
`545.5` / `585.7 MiB` to `360.3` / `371.7 MiB` working set / private.

### LAYOUT-3 · The continuous view builds one page of the whole song on one thread, then copies it again into strips, on every edit

Where: `src/notation/src/page_layout.cpp:984` (`cutIntoStrips`), called from `src/app/src/score_document.cpp:369`.

Axis, impact, effort, verdict: cpu, medium, M, done.

Evidence:

```cpp
    std::vector<DisplayList> strips(count);
    const auto deal = [&]<typename Item>(std::vector<Item> DisplayList::* member, auto anchor) {
        for (const Item& item : page.*member) {
            (strips[stripAt(anchor(item))].*member).push_back(item);
        }
    };
```

```cpp
        if (continuous) {
            pages = notation::cutIntoStrips(pages.front(), page.height);
        }
```

Why it matters: the layout worker pays it per edit while the continuous view
is on. With `options.height` at 0 `stackPages` makes one page, so its loop
over pages runs on one thread (`std::min(threads, pages.size())` is 1).
`cutIntoStrips` then copies every item again with `push_back`, without
`reserve`, and a binary search per item. At the peak the geometry exists
three times: the cache's systems, the one page and the strips. Estimate, not
recorded: for the 20 staves, two copies of about 35 MB on one thread, where
the A4 layout copies once on several.

Proposal: first record it. Then, as a small step, count the items per strip
and reserve before dealing. The larger step is to stack straight into
strips: the stacking takes the strip height and starts a new list at the cut
between systems, where `cutIntoStrips` cuts today. A strip is then a page
for LAYOUT-1.

How to measure it: a bench case beside the relayout one: the large song,
`options.height = 0` plus `cutIntoStrips`, after a one-note edit, for one
track and 20 staves. The strips must equal today's output.

Second reading: the code is as quoted, at lines 983 to 988, and the call is
at line 369 on every layout that is not answered from the memory. The
first reading's "about twice the 3 ms" is likely too low, because that 3 ms
is a copy on several threads and this one is on one; no row in
`docs/performance.md` covers the continuous view after an edit. Verdict
partial because the cost has no number yet. One care for the larger step:
`cutIntoStrips` deals each item by its own y, not by its system, so stacking
into strips gives the same lists only if no item of a system lies past the
cut halfway to its neighbour; the equality test decides it.

Done on 2026-12-02 (ADR-0245, PR #410): continuous views stack straight into
strips from their own tops so each strip is a page in `PageLayoutCache`.
Measured on the large song (`docs/performance.md`): 20-staff strip relayout
after a one-note edit drops from `30.7`–`31.5 ms` to `3.7`–`3.9 ms`, and strip
view memory drops from `102.5 MB` to `46.6 MB`.

### LAYOUT-4 · After each edit every page is compared item by item with the page before

Where: `src/app/src/score_document.cpp:273` (`findIssues`).

Axis, impact, effort, verdict: cpu, low, S, done.

Evidence:

```cpp
        if (before != nullptr && p < before->size() && p < memory.issues.size() &&
            (*before)[p] == pages[p]) {
            result.issues[p] = memory.issues[p];
        } else {
            changed.push_back(p);
        }
```

Why it matters: the layout worker pays it per edit. `DisplayList::operator==`
walks ten vectors. Recorded (2026-11-27): 1.95 ms for the 126 pages of the
20 staves, 15 us a page, against 0.16 ms to check the one page that changed.
The comparison is over nine tenths of the issues step and adds about half of
the 3.78 ms of the layout itself.

Proposal: with LAYOUT-1 a reused page is the same pointer, so the test is a
pointer compare per page. Without it, leave the code as it is.

How to measure it: the 2026-11-27 row "tell which of those pages a layout
left as they were" (1.95 ms), before and after. The issues found must be the
same.

Second reading: the code is as quoted and the numbers are recorded as cited.
Impact lowered from medium to low: 2 ms on a worker for a 126-page score,
and far less for one track, is nothing a person notices; the recorded row
presents it as the saving it is (2.1 ms instead of 20.7 ms). The stand-alone
variant, a flag per page from `PageLayoutCache`, is not worth its own
change: between the cache and `findIssues` the pages pass through the staff
size fitting and, in the continuous view, `cutIntoStrips`, so the flag would
need to be carried through both. The comparison by value also keeps the
issues of a page that was laid out again and came out the same, which a flag
would not. Do it only as a by-product of LAYOUT-1.

Done on 2026-12-02 (ADR-0244, PR #406): with `LAYOUT-1` returning unchanged
pages as the same shared pointers, `findIssues` tells pages apart by address;
checking the 126 pages of 20 staves drops from `2.1`–`2.4 ms` to `10`–`17 µs`
(`docs/performance.md`).

### LAYOUT-5 · Display-list items carry 8 to 16 bytes of padding each

Where: `src/notation/include/ghostnote/notation/display_list.hpp:89`.

Axis, impact, effort, verdict: memory, low, M, done.

Evidence:

```cpp
struct GlyphItem {
    Glyph glyph{};
    Point origin;
    Role role{};
    SymbolNumber symbol = 0;
    std::size_t measure = 0; ///< index of the measure it belongs to in the song
    double scale = 1.0;      ///< of the glyph's size: 1 at the staff's size
```

Why it matters: every item of every page and of the cache's copy, copied per
edit. Estimate from the declarations (MSVC x64; `Glyph` and `Role` are
`std::uint8_t`, `SymbolNumber` is `std::uint16_t`, `Point` is two doubles):
`GlyphItem` is 48 bytes, `LineItem` 64, `TextItem` 72, `CurveItem` 96. With
the small fields together and a 32-bit measure index, `GlyphItem` is 32,
`LineItem` 56 and `CurveItem` 88. Coordinates stay doubles, so the output
does not change.

Proposal: only after the bench shows the saving: put `glyph`, `role`,
`symbol` and a `std::uint32_t` measure in one 8-byte word, and add
`static_assert`s on the sizes. This is the geometry, not the musical model:
ADR-0129 is not touched.

How to measure it: `sizeof` of each item in the bench's `[memory]` case and
the row "the geometry pages hold" (2.9 MB and 34.7 MB), before and after.

Second reading: the declarations are as quoted and the sizes of today follow
from them. Two corrections. `TextItem` does not shrink to 64: its small
fields are four bytes, the two-byte symbol number and a 32-bit measure, ten
bytes in all, so it stays 72. Fret numbers are `TextItem`s, so tablature
gains little; the saving is in notation glyphs, lines and curves, and the
"15 to 25 %" is likely nearer 10 to 15 % on a view with tablature
(estimate). And `measure` is a public `std::size_t` read across the writers,
the painter and the editor; narrowing it means conversions at every use, so
the effort is M, not S. The header's own comment on `SymbolNumber` ("It sits
in the items' padding, so it costs no memory") shows the layout of these
structs was already weighed. Impact lowered from medium to low.

Done (2026-12-16): narrowed `measure` to `std::uint32_t` across the six
display-list item structs (`GlyphItem`, `LineItem`, `BeamItem`, `TextItem`,
`CurveItem`, `PolygonItem`) and reordered `GlyphItem` and `LineItem` fields
without bitfields (`voice` had been added after `c4a5b88`, leaving `GlyphItem`
with 9 bytes of small fields and thus 40 bytes rather than 32). Added
`static_assert` size guards in `tests/notation/test_page_layout.cpp`.

Measured (`release` preset, Windows MSVC x64, `bench -- "[notation][memory]"`):

| Item | Before | After | Saved |
|---|---:|---:|---:|
| `GlyphItem` | 48 B | 40 B | 8 B |
| `LineItem` | 64 B | 56 B | 8 B |
| `BeamItem` | 56 B | 48 B | 8 B |
| `TextItem` | 72 B | 72 B | 0 B |
| `CurveItem` | 96 B | 88 B | 8 B |
| `PolygonItem` | 40 B | 32 B | 8 B |

| View (`heldBytes`, `bench_notation.cpp`) | Before | After | Saved |
|---|---:|---:|---:|
| one track, notation (12 pages) | 2.2 MB | 1.9 MB | 0.3 MB (-13.6 %) |
| one track, tablature (12 pages) | 1.7 MB | 1.6 MB | 0.1 MB (-5.9 %) |
| one track, both (21 pages) | 3.1 MB | 2.9 MB | 0.2 MB (-6.5 %) |
| the six views of one track | 13.4 MB | 12.3 MB | 1.1 MB (-8.2 %) |
| every track, notation (72 pages) | 34.7 MB | 29.9 MB | 4.8 MB (-13.8 %) |
| every track, tablature (56 pages) | 26.2 MB | 25.0 MB | 1.2 MB (-4.6 %) |
| every track, both (42 pages) | 52.6 MB | 47.7 MB | 4.9 MB (-9.3 %) |
| the six views of every track | 215.5 MB | 193.9 MB | 21.6 MB (-10.0 %) |
| one track of 1500 measures, notation (35 pages) | 6.5 MB | 5.8 MB | 0.7 MB (-10.8 %) |
| one track of 1500 measures, both (63 pages) | 9.4 MB | 8.6 MB | 0.8 MB (-8.5 %) |
| the six views of one track of 1500 measures | 40.4 MB | 37.0 MB | 3.4 MB (-8.4 %) |
| count the bytes (`every track, both`, 100 samples mean) | 12.10 ms | 10.12 ms | 1.98 ms |

### LAYOUT-6 · A change of page geometry measures every measure again although widths do not depend on the page

Where: `src/notation/src/page_layout.cpp:844`; `src/notation/src/staff_size.cpp:141`.

Axis, impact, effort, verdict: cpu, low, S, done.

Evidence:

```cpp
    const bool related = before && before->font == &font && before->options == options &&
                         std::ranges::equal(before->staves, staves) &&
                         before->song->measureCount() == now.measureCount() &&
                         sameTracks(*before->song, now, staves);
```

Why it matters: `detail::measureWidths` takes the song, the staves, the
font, a range and `options.density` (lines 836 and 858), never the page's
width, height or margins. Yet any difference in the options throws the
widths away with the systems. That happens on a change of paper, margins or
staff size, and twice in a row when the staff size is fitted: `fitPages`
lays out at the start size and once more at the narrowed one, each with
other options.

Proposal: split `related` in two. Keep `State::widths`, updating only the
stale measures, whenever staves, font, density, measure count and tracks are
as before; reuse the systems only when the whole options are equal, as now.
Time a full layout first: if measuring is under about 15 % of it, leave it.

How to measure it: a bench case: lay out the large song through
`PageLayoutCache`, then again at another page width, with and without the
kept widths; `lastReuse().measured` should read 0 on the second call and the
pages must equal `layoutPages()` at the new options.

Second reading: the code is as quoted, and the calls to `measureWidths`
confirm that only the density reaches it. The share of measuring in a full
layout is not recorded. The cost reaches a person in one narrow case that
the first reading did not name: while the measure that forced the narrowing
is itself being edited, `ViewLayout::layout` starts again from the size the
staves ask for (`sameMeasure` fails), so each such edit runs two full
layouts, neither related to the cache. Every other edit lays out once
(`narrowed_`). A paper change is a rare, deliberate action. Impact stays
low.

Done (2026-12-17): split `related` in `PageLayoutCache::layout()` into
`keepWidths` (matching `font`, `staves`, `options.density`, `options.firstMeasure`,
laid-out span length, `measureCount`, and `sameTracks`, updating any stale
measures via `LayoutChanges::measureAgain`) and `related` (`keepWidths` plus
full `before->options == options` for system and page reuse). Added unit tests
in `tests/notation/test_incremental_layout.cpp` and `tests/notation/test_staff_size.cpp`
verifying `lastReuse().measured == 0` and exact `layoutPages()` equality across
width, margins, staff size, strip flow, and `fitPages` narrowing, plus width
change benchmarks in `tests/bench/bench_notation.cpp`.

Measured (`release` preset, Windows MSVC x64, `bench_notation.cpp`, 100 samples mean):

| Case (`largeSong`, 500 measures) | Full `layoutPages` | `measureWidths` | Share |
|---|---:|---:|---:|
| one track (notation + tab), all cores | 2.95 ms | 0.62 ms | 21.1 % |
| one track (notation + tab), 1 thread | 11.18 ms | 3.70 ms | 33.1 % |
| all 20 staves, all cores | 26.77 ms | 6.36 ms | 23.8 % |
| all 20 staves, 1 thread | 160.25 ms | 57.06 ms | 35.6 % |

| `PageLayoutCache` alternating width / narrowing | Before | After | Saved |
|---|---:|---:|---:|
| one track, alternating page width (all cores) | 2.63 ms | 1.99 ms | 0.65 ms (-24.5 %) |
| all 20 staves, alternating page width (all cores) | 24.96 ms | 18.44 ms | 6.52 ms (-26.1 %) |
| one track, fresh `ViewLayout` narrowing | 4.74 ms | 4.17 ms | 0.57 ms (-11.9 %) |

## Already solved

- Incremental relayout (ADR-0052): only stale measures are measured and only
  changed systems laid out (`page_layout.cpp:844` to `:933`); recorded 0.48 ms
  with 1 of 125 systems and 3.78 ms with 2 of 126 after a one-note edit.
- Layout issues are swept in bands, checked only on changed pages after an
  edit (recorded 0.16 ms a page) and on every core for a new view (recorded
  1.3 ms for 72 pages).
- `stackPages` reserves each page's vectors before appending
  (`detail::reserveFor`) and fills pages on several threads above
  `kParallelItems`, each page from its own systems.
- A view shown before with the same song returns its pages without any
  layout (`memory.song == song && memory.pages` in `layOut`).
- The fitted staff space is remembered (`ViewLayout::narrowed_`), so an
  ordinary edit lays out once, unless the measure that forced the narrowing
  was edited.
- Tempo and dynamic context are looked up once per system, and the tempo
  table is built only when a header before the system changed
  (`sameContext`); recorded 2.52 ms against 2.55 ms with a change in every
  measure.
- Pages reach the interface as a shared pointer (`ScoreDocument::page`), so
  applying a layout on the interface thread copies no geometry.
- Reported by the first reading and not checked again in the second: change
  detection compares shared measures by address (ADR-0051); line breaking is
  a dynamic program whose inner loop stops when the line is overfull;
  `layoutLine` reuses its scratch vectors across the measures of a system;
  text widths come from a built-in table without a font engine.
