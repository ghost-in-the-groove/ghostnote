# 0232. The steps' help by sections, and a reply with what changed

- Status: Accepted
- Date: 2026-12-02

## Context

The chat's `edit` tool is `ghostnote-cli edit` in another wrapper
(`docs/chat-study.md`, section 5), and its grammar is to be a resource read on
demand, by section, never in the tools' definitions. `edit --help` printed
every form of the 92 steps in one paragraph, 5 KB at once, with nothing on
how they count (measures from 0, strings from 1) or on the notation of the
write step (ADR-0231). And `edit --json` replied with the whole song's
summary, every track and measure header, to say that one note went in: the
reply grows with the song, not with the edit.

## Decision

1. **Every step is declared with its section**, in the steps' table
   (ADR-0218), beside its verb and forms: `song` (tracks, their sound and
   tuning, the credits), `measures` (time, key, tempo, repeats, endings,
   signs, sections, loops), `layout` (breaks, spacing, room, the page's
   settings), `notes` (whole measures: notes, rests, `write`, copy, paste,
   transpose, frets), `caret` (the caret and what typing at it enters),
   `techniques` (marks on the caret's note, beat or measure), `history`.
   An eighth section, `notation`, has no step: it is the measure the write
   step takes. Each section has a line saying what its steps do and a few
   saying how they count and what they share.
2. **`edit --help [SECTION]`**: with no section, edit's own options, then
   the sections, each with its line and its verbs (2.4 KB); with a section,
   its steps' forms one a line and its notes; a step's verb shows its
   section. `--json` gives `{"sections": [{"name", "about", "verbs"}]}` and
   `{"section", "about", "forms", "notes"}`. A name that is neither is a
   usage error naming the sections (ADR-0230).
3. **`edit --changes`** replies with what the steps changed in place of the
   song: `{"changed": {"measures": [[first, last]...], "measureCount":
   [before, after], "tracks": [...], "trackCount": [before, after],
   "song": [...]}, "issues": {"raised": [...], "cleared": [...]}`, then the
   caret, the input duration, the undo and redo history and the reports of
   the run's last steps, as the whole reply ends them. The counts are there
   only when they changed. Without `--json`, a line `changed: measures 1, 3;
   credits` (or `changed: nothing`), a line for each issue raised and
   cleared, then the caret and the history.
   - A measure changed is one of the song after whose header, or measure of
     a staff of a track both songs have, differs from the one before.
     Measures the songs share (ADR-0051) are compared by address, so the
     comparison costs a pointer for every measure no step touched. When
     measures came or went, the span is what lies between the measures that
     stayed the same from the start and from the end.
   - A track changed is one whose own settings changed (name, instrument,
     mix, mix changes, staves, clefs, tunings, capos) or that is new;
     `song` names the credits, the tempo, the loops and the layout (its
     settings and adjustments) when they changed.
   - The issues are those `validate()` finds in each song: raised in the
     song after, cleared from the one before (their measures counted in it).

## Update, 2026-12-21: core answers what changed, and by parts

The list of a track's settings was written by hand beside the reply and
missed the colour, the sends, the effects and the rigs, and nothing compared
the buses, so those edits replied `changed: nothing`.

- `songChanges()` lives in core (`song_changes.hpp`), next to the model; the
  steps only word the reply.
- `tracks` is `[{"track": 0, "parts": ["colour"]}]`, `tracks 0 (colour)` in
  text. The parts are `name` (the short one too), `instrument`, `staves`,
  `colour`, `mix`, `mix-changes`, `sends`, `effects`, `rigs`, `rig-changes`
  and `new`; `song` also names `recording`, `reverb-bus`, `delay-bus` and
  `master-bus`.
- A difference no part names is answered by `other`, found with the defaulted
  comparisons of `Track` and `Song`, so a field added later never reads as no
  change. Every edit step has an example in the tests, which refuse `other`
  and an empty answer for a song that did change. A track whose measures also
  differ is not searched for `other`: the measures already say it changed,
  and comparing the rest alone would cost a copy of the track.

## Consequences

- An agent reads the grammar of one section at a time, and the notation
  once; a person reads the same text in a terminal.
- A new step must say its section, or the table does not compile; the tests
  hold that the sections list every form once, in the table's order, and
  that the notation's example is a measure the write step takes.
- The reply of `--changes` grows with what changed, not with the song. It
  copies the song before the steps (shared, ADR-0051) and validates both, so
  it costs one more validation than the reply with the song.
- Measures moved without changing (an insertion among equal measures) count
  as the same: what is compared is what they hold, not where they came from.
  Issues behind measures inserted or removed are reported raised and cleared,
  as they moved.
