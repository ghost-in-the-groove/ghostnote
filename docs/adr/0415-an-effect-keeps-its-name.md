# 0415. An effect keeps its name wherever its chain puts it

- Status: Accepted
- Date: 2026-12-10

## Context

A chain of mixing effects (ADR-0340) is a list: until now an effect was named
by its place in it. The lower panel's lanes of an effect's parameter
(ADR-0375) were kept as `fx:<place>:<parameter>`, the lane view and the
document's point edits took the place, and the chain editor's current card
followed its effect only through its own edits.

Since the Effects tab (ADR-0413) reorders and removes effects, a place no
longer names an effect: an effect moved, or one before it removed, left its
lane showing, and editing, whatever effect came to sit there. The effect's
changes during the song (ADR-0342) live in the effect and travel with it;
what pointed at it from outside did not. The views ADR-0413 plans next (the
knob frame and `Player::previewEffect()`, the macros, the meters, each
effect's full view) all need to point at an effect across edits.

## Decision

1. **An identifier in the effect.** `core::Effect::id`, an `EffectId`
   (`std::uint32_t`), unique in its chain, from 1. It sits in the padding
   after the kind and the bypass flag: an `Effect` stays 56 bytes on 64-bit
   builds, and nothing else grows.
2. **Scope: its chain.** A track's chain, a bus's or the master's numbers its
   own effects. That is the scope every edit keeps without looking further:
   a track copied or moved takes its chain as it is, an import builds chains
   one at a time, and undo and redo swap whole chains (`SetEffects`), ids
   and all. A rig's block is named by its own identifier (ADR-0410); the
   effect inside a block keeps 0.
3. **Given by the song.** 0 means "not given yet": `Effect::of()` makes one,
   and `Song::setEffects()` gives each effect with 0 the next identifier, one
   above the chain's highest (`nextEffectId()`, in order). So every chain a
   song holds has its effects numbered, whatever made them: an importer, the
   command line, a reader, an edit. `addEffect()` gives the new effect its
   identifier itself. `checkEffects()` refuses two effects with one
   identifier in a chain. As with a rig's identifiers, the highest one taken
   out may come back on the next effect added; any other is not given again
   while the chain holds a higher one. Keeping a counter per chain to avoid
   that would add a value to every track and every undo step of a chain for
   a case only a lane's remembered height notices.
4. **Saved where it is not its place.** The native format writes `"id"` on
   an effect only when it is not its place in the chain plus one. A chain
   never reordered writes nothing new, so files and their size are as
   before; a file without ids (every file before this one) reads with ids by
   place, 1 for the first. An id that repeats one in its chain is refused as
   any other invalid chain.
5. **Names that follow the effect.** `effectIndexOf(chain, id)` finds an
   effect's place now. The lower panel's lanes are `effect:<id>:<parameter>`
   (of the caret's track's chain; a lane of a bus's chain would add its word,
   `effect:master:<id>:<parameter>`, without clashing). A lane id saved in the
   old form, `fx:<place>:<parameter>`, reads as `effect:<place + 1>:...`,
   which is right for every file saved before ids existed. The lane view
   (`MixLaneView::effectId`) and the document's point edits
   (`setEffectPoint()`, `moveEffectPoint()`, `removeEffectPoint()`) take the
   id and find the place at the moment they draw or edit. The chain editor
   keeps its current card by id through edits, undo and redo, and tells the
   views of a moved effect as a moved row. `ghostnote-cli effects --json`
   prints each chain effect's `"id"`.
6. **The command line still counts places.** The edit steps (`effect-set 0 1
   gain -6`) name an effect by its place as the chain is when the step runs,
   which is the same effect for that step; a user reads the places in
   `ghostnote-cli effects`.

## Consequences

- An effect's lanes, its card, and later its preview, macros and meters
  follow it when it moves or another is removed, through undo and redo, and
  through a save and a reload.
- Cost: no byte more per effect, no pass over a song on any hot path. Finding
  a place by id walks one chain of at most 16 effects when a lane draws or an
  edit is made; the song's setter walks the chain it is given once more.
- Comparing effects compares their ids too: code that asks whether an effect
  is at its defaults compares its kind, values and changes, not the whole
  effect (the MIDI writer's default reverb).
- What interface PRs 2-12 of ADR-0413 build addresses an effect as (chain
  place, `EffectId`): `Player::previewEffect()` and any per-effect state the
  window keeps (A/B, a full view open) take the id and resolve the place when
  they act.
