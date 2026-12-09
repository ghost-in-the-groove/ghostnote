# 0398. A length is spelled as note values by one rule

- Status: Accepted
- Date: 2026-12-09

## Context

Four places turned a length of whole notes into note values, with three policies:
the piano roll's `splitIntoDurations()` (up to three dots, then tuplets), the
MusicXML reader (plain values only), the text tablature reader (up to two dots)
and the validation that splits a beat (one dot). A gap of 11/16 became a half,
an eighth and a sixteenth in MusicXML and a half and a dotted eighth elsewhere,
so the same gap read differently by the way it came in.

## Decision

`core/duration_split.hpp` holds the one rule, moved out of the piano roll, which
it is not a concept of:

- `splitIntoDurations(length, preferred)`: plain and dotted values up to
  `Duration::kMaxDots` dots, then tuplets, largest first, and the preferred
  duration when it is the length.
- `splitIntoPlainDurations(length)`: the same without tuplets, for a beat outside
  a tuplet (MusicXML gaps and notes without a type, splitting a beat in
  validation). MusicXML can write the dots, so it needs no spelling of its own.

The piano roll, validation, the MusicXML reader and the text tablature reader call
them; their copies are gone. `tests/core/test_duration_split.cpp` checks over every
multiple of a 128th, and over tuplet lengths, that the parts add up, respect the
dots allowed and run from the largest to the smallest.

## Consequences

- A gap has one spelling wherever it is filled.
- A different spelling (say, never more than two dots) would be a parameter of
  this rule, added with the writer that means it, not a copy.
