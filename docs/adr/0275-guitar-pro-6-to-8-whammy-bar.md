# 0275. The whammy bar of Guitar Pro 6 to 8 files

- Status: Accepted
- Date: 2026-12-02

## Context

A beat's whammy bar is a bend curve the beat's notes follow (ADR-0060). The
model holds it, and the Guitar Pro 3-5 reader read it. The Guitar Pro 6-8
reader did not. Looking at 150 public Guitar Pro 6-8 files showed how they
store it:

- Guitar Pro 7 and 8 write a beat's `<Whammy>` with seven attributes:
  `originValue`, `middleValue` and `destinationValue`, and `originOffset`,
  `middleOffset1`, `middleOffset2` and `destinationOffset`. The reader never
  looked at it, so 28 dips and dives in five files were lost without a
  warning.
- Guitar Pro 6 writes the same seven numbers as beat properties, from
  `WhammyBarOriginValue` to `WhammyBarDestinationOffset`, behind a
  `WhammyBar` property. The reader warned "whammy bar dropped".
- The values are in hundredths of a tone and the offsets in percent of the
  beat, as for a note's bend.
- Guitar Pro 6 leaves out the offsets it keeps at their default, for both
  the whammy bar and a note's bend. A middle value with no middle offset
  means a point half-way. The bend reader skipped such a middle point, so a
  bend up and partly back down became a straight line.
- `VibratoWTremBar`, with a `Strength` of `Slight` or `Wide`, shakes a whole
  beat with the bar. It is on 33 beats in seven files and was dropped
  without a warning.

## Decision

- **Both forms become the beat's whammy bar.** The `<Whammy>` attributes, or
  the `WhammyBar*` properties, are read as the points of a bend curve:
  - the origin, the middle at each of its offsets, then the destination;
  - an offset left out at its default: the origin at 0, the middle at 50,
    the destination at 100;
  - a point that does not come after the one before is skipped, as for
    bends;
  - a curve that never leaves 0 is no whammy bar.

  The warning goes, because nothing is dropped any more.
- **A note's bend follows the same rule.** It is read by the same code, so a
  middle value with no offset is a point half-way.
- (Changed by ADR-0478: the beat has a vibrato of the bar of its own.)
  **Vibrato with the bar is the vibrato of the beat's notes**, slight or
  wide as the strength says. A note's own vibrato is kept.
  - The model has no vibrato for a whole beat. The notes' vibrato sounds the
    same, every note shaking together, and is drawn over them.
  - What is lost is only the "w/bar" Guitar Pro writes beside the wavy
    line. A beat vibrato is not worth a new field for that.

## Consequences

- The 28 `<Whammy>` beats, the eight Guitar Pro 6 ones and the 33 beats of
  bar vibrato in the public files are now kept.
- Two Guitar Pro 6 bends with only a middle value come back with their
  middle point.
- A note's or beat's properties are looked at once, rather than searched
  once for each of the seven numbers, so a bend costs no more than before.
- Ghostnote does not write Guitar Pro files, and writing them is not needed
  (Milestone 7), so no writer has to turn the notes' vibrato back into bar
  vibrato.
