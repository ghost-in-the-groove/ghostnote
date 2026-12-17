# 0455. Apply engraving styles to finished display lists

- Status: Accepted
- Date: 2026-12-17

## Context

Changing the style of a score should keep its page breaks, click targets and
selection. The layout cache keeps shared pages and cuts them into bands. A
different font can lack symbols such as guitar chord diagram markers.

## Decision

Keep Bravura metrics for layout. A window remembers two stable names, the
engraving face and a staff stroke override. The value passed to a paint job
contains just two enums. The notation library owns the presets, stroke rules,
outline fitting and chord positioning. It has no access to the settings store.

Take the five additional SMuFL faces and three companion chord fonts from the
MuseScore 4.5.2 distribution under SIL OFL 1.1. Pin each file by SHA-256 and
include each family's notice. Read outlines on first use and fit them to the
reference glyph boxes once. Keep Bravura for unsupported music symbols and
the regular text face for chord names outside the companion repertoire.

## Consequences

Changing style invalidates the displayed textures. It costs no layout or
sequence work and changes no song data. Workers retain the style they started
with and the existing paint ticket discards obsolete results. Parsed drawing
paths are shared across zoom levels and limited to the five optional families.
The fit can change the proportions of a glyph compared with engraving directly
at the font's natural metrics. SVG and custom metadata keep their existing
semantics. PDF export captures the window style when requested. Its worker
loads fitted outlines for that export only. The CLI selects the same presets
with explicit PDF options.
