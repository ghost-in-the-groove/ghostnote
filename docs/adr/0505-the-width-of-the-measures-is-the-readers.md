# 0505. The width of the measures is the reader's, unless the song says it

- Status: Accepted
- Date: 2026-12-27

## Context

How wide a measure is laid out follows from the ideal space of its notes: three
staff spaces for a quarter note, times the square root of longer and shorter
values (ADR-0013), times the density of the song's layout settings (ADR-0153).
Two things were wrong with that.

The usual width was too narrow to read. An eighth note had 2.1 staff spaces of
its own, and less once the system was tightened to fit one more measure, so in
a run on one string two frets often stood closer than the width of a digit:
`5 7` read as `57`. And a reader who wants wider measures (a small screen, a
stand two metres away) had to say so in every song, changing the song to suit
the reader.

What a wider measure costs is music on the page. We laid out 30 tracks of 12 real
songs as notation and tablature on A4 at several widths and counted, among frets
that follow each other on a string, those closer than one digit; the measures a
system holds with up to 4 columns, 5 to 9, and 10 to 17; and the pages:

| Quarter note | Frets that run together | Measures a system | Pages |
|---|---|---|---|
| 3.0 spaces (before) | 18.5 % | 7.7, 4.4, 3.1 | 64 |
| 3.3 | 14.9 % | 7.2, 4.2, 3.1 | 68 |
| 3.6 | 10.5 % | 6.9, 4.1, 3.0 | 70 |
| 3.9 | 6.4 % | 6.3, 3.9, 2.9 | 74 |
| **4.0 (now)** | 5.7 % | 6.3, 3.8, 2.8 | 74 |
| 4.2 | 4.7 % | 6.0, 3.7, 2.8 | 77 |
| 4.5 | 3.1 % | 5.7, 3.5, 2.7 | 79 |

## Decision

- **A quarter note has four staff spaces**, where the gain slows: narrower, each
  step still parts many frets; wider, it parts few and costs a few pages each
  time. The frets that run together go from about 1 in 5 to 1 in 18, and a
  system holds six measures of quarters, four of eighths or three of
  sixteenths, for a sixth more pages.
  Density multiplies it as before, so this width is what 100 % means now, and
  70 to 150 % stays the range.
- **The width is a preference** ("Width of the measures", Settings ▸ Score),
  drawn beside it as an open line laid out at that width: a page stretches every
  line to its edge, and hides the difference. It is on screen and in the PDF,
  like the way symbols are drawn (ADR-0476), and never in the song.
- **A song may have its own.** `LayoutSettings::density` is optional: none
  leaves it to the reader. Layout ▸ Layout settings… sets it for the song or
  gives it back to Settings, as one undo step, and the step `layout-settings
  density <percent|default>` does both. `.ghost` writes it only when set.
- A measure's own spacing (ADR-0152) still multiplies either.
- `ghostnote-cli` has no reader: a song without a width is laid out at 100 %.
- The samples of a line of music that menus and Settings draw keep their
  spacing: they show a symbol, not a page.

## Consequences

- Every song without a width of its own is laid out wider; there are no saved
  files to keep as they were.
- A song that sets 100 % says so, which no longer is the same as saying nothing.
- Changing the preference lays out the open song again, whole. The layout before
  it is kept (ADR-0175), so going back is immediate.
