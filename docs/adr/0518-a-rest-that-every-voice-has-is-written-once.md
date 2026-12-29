# 0518. A rest that every voice has is written once

- Status: Accepted
- Date: 2026-12-29

## Context

With several voices on a staff, the rests of each go to its side (ADR-0012), clear
of the notes of the others (ADR-0151). Where all of them rest at once and as long,
the same rest was written twice, one over the other. On drums, hands and feet in
two voices, that happens in most measures, and a silence was read as two things.

Engravers write one rest for all the parts of a staff that rest together.

The colours of the voices had the same trouble. Show all voices paints voices 2 to
4 in a colour each, which helps while writing and gets in the way of reading.

## Decision

- When every voice of the measure rests from the same time and for the same
  duration, one rest is written, in the middle of the staff, where a single voice's
  goes. It is of no voice (`GlyphItem::voice` 0): it is not dimmed with one nor
  coloured as one. A measure's rest is written once too.
- Any other rest stays on the side of its voice: those of two voices that rest for
  different lengths, and those of two of three voices while the third plays.
- The song does not change. Each voice keeps its rest, the caret stops at it and
  exports write it.
- The colours are the reader's: "A colour for each voice", in the View menu, the
  voices' menu and Settings ▸ Score ▸ View, on at first. Off, showing all the voices
  paints them in the ink of the notes.

## Consequences

- Scores with several voices have fewer signs, and no measure is wider.
- With the colours off, only the stems and the side of the rests tell the voices
  apart, as on paper.
