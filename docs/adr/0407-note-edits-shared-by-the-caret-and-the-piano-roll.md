# 0407. Note edits shared by the caret and the piano roll

- Status: Accepted
- Date: 2026-12-09

## Context

The caret (`entry.cpp`) and the piano roll (`piano_roll.cpp`) edit the same
notes. Each owned the whole way from what it points at to the edit: the
caret from its beat and string, the roll from an exact note address, then
each walked the tie chain (ADR-0394) and made the edit on it with its own
template (`editTiedChains()`, `editRollChain()`). The readings around them
were copied too: the loudest struck dynamic and the dynamic in force a new
note takes, the written interval of a transposing instrument, what a rest
keeps of a beat's effects, the note on a string, and moving a note with its
chain to another string (`moveToString()`, `shiftNoteString()`).

Every per-note value was therefore added twice in one change, with two test
sets (velocity, ADR-0303; played timing, ADR-0306), and the copies had
drifted: moving a note to another string from the caret left the chord out
of the order entering frets keeps it in (from the highest string down),
while the roll kept it.

## Decision

One private module of `ghostnote_core`, `src/note_edits.hpp`, owns
"notes -> their tie chains -> one edit over each chain":

1. **Per-note values.** `NoteEdit` is a variant of the per-note values set
   over whole chains (`NoteVelocity`: every note of the chain; `NoteTiming`:
   the note struck, its tied notes keeping none). `editChains()` takes notes
   of one voice, goes to each chain's head, edits each chain once however
   many of its notes are named, and returns one undo step named after the
   value, copying only the measures that change. A new per-note value is a
   new alternative of the variant and its two lines in `note_edits.cpp`.
2. **String moves.** `moveChainToString()` moves the note on the caret's
   string and its chain some strings up or down, skipping strings that are
   taken or out of reach, and puts the moved note back where the chord keeps
   it. The caret moves one string ("Change string"), the roll any number
   ("Move note to another string").
3. **Front ends.** The caret resolves its beat and string to the notes its
   edits reach (`isEffectTarget()`); the roll checks its address and names
   one note. Neither walks a chain or builds the commands any more.
4. **Readings.** `struckDynamic()`, `dynamicInForce()`, `floorDiv()`,
   `writtenInterval()`, `inverse()`, `restEffects()` and `noteOnString()` are
   stated once here.

Which notes a selection or the caret reaches stays with the front ends; the
drum staff question (clef only in the caret, clef or instrument in the roll)
is not settled here.

## Consequences

- The caret and the roll give the same song for the same edit; tests in
  `tests/core/test_note_edits.cpp` pin each edit through the module and
  compare the two front ends.
- A string move from the caret now keeps the chord in string order, as the
  roll did.
- Quantize and humanize (ADR-0372) still make their own passes over several
  tracks; they resolve chains through `TieChains` but do not use
  `editChains()`.
