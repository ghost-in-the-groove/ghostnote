# Corpus sources

Every file in this directory, who made it, its licence and what it exercises
(rules: `README.md`). All files so far were made by Ghostnote contributors from
the public format specifications, by hand or by a script kept next to them,
and are released under CC0 1.0.

## MusicXML (`musicxml/`)

Written by hand against the MusicXML 4.0 specification (W3C Music Notation
Community Group).

| File | Exercises |
|---|---|
| `melody.musicxml` | Title, composer and rights; tempo; accidentals; dotted note; key and meter change; whole-measure rest |
| `guitar-tab.musicxml` | Standard staff with an octave clef plus a TAB staff (drop D, capo 2) merged into one fretted staff; string/fret only on the TAB staff; hammer-on, bend and release, natural harmonic, slide, staccato, accent, triplets, tie, dead note, dynamic |
| `piano-voices.musicxml` | Two staves; voices numbered 1-4 and 5-8; chord; `forward` and `backup`; meter and tempo change; a grace note and a chord symbol; lyric, repeat and text direction (reported as warnings) |
| `drums.musicxml` | Percussion clef; unpitched notes mapped to General MIDI keys through `midi-unpitched`; chord of two drums |
| `transposing.musicxml` | Pickup measures; B-flat clarinet with `transpose` and a written key; bass with an octave clef and its own `divisions` |
| `clef-changes.musicxml` | Clef changes: a cello into the tenor clef and back to the bass clef after a measure's last note, a piano's left hand into the treble clef and back |
| `slurs.musicxml` | Slurs: over stems down, over stems up with a staccato under the slur, over stems both ways, over a high note, across a barline, nested, over a beamed run, on the bass staff and on both voices of a staff |
| `lead-sheet.musicxml` | Chord symbols under held notes, placed by `backup` and `forward` or by an `offset`, and words between beats, which split the held notes into tied ones; a chord under a note with a fermata, which stays whole and warns; a chord over a measure rest, written out as a rest |
| `fermatas.musicxml` | Fermatas: normal, angled and square, upright and inverted, on notes, a chord, a rest and a whole-measure rest, and on both voices of a piano staff while the voice holds its own |
| `transposition-change.musicxml` | A clarinet part that changes from the E-flat clarinet to the B-flat one and back, with its written keys, all in concert B-flat major |
| `mix-changes.musicxml` | A guitar and a drum kit whose volume, pan and program change as they play (ADR-0191, ADR-0208): a sound before the first note that sets the start mix, changes at a beat, two at one place, a pan and a program that repeat the value in force, a volume in a direction with an offset; on the kit, programs at the start, one that would change the kit and one that names its own |
| `unread-marks.musicxml` | Marks the model has no place for (ADR-0279): a violin with a mute among its directions and an open string among its technical marks, beside levels, a `pppp`, a sforzando and a forte-piano (ADR-0478), words extended by dashes and an up-bow that are kept |

## Guitar Pro 6-8 (`gp/`)

Written by `gp/generate.py` (run it to rebuild them): a zip archive (`.gp`) or
a compressed Guitar Pro 6 container (`.gpx`) with the score as GPIF XML, every
element written by hand following the structure of files saved by Guitar Pro
(ADR-0010).

| File | Exercises |
|---|---|
| `guitar-techniques.gp` | Electric guitar in drop D with a capo; palm mute, hammer-on in a triplet, bend with vibrato, natural harmonic with let ring, tie, dead note with an accent, shift slide, staccato, pick stroke, dynamics; a tempo change in the middle of a bar; 4/4 then 3/4; a repeat, a grace note, chord diagrams on the staff (one named by two beats, one by none) and a beat naming a missing one (reported) |
| `band.gp` | Four-string bass, two-staff piano with a second voice, a drum kit whose notes name its articulations, a B-flat clarinet given by concert pitches only; F major; a gradual tempo change in dotted quarters, lyrics and a short voice (reported); the piano and the clarinet carry the default tunings Guitar Pro gives every staff, and its part configuration shows them without tablature; a guitar chord diagram over the piano |
| `duet.gpx` | Guitar Pro 6: a container with three files, compressed with literals and back references; steel-string guitar in E-flat tuning (spelled with flats) with a capo, both on the track; a drum kit from the General MIDI table whose notes give their MIDI keys; E-flat major; a tempo without a beat unit; let ring; a chord diagram on the track; a drum note that names only a kit element (reported) |
| `pitched-v6.gpx` | Guitar Pro 6 notes of a flute, an instrument without strings: each names its pitch class and octave (`Tone`, `Octave`) with the accidental it is written with, and no MIDI number; C, E flat, F sharp and A in C major, then in F major a B flat written as natural to the key, C flat, B sharp and a G with no accidental |
| `double-coda.gp` | Signs and jumps (ADR-0049): segno, segno segno, coda and double coda signs, "Da Coda" and "Da Double Coda" on one bar, "Da Segno Segno al Double Coda"; played 1 2 3 4 5 3 4 7; an "Intro" section (letter A) and a section with only the letter B, after a double barline (ADR-0103) |
| `simile.gp` | Measure repeats (ADR-0102): a bar repeating the bar before, two bars repeating the two before, each keeping the whole rest Guitar Pro writes in such a bar; 25 notes played over 7 measures |
| `fermatas.gp` | Fermatas on the master bar (ADR-0276) over a guitar in quarters and a bass in eighths: short at the start, medium half-way through the first quarter (where only the bass starts a beat), long on the last quarter; then over halves and a whole note, short at the start, medium where no beat starts, and one past the end of the bar |
| `slurs.gp` | Slurs as Guitar Pro 7-8 write them, a beat's `Legato` with origin and destination: a slur over three quarters then one not slurred, and two halves slurred |
| `harmonic-case.gp` | Harmonic kinds in whatever case, as programs other than Guitar Pro write them: natural, ARTIFICIAL, pinch and tap, then semi, a feedback harmonic, a kind no program writes, and a plain note |
| `rasgueado.gp` | A rasgueado (ADR-0478): a nylon guitar's chord strummed finger by finger, then the same chord plain |
| `rig-chain.gp` | The effect chain of a track's sound (ADR-0433): a guitar with a drive pedal, an amp, a graphic equaliser, a bypassed wah, a chorus, a reverb and a pedal with no counterpart; a bass whose chain is heard as nothing; a clean amp with a pedal equaliser, a tremolo and a bass equaliser pedal; a track with only the studio chain; a plain one; a track switching between a clean, a crunch and a plain sound (ADR-0435); a track with eleven sounds |
| `sound-change.gp` | A track's sound changing (ADR-0208): Sound automations naming the guitar's clean and overdriven sounds, one naming no sound of the track, and one changing the drums' kit |
| `whammy-bar.gp` | The whammy bar of Guitar Pro 7-8, a `<Whammy>` on the beat (ADR-0275): a dip, a dive, a pre-dive released and a raise held; vibrato with the bar over a chord, over a note with its own wide vibrato, and a beat without |
| `whammy-bar-v6.gpx` | The whammy bar of Guitar Pro 6, `WhammyBar` beat properties (ADR-0275): a dip with no offsets, a pre-dive with middle offsets but no middle value, a dive with every offset; a bend with a middle value and no offsets; vibrato with the bar |
| `fingers.gp` | Fingerings (ADR-0093): a nylon guitar whose notes name the fretting hand's finger in `LeftFingering` and the plucking hand's in `RightFingering`, P, I, M, A and C from the thumb; a chord fingered note by note, an open string plucked only, a note fretted with the thumb and one with neither |
| `reported-losses.gp` | What other editors' importers are reported to lose: four bends one after the other on the same string (full, full, bend and release, pre-bend), each its own; a natural harmonic with slight vibrato and an artificial one with wide; tenuto, portato (tenuto and staccato) and an accent with a tenuto; accented text in the credits, a section and a track's name |

## Guitar Pro 3-5 (`gp/`)

Written field by field by `gp/generate_binary.py` (run it to rebuild them),
following the structure of the binary format (ADR-0010); unused fields hold
neutral values.

| File | Exercises |
|---|---|
| `techniques.gp5` | Guitar Pro 5.10: overdriven guitar with a capo; palm mute, hammer-on in a triplet, full bend with vibrato, natural harmonic with let ring, a tie that does not repeat its fret, dead note with a heavy accent, dynamics, a second voice, shift slide with staccato and a down pick stroke, upward strum, tremolo picking, slide out, tapped harmonic, whammy-bar dip; a tempo change in the middle of a measure; G then D major; 4/4, 3/4; an "Intro" marker, a repeat; triplet eighths in measure 2 and sixteenths in measure 3; a chord diagram, a grace note; text (reported) |
| `quartet.gp4` | Guitar Pro 4.06: bass with slap, pop, slide in and a harmonic; piano and flute programs that keep only their pitches; drums on channel 10; F major; a tempo change from a mix table, a tie, a bend, vibrato, a chord diagram with a string not played; triplet feel on the whole song; lyrics, a volume change and a trill (reported) |
| `melody.gp3` | Guitar Pro 3.00: a Windows-1252 title; nylon guitar with a per-beat natural harmonic, hammer-on, slide, tapped quintuplet, wide vibrato with let ring, whammy-bar dip and a downward strum; A minor, 4/4 then 6/8; chord diagrams in both formats; text (reported) |
| `dal-segno.gp5` | Guitar Pro 5.10 directions (ADR-0049): a segno, "Da Coda", "Da Segno al Coda" and a coda sign; played 1 2 3 4 2 3 5 6; a double barline closing bar 4 (ADR-0103) |
| `fade.gp5` | Guitar Pro 5.00: a mix table on the second beat that turns the guitar down, pans it right and changes the tempo (ADR-0191), with the beats after it read as written |
| `swell.gp5` | Guitar Pro 5.10 mix tables that take some beats (ADR-0194): a volume fall over two beats, a pan over six that runs into the next measure's eighths, a rise cut short by the next table, and a pan on the last beat that runs past the end |
| `start-mix.gp5` | Guitar Pro 5.10 mix tables on the very first beat (ADR-0297): the guitar's sets the overdriven guitar, 12 of 16 and a balance of 6, which are its own from the start; a later table back to its clean guitar, and one repeating its volume; the kit's tables name a program at the start, the kit's own later, and another one, dropped with a warning |
| `wah.gp5` | Guitar Pro 5.10 mix tables that move the wah (ADR-0429): closed, open and off, then a table without a wah |
| `wah-beats.gp` | Guitar Pro 7 wah marks on beats (ADR-0429): open, closed, open on a rest and none, then a word that is neither (`Halfway`) |
| `piano.gp5` | Guitar Pro 5.10 keyboards on a grand staff (ADR-0075): a piano with an accented upward strum, a melody and a left hand in the second voice, split at middle C; an electric piano whose left hand is always the second voice |
| `channel-effects-v5.gp5`, `channel-effects-v4.gp4` | Guitar Pro 5.10 and 4.06 channel effects (ADR-0347): a guitar with a reverb of 12 of 16 and a chorus, a bass with a reverb of 16 that a mix table sets to 4 and a second raises to 16 over two beats (ADR-0456), and a phaser, a piano with the guitar's reverb and a tremolo that a mix table turns off, and a kit with none; the 5.10 file adds a master equalizer with one band raised and a master reverb. Made by `generate_binary.py` |
| `reported-losses-v5.gp5`, `reported-losses-v4.gp4` | Guitar Pro 5.10 and 4.06, what other editors' importers are reported to lose: Windows-1252 accents in every credit, the notice, a marker, a track's name and the lyrics; four bends one after the other on the same string (full, full, bend and release, pre-bend), each its own; natural and tapped harmonics with vibrato |

## MIDI (`midi/`)

Written byte for byte by `midi/generate.py` (run it to rebuild them) from the
Standard MIDI File 1.0 specification; the "played" timing is a fixed
pseudo-random sequence, not a recording.

| File | Exercises |
|---|---|
| `played-piano.mid` | Format 1 with a conductor track (title, copyright, D major); two hands played without quantization (starts off by up to 24 ticks, early and late releases, uneven velocities) split at middle C into two staves; a last note released just after the barline; sustain pedal (reported) |
| `played-drums.mid` | Four measures of a rock beat, hands and feet, played at 124 bpm off by up to 8 ms and starting 50 ms late in a file that says 120: written on its own beat (ADR-0517) |
| `drums.mid` | Channel 10 at 96 ticks per quarter note with short drum-machine notes: crash, closed and open hi-hat, snare and kick on the hands' and feet's voices, pedal hi-hat |
| `band-format0.mid` | Format 0 with three channels becoming three tracks named by program (fingered bass, steel guitar, flute); 3/4 then 6/8; B-flat major spelling; triplet eighths; a tempo change; a lyric on the flute, the highest of the notes it starts with |
| `guitar-strings.mid` | A MIDI guitar in mono mode (ADR-0257): string 1 on channel 1 to string 6 on channel 6 of one track, no program; an E minor chord; notes that could lie on other strings (E4 on the B string, G4 on the B and the E string, A3 on the D string, A2 on the low E); a bend on the G string as pitch bend (reported); a string's note released 20 ticks into its next one |
| `bass-strings-format0.mid` | Format 0: piano chords on channel 1, drums on channel 10, and a four-string bass on channels 8, 9, 11 and 12, one a string around the drums' channel, each with the fingered bass's program (ADR-0257) |
| `guitar-strings-named.mid` | A guitar a channel a string as the export writes it (ADR-0258): drop D with a capo at the second fret named in a text event, each string's channel with the overdriven guitar's program and a pitch bend range of 24 semitones (RPN 0); a power chord and a melody, a bend on the B string as pitch bend (reported); standard tuning named again from the third measure |
| `mix-changes.mid` | A guitar and a drum kit whose volume, pan and program change as they play (ADR-0191, ADR-0208): the program, volume and pan set before the first note; a pan at the very start after it, a volume on the second beat, two volumes at one place the last of which repeats the one in force, a program change and one that repeats it, a volume that repeats the one in force; on the kit's channel, a program that would change the kit and one that names its own |
| `karaoke.kar` | A karaoke file (format 1): the "@KMIDI KARAOKE FILE" mark; a track of words in text events after a header whose "@T" lines give the title and artist; words parted by spaces, with "\" and "/" starting a paragraph and a line; the words sung by the melody track, not the piano under it |

## Text tablature (`text/`)

Written by hand the way tabs are typed on the web (ADR-0209): staves among
prose, made for these tests, not copied from any tab site.

| File | Exercises |
|---|---|
| `riff.txt` | Title, artist and transcriber labels; "Standard tuning, 100 bpm" on one line; a separator line of dashes that is not a staff; two six-string staves with their letters; a PM line with its dashes over the first measure; a hammer-on, a bend and release, vibrato; chord names over both staves; "x2" under the first staff with no repeat start (repeated from its first measure, reported); no time signature (4/4, reported); the rhythm from the spacing (reported) |
| `rhythm-line.txt` | "Tuning: Drop D" over a staff without letters, a capo, "Time: 3/4" and a tempo; a rhythm line of quarters and eighths over two measures, and a third measure without one (its rhythm guessed, reported) |
| `two-parts.txt` | A guitar tuned a half step down, its letters written with flats, between `||*` and `*||` repeat signs; a four-string bass after it, also a half step down, read as a second track from measure 1 (reported) |
| `lyrics.txt` | "Time: 3/4"; two staves with a verse under each, and a second verse under the second: "lit-tle" written as one word under two notes, a word held with "__", a hyphen joining two measures, a comment in brackets; prose after a blank line that is not sung (ADR-0254) |
| `triplets.txt` | Twelve evenly spaced notes in a 4/4 measure (eighth triplets); two quarters, three triplet eighths and a quarter spaced in proportion; quarters that stay plain (ADR-0254) |
| `rhythm-meter.txt` | No time signature written: a rhythm line of quarters, then of a quarter, a dotted quarter and an eighth, gives 3/4; a second staff without letters keeps it (ADR-0254) |
| `pre-bends.txt` | Pre-bends written `(7)b9` and released `(7)b9r7`, beside a bend `8b10`, a ghost note `(5)` and `(8)b10r8` (ADR-0254) |
| `across-bars.txt` | Techniques against a bar line: a hammer-on `5h\|7`, a pull-off `7p\|5`, a slide `7/\|9`, a bend whose target is after the bar `7b\|9` (the bent note held into the measure) and a hammer-on written after the bar `5\|h7` (ADR-0254) |
| `guitar-and-bass.txt` | A six-string guitar and a four-string bass typed as one run of ten lines, both labelled, chord names over the guitar (ADR-0254) |
