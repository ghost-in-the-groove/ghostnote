# 0466. An effect kind's facts, said once

- Status: Accepted
- Date: 2026-12-20

## Context

What a kind of effect is lived in tables spread over four libraries. The
compiler held seven of them (a `switch` without a default over `EffectKind`);
nothing held the rest. "Where a block goes" (a chain and a rig, or a rig only)
was said four times: core's `onlyInRig()`, the audio's width and holdable
lists, the strip's sections and the Add menu's hand count ("kinds minus 7").
A kind that was forgotten in one of them compiled, ran, and showed as
something else in the window.

A related fault came from the same split: core answers "does this block change
the sound" by kind, the audio by file, so a cabinet or a capture with no file
showed as sounding on its card while it passed the sound through (ADR-0447).

## Decision

1. **One row per kind in core.** `EffectKindFacts` (`effect_kind_facts.hpp`)
   holds, for each kind, where it may stand (`Placement`), what it does to the
   width of the sound (`KindWidth`, moved from the audio), whether it routes
   the sound (a split, a mix), is made at the source and stands at a rig's
   input. The table is `constexpr`, with the row's own kind in it: a kind
   without a row, or a row out of order, does not compile.
   `onlyInRig()`, `madeAtSource()`, `audio::kindWidth()`, the rig's
   parameter and switch rules, the strip's input section and the Add menu's
   count read the row.
2. **What stays where it is.** `blockFiles()` (the files a kind plays) stays in
   `rig.hpp`: it carries the file kind and the count, and "needs a file" is
   `blockFiles(kind).most > 0`. `makeProcessor()` and `cost` stay in the audio
   (they build and measure processors, which core has none of); `holdable()`
   stays too, because it is per parameter and depends on what the processor
   can keep. The strip's lists of pedals and of what goes after the amp stay in
   the app: they are an order for a menu, and a test holds them to the row.
3. **One test walks every kind** (`core.effect kinds`, `app.effect kinds`): the
   row agrees with itself and with `onlyInRig()`; a chain takes the kinds whose
   row says so and refuses the others, a rig takes all; a kind that plays files
   takes them and the others refuse; every kind has a name, its view shows
   each parameter once, and the strip offers it; every parameter has a
   display name, but for a list of 73 older ones the window still writes in
   title case from the identifier (the test fails for a new one that is not
   named, and for a listed one that is, so the list only shrinks). A new kind
   fails there until each table has it.
4. **A block's sound is a fact of the block.** `blockChangesSound()` is
   `changesSound()` of its effect and, for a kind that plays files, a file it
   can play. The rig's cards use it.

## Consequences

- A new kind adds one row and the tests say which other tables are missing.
- The window's own tables (names, sections, the QML views) are still written
  by hand: the test holds them to the kinds, it does not generate them.
- The audio's width is a core type now; `audio::KindWidth` is an alias.
