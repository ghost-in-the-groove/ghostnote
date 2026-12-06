# 0201. Tuning changes within a track

- Status: Accepted
- Date: 2026-11-29

## Context

A fretted staff had one tuning for the whole song (ADR-0046). Players retune
in the middle of a piece: a song starts in standard tuning and drops the
sixth string to D for its last part, a set played straight through moves
from one tuning to the next. Guitar Pro users ask for it, and Guitar Pro
cannot write it: there the whole track has one tuning.

Every fretted note keeps its sounding pitch and its string and fret, which must
agree under the tuning (ADR-0004; validation checks it), so a tuning change
decides what a fret sounds from that measure on. How the formats keep one:

- MusicXML writes `<staff-details>` with `<staff-tuning>` per string in a
  measure's `<attributes>`, in any measure; the tuning holds until the next.
- Guitar Pro 3-8 and MIDI have none: a track has one tuning.
- Engravers mark a retuned string above the staff where it changes, its string
  number in a circle and its new note ("⑥ = D").

## Decision

**A measure of a fretted staff can retune its strings**: `Measure::tuning`, a
`SharedOptional<Tuning>` with as many strings as the staff's tuning, holds from
the start of that measure until the next change, as clef changes do
(ADR-0087). A measure without one costs a null pointer; copies of one share it.
`Staff::tuningAt(m)` is the tuning in force at measure m, the latest change at
or before it, else the staff's own, which is the tuning the staff starts with;
`frettedNoteAt(m, string, fret)` is the note a fret plays there. The capo stays
the staff's, and a change never changes the number of strings.

Everything that turns frets into pitches or pitches into frets uses the tuning
in force at the measure: typing a fret or a note name, moving a note to
another string, choosing strings and frets, transposing, pasting and
validation. Playback reads the pitches and does not change.

**Edited** as one undo step, "Change tuning": `makeTuningChange()` retunes the
strings from a measure until the next change, keeping the pitches (the notes
find strings and frets, as retuning does) or the frets (they sound what they
play now). Choosing the tuning in force before the measure, or none, takes the
change away, and its measures go back to that tuning the same way. At the first
measure it is the staff's own tuning, as `makeRetune()` sets it, and retuning a
staff now changes the measures before its first change only; a retuning to
another number of strings drops the changes, whose strings would no longer
match.

Changes live in the measures, so inserting and undoing measures carry them.
Removing measures keeps what is in force after them: the last change removed
moves to the first measure after the gap, unless that measure has its own or
the tuning there would not change. When removing initial measures, the tuning
in force at the first remaining measure becomes the staff's starting tuning.
The native reader also accepts files written by older versions with a tuning
change at measure zero and moves it into the staff's starting tuning.
Pasting keeps the tuning in force where the
music lands: the pasted notes find strings when it differs from the copied
music's, and a measure pasted over keeps its own change.

**Kept** by the native format as a staff's `"tunings"`, the measures that
change it and their open strings (`{"measure":8,"tuning":"D2 A2 D3 G3 B3 E4"}`);
a change with another number of strings than the staff's is an error.
MusicXML reads and writes `<staff-tuning>` in a measure's `<staff-details>`,
and reads the frets after a change under it. A change read after the notes of
a measure starts the next one, with a warning when notes of its staff follow
it there; a change to another number of strings, and a capo change, are
dropped with a warning. Guitar Pro and MIDI files hold none, so a song read
from one has none; MIDI export writes the pitches and needs nothing.

**Drawn** above the staff where the tuning changes, at its first column: each
string tuned to another note than in the measure before, lowest first, its
number in a circle and its new note without the octave ("⑥ = D"). It shares
the rows of beat texts (ADR-0081), below a text on the same beat, takes no room
between the columns, and shows over the standard notation of a fretted staff
or on its tablature when that stands alone. Its items have the role `tuning`.
Tablature finds a fret for a note without one under the tuning in force at
its measure.

**Shown and typed** headlessly: the CLI's `edit` takes `tuning <track> <tuning>
from <measure>` (`none` takes a change away, `frets` keeps the frets), and the
song report lists each track's changes. In the app the measure popup offers the
tuning in force at the caret's measure, among the presets with as many strings,
keeping the sound or the frets, and a cross takes the measure's change away;
the tuner tunes to the strings in force at the caret's measure.

## Consequences

- `Measure` grows by one shared pointer (16 bytes); a change is allocated once
  and shared by the measure's copies (undo, copies of the song).
- `tuningAt()` walks back to the last change; code that goes through the
  measures in order keeps the tuning as it goes instead.
- Not covered: a change in the middle of a measure, capo changes, a change of
  the number of strings.
