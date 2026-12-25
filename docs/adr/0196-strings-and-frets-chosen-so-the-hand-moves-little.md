# 0196. Strings and frets chosen so the hand moves little

- Status: Accepted
- Date: 2026-11-29

## Context

On a fretted instrument most notes can be played in several places: E4 on
the open first string, at the fifth fret of the second, the ninth of the
third and so on. Which place a note takes decides how the fretting hand
moves. Tablature that jumps along the neck for no reason is the complaint
players make most about generated tabs (seven-fret jumps in the middle of a
phrase), and score editors that write tablature from notation either choose
the places with no look at the notes around them or give the player no say.

Ghostnote places notes in three ways today. Typing puts a note on the caret's
string. Importing MusicXML or MIDI without tablature, transposing (ADR-0026)
and retuning (ADR-0046) put each note on the nearest string that can play
it, one beat at a time, with no look ahead. None of them asks how far the
hand travels.

## Decision

**`core::chooseFrets(song, Fretting{first, count, tracks})`** chooses a
string and fret for every note of some measures of the fretted staves of
some tracks, and returns one undo step, "Choose strings and frets"
(`FrettingResult::command`, null when no note moves), the notes it moves
(`FretMove`: where, from and to), and how the hand moves over them before
and after (`HandMoves`: shifts, frets gone over, stretches).

**The hand.** It covers four frets, one a finger. A **moment** is a time at
which some note starts; the notes sounding then are the ones starting and
the ones held into it from before, in any voice, a tie holding its note on.
The fretted notes of a moment say where the index finger can be. The hand
stays where it is while the frets of the moments that follow fit under it,
and shifts when they do not; open strings need no hand, so a moment with no
fretted note leaves it free.

**What a way of playing costs**, in units small enough for the tie-breaks:

| | Cost |
|---|---|
| a shift of d frets | 160 + 40 d², or 160 + 40 d when the hand held nothing before it (an open string or a rest gives it time) |
| a moment's notes over five, six, seven or more frets | 160, 480, 1920 and 960 a fret more |
| a note on another string than it was | 128 |
| a hammer-on, pull-off or slide on another string than its note | 256 |
| a bent note on an open string | 960 |
| a note with vibrato on an open string | 64 |
| the hand's lowest fret, each moment | 1 a fret |

The square makes a long jump worth moving many notes and a shift of a fret
or two worth moving almost none, so a passage the player wrote stays as it
was unless it jumps. Of ways as good, the one that moves the fewest notes,
then the one lowest on the neck, wins.

**The search** goes through the moments in order and keeps, at each, the 32
cheapest ways of playing everything up to it (a beam search). A way at a
moment is where its notes are and where the hand is: two ways that put the
notes in the same places but leave the hand in different places are both
kept, since where the hand is decides what the moments after cost. Each
moment's notes are tried at each of their positions, on strings of their
own, within seven frets while some way is; a note held into a moment keeps
the place it took, so a way continues only the ways before that agree with
it. The 48 cheapest ways of a moment are weighed against the ways before.

**What keeps its place**: a natural harmonic (its node is its sound), a note
whose finger is written (ADR-0093: the player decided), a note tied to or
from a note outside the measures, over a measure repeat or into a change of
tuning (the last two added 2026-12-25: the sign plays the music of a measure
that can be far from there, and each tuning has its own frets for the note,
but a tie holds on one string only), and a note no other string plays. The
measure before and the measure after the passage take part as they are, so
the passage joins them; they are never changed. A note's grace notes are
moments of their own just before it.

**`ghostnote-cli fretting FILE [--measures FIRST COUNT] [--track T]...`** says,
with `--json`, how the hand moves before and after and which notes would go
where, changing nothing; the edit step `fretting [measures <m> <n>] [tracks
<t>...]` makes the change, and `edit` reports what it moved.

## Consequences

- Over the 246 public Guitar Pro files the import is checked against, the
  hand's shifts go from 3 771 to 2 015, the frets it goes over from 7 801 to
  3 677, and its stretches from 353 to 151, moving 2 278 notes. No file
  goes over more frets; one goes over fewer with two short shifts instead of
  one long jump.
- Not modelled: the plucking hand (strings skipped), frets narrowing up the
  neck, a let-ring note ringing past its beat, tapped notes, and the sound
  of a string, which is why a player may put a passage on a lower string on
  purpose. The command works on the measures the player chooses, and a note
  with its finger written stays.
- The search is deterministic: the same song gives the same places.
- Cost: a few transitions per moment for single notes, up to 48 × 32 for
  chords; the memory held is the kept ways' places for every moment of the
  passage, freed when it returns.
- In the app, Edit ▸ Choose strings and frets (Ctrl+Shift+F) does it for
  the tracks shown, in the selected measures or else the caret's, as one
  undo step, and says how many notes moved and how the hand's shifts
  changed. Transposing, retuning and importing keep their nearest-string
  placement.
- What the search chooses stays the player's to change: Ctrl+Up/Down
  (`moveToString()`, the edit step `string <up|down>`) moves the caret's
  note to the nearest free string above or below, with the notes tied to it.
  (Amended 2026-12-25.) Keeping its pitch means the key it sounds. A natural
  harmonic is a partial of its open string, so on another string it goes to the
  node that rings the same key (the 5th fret of a string, the 7th of the next
  higher one), or else becomes an artificial harmonic over the note its old
  string gave open, as transposing does (ADR-0026); where the neck has neither
  the string is passed over. It used to be touched as many frets further along,
  which rang another partial, more than an octave away.
