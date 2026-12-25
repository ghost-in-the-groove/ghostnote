# 0478. Strums that last, and the marks guitarists, bowed strings and drummers write

- Status: Accepted
- Date: 2026-12-22

## Context

The panel of symbols (ADR-0477) was compared with what scores for each
instrument write. The model kept a strum as a direction and nothing else: every
one took 10 ms a string (ADR-0025), an arpeggio was a slower strum on a keyboard
only, and Guitar Pro's rasgueados, volume swells, golpes and pick scrapes were
dropped with a warning (ADR-0277), as were MusicXML's sforzandos (ADR-0279).

## Decision

**A strum has a way, a style and a timing.** `Strum` still says which way.
`StrumStyle` says how the hand goes: a *brush* in one movement, an *arpeggio*
string by string, a *rasgueado* finger by finger. `StrumTiming` says how long it
takes from the first string to the last, in 480-ppqn ticks up to a quarter note,
and how much of that comes before the beat. Without ticks a style takes its own
time: 10 ms a string, an eighth note and a sixteenth. It never takes more than
half the note.

**The strum of a chord is a line beside its numbers,** from over its highest
string to under its lowest: straight with an arrowhead for a brush, wavy for an
arpeggio. The arrow follows the strings on the page, so a stroke down points up.
A standard staff without its tablature draws it beside the noteheads. A single
note keeps its arrow over the staff, where a pattern of strums is read, and a
rasgueado is written "rasg.".

**The other marks belong to the beat,** each a field of `BeatEffects`:

| Mark | Drawn | Played |
|---|---|---|
| `Fade` in, out, swell | A sign over the staff | The track's volume moves within the beat |
| `Stress` sf, sfz, fp | With the dynamics | +24, +32 and +24 of velocity; after fp the volume falls to 0.55 |
| `PickScrape` down, up | A wave across the string | As a dead note |
| `golpe` | A sign over the staff | Not heard |
| `Pizzicato` from here on, `arco` | Words over the staff | General MIDI's pizzicato strings until the bow is back |
| `barVibrato` | "w/bar" and a wave | A wide or slight vibrato of the pitch line |
| `buzzRoll` | "z" on the stem | A tremolo in sixty-fourths, softer |
| `BassTechnique::LeftTap` | A sign over the staff | Softer than a picked note |

`Sticking`, the hand of a drum stroke, belongs to the note: "R" and "L" in one
row under the staff, not heard.

**No mark goes into another.** `layoutIssues()` looks at every mark round the
notes, its lines and curves too, and the tests keep the corpus and random edits
of it free of overlaps. For that:

- A mark that would meet the one of the note before goes over it, as fermatas
  and words on short notes do.
- The articulations of two voices go outside the staff, on the side of the
  stems: the other voice is on that of the noteheads.
- The strings of a chord hammered on, pulled off or slid together share one arc,
  over them all. An arc inside a chord goes between its numbers, not over them.
- What joins two numbers stops at the line of a strum between them, and lies low
  along its string under the numbers of others.
- The prebend of a chord's note rises beside the numbers over it.
- "w/bar" is said once for beats in a row, whatever the bar does in each.

**Volume within a beat is a lane of its own.** `Sequence::swell()` holds what
fades and fortepianos do to a track, multiplied into its fader, so that neither
the mix's changes (ADR-0208) nor the notes' velocities carry it.

**A pitched string that is bowed knows it:** `isBowed()` reads the General MIDI
program, and only those write and play pizzicato.

**Files.** The native format keeps every field. Guitar Pro is read, MusicXML
read and written:

| | Guitar Pro 6 to 8 | Guitar Pro 3 to 5 | MusicXML |
|---|---|---|---|
| Arpeggio | `Arpeggio` | | `arpeggiate` |
| Brush | `Brush` | Stroke | `arpeggiate` and a hidden `other-notation` "strum" |
| Rasgueado | `Rasgueado` | Its flag | The same, "rasgueado" |
| How long | Property 687935489 | Stroke speed | Dropped on writing, with a warning |
| Fades | `Fadding` | Fade in | Dropped on writing, with a warning |
| Stress | | | `sf`, `sfz`, `fp` and their kin in `dynamics` |
| Pick scrape | `Slide` 64, 128 | | Dropped on writing, with a warning |
| Golpe | `Golpe` | | `golpe` |
| Left-hand tap | `LeftHandTapped` | | `tap` with `hand="left"` |
| Bar vibrato | `VibratoWTremBar` | | Dropped with the bar |
| Pizzicato | | | `words` and `sound pizzicato` |
| Buzz roll | | | `tremolo type="unmeasured"` |
| Sticking | | | `fingering` R or L on percussion |

The duration of a strum in Guitar Pro 6 to 8 is an integer property with no
published unit. It was first read as 960ths of a quarter note, an assumption.
2026-12-25: it is read as 480ths of a quarter, the model's own ticks. No Guitar
Pro document gives the unit, so this is inferred. One song kept both as a Guitar
Pro 6 and as a Guitar Pro 5 file has 120, 240 and 480 on the strums whose stroke
speeds are 4, 5 and 6, on all 11 of them. Those speeds are note values in
PyGuitarPro and TuxGuitar: a 16th, an eighth and a quarter. alphaTab takes the
property as it is and turns the speeds 4, 5 and 6 into the same 120, 240 and
480. So one strum lasts as long whichever version of the file it comes from.

**The panel** puts strums and arpeggios in one box, the low notes first on one
side and the high ones first on the other, and draws the chord opened in time:
an end is dragged for how long it takes, the chord for where it falls.

**A symbol is heard before it is put on.** The card of the symbol under the
pointer plays the notes of its drawing with the sound of the caret's track, and
the boxes of a curve and of a strum play the caret's own beat, the strum with
clicks so that what comes before the beat is told from what comes on it. The
phrase is a song of its own, rendered on a worker as an export is, and handed to
the player as samples: the audio thread only adds them. A track's rig and effects
are not in it.

**The command line** has a step for each (`strum`, `scrape`, `golpe`, `fade`,
`stress`, `bowing`, `bar-vibrato`, `buzz-roll`, `sticking`, `grace flam|drag`),
and the compact notation a mark.

## Consequences

- A vibrato made with the bar in Guitar Pro is no longer read as one of the
  fretting hand (ADR-0275).
- Volume swells, rasgueados and dynamics that stress a note leave the lists of
  what imports drop (ADR-0277, ADR-0279).
- Arpeggios of Guitar Pro 6 to 8 sound slower than before: as long as an
  arpeggio, not as a strum.
- A golpe and a pick scrape have no sound of their own until a sampled library
  has one.
- A MIDI file written as played has the timing and the stresses in its notes.
  Fades, golpes, pick scrapes and pizzicato marks are dropped with a warning.
