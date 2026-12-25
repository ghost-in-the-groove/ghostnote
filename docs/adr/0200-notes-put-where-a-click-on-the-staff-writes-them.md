# 0200. Notes put where a click on the staff writes them

- Status: Accepted; the mode and the note under the pointer superseded by 0491
- Date: 2026-11-29

## Context

Notes go into Ghostnote from the keyboard: frets on a string (ADR-0032), note
names in the octave nearest the note before (ADR-0034), the arrows for a
semitone. A click on the score only places the caret: on tablature on the
string under it, on standard notation on the beat, whatever the height of
the click.

Players who come from MuseScore, Sibelius or a pencil expect another way:
point at a line or a space of the staff and the note is there. It is the
way in for whoever does not know the keys yet, and the fallback that Guitar
Pro and StaffPad are blamed for lacking. On a fretted staff it is also the
quickest way to write a passage from a printed score: the note goes where it
is written, and the strings and frets follow (ADR-0196 for the passage, the
nearest string for the note).

## Decision

**`core::enterWritten(song, caret, written, duration, mode, typing)`** puts
the note written `written` steps from C0 (C4 is 28) on the caret's staff:
the place on the staff, read as the staff writes it. The step takes the
accidental of the measure's key (the written key on a transposing
instrument); on the caret's beat the note sounds where the beat's octave
line puts it (ADR-0089), so a click under an 8va line gives what is printed
there. `PitchMode::Replace` and `AddToChord` and the typing modes work as
for note names, with two differences that come from knowing the octave: a
note joins a chord in its place among the notes, not above the highest, and
a note the chord already has changes nothing. On a fretted staff the note
goes on the caret's string when it reaches it, otherwise on the nearest
string that does, and the caret follows. Refused on a percussion staff and
outside MIDI 0 to 127, as note names are. `enterPitch()` and `enterWritten()`
share the placing, so the two ways in cannot drift apart.

**`notation::notePlaceAt(list, song, point, current, font)`** reads a click:
the caret `caretAt()` picks, the step of the staff under the point (half a
staff space a step from the top line, rounded) in the clef in force at the
measure, and the centre of the notehead the note would show, at the caret's
beat, for a preview under the pointer. Empty on tablature and on a
percussion staff, whose clicks keep choosing strings and lanes.

**In the CLI**, the edit step `pitch <C..B><octave> [add]` (`pitch E5`)
puts a note where it is written; without an octave, `pitch` still types a
note name in the nearest octave. `render --note-at PAGE X Y` reports with
`--json` `"noteAt": {"page", "x", "y", "written", "track", "staff",
"measure", "beat", "head"}`, `written` as a name such as `"E5"`, `null` where
a click puts no note.

**In the app** a click puts a note only while the entry bar's notes-by-click
tool is on: a notehead follows the pointer over a standard staff, a click
puts the note there, Shift and a click adds it to the beat's chord. With the
tool off a click places the caret as before, since a click that wrote notes
unasked would take away the click that moves the caret. On tablature a click
places the caret on its string with the tool on or off, and the digits do
the rest.

## Consequences

- A clicked note takes the key's accidental, not one written earlier in the
  measure: the same rule as note names. A chromatic note is a click and
  Alt+Up or Alt+Down (a semitone, `shiftPitch()`).
- The note's octave is the one written, so a click far from the previous note
  is not pulled back towards it, as a typed note name is.
- The reach of a click is the reach of `caretAt()`: three staff spaces beyond
  the system, which covers the ledger lines a part usually needs. Notes
  further out are typed, or moved by octaves.
  (Amended 2026-12-25: the reach is four and a half spaces, as a guitar's open
  sixth string and drop D lie 3.5 and 4 spaces under the staff. The nearest
  staff still wins, so where the tablature or the next system is nearer a
  click there picks that one, and these notes are typed.)
- Cost: `notePlaceAt()` is the search `caretAt()` already makes over one
  page's measures and staves, run on each move of the pointer while the tool
  is on and never otherwise.
