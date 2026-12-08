# 0376. Played start and length in MusicXML import

- Status: Accepted
- Date: 2026-12-08

## Context

[ADR-0306](0306-played-start-and-length.md) added `core::NoteTiming`
(`startOffset` in `[-7680, 7680]` and `playedLength` in `[0, 61440]` at
480 ppqn) so each note can play earlier or later than written and hold its own
sounding duration without altering written notation.

MusicXML 4.0 represents per-note micro-timing on `<note>` through the optional
`attack` and `release` attributes, both expressed as signed decimal deltas in
the current measure's `<divisions>` (units per quarter note). Ghostnote's
MusicXML reader (`musicxml.cpp`) previously ignored both attributes.

## Decision

1. **Single-pass attribute scanning and unit conversion (`musicxml.cpp`)**:
   - Extend `NoteParts` with raw `const char* attack = nullptr` and
     `const char* release = nullptr` pointers so notes without timing attributes
     pay no optional initialization or parsing cost.
   - Replace the dedicated `note.attribute("dynamics")` lookup in `scanNote()`
     with one pass over `note.attributes()` guarded by a two-byte prefix check
     (`dynamics`, `attack`, `release`), and dispatch `<note>` child elements via
     `switch (n[0])` to avoid per-element string-length scans.
   - Defer parsing `attack` and `release` to `readMarks()` only when non-null,
     accepting finite doubles and rejecting empty strings, `NaN`/`Inf`, and
     trailing non-whitespace characters.
   - Convert from MusicXML score `<divisions>` to 480-ppqn ticks via
     `musicXmlTimingDeltaTicks()`, clamping finite scaled values before
     `std::llround` so extreme inputs never overflow `long long`.

2. **Single-note mapping and guards**:
   - Ignore `attack` and `release` on rests, cue notes, grace notes, and
     non-positive `<duration>` events (`length <= Fraction(0)`).
   - For non-tied notes (`!fx.tiedFromPrevious`, checked after reading both
     `<tie type="stop"/>` and `<notations><tied type="stop"/></notations>`):
     - Clamp `startOffset` to `[-NoteTiming::kMaxStartOffset, NoteTiming::kMaxStartOffset]`.
     - Compute `playedTicks = writtenTicks + releaseTicks - startOffset` from the
       note's written duration in 480-ppqn ticks.
     - Leave `playedLength = 0` when `playedTicks == writtenTicks` (including
       rigidly shifted notes with equal `attack` and `release`); otherwise clamp
       `playedLength` to `[1, NoteTiming::kMaxLength]`.
   - Preserve `timing` when merging TAB staves onto standard notation
     (`mergeEffects()` copies `from.timing` when `!into.timing.isCustom()`).

3. **Tied chains and zero-cost common path ([ADR-0306](0306-played-start-and-length.md))**:
   - Maintain the [ADR-0306](0306-played-start-and-length.md) invariant that only
     the attack note of a tied chain holds `NoteTiming` while every
     `tiedFromPrevious` continuation keeps default `NoteTiming{}`. Ignore any
     `attack` attribute on a tied continuation.
   - Record non-zero `release` deltas in a sparse per-part side vector
     (`pendingTieReleases_`), tracking splits introduced by `build()` or
     `beatAt()` chord/text placement and merges from TAB staves, and mark
     `hasCustomTiming_ = true` on `PartReader` only when at least one note sets
     a custom timing or non-zero release.
   - When `hasCustomTiming_` is true, finalize tied chains per `(staff, voice)`
     at the end of `PartReader::read()` (`resolveTiedPlayedTiming()`), summing
     `writtenTotal` across tied beats and across measure boundaries using the
     same pitch/string matching and barline-continuity rule as
     `core::soundingNotes()`, applying `startOffset` from the attack note and
     `endReleaseTicks` from the final note of the chain (omitting `playedLength`
     when `playedTicks == totalWrittenTicks`).
   - When `hasCustomTiming_` is false (all files without `attack`/`release`),
     the side vector stays empty and the final pass is skipped with zero extra
     allocations.

4. **Deferred MusicXML export**:
   - Writing `NoteTiming` back as MusicXML `attack` and `release` attributes in
     `musicxml_export.cpp` is deferred to a separate change so import and export
     do not conflict while export work proceeds concurrently.

## Consequences

- MusicXML scores with `attack` and `release` preserve their played start
  offsets and sounding durations in `core::NoteTiming` and `audio::Sequence`
  across varying `<divisions>`, single notes, chords, percussion, merged
  standard+TAB staves, and tied chains within and across measures.
- MusicXML and `.mxl` imports without `attack` or `release` incur negligible
  instruction overhead and zero extra heap allocations.
