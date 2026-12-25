# 0439. Song template model and content boundaries

- Status: Accepted
- Date: 2026-12-14

## Context

Reusable song templates (IT-10) let players start a new song from a configured
ensemble, score layout, structure, and optional sound chain without copying the
source document's identity, undo history, linked recordings, private file paths,
or stale automation/repeat state when parts of the song are left out.

## Decisions

1. **Versioned template wrapping the core model.** `SongTemplate` carries
   `formatVersion = kSongTemplateVersion` (`1`), template metadata (`id`,
   `name`, `description`), explicit `SongTemplateOptions` flags recording what
   was included, a separate `TemplateViewHints` struct, and a sanitized
   `core::Song`. Reusing `core::Song` avoids duplicating instrument, staff,
   header, mix, effect, and rig validation while keeping template rules inside
   `ghostnote_core`.
2. **Six-group boundary matrix.** Every field belongs to one of six groups:
   - **Ensemble** (`includeEnsemble`, default on): track order, track names,
     instruments, staves, open tunings, capos, colours, playing styles, and
     per-track identity.
   - **Score setup** (`includeScoreSetup`, default on): starting key and time
     signature at measure 0, initial tempo (`startTempo`), paper/margin/spacing
     settings (`layoutSettings`), measure layout breaks matching the score
     structure, and `TemplateViewHints`.
   - **Structure** (`includeStructure`, default on): measure count (at least 1),
     section boundaries, per-measure meter/key/tempo changes, measure clefs and
     retunings, and valid named loops. When omitted, a single measure (`4/4`
     and `C` or measure 0's setup) is kept and loops/measure layouts/per-measure
     automation are dropped.
   - **Sound** (`includeSound`, default off): mix, sends, validated mix
     changes, bus and track effect chains with validated automation, and rigs
     with macros, snapshots, and validated rig changes.
   - **Music** (`includeMusic`, default off): written beat voices (notes, rests,
     lyrics, chord symbols, graces, beat/note effects) and measure repeat signs
     when structure is also included.
   - **Document identity** (always excluded): `SongInfo` title/credits, linked
     `RecordingAttachment` (private paths, sync points), source file paths,
     and undo history.
3. **Resolving dangling references and private assets.**
   - When `includeStructure` is false, all measure-indexed automation
     (`MixChange`, `EffectChange`, `RigChange`), named loops, measure layouts,
     and `MeasureRepeat` signs are stripped so no reference points past the
     resulting song.
   - Even when `includeStructure` is true, automation points, loops, and rig
     changes are filtered to valid measures, offsets, and surviving rig/snapshot
     identifiers.
   - Rig block file attachments (`RigBlock::files`) are stripped and any
     previously file-backed block is bypassed so a template never embeds or leaks
     private media paths. Amended 2026-12-25: only a block holding a file of the
     player's own; the cabinets Ghostnote carries (ADR-0436) stay, on.
4. **View hints stay outside `Song`.** `TemplateViewHints` (page vs continuous
   mode, vertical vs horizontal reading direction, notation/tablature visibility)
   is stored alongside `Song` on `SongTemplate` so saved score notation and
   layout invariants are unaffected.
5. **Independent instantiation and validation.** `instantiateSongTemplate()`
   returns an independent `Song` copy with `SongInfo{}` and no attached
   recording. `validateSongTemplate()` checks `formatVersion`, excluded document
   identity, no file of the player's in `RigBlock::files`, and
   `core::malformation()`.

## Consequences

- Built-in templates (IT-11) and personal templates (IT-12) share one core
  contract without UI or persistence code inventing ad-hoc cleanup logic.
- All 32 flag combinations produce a valid `core::Song` accepted by
  `core::malformation()`.
