# 0461. One rule for where a tuplet group closes

- Status: Accepted
- Date: 2026-12-19

## Context

A run of beats in one tuplet is drawn and exported as groups (a bracket and a
number). Three places each decided where a group ends, and they disagreed:

- the score layout closed a group when the written length divided by `actual`
  was exactly 1/2^k and at least the shortest undotted value;
- the piano roll closed it when that unit had a power-of-two denominator (any
  numerator) and was at least the gcd of the dotted lengths;
- the MusicXML export closed it as soon as the unit was at least the shortest
  value, with no power-of-two test. A triplet of eighth, eighth, sixteenth,
  sixteenth came out as two brackets, the second over a lone sixteenth.

## Decision

The score layout's rule is the rule. `core::TupletGroupCloser`
(`tuplet_group.hpp`) takes the beats of one tuplet in order and says which one
closes the group: the written lengths (dots included, tuplet ignored) divided
by `actual` make a unit of exactly 1/2^k whole notes that is at least the
shortest undotted note value seen. It holds two fractions and a flag: O(1) per
beat, no allocation, no extra pass over the song (ADR-0052). Each caller keeps
its own bookkeeping and calls `reset()` where its tuplet changes.

The score layout and the MusicXML export use it. The piano roll still has its
own rule and moves to the closer in a later change.

## Consequences

- MusicXML export brackets now match the score's.
- Any later change to the rule is one change, with one table test.
