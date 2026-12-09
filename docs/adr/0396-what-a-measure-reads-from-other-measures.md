# 0396. What a measure reads from other measures, answered in one place

- Status: Accepted
- Date: 2026-12-09

## Context

ADR-0052 lays out an edited song again only where the edit reaches: a measure
is measured again, and a system laid out again, when it, its neighbours or
what it reads from before it changed. Its consequence said that a new read of
another measure "must be added to the reuse conditions; the property test is
the guard". There were two hand lists of those conditions:
`changesBetween()` and `sameContext` in `page_layout.cpp` for
`PageLayoutCache`, and `sameMeasure()` in `staff_size.cpp`, a shorter one,
for `ViewLayout`'s narrowed staff space (ADR-0176). The staff writers read
about twenty things outside their measure, each where it was needed.

Three past faults were a read missing from the list (a tempo ramp, a held
syllable, tuning runs and two-measure similes), and two were still there:

- Tuning runs were followed only for tablature staves, but the standard
  staff labels a tuning change with the strings it retunes from the tuning in
  force before it: on a guitar track shown in standard notation alone, an
  edit to the first of two tuning changes left the second with its old label.
- `ViewLayout` kept the staff space it had narrowed to while the measure that
  needed it was unchanged, but that measure's width also depends on its
  spacing, the density, the measures next to it and the clef the next one
  changes to. Once narrowed, the view never grew back, and stayed smaller than
  the PDF export of the same song.

The property test drew only notation with tablature, and never retuned.

## Decision

**One module, `src/notation/src/measure_context.{hpp,cpp}`, owns what a
measure's layout reads from other measures.**

- `MeasureContext` holds, for a measure on a staff, what it reads beyond
  itself and its neighbours, and what its width reads of the measure after:
  the clef in force and the clef the next measure changes to, the tuning in
  force and the one before it, the measure repeat sign it shows, and whether
  the next measure opens with a start repeat. Tunings compare by value.
- The writers read it through `StaffContext`, which works a measure's context
  out from the one before when measures come in order: the standard writer's
  clefs, closing clef and repeat sign, the tablature writer's tuning for
  automatic frets and repeat sign, the tuning labels of both.
- What only a system's first measure reads from before it (the tempo, the
  dynamic in force, the syllables held into it) is declared there too; the
  writers carry it on inside a system.
- `LayoutChanges` compares two versions of a song: each measure itself (its
  header, its content on a shown staff, its spacing, a sound change in it),
  its context, and where a system starts, what it reads from before it.
  `PageLayoutCache` measures again a measure that `measureAgain()` names and
  lays out again a system that `layOutAgain()` names. `ViewLayout` keeps its
  narrowed staff space only while the measure that needed it is not one
  `measureAgain()` names, and the layout options are the same.
- Contexts are worked out only where they may differ: around a changed
  measure (from two measures before it to the one after), and on from there
  while what carries from measure to measure (clef, tuning) differs. A
  one-note edit works out a handful.

## Consequences

- A new read of another measure is a field of `MeasureContext`, read by the
  writer through `StaffContext`: both caches compare it from then on. The
  property test remains the guard for reads that bypass it; it now also lays
  out a fretted track's standard staff alone and makes tuning changes.
- Tuning runs are followed on every view, and the view's staff space grows
  back when the measure that narrowed it gets narrower by any route.
- Corrects ADR-0176: the narrowed staff space is kept while the measure that
  needed it lays out as wide as it did, not merely while it is unchanged.
- Reopens the consequence of ADR-0052 quoted above, not its decision.
