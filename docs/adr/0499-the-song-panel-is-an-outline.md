# 0499. The Song panel says what the song is and lists its sections

- Status: Accepted
- Date: 2026-12-26
- Changes ADR-0059 (where the credits are typed) and ADR-0488 (the drawings of
  the lower panel's tabs, now of every panel)

## Context

The Song panel was a form: a label and a field for each value, the tempo between
the artist and the credits, the time and key signatures as three drop-down
lists, and the length under them. A folded part said nothing of what was in it
but for a dot. The notes of the song, the only long text, were inside Credits,
folded.

Nothing in the window listed the song's sections. They are named over the
staves, and the song map and the command palette show them, but renaming one,
taking its name away or seeing where the tempo and the key change meant finding
the measure first.

The rail beside it drew Song as a list, Track as two boxes and the tuner as a
fork, each in one line, while the lower panel's five tabs have drawings with a
piece that lights (ADR-0488).

## Decision

**A card with the name.** The title and the artist are the two lines of a card,
with no labels: their placeholders say what goes in each.

**A folded part says what is in it**, in one line at the right of its name:
the credits as they read, how many sections and measures and how long the song
lasts, the first line of the notes. The credits the score shows are apart from
those only the file keeps. The notes are a part of their own, open when there
are some.

**Initial values, as music writes them.** The tempo, the time signature and the
key are three tiles with a note, a staff with the two numbers and a staff with
the signs. A tile opens under them the card that changes it: a stepper, the six
usual time signatures with any other beside, and the fifteen keys in two rows,
sharps over flats. Where the song itself changes the value later, the card says
up to which measure it reaches. The wheel moves the tempo only while its card is
open, so that scrolling the panel never edits the song.

**The structure is an outline** (`core::songOutline`): a row for each named
section, with its measures and the tempo, time signature and key that change
where it starts, and a row for each measure between them where one changes. What
the song starts with is no change. The row of the caret is lit. A click takes
the score and playback there, a double click or F2 names the section in its row,
and its menu repeats it as a loop or takes its name away. A section being named
is only a row until it has a name: nothing is written before, and an empty name
writes nothing.

**The rows follow edits without being made again.** `SongOutlineModel` compares
the outline of the new song with the one it lists and changes only the rows
between the first and the last that differ; most edits change none. The panel
makes the rows in sight alone, as a song from a sequencer may change its tempo
in every measure.

**Every panel has a drawing with a piece that lights** (`Icons.tabs`,
`TabIcon`): Song a cover, Track a jack plug, the tuner a fork with a wave at
each side, the chat a question and its answer. The rail draws them, and the
lower tabs', with the piece in the accent while the panel is open. Note effects
and Tracks in view keep their one-line icons.

`ghostnote-cli find --outline` prints the same outline.

## Consequences

- The outline has the written song, once: it does not say what is repeated, nor
  the loops the song keeps, which stay in the practice controls.
- An accelerando shows as the tempo of the measure it starts in; its end shows
  where it is written.
- The rows have one height, the changes too, so that the place of each is known
  without making it.
- `SongPane` keeps the rule for what is typed (it goes into the song it was
  typed in, whatever is shown when the field is left); `SongDetails` and the
  parts in it hand their text to it.
