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

`ghostnote_core` owns "notes -> their tie chains -> one edit over each
chain", once for both:

1. **Per-note values.** `setRollNoteVelocities()` and `setRollNoteTimings()`
   (`piano_roll.hpp`) give each of a list of notes its value over its whole
   chain (`NoteVelocity`: every note of it; `NoteTiming`: the note struck,
   its tied notes keeping none), in one undo step that copies only the
   measures that change. A chain named twice takes the last value. (Amended
   2026-12-23: this was `editChains()`, one value for notes of one voice,
   which the edits of a selection had to repeat note by note on a copy of the
   song.)
2. **String moves.** `moveChainToString()` moves the note on the caret's
   string and its chain some strings up or down, skipping strings that are
   taken or out of reach, and puts the moved note back where the chord keeps
   it. The caret moves one string ("Change string"), the roll any number
   ("Move note to another string"). (Amended 2026-12-25: a natural harmonic
   keeps the key it sounds, ADR-0196.)
3. **Front ends.** The caret resolves its beat and string to the notes its
   edits reach (`caretReaches()`); the roll checks its address and names
   one note. Neither walks a chain or builds the commands any more.
4. **Readings.** `struckDynamic()`, `dynamicInForce()`, `floorDiv()`,
   `writtenInterval()`, `inverse()` and `noteOnString()` are stated once here.
5. **The members of a beat.** (Added 2026-12-23.) What a rest keeps, what a
   tied part keeps, what a beat gives a chord it joins and what is drawn or
   heard were five lists written by hand, and each mark added missed some. The
   private `beat_parts.hpp` lists every member of `Beat`, `BeatEffects` and
   `NoteEffects` once, with its class; a member without one does not compile.
   A class says three things:
   - whether the mark is of its **place** and stays when the notes go
     (hairpin, fermata, slur, octave line, pedal, wah, pizzicato, chord symbol,
     text, lyrics, room), or of the **notes** (all others);
   - on which **parts** of a beat cut in tied parts it is. The first has what
     is struck: attacks, bends, the whammy bar and fades, whose one curve or
     sign is over the whole held note. The last has what ends: a slide out, a
     breath, a fermata. Every part has what lasts: vibrato of the hand or the
     bar, palm mute, let ring, tremolo, the dynamic, a hairpin, the pedal (a
     change goes on as a pedal held);
   - whether it is **drawn** and **heard**, for what an edit asks to be redone.

   The operations (`partOf()`, `cutBeat()`, `makeRest()`, `take()`, `join()`,
   `drawnTheSame()`, `heardTheSame()`) read the classes only.

   A mark of a place has one owner when notes move, so that none is lost and
   none is left behind as well as taken. A beat whose every note goes takes the
   marks of its place with it. A line (hairpin, slur, octave line, pedal) that
   goes on over the beats on both sides is theirs: the rest stays under it and
   the beat goes without. When only some of the notes go, or a tied part leaves
   a text, a chord symbol or lyrics, the marks stay. Notes written over rests
   leave the marks of the rests at their places: a held note is cut there for a
   mark it does not have.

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
  tracks; they resolve chains through `TieChains`.
