# 0420. The command search, made ready once

- Status: Accepted
- Date: 2026-12-10

## Context

The command palette (ADR-0135) searches about three hundred commands with a
song open. Each key typed into it:

- folded every name, group and set of words again (capitals, accents) and
  split them into words, three hundred times three;
- built a list of positions for every way a word could match, kept or not,
  and the name as rich text for every command found, shown or not;
- turned every match into a map for QML, which built a row object for each
  and replaced the list's model: the list destroyed every row it showed and
  made them again, check mark icons included, which cost a shape each.

On the command bar, the palette's button read "Find…" beside its keys in
faint text: it looked like a search of the score, not like a field, and did
not change while the palette showed. In the palette, the row Enter runs was
told from the one under the pointer by a shade only; the groups and the keys
made two ragged columns; the help at its foot was one sentence, cut in a
narrow window; what a command that cannot run waits for read as softly as the
help; nothing said how many commands were found, and the placeholder was an
instruction where the interface's rules ask for an example.

## Decision

**What is typed is compared, not prepared** (`CommandIndex`,
`command_search.hpp`):

- The palette's commands are made ready once each time it opens: each field
  folded, split into words and sketched as 64 bits, one for each of a to z
  and 0 to 9 and the rest shared, of the characters it holds. A word typed
  whose bits a field lacks is not looked for in it.
- **Found is found.** A word typed is found in a field when one of the ways
  of ADR-0135 finds it there, however poorly it scores (at least 1). Every
  way finds a word's start where it finds the word, so a text that grows
  finds nothing the shorter one missed: the palette searches only what the
  text before found, and a text cut back to one searched before (Backspace)
  shows its rows again without searching. Ties keep the commands' order,
  whichever list they were searched in, so both give the same rows as a
  search from scratch; a test types and takes back texts a key at a time and
  compares every step.
- What a word matched of a name is counted in a set of bits on the stack, not
  a list: the score needs only how much of the name is covered. The letters
  in bold are worked out again for the rows a view shows, when it asks.

**The rows are a model** (`CommandSearch` is a `QAbstractListModel`): a
heading, the lead (what the text names beyond the names: a measure, a tempo, a
time signature) or a command found, with its rich-text name, group, keys,
whether it runs and whether it is on. A new text changes the rows the two
lists share in place and inserts or removes only the rest; the list reuses
rows that go (`reuseItems`). The palette keeps its commands (and their
functions) in QML and asks `commandAt(row)` which one a row is.

**How it looks:**

- The command bar's button is a field: a magnifier, "Find a command" and its
  keys drawn as a key cap (`KeyCap.qml`), 200 pixels wide when the bar has
  room, its words and keys only when it has less, an icon in a narrow window.
  It is lit while the palette shows, as the panels' buttons are, and a click
  on it then closes the palette rather than open it again.
- The palette's rows (`CommandRow.qml`): the row Enter runs wears a bar of the
  accent over the shade the pointer gives; the keys are key caps in a column
  as wide as the widest keys offered, the groups ending where it starts; only
  a row that is on makes its check mark.
- Its field takes an example ("Palm mute, 12, tempo 90, 3/4…"), a button
  clears it for the pointer, and the magnifier darkens once something is
  typed. Its foot shows the keys that work there as key caps (the one that
  runs and stays is the first to go when there is no room), how many
  commands were found, or, in the ink of the text, what the chosen command
  waits for. A screen reader hears the chosen command, its group and keys or
  what it waits for as the field's description.
- It grows a little into place as it shows (98 % to full size with its fade,
  `quick`), and fades as it goes.

## Consequences

- A key typed costs a search of what the text before found and a few rows
  remade, not three hundred maps and a list rebuilt: the numbers are in
  `docs/performance.md` (`bench -- "[palette]"`).
- A word that the old weights scored at nothing in a group or the extra words
  (a run of letters far apart) is now found, last.
- New rows need nothing: a command offered by `CommandPalette.qml` is
  searched and shown as before. A role the rows show is added to
  `CommandSearch`'s roles and `CommandRow`'s required properties together.
