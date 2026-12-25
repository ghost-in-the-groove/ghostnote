# 0279. What MusicXML import still drops, and why

- Status: Accepted
- Date: 2026-12-02

## Context

Milestone 7 asks that files open with nothing lost, MusicXML the same way as
Guitar Pro (ADR-0277). Every element and attribute a MusicXML file holds was
compared with what Ghostnote holds after `ghostnote-cli import --json`:

- over the self-made corpus (`tests/corpus/musicxml`);
- over a sweep of 217 public files, the MusicXML test files of the same
  reader whose Guitar Pro files were swept: 34 samples of real scores, a test
  suite of 150 small files, one per feature, and 33 examples written to
  MusicXML 3.0 and 4.0. They are read locally and never added to the
  repository. Five of them are `score-timewise`, which the import refuses
  (ADR-0007).

Every element path and attribute was listed with the files that hold it, and
each name the reader never looks at was followed into the files.

One loss was worth fixing, and is fixed: the notes after a transposition
change sounded by the first transposition (ADR-0278).

The reader dropped three kinds of marks without a word: dynamics that are not
levels (`sf`, `sfz`, `fp`...), directions it does not read (a harp's pedals,
a mute, an image...) and technical marks it does not read (an open string,
a fingernail, a double tongue...). Each now warns, as articulations and
ornaments already did.

What is left is either a warning the import gives, or a datum it drops
without one. Each needs a decision or a task.

## Decision

### The warnings given in the sweep

| Warning | Files | Decision |
|---|---|---|
| pickup measure filled with leading rests | 16 | Kept (ADR-0007): the model has no partial measures, and the rests sound the same silence. Task: pickup measures (ADR-0277). |
| voices longer than their measure kept as written | 15 | Kept. Nothing is dropped. |
| clef changes inside a measure moved to the next measure | 9 | Kept (ADR-0087). |
| slurs on grace notes dropped | 8 | Kept (ADR-0086). |
| text directions dropped | 7 | Kept (ADR-0081): words after the last note of their staff in a measure have no beat to go on. |
| grace notes after the last note of a voice dropped | 7 | Kept (ADR-0079): a grace note goes with the note after it. |
| tremolos between notes dropped | 6 | Task: tremolos between two notes. |
| short measure filled with rests | 5 | Kept (ADR-0007), as the pickup above. |
| slurs between voices dropped | 4 | Kept (ADR-0086). |
| cue notes dropped | 4 | Kept: cue notes are another part's, printed small to help the player count; they are not played. |
| gaps off the 1/128 grid ignored | 4 | Kept: a silence the model's rests cannot hold is closed up; no note is dropped. |
| non-traditional key signatures dropped | 4 | Kept: the notes keep their accidentals; the model's keys are major and minor ones (ADR-0026). |
| fingerings other than one finger dropped | 4 | Kept (ADR-0093). |
| plucking fingers other than p, i, m, a and c dropped | 4 | Kept (ADR-0093). |
| drum notes without a MIDI key placed by their staff position | 4 | Kept. Nothing is dropped: the note gets the drum its line stands for. |
| ornaments dropped | 3 | Kept (ADR-0091): shakes, schleifers and delayed turns have no place in the model. |
| composite time signatures read as their first part | 3 | Kept: a measure has one time signature. |
| clef changes dropped | 3 | Kept (ADR-0087): clefs the model does not have. |
| string and fret off the neck dropped | 3 | Kept: the note keeps its pitch. |
| slurs without an end dropped | 2 | Kept (ADR-0086). |
| notes in a fifth voice on a staff dropped | 2 | Kept (ADR-0007): a staff holds four voices. |
| notes without a readable length dropped | 2 | Kept: a note with no type and no duration has no place in time. |
| figured bass dropped | 2 | Kept: the figures are a continuo player's shorthand for chords they make up; chord symbols hold the guitar's (ADR-0080). |
| unmeasured time dropped | 1 | Kept: the measures keep the time signature before them. |
| clef octave changes dropped | 1 | Kept (ADR-0087): the notes keep their pitch. |
| key signatures with more than seven accidentals dropped | 1 | Kept (ADR-0026). |
| modes other than major and minor read as major | 1 | Kept: a mode's signature has the accidentals of a major key, and the notes are the same; only the key's name changes. |
| articulations other than staccato, tenuto, accents and breaths dropped | 1 | Kept (ADR-0088). |
| octave lines of three octaves dropped | 1 | Kept (ADR-0089). |
| notes after a transposition change written in the first transposition | 1 | Kept (ADR-0278). |
| string and fret without a tuning dropped | 1 | Kept: the staff has no strings; the notes keep their pitch. |

### The new warnings

| Warning | Files | Decision |
|---|---|---|
| dynamics other than ppp to fff dropped | 8 | Read since ADR-0478 as stresses of the beat. `sf`, `sfz`, `sffz`, `fz`, `rf` and `rfz` stress one note; `fp`, `sfp` and `sfpp` stress it and fall back. Softer than ppp is still ppp, louder than fff still fff. |
| directions other than words, dynamics, tempos, hairpins, octave lines, pedals, rehearsal marks and signs dropped | 2 | Kept: accordion registrations, harp pedals, damping, mutes, eyeglasses, percussion pictograms, principal voice marks, scordatura, staff divisions, symbols and images have no place in the model. Dashes and brackets only draw how far the words before them go, and are dropped without a warning. |
| technical marks other than fingers, string and fret, hammer-ons, pull-offs, bends, harmonics, taps, wah marks and pick strokes dropped | 1 | Kept: open strings, thumb positions, tonguing, snap pizzicato, heels, toes, fingernails and the marks of winds, brass, harps and handbells have no place in the model. |

### The warnings the sweep did not meet

Each has its decision where it was made: measures beyond the first part
(ADR-0007), chord symbols written as functions (ADR-0080), chord symbols
between beats (ADR-0096), tuning and capo changes (ADR-0201), measure repeats
of more than two measures (ADR-0102), instrument changes (ADR-0208), tempos
outside 10-999 BPM (ADR-0042), sostenuto pedal marks (ADR-0092), two jumps in
one measure (ADR-0049), fermatas on barlines (ADR-0085), verses after the
16th and lyrics on grace notes (ADR-0084), TAB notes without a matching note
and pitches corrected to match string and fret (ADR-0007). The others name
what the model cannot hold: time signatures and swing it has no value for,
alternate endings after the eighth time, notes outside the MIDI range, and
notes that start inside another note of their voice.

2026-12-25: a note of a chord written on another staff (a chord shared by the
hands) goes to the staff of the chord's first note, at its time, with a
warning: the model has no chord over two staves.

### Data dropped without a warning

These are not part of the music the model holds, or Ghostnote makes them
again, so they stay dropped without a warning:

- **Layout**: beams (62 files), stems (42), the accidentals shown (37),
  tuplet brackets and the note value they name (19), staff lines (13),
  multi-measure rests (6), staff sizes and line details, part brackets,
  print, page and system layout, the positions of credits and directions,
  lyric line ends, a chord frame's number of frets. Ghostnote lays out the
  score itself (ADR-0013, ADR-0153). A tuplet's length comes from its note
  value and its ratio: in every file checked, `normal-type` only names the
  value the bracket shows.
- **Sound settings**: MIDI channels (49 files), devices (10) and banks (3),
  virtual instruments and instrument sounds. Ghostnote's sound is its own
  (ADR-0043); the MIDI program is read.
- **Display**: part names and abbreviations as displayed, movement numbers
  (13), the naturals that cancel a key and the octave of a key's
  accidentals, analysis groupings.
- **Time signature symbols**: a 4/4 or 2/2 drawn as C or ¢. Task: common
  and cut time.
- **`non-arpeggiate`**: a bracket that says a chord is not rolled; it is
  played together, as without a mark.
- **Artificial harmonics' pitches** (`base-pitch`, `touching-pitch`,
  `sounding-pitch`): the harmonic is read 12 frets above, as Guitar Pro 5's
  (ADR-0277).
- **A bend with the whammy bar** (`with-bar`): read as the note's bend; it
  sounds the same.

### New tasks

They are on the roadmap after 1.0, as the Guitar Pro ones (ADR-0277).

- Tremolos between two notes: two notes or chords alternated for the length
  of both, read from MusicXML.
- Accents written as dynamics: `sf`, `sfz`, `fp` and the others, stressing
  their note, read from MusicXML.
- Common and cut time: a 4/4 or 2/2 time signature drawn as C or ¢, read from
  MusicXML.

## Consequences

- Every warning a MusicXML import gives now has a decision or a task.
- Sforzandos, unread directions and unread technical marks are no longer
  dropped without a word.
- A future sweep compares against this list: a new warning, or a new name
  the reader does not look at, is a new loss.
