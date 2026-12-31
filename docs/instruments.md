# Instruments

How Ghostnote models instruments, and what each family needs. The model is
described in ADR-0004; this page is the plan for supporting each family.

## Principle: instruments are data

Adding an instrument should not need new code paths. An instrument is a preset:

| Field | Example (electric bass) |
|---|---|
| id | `"electric-bass"` (stable across versions) |
| family | `Guitars`, `Basses`, `Keyboards`, `Percussion`, `Strings`, `Winds`, `Brass`, `Voices`, `Folk` |
| name | "Electric Bass" |
| kind | `Fretted`, `Percussion`, `Keyboard`, `Pitched` |
| staves and clefs | one staff, bass clef sounding an octave lower |
| tuning (fretted only) | `bass` preset, `E1 A1 D2 G2` |
| written offset | +12 semitones (written an octave above the sound) |
| General MIDI program | 33 (0-based) |
| default views | notation + tablature |
| aliases | searchable alternate names (`"bass"`, `"bass guitar"`, `"4-string bass"`, `"finger bass"`) |

Code only differs by **kind**: fretted staves have a tuning and can show
tablature; percussion staves use a drum map; keyboards default to two staves.

## Catalogue families

Built-in presets are partitioned into nine families (`core::InstrumentFamily`,
listed by `ghostnote-cli instruments`).
Each supported preset appears exactly once under its family:

| Family | ID | Presets |
|---|---|---|
| Guitars | `guitars` | `electric-guitar`, `distortion-guitar`, `acoustic-guitar`, `classical-guitar`, `seven-string-guitar`, `eight-string-guitar`, `jazz-guitar`, `twelve-string-guitar` |
| Basses | `basses` | `electric-bass`, `five-string-bass`, `six-string-bass`, `fretless-bass` |
| Keyboards | `keyboards` | `piano`, `electric-piano`, `organ`, `synth`, `harpsichord`, `accordion` |
| Percussion | `percussion` | `drum-kit`, `drum-machine`, `timpani`, `xylophone`, `marimba`, `vibraphone`, `glockenspiel`, `tubular-bells`, `kalimba` |
| Strings | `strings` | `violin`, `viola`, `cello`, `contrabass`, `string-ensemble`, `harp` |
| Winds | `winds` | `flute`, `piccolo`, `recorder`, `clarinet`, `oboe`, `english-horn`, `bassoon`, `soprano-sax`, `alto-sax`, `tenor-sax`, `baritone-sax`, `harmonica`, `pan-flute`, `ocarina` |
| Brass | `brass` | `trumpet`, `french-horn`, `trombone`, `tuba`, `cornet`, `brass-section` |
| Voices | `voices` | `voice`, `choir` |
| Folk | `folk` | `ukulele`, `mandolin`, `banjo` |

Beside them, every General MIDI sound can be a track: `midi-0` to `midi-127`
(`core::soundPresets()`), with the staves, clef and kind usual for that sound
(ADR-0485). They work wherever a preset's id does (`add-track midi-104` gives a
sitar) but are not part of the catalogue.

User favourites and recent instrument picks live separately from the catalogue
(`InstrumentChoices` in settings, stored by stable preset ID), so editing user
choices never alters the catalogue and imported custom instruments keep their
own name, program, clef, tuning and written offset untouched.

## Families

### Guitars and other fretted instruments

- Sounding pitches come from the tuning (`Tuning` presets: standard, drop D,
  DADGAD, open G/D, 7 and 8 strings, half step down).
- Notation uses the treble clef with an 8 below (written an octave higher than
  it sounds): written offset +12.
- Tablature is a view of the same staff: string and fret come from each note's
  `FretPosition`.
- Ukulele, mandolin and banjo are the same kind with other tunings. Ukulele and
  banjo are re-entrant (a lower-numbered string is not always the highest note),
  which the model allows.
- Techniques (bends, slides, hammer-ons, harmonics, palm mute) are note effects
  (milestone 1, effects item).

### Bass

- 4, 5 and 6 strings: `bass`, `bass-5`, `bass-6`, `bass-drop-d` presets.
- Bass clef with an 8 below: written offset +12, like the guitar.
- Specific techniques to model as effects: slap, pop, tapping, ghost notes.
- GM programs: 32 acoustic, 33 finger, 34 pick, 35 fretless, 36 and 37 slap.

### Drum kit and percussion

- One percussion staff (percussion clef, five lines) or a one-line staff for a
  single instrument.
- A note keeps its MIDI pitch, an optional stroke identity and, for imported
  instrument sets, its source slot (ADR-0458). The drum map supplies the
  head, position and stem direction. MIDI export uses channel 10.
- Conventional drum map (treble-clef positions, so the staff reads like a
  normal five-line staff):

| Kit piece | GM key | Staff position | Notehead |
|---|---|---|---|
| Bass drum | 36 (35) | F4, first space | normal |
| Floor tom | 43 (41) | A4, second space | normal |
| Snare | 38 (40) | C5, third space | normal |
| Side stick | 37 | C5 | circled x |
| Mid tom | 47 (45) | D5, fourth line | normal |
| High tom | 50 (48) | E5, fourth space | normal |
| Ride cymbal | 51 (59) | F5, top line | x |
| Ride bell | 53 | F5 | diamond |
| Closed hi-hat | 42 | G5, space above | x |
| Open hi-hat | 46 | G5 + "o" above | x |
| Crash cymbal | 49 (57) | A5, ledger line above | x |
| Hi-hat pedal | 44 | D4, space below | x |

  A muted triangle, cuica or surdo has a "+" above, as an open hi-hat its "o".

- Voices: hands in voice 1 (stems up), feet in voice 2 (stems down). This is a
  default of the drum map, not a rule of the model.
- Entry (ADR-0035): the caret moves over one lane per kit piece of the table
  above, top of the staff first, and toggles that piece's hit on its beat.
- On either hi-hat lane, 1 closes the hat, 2 plays it half open, and 3
  opens it. The foot remains a separate lane. On snare use 1 for the head,
  2 for side stick and 3 for rimshot. Ride offers bow, edge, bell and choke.
  The piano roll's Hi-hat opening lane says exactly how far (ADR-0508), and
  the sign follows. The menu of a hi-hat there has it open or close while it
  rings (ADR-0511).
  A number replaces the hand stroke, keeping the other instruments on the
  beat. Enter toggles the current lane. Delete removes its hit.
- "Human touch", in the track's panel, plays the strokes with the weight and
  the looseness of a player (ADR-0513), and "Smart articulations" chooses where
  each lands: the hi-hat on its edge on the beat and on its top between
  (ADR-0514). What the score marks stays.
- Press 0 to open Map. In the Percussion tab, choose Drum kit, then Acoustic,
  Electronic or Progressive. The acoustic and electronic kits keep all 18
  pieces in the same positions, including the pedals. The electronic snare
  and toms use shallow mesh pads. Changing the view preserves the track's
  sounds and assignments. Pads opens first for hand percussion. The piece
  picker also lists sounds outside the pictured kit. Choose illustrations,
  a list or a strip below the kit.
- Click to audition. Turn on Edit to toggle the stroke at the caret. The
  headphones always preview. On the ride, strike the bell, bow or edge.
  The hi-hat controls include its separate foot pedal (P). While the panel
  has focus, use the keys shown beside the strokes.
- The pattern follows the active voice, one measure at a time, in pages of
  up to 16 written beats. Click a beat to move the caret or, with Edit on,
  toggle the selected stroke there. A plus marks space to append a beat.
  Playback lights the kit and locks out writing.
- Map searches by family, source name, stroke or number. Type the full
  stroke number and press Enter to audition it or toggle it with Edit on.
  Assign source changes the interpretation of that source throughout the track.
- Mix provides mute, solo, volume and pan per group, and first a fader for each
  group of microphones a sampled kit names (ADR-0515). Brushes soften the
  built-in snare. Extract previews the voices, hits and measures that will
  move to a new adjacent track. Shared effects will process each part
  independently. Undo restores the whole operation in one step.
- Later: a drum-tablature view (one text line per kit piece) for players who
  read it.

### Keyboards

- Piano: one track with two staves (treble and bass clef); notes can cross
  staves. No tablature. Pedal marks are effects.
- GM program 0 (acoustic grand) and the 0-7 family.

### Other pitched instruments (voice, strings, winds, brass)

- One staff, the usual clef for the range, no tablature.
- Transposing instruments set the written offset: B-flat trumpet, cornet,
  clarinet and soprano saxophone +2, alto saxophone +9, tenor saxophone +14,
  baritone saxophone +21, horn in F and English horn +7. Piccolo and xylophone
  sound an octave above what they read (-12) and the glockenspiel two (-24).
  Notes keep the sounding pitch; the score can show concert or written pitch.
- Voice adds lyrics (later milestone).

## Order of work

1. Model: `Instrument` (kind, GM program, written offset), clef per staff,
   fretted staves with tuning and capo (milestone 1).
2. Importers map Guitar Pro and MusicXML instruments onto presets (milestone 2).
3. Notation: tablature, standard staff with written offset, percussion staff with
   the drum map (milestone 3).
4. Playback: GM programs through a SoundFont, drum kit on channel 10
   (milestone 4).
5. Editor: instrument picker with presets, drum map editor (milestone 5).
