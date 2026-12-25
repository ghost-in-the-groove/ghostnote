# 0480. Lyrics as a sheet of lines

- Status: Accepted
- Date: 2026-12-22

## Context

ADR-0084 keeps a syllable per verse on each beat, and types a verse whole, as
one text from a measure on. That works for what files hold, not for writing the
words of a song:

- A singer's words come in lines. The text of a verse has none, so a word added
  in the first line moves every syllable after it, to the end of the song.
- The hyphens that part the syllables have to be typed, and the blanks for the
  notes that a syllable is held over counted.
- Which verse a line belongs to follows from the repeats, which the text does
  not show. A chorus typed as the first verse from its measure on took away the
  first verse before it, because `setVerse()` replaced the whole verse.

## Decision

**The lyrics of a staff are read as a sheet.** `core::LyricSheet` works out,
from the song alone, the rows a singer reads: the notes of the staff's first
voice in the order they are played, a row a phrase. Nothing of it is saved but
the ends of the lines. The beats stay the one place the words are (golden
rule 1), so the score, the files and the undo history need nothing new.

- A *stanza* runs from the start of a section, the return of a repeat or two
  measures of silence to the next. A pass through a repeat sings the verse of
  that pass, the rule MIDI export has (ADR-0084). The first two passes are
  always there. A later one shows once the pass before it sings, and verses no
  repeat sings follow the last pass.
- A *row* is a line written or, where nothing is, a phrase guessed from the
  music: parted where a long note or a rest stands out, at the measure nearest
  the middle when a long run has neither, never before a slurred note.

**A syllable remembers that it ends a line.** `Syllable::lineEnd` is set on the
last syllable of a line. Without it, a line shorter or longer than the guessed
phrase would come back broken elsewhere. The native format writes it as a line
break at the end of the syllable's string (`"mor\n"`), MusicXML as `<end-line/>`
(`<end-paragraph/>` reads as one too), MIDI as a carriage return after the
syllable, the compact notation as `/`, and the text of a verse as the line
break it was typed with. The score does not show it.

**Words part by themselves.** `lineSyllables()` parts a line by the rules of
Spanish or only at the hyphens written (`SyllableRule`). Spanish spelling
decides its syllables, so they need no dictionary. Other languages need one, or
patterns with a licence of their own, so their words are parted by hand as
before. A hyphen inside a word always wins, and a word the song parts where the
rule has no syllable starting reads back with its hyphens. `syllableRuleOf()` tells when the words a
staff already has are not Spanish: more than one in eight would be crowded. For
a text about to be written it goes by the spelling (`speltAsSpanish()`), and
choosing the other rule parts every line again.

**Syllables settle on the notes.** `settleSyllables()` finds the cheapest way to
sing a line on the notes of its row, each syllable on the note of the one before
or a later one, in O(syllables × notes). In order of preference: a note each;
slurred notes go on with the syllable before them; two words whose vowels meet
share a note (written with "‿", as MusicXML's elisions are read); notes are left
free at the end. What still has no note stays on the last one, so nothing typed
is lost, and the sheet says how many syllables those are.

**A syllable moved by hand stays where it was put.** No mark says which were
moved: a row is *settled* when every syllable is where `settleSyllables()` puts
it, and otherwise the syllables a new text keeps, from the start and from the
end of the line, keep their notes.

**A verse typed from a measure leaves what is before it.** `setVerse()` replaces
the verse from its first measure on.

The edits (`type`, `move`, `place`, `settle`, `pushDown`, `cut`, `join`,
`runOn`, `splitLongest`, `pour`, `clear`) each return one undo step.
`splitLongest()` is the only one that changes the music: it parts the longest
note of a row in two for a syllable more. `pour()` spreads a pasted text, a
line a phrase: headings go to the section of that name or kind, lines of chord
names are skipped, and lines with no notes are given back.

`ghostnote-cli lyrics <song>` prints the rows, and the edit step `lyric` makes
the edits on them by their numbers.

**The app shows the sheet in the place of the score.** The lyrics command
(Ctrl+Shift+L) swaps the pages for the sheet of the caret's staff and back; the
lyrics popup, which typed a whole verse, is gone. A row is its notes, as a
melody, as tablature or only as chords, over its words, each syllable under the
note that sings it. A note is as wide as it lasts or as its word needs.

- A line is written as in any text field. One `TextInput` out of sight takes the
  keys, the input methods and the clipboard for all the rows, and
  `LyricRowItem` paints the text, the cursor and the selection where the
  syllables are.
- One gesture corrects it: a syllable is dragged to its note, and the others
  make room.
- *Mark by ear* plays the song from the line, counted in, and a key or a click
  on each syllable puts it on the note that sounds. The nearest note to the tap
  is taken, 30 ms before it, since a finger follows what it hears. The whole
  take is one undo step. An undo or another edit of the song during the take
  gives it up: playback stops and the count-in is as it was (2026-12-25).
- `LyricSheetModel` keeps the rows, their text and the take, and runs the edits
  of `core::LyricSheet` through the document. `layOutLyricRow()` places the
  notes and the words, without Qt.

## Consequences

- A line can be typed, corrected or moved without touching the others.
- Verses of other languages read and write as before, with their hyphens.
- Two readers of one song agree on the rows only where lines were written; the
  guess for the rest may improve without a change of format.
- The sheet reads the whole staff again after each edit. It is linear in the
  beats played, and edits write only the measures they change (ADR-0051).
- The sheet hides the score while it is open: both show the same place, since
  the caret goes to the line being written.
- Tests: `core.*` cases of `test_syllables.cpp` and `test_lyric_sheet.cpp`,
  the line ends in the `io.*` round trips, `cli.lyrics_*`, the model, the
  geometry and the rows in `tests/app/test_lyric_*.cpp`, and the window in
  `app.smoke_lyrics`.
