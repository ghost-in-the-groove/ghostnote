# Glossary (Spanish -> English code names)

Use the **Code name** column for types, functions and files so the whole code
base speaks one vocabulary. American terms follow MusicXML.

| Español | English | Code name | Notes |
|---|---|---|---|
| canción / partitura | song / score | `Song` | Whole document |
| datos de la canción | song info | `SongInfo` | Title, artist, album... |
| pista | track | `Track` | One instrument |
| golpe (de percusión) | stroke | `DrumSound`, `drumSound()`, `drumId()` | One row of core's table of drum strokes: name, group, output key, kit piece, staff place, head, foot and what it stops (ADR-0470). `drumId()` is a note's stroke, the output key when the note names none |
| instrumento | instrument | `Instrument`, `InstrumentPreset` | Kind, GM program, written offset |
| pentagrama | staff | `Staff` | Plural `staves` |
| tablatura | tablature | view of a fretted `Staff` | Not a separate type (ADR-0004); `StaffView::Tablature` in layout, `TrackView` for whole tracks |
| sistema | system | `layoutSystem()`, `SystemBox` | Staves laid out together, notes that start together aligned (ADR-0013); a line of a page (ADR-0014) |
| página | page | `layoutPages()`, `PageLayoutOptions` | Systems stacked between margins, with the title on the first (ADR-0014) |
| salto de línea | line break | `LineBreaker` | Where one system ends and the next starts, chosen to space the systems evenly (ADR-0014) |
| salto de sistema | system break | `Break::System` | A system that starts at a measure because the writer said so, stored in the measure's layout (ADR-0152); the line breaker chooses the others |
| salto de página | page break | `Break::Page` | A page, and so a system, that starts at a measure because the writer said so (ADR-0152) |
| mantener con el anterior | keep with previous | `Break::Keep` | No system starts at the measure while it fits beside the one before (ADR-0152) |
| ajuste de maquetación | layout adjustment | `MeasureLayout`, `Beat::room` | What a writer asks of the layout where its rules are not enough, stored on what it adjusts: a measure's break and spacing, a beat's room (ADR-0152) |
| aire (antes de un tiempo) | room | `Beat::room` | Space added before a beat's column, or taken from it down to the ink, in quarter staff spaces (ADR-0152) |
| espaciado del compás | measure spacing | `MeasureLayout::spacing` | A measure's ideal spaces in percent, 50 to 200, looser or tighter than the others and never under its ink, in the scope of the view (ADR-0152) |
| ajustes de la partitura | layout settings | `LayoutSettings` | The song's paper, staff size, margins, spacing density and least distances between staves and systems (ADR-0153); without a density, its measures are as wide as the reader chose (ADR-0505) |
| ámbito de maquetación | layout scope | `LayoutScope` | Whose measure layouts a view reads: a track's own when it is shown alone, the song's when staves of several tracks are (ADR-0152) |
| justificar | justify | stretch | Stretch or tighten a system's spacing so that it fills the width (ADR-0014) |
| incidencia de maquetación | layout issue | `LayoutIssue`, `layoutIssues()` | What a laid-out page could not keep: ink that must never touch overlapping (noteheads, fret numbers, syllables...), or a measure wider than the page (ADR-0150). Not an `Issue` of `validate()`, which is about the song |
| muelle | spring | `Spring` | The space after a column of notes: an ideal length and the least its ink needs (ADR-0014) |
| créditos | credits | `Role::Credit` | Title, subtitle, artist, words and music by, copyright and page numbers |
| lista de visualización | display list | `DisplayList` | What layout produces: glyphs, lines, beams, text and curves in staff spaces (ADR-0012) |
| fila de técnicas | technique row | `Row`, `TechniqueRows` | Marks of one kind over a tablature, or over a standard staff alone, on one baseline; rows share a height where their marks do not meet (ADR-0476) |
| dibujo de un símbolo | symbol drawing | `SymbolDrawings`, `kSymbolChoices` | One of the ways a symbol can be drawn, such as a vibrato as a wave of its string or over the staff; a preference of the reader, not part of the song (ADR-0476) |
| color de un símbolo | symbol colour | `SymbolColours`, `SymbolKind` | The ink of one of the twelve symbols that take one of their own, that of the notes unless chosen; a preference of the reader (ADR-0476) |
| símbolo | symbol | `Symbol`, `SymbolEntry` | What the panel beside the score puts on a note, a beat or a measure: a technique, an articulation, a dynamic, a repeat sign (ADR-0477) |
| forma (de un símbolo) | form | `SymbolForm` | One of the ways to write a symbol: a bend's “bend and release”, a harmonic's “pinch” (ADR-0477) |
| paleta de símbolos | symbol palette | `SymbolPalette`, `kSymbolPalettes` | A colour for each symbol, ready or kept by the reader under a name (ADR-0476) |
| clave | clef | `Clef` | A staff's clef; a measure can change it until the next change, `Staff::clefAt()` (ADR-0087) |
| compás (unidad) | measure | `Measure` | Not "bar"; one staff's content |
| cabecera de compás | measure header | `MeasureHeader` | Song-wide: signatures, repeats |
| indicación de compás | time signature | `TimeSignature` | |
| armadura | key signature | `KeySignature` | `fifths` + `KeyMode` (major/minor) |
| tónica | tonic | `tonic()` | |
| voz | voice | `Voice` | Up to 4 per staff |
| tiempo / pulso (posición) | beat | `Beat` | Group of notes starting together |
| nota | note | `Note` | |
| silencio | rest | `Beat::isRest()` | A beat without notes; an empty voice is a measure rest |
| cifrado (acorde) | chord symbol | `ChordSymbol`, `Beat::chord` | The harmony named above a beat ("Am7", "C/G"); it does not sound (ADR-0080) |
| texto (de tiempo) | beat text | `Beat::text` | Words written above a beat ("let it ring", "ad lib."); it does not sound (ADR-0081) |
| letra | lyrics | `Beat::lyrics` | The words sung, a syllable per verse on each beat that sings it (ADR-0084) |
| estrofa | verse | | One line of lyrics: verse n + 1 is `Beat::lyrics[n]` (ADR-0084) |
| sílaba | syllable | `Syllable` | The part of a word sung on one beat; a hyphen joins it to the next one of its word (ADR-0084) |
| extensor (de sílaba) | extender | `Syllable::extend` | The line after a syllable held over the notes after it that sing nothing in its verse (a melisma) (ADR-0084) |
| verso (de la letra) | line (of lyrics) | `Syllable::lineEnd` | The words up to where the poem breaks; its last syllable is marked (ADR-0480) |
| hoja de letra | lyric sheet | `LyricSheet` | The lyrics of a staff read as rows in the order they are sung (ADR-0480) |
| frase | phrase | `lyricPhrases()` | Notes that sing one line, guessed from the rests and the long notes (ADR-0480) |
| sinalefa | elision | `kTieSign` | The end of a word and the start of the next sung on one note, written "me‿en" (ADR-0084, ADR-0480) |
| diagrama de acorde | chord diagram | `ChordDiagram` | Where a chord's strings are stopped, from string 1 down, with the fret at the top of the grid (ADR-0080) |
| nota de adorno (apoyatura, mordente) | grace note | `Grace`, `Beat::graces` | Small notes that take no time, leading into the beat that holds them; on the beat or before it (ADR-0079) |
| compás incompleto / sobrecargado | incomplete / overfull voice | `VoiceFill` | Shorter / longer than its time signature |
| incidencia | issue | `Issue`, `IssueKind` | Inconsistency found by `validate()` |
| documento | document | `Document` | A song being edited: song + undo/redo history + save point |
| orden / acción de edición | command | `Command` | One reversible edit (`apply`/`revert`), ADR-0005 |
| deshacer / rehacer | undo / redo | `undo()`, `redo()` | |
| sesión de edición | editing session | `EditSession` | What keyboard entry keeps from one action to the next: the caret, the input duration, the digit waiting for a second one, the selection and the measures copied, kept inside the song they edit (ADR-0127) |
| cursor de edición | caret | `Caret` | Beat and string where typing enters notes; the free slot follows the last beat of a short measure (ADR-0021) |
| modo inserción | insert mode | `TypingMode::Insert` | Typing a note on a beat puts a new beat before it, pushing what follows on, instead of changing the beat (overwrite, the default) |
| rechazo | refusal | `Refusal`, `Entry::refused`, `EntryResult` | Why an edit at the caret was not made: nothing at the caret takes it, it needs strings or drums, the note would leave the neck, ...; returned as a value, never thrown (ADR-0180) |
| punto de guardado | save point | `markSaved()`, `isModified()` | |
| archivo nativo | native file | `.ghost`, `saveNative()`, `loadNative()` | Zip with `song.json` (ADR-0006) |
| importación / aviso | import / warning | `ImportResult`, `warnings` | A foreign file read into the model; each warning is a feature it had that the model cannot hold yet (ADR-0007) |
| exportación | export | `ExportResult`, `exportMusicXml()` | The song written in a foreign format; each warning is a feature that format cannot hold (ADR-0008) |
| GPIF | GPIF | `importGpif()` | The XML score inside Guitar Pro 6-8 files: master bars, bars, voices, beats and notes linked by id (ADR-0010). Guitar Pro 3-5 files are a binary stream instead |
| nota sonora | sounding note | `SoundingNote`, `soundingNotes()` | A note as it sounds: start and length in whole notes from the start of the song, tied notes joined, velocity from the dynamic (ADR-0009) |
| secuencia / compás tocado | sequence / played measure | `audio::Sequence`, `PlayedMeasure`, `PlayedNote` | The song as it is played: measures in play order with repeats unrolled, notes and note events in seconds (ADR-0017). A played measure is counted along that order, so a repeat makes several of one written measure |
| compás escrito | written measure | `MeasureHeader`, an index into `Song`'s measures | A measure as the score writes and numbers it, however often it plays. What a player reads anywhere is this number, and a named loop or a selection is made of written measures |
| línea de compases tocados | line of played measures | `app::PlayedMeasures` | The window's translation between seconds, played measures and written measures: what the song string draws, where its loop handles are dragged to, and the written measures an A-B loop plays |
| evento de nota | note event | `NoteEvent`, `EventKind` | What a synthesizer is told: a key struck (`NoteOn`) or released (`NoteOff`) on a track at a time |
| identidad de una nota | strike identity | `NoteStrike::id`, `NoteRef` | Which strike of its track a sounding note is, from its attack to its release, ties and joined notes included: what tells one key on two strings apart (ADR-0486) |
| timbre | timbre | `audio::Timbre`, `timbreFor()` | The sound the built-in synthesizer gives a track, picked from its instrument (ADR-0018) |
| reproductor / transporte | player / transport | `audio::Player`: `play()`, `pause()`, `seek()`, `position()` | Plays a song in real time; the transport is where it is and whether it moves (ADR-0019) |
| cursor de reproducción | playback cursor | `notation::cursorAt`, `ScoreDocument::cursorAt` | The line across a system that shows what plays; it stands on each column of notes as it starts |
| registro de eventos | event log | `LoggedEvent`, `OfflineRenderer::log()` | The note events a render dispatched, each with its sample frame; what playback tests compare |
| cuantización / rejilla | quantization / grid | MIDI import | Placing played or exported MIDI notes on a rhythm grid chosen per beat before writing them as notes, rests, ties and tuplets (ADR-0009) |
| figura / duración | duration, note value | `Duration`, `NoteValue` | Length is a `Fraction` of a whole note |
| posición temporal | time position | `Fraction` | Whole notes from the song or measure start |
| puntillo | dot | `dots` | |
| grupo irregular / tresillo | tuplet / triplet | `Tuplet` | |
| ligadura de prolongación | tie | `tiedFromPrevious` | Same pitch, no new attack |
| cadena de ligaduras | tie chain | `TieChains`, `continuesTie()` | A note struck (its head) and the notes tied on to it, each in the beat after the one before: the same key, on the same string when both have one, over a barline only after a voice that fills its measure; one rule for playback, checks and edits (ADR-0394) |
| ligadura de expresión | slur | `BeatEffects::slur`, `Role::Slur` | A curve over notes played as one phrase: each beat but the last slurred to the next of its voice (ADR-0086) |
| plica | stem | `Stem` | |
| articulación | articulation | `staccato`, `staccatissimo`, `tenuto`, `Accent` | Staccato, staccatissimo (ADR-0094), tenuto (with staccato: portato, ADR-0088), accent, marcato |
| barra (de corcheas) | beam | `Beam` | |
| alteración | accidental | `Accidental` | |
| altura | pitch | `Pitch` | step + alter + octave |
| nombre de nota | step | `Step` | C D E F G A B |
| enarmonía | enharmonic | `isEnharmonicWith` | Same sound, different spelling |
| intervalo | interval | `Interval` | Diatonic steps and semitones: a major second is {1, 2} |
| portapapeles | clipboard | `Clipboard`, `MeasureClip`, `copyMeasures()`, `makePaste()` | Copied measures of some tracks, pasted over measures or into new ones (ADR-0027), in the song they came from or any other open (ADR-0160) |
| transposición | transposition | `Transposition`, `makeTranspose()` | Moving notes by an interval; keys follow when every pitched track moves (ADR-0026) |
| afinación | tuning | `Tuning` | |
| reafinar | retune | `Retuning`, `makeRetune()` | A new tuning or capo for a fretted staff, keeping the pitches or the frets (ADR-0046) |
| cambio de afinación | tuning change | `Measure::tuning`, `TuningChange`, `makeTuningChange()` | The strings retuned from a measure until the next change, within a track (ADR-0201) |
| cuerda | string | `string` (index) | 1 = highest |
| traste | fret | `fret` | Relative to the capo |
| posición (cuerda/traste) | fret position | `FretPosition` | |
| colocación en el mástil | fretting | `Fretting`, `chooseFrets()`, `HandMoves`, `FretMove` | The strings and frets chosen for a passage so that the fretting hand shifts and stretches least (ADR-0196); which finger plays a note is its fingering |
| cuerda propuesta | proposed string | `planString()`, `StringPlan`, `StringRules` | The string a note written on the notation would take, by the hand, and what it does to the notes there, before it is written (ADR-0503) |
| desplazamiento (de la mano) | shift | `HandMoves::shifts` | The fretting hand going to another position, when the next notes lie outside the four frets it covers (ADR-0196) |
| cejilla | capo | `capo` | |
| bend | bend | `BendCurve` | Points of (percent of the note, cents) |
| ligado ascendente / descendente | hammer-on / pull-off | `legatoFromPrevious` | Up = hammer-on, down = pull-off |
| deslizamiento | slide | `SlideIn`, `SlideOut` | |
| palm mute | palm mute | `palmMute` | `P.M.`, `P.M. 70 %` with part of the palm on (`PalmMute::percent`) |
| dejar sonar | let ring | `letRing` | |
| púa abajo / arriba | pick stroke | `PickStroke` | Down / up |
| estilo de tocar | playing style | `PlayingStyle`, `playingStyleOf()` | How a track's strings are plucked where nothing is written: pick, fingers, slap... `Auto` is the instrument's usual one (ADR-0495) |
| toque humano | human touch | `Track::humanTouch()`, `Performer`, `PitchTouch` | Plays what is written plain as a person does: with the weight of the metre and the hands, a little loose in time and force, and no two cycles of a vibrato alike. What the score marks stays (ADR-0513) |
| articulaciones inteligentes | smart articulations | `Track::smartArticulations()`, `DrumPlace` | The player chooses what the score leaves open: where a hi-hat or a snare is struck, which long notes of a guitar shake (ADR-0514) |
| golpe de la mano | hand stroke | `HandStroke`, `strokeOn()` | What strikes one note: the pick down or up, or a finger (ADR-0495) |
| variar las notas repetidas | varied takes | `Track::variedTakes()` | Whether a sampled instrument goes round its takes of a note and changes each a little (ADR-0495) |
| pista doblada | doubled track | `Track::doubled()`, `NoteStrike::player` | Plays other takes than a track on the same library, so that two on one part sound as two players (ADR-0495) |
| rasgueo | strum | `Strum`, `StrumStyle::Brush` | Down strikes a chord from its lowest string, up from its highest; 0.01 s between strings in playback unless it says how long it takes (ADR-0025, ADR-0478) |
| arpegio | arpeggio | `StrumStyle::Arpeggio` | A chord whose strings sound one by one, a wavy line beside it (ADR-0478) |
| rasgueado | rasgueado | `StrumStyle::Rasgueado` | A chord strummed by each finger in turn, "rasg." (ADR-0478) |
| duración del rasgueo | strum timing | `StrumTiming` | From the first string to the last, and how much of it comes before the beat (ADR-0478) |
| rascar con la púa | pick scrape | `PickScrape` | The edge of the pick along the wound strings (ADR-0478) |
| golpe en la caja | golpe | `BeatEffects::golpe` | A tap on the top of the guitar with the beat (ADR-0478) |
| entrada, salida gradual; oleada | fade in, fade out; volume swell | `Fade` | The volume moved within a beat (ADR-0478) |
| golpe de volumen | stress | `Stress` | A sforzando or a fortepiano, on its beat alone (ADR-0478) |
| pizzicato, arco | pizzicato, bow | `Pizzicato` | A bowed string plucked from a beat on, or bowed again (ADR-0478) |
| vibrato con palanca | whammy bar vibrato | `BeatEffects::barVibrato` | Made with the bar, not with the finger (ADR-0478) |
| redoble cerrado | buzz roll | `BeatEffects::buzzRoll` | A roll whose strokes are not counted, "z" (ADR-0478) |
| mano (baqueta) | sticking | `Sticking` | The hand a drum stroke is written for, R or L (ADR-0478) |
| abertura del charles | hi-hat opening | `HatPedal`, `hatPedalOf()`, `setHatPedal()` | Where the pedal of a hi-hat is as a stick strikes it, as MIDI's controller 4: 0 open, 127 shut. It says the stroke the score writes (ADR-0508), and where the pedal goes while the hat rings (ADR-0511) |
| micros de la batería | kit microphones | `DrumMicrophone`, `KitMicrophone` | A group of microphones a sampled kit was recorded with, close, over it or in the room, and how loud the track has it (ADR-0515) |
| trémolo de púa | tremolo picking | `BeatEffects::tremoloPicking` | The note struck again and again at that note value (ADR-0025) |
| nota muerta | dead note | `deadNote` | |
| nota fantasma | ghost note | `ghost`, `Role::Parenthesis` | Played very softly; its fret number and notehead between parentheses (ADR-0099) |
| armónico natural / artificial | natural / artificial harmonic | `Harmonic` | Fret in tenths |
| ataque (de la cuerda) | touch | `audio::Touch` | How playback strikes a string: normal, palm mute, dead, harmonic (ADR-0022) |
| vibrato | vibrato | `Vibrato` | |
| dinámica | dynamic | `Dynamic`, `setDynamic()`, `dynamicAt()`, `Role::Dynamic` | How loud a note is played, ppp ... fff (mf by default); set at the caret, it holds until the next change (ADR-0047), and a mark under the staff shows where it changes (ADR-0044) |
| regulador | hairpin (crescendo, diminuendo) | `Hairpin`, `BeatEffects::hairpin`, `Role::Hairpin` | A wedge under the staff over beats that get louder or softer; consecutive beats with the same hairpin share one (ADR-0078) |
| calderón | fermata | `Fermata`, `BeatEffects::fermata`, `FermataHold`, `Role::Fermata` | A beat, a note or a rest, held longer than written while every voice waits: short (1.5 times), normal (twice) or long (three times) (ADR-0085) |
| ornamento | ornament | `Ornament`, `NoteEffects::ornament` | A mordent or a turn on a note (and, apart, the trill); not a grace note, which is a "nota de adorno" (ADR-0091) |
| mordente | mordent; upper mordent (inverted mordent) | `Ornament::Mordent`, `Ornament::UpperMordent`, `NoteEffects::ornament`, `semitonesToPreviousStep()` | Quick notes at the start of a note: down to the step below and back, or up to the step above and back (ADR-0091) |
| grupeto | turn; inverted turn | `Ornament::Turn`, `Ornament::InvertedTurn`, `ornamentSteps()` | Quick notes going round a note, from the step above (or below) to the other side and back (ADR-0091) |
| trino | trill | `Trill`, `NoteEffects::trill`, `semitonesToNextStep()`, `Role::Ornament` | A note alternated quickly with another, by default the next step up in the key, written "tr" over the note and a wavy line (ADR-0090) |
| pedal de resonancia | sustain pedal; pedalling; pedal change | `Pedal`, `BeatEffects::pedal`, `PedalSpan`, `pedalSpans()`, `Role::Pedal` | Beats in a row under the pedal share a pedalling: every note sounding in it rings on until the pedal comes up. A change lifts it and presses it again at a beat. Drawn as "Ped." and a line under the staff (ADR-0092) |
| digitación | fingering; plucking finger | `Finger`, `NoteEffects::fingering`, `NoteEffects::pluck`, `Role::Fingering` | The finger that plays a note: 1 to 5 from the thumb, or on a fretted instrument T and 1 to 4 from the index; the plucking hand's p, i, m, a, c (ADR-0093) |
| respiración / cesura | breath mark / caesura | `Breath`, `BeatEffects::breath` | A comma over the staff, or two strokes through its top line, after a beat: its notes end a little early (ADR-0095) |
| marca de wah (abierto / cerrado) | wah mark (open / closed) | `Wah`, `BeatEffects::wah`, `Song::wahMarks()`, `LaneSource::Wah` | The wah pedal's position written over a beat, "o" open and "+" closed, held until the next mark; a rest may hold one. Its lane for a rig is 1 while open and 0 while closed (ADR-0429) |
| línea de octava | octave line (8va, 8vb, 15ma, 15mb) | `Ottava`, `BeatEffects::ottava`, `ottavaOctaves()`, `Role::OctaveLine` | A dashed line over (or under) beats whose notes sound one or two octaves above (or below) where they are written (ADR-0089) |
| repetición / casilla | repeat / alternate ending (volta) | `MeasureHeader::repeatStart`, `repeatTimes`, `alternateEndings`; `RepeatMarks` | `Song::playOrder()` unrolls them (ADR-0016); `changeRepeats()` sets them (ADR-0123) |
| doble barra | double barline | `MeasureHeader::doubleBar` | Two thin lines closing a section (ADR-0103) |
| repetición de compás (símil) | measure repeat (simile) | `Measure::repeat`, `MeasureRepeat`, `repeatSource()` | A staff's measure plays the measure, or the two measures, before it (ADR-0102) |
| señal / coda / salto | sign (segno, coda) / jump (D.C., D.S., al Fine, al Coda) | `MeasureHeader::segno`, `coda`, `fine`, `toCoda` (each a `NavigationSign`), `jump` (`JumpTo`), `jumpThen` (`JumpThen`); `NavigationMarks` | Navigation marks; `Song::playOrder()` follows them (ADR-0049); `changeNavigation()` sets them (ADR-0123) |
| sección / marcador / ensayo | section (marker, rehearsal mark) | `MeasureHeader::section`, `changeSection()` | The named part of a song (intro, chorus...) that starts at a measure and runs to the next one that names a section (ADR-0062) |
| tempo | tempo | `Tempo`, `TempoChange` | bpm of a beat unit; changes live in `MeasureHeader` |
| cambio gradual de tempo | gradual tempo change | `TempoChange::gradual` | Accelerando or ritardando to the next change's tempo (ADR-0082) |
| mapa de tempo | tempo map | `TempoMap` | The song's written tempo walked once: where each measure starts in seconds and where an offset into it falls, through gradual changes and fermatas (ADR-0388) |
| swing (sensación de tresillo) | triplet feel | `MeasureHeader::tripletFeel`, `TripletFeel`, `swung()` | Pairs of eighths or sixteenths played long and short: 2:1 (swing, shuffle), 3:1 (dotted) or 1:3 (Scottish) (ADR-0104) |
| metrónomo | metronome | `SequenceOptions::metronome` | A click on every beat, a high wood block on the first; events on `Sequence::metronomeTrack()` (ADR-0024) |
| pulso | pulse | `TimeSignature::pulseLength()` | The beat a player counts: three of the denominator's value in a compound meter (6/8: a dotted quarter) |
| compás compuesto | compound meter | `TimeSignature::isCompound()` | 6/8, 9/8, 12/8, 6/4 |
| velocidad de reproducción | playback speed | `SequenceOptions::speed` | 0.25 to 2 times every written tempo (ADR-0024) |
| bucle A-B | A-B loop | `Player::setLoop()` | Playback that reaches B goes on from A (ADR-0024) |
| pasada | pass | `Player::loopPasses()` | Once through the loop, from A to B |
| bucle con nombre | named loop | `NamedLoop`, `Song::loops()` | A passage saved with the song to practise, by name: measures `first` to `last`, played from the first time `first` plays (ADR-0197) |
| entrenador de velocidad | speed trainer | `audio::SpeedTrainer`, `trainerSpeed()` | The loop played pass after pass at a speed that steps towards another, every few passes (ADR-0195) |
| claqueta (cuenta previa) | count-in | `CountIn`, `Sequence::countInAt()` | One or two measures of beats before playback starts, at the tempo there (ADR-0024, ADR-0490) |
| afinador | tuner | `Tuner`, `PitchDetector`, `tunerReading()` | YIN pitch detection; the nearest note, its cents and the nearest open string (ADR-0028); smoothed readings from the audio input (ADR-0029) |
| vista de práctica | practice view | `PracticeView` | The panel that shows a track's notes coming to be played, in one or more panes, on the song's one transport; it only reads the song (ADR-0438) |
| autopista (de notas) | highway | `practice::HighwayKind` | What a pane draws for a track: rows with cues moving to the hit line, in depth or flat (falling). Its kind comes from the track: strings, keys, drums, fretless, pitch or generic (ADR-0438) |
| fila (de una autopista) | row | `practice::Row` | One string, key, piece of the kit or pitch of a highway. Not a lane, which is a parameter's changes or a staff's technique band (ADR-0438) |
| indicación (nota por tocar) | cue | `practice::Cue`, `practice::cues()` | One thing to play, read from the played notes of one written note: start and end in seconds, its row, its marks. Not an orchestral cue note (ADR-0438) |
| línea de golpeo | hit line | | Where a cue stands on its highway at the moment it starts (ADR-0438) |
| reloj de la canción | song's clock | `Player` | Where the song is, and where it is heard, at a moment: each audio block stamped with its frame and the steady clock's time, read without a lock by what draws and what judges (ADR-0438) |
| nota oída | heard note | `audio::HeardNote`, `audio::NoteDetector` | What an input gives of the playing: a time, a key with its cents, a level and how sure it is; from a MIDI message or found in sound (ADR-0438) |
| objetivo | target | `practice::Judge` | The cues of a track that start together, judged as one: a note or a chord (ADR-0438) |
| veredicto | verdict | `practice::Verdict` | What the judge says of a target or a heard note: hit, early, late, wrong, missed, extra or not judged, the last for whatever the input could not hear surely (ADR-0438) |
| espera | wait | `Player` | Playback that holds at the next target by itself and goes on when it is played (ADR-0438) |
| registro de práctica | practice log | `practice::Log` | How a player did on a song, by session and by written measure, kept outside the song's file (ADR-0438) |
| banco de sonidos | sound bank | `audio::SoundBank`, `builtinBank()`, `SoundFont` | Where the tracks get their sound: the built-in synthesizer, or a SoundFont (SF2, SF3; ADR-0043) |
| sonido de pista | track sound | `audio::TrackSound` | One track's sound as it plays, made by a sound bank for its instrument (ADR-0043) |
| preset (de SoundFont) | preset | `SoundFontPreset`, `SoundFont::presetFor()` | One sound of a SoundFont, by bank and program; bank 128 holds drum kits |
| mezclador | mixer | `Mixer` | |
| mezcla de pista | track mix | `TrackMix` | Volume (fader position 0..1), pan (-1..1), mute, solo, mono (its two sides as one); `Song::audible()` (ADR-0020) |
| cambio de mezcla (automatización) | mix change | `MixChange`, `Track::mixChanges()` | The volume or pan of a track changing at a place in the song, at once or gradually to the next change; `TrackMix` holds before the first one (ADR-0191). Also its General MIDI program, at once: a sound change (ADR-0208) |
| efecto (de mezcla) | mixing effect | `Effect`, `EffectKind` | What changes a track's or the mix's sound after it is played: a kind, its values by parameter and a bypass flag (ADR-0340). Not a note's technique (`NoteEffects`) |
| ficha de la clase (de efecto) | effect kind facts | `EffectKindFacts`, `effectKindFacts()` | The one row per `EffectKind` in core that says what the kind is whatever its values: where its blocks may stand (`Placement`: a chain and a rig, or a rig only), its `KindWidth`, whether it routes the sound, is made at the source or stands at a rig's input; a test walks every kind against the window's and the audio's own tables (ADR-0466) |
| ficha del parámetro de mezcla | mix parameter facts | `MixParameterFacts`, `mixParameterFacts()` | The one row per `MixParameter` in core that says what the parameter is whatever its values: its range, whether it takes only whole numbers or may move gradually, its `MixRole` (a level of the fader, a send or the sound) and where its value stands before the first change (`TrackMix`, `TrackSends` or the instrument's program); the song, the validator, the settling, the formats' readers and the window's lanes read it, and a MIDI controller's number and scale stay in the format (ADR-0456) |
| identificador de efecto | effect id | `EffectId`, `Effect::id` | What names an effect in its chain wherever it is moved or another is removed: unique in the chain, from 1, given by the song; lanes, cards and previews name an effect by it, not by its place (ADR-0415) |
| dirección de efecto | effect address | `EffectAddress`, `ChainEffectAddress`, `RigBlockAddress` | Where an effect is: an effect id in a track's or a bus's chain, or a block id in a track's rig. The verbs that edit an effect take one, so a chain's effects and a rig's blocks follow the same rules (ADR-0464) |
| rig, equipo | rig | `Rig` | A track's pedals, amp and cabinet as blocks joined by cables, played after its sound and before its chain; a track holds up to 8, the first its sound from the start (ADR-0410) |
| bloque | block | `RigBlock` | An effect placed in a rig, named by an identifier unique in it and never used again; with no cable written it takes the block before it (ADR-0410) |
| cable | cable | `RigCable` | What joins an output of a block (or the rig's input) to an input of a later block; several into one input are summed (ADR-0410) |
| archivo del bloque, recurso | asset | `Asset`, `RigBlock::files` | A file a block plays (a capture, an impulse response): its bytes as the player gave them, their SHA-256, a kind, a name, an author and a licence; at most 8 MiB, kept once in the song as `assets/<hash>.<type>` (ADR-0414) |
| archivo que falta | missing file | `Asset::missing()`, `missingFiles()` | A file a block plays whose bytes could not be read: it stays in its block by name and hash, the sound goes past it, and the same file found again goes into every block that misses it (ADR-0447) |
| archivo de equipo | rig file | `.ghostrig` | One rig and the assets it plays, saved apart from any song and loaded into one (ADR-0414) |
| biblioteca de rigs | rig library | `RigLibraryIndex`, `RigLibraryEntry`, `io::listRigLibrary()` | The player's own `.ghostrig` files in the `rigs` folder of the app's data folder, beside an `index.json` that holds each file's name, style and gain tags, size and date and the player's favourites and recents, so that listing opens only a file that changed; the tags are in the files (they travel with a rig), favourites and recents only in the index (ADR-0441, section 4) |
| biblioteca personal | personal library | `PersonalLibrary<Traits>`, `io::PersonalLibraryLoad` | The named entries a player keeps beside the built-in ones (tunings, chords, song templates), with one set of rules: unique names with case ignored, `personal-<slug>` ids, "(Copy)" names, read-only built-ins; read bounded and written whole, and a file or entry that could not be read is kept aside as `<name>.unreadable`, never written over (ADR-0459). Rigs keep their own library but share its files' rules |
| pantalla, caja | cabinet | `EffectKind::Cabinet` | A rig block that plays one or two impulse responses of a speaker cabinet and blends them (ADR-0410, ADR-0414) |
| utilidad | utility | `EffectKind::Utility` | The simplest effect: gain, polarity, mono and stereo width (ADR-0340) |
| ecualizador | equaliser, eq | `EffectKind::Equalizer` | An effect of up to 24 bands and an output gain (ADR-0341) |
| cambio de efecto (automatización) | effect change | `EffectChange`, `Effect::changes` | A parameter of an effect changing at a place in the song, at once or gradually to the next change, as a mix change does; the effect's own value holds before the first one (ADR-0342) |
| posición de la mano | hand position | `HandSpan`, `rollGuide()` | The frets the hand covers without moving along the neck, read from the notes and shown over the piano roll of a fretted instrument (ADR-0487) |
| carril | lane | `EffectLane`, `Sequence::effectLanes()` | One parameter's changes as the song is played, in seconds, every time their measure is played (ADR-0342) |
| saturación | saturation | `EffectKind::Saturation` | An effect that drives the sound into a curve for its harmonics: a drive, a style (tube, tape, warm, clip), a clean band, tone, mix and output, the level matched by an estimate, oversampled 2x or 4x (ADR-0344) |
| reverberación | reverb | `EffectKind::Reverb` | An effect that adds the sound's reflections in a space: room, hall or plate, its decay in seconds and per band, a pre-delay in ms or in note values, early reflections and a late tail (ADR-0345) |
| tiempo de decaimiento (RT60) | decay, decay time | `ReverbParameter::kDecay`, `reverbDecay()` | The time a reverb's tail takes to fall 60 dB, set for the middle band and as a share of it for the lows and the highs (ADR-0345) |
| nota de tempo | note value (of the tempo) | `TempoSync`, `tempoSyncLength()` | A length given as a note value, straight, dotted or triplet, that follows the song's tempo where it plays: a reverb's pre-delay (ADR-0345), a delay's time (ADR-0346) |
| eco, retardo | delay, echo | `EffectKind::Delay` | An effect that repeats the sound after a time in ms or in note values, each repeat the feedback's share of the last, through a low and a high cut; stereo or ping-pong (ADR-0346) |
| ping-pong | ping-pong | `DelayMode::PingPong` | A delay whose echoes go from one side to the other (ADR-0346) |
| ataque (de un sonido), sostenido | attack, sustain (of a sound) | `EffectKind::TransientShaper` | What a transient shaper raises or lowers: the start of a sound, while its level is still rising faster than it has been, and its tail, while it falls faster than it has been (ADR-0349) |
| dinámica multibanda | multiband dynamics | `EffectKind::Multiband` | An effect that splits the sound in two or three bands by Linkwitz-Riley crossovers that add up flat, compresses each on its own and sets each band's gain; one depth scales what every band takes off (ADR-0389) |
| pedal de saturación suave | overdrive | `EffectKind::Overdrive` | A drive pedal: a soft, slightly asymmetric curve with the lows cut before it and a mid hump after it; drive, tone and level (ADR-0411) |
| pedal de distorsión | distortion | `EffectKind::Distortion` | A drive pedal harder than the overdrive: a hard curve, more gain, a tighter low cut; drive, tone and level (ADR-0411) |
| pedal de fuzz | fuzz | `EffectKind::Fuzz` | A drive pedal with a hard, lopsided curve that gates quiet sounds when starved; drive, tone, level and starve (ADR-0411) |
| amplificador | amp | `EffectKind::Amp` | A guitar amp of Ghostnote's own: two or three driven stages in one oversampled section, a passive tone stack, a presence shelf and a master level; gain, bass, middle, treble, presence, master and a voicing (clean, crunch, lead) (ADR-0416) |
| coro | chorus | `EffectKind::Chorus` | An effect that mixes the sound with a copy delayed by a time that swings slowly, a side of the copy each; rate (Hz or a note value), depth, delay, width and mix (ADR-0426) |
| flanger | flanger | `EffectKind::Flanger` | A short swept delay mixed in, with feedback, one side each; rate (Hz or a note value), depth, delay, feedback, width and mix (ADR-0426) |
| phaser | phaser | `EffectKind::Phaser` | Allpass stages swept by a slow wave and mixed in; 4, 6 or 8 stages, or the vibe's four uneven ones; rate (Hz or a note value), depth, feedback, width and mix (ADR-0426) |
| trémolo | tremolo | `EffectKind::Tremolo` | The level swung by a slow wave (sine, triangle or soft square); rate (Hz or a note value), depth and width (ADR-0426) |
| puerta de ruido | gate | `EffectKind::Gate` | A block of a rig that shuts the sound between notes: keyed by the track's notes it opens just before each one and shuts after its release, reading the score and no sound; on a threshold it follows the level, with hysteresis, hold and release (ADR-0427) |
| carril de la partitura | score lane | `LaneSource`, `Sequence::scoreLane()`, `RigFollow` | A list of points from 0 to 1 over the song read from the score, in seconds, which a block's parameter may follow: the notes (0 between them, the velocity while one sounds), the wah marks (ADR-0429) and the whammy bar (0.5 at rest, ADR-0410 section 7) (ADR-0427) |
| altavoz rotativo | rotary speaker | `EffectKind::Rotary` | A horn and a drum split at a crossover, each turning at its speed (slow or fast, the speed moved to as the rotor's weight lets it), with a Doppler shift and a swell from two mics; speed, slow, fast, ramp, crossover, depth, balance, width and mix (ADR-0428) |
| octavador | octaver | `EffectKind::Octaver`, `OctaverParameter` | A rig's block at its input that plays the track's notes again up to two intervals away, each at its level beside the dry sound: layers of the sound, not a processor of it, so a chord stays a chord (ADR-0410, section 7) |
| pedal whammy | whammy pedal | `EffectKind::Whammy`, `WhammyParameter` | A rig's block at its input that plays the track's notes again an interval between the heel's and the toe's, set by its position, which may follow the whammy bar; its layer bends without being struck again (ADR-0410, section 7) |
| capa | layer | `detail::SourceLayers`, `detail::TrackLayers`, `detail::LayeredSound` | One sound of the track's notes struck again an interval away at its level, which an octaver or a whammy pedal makes; one sound for each interval however many of the track's rigs make it, sounding only while one of them is fed; it costs voices, not sample memory (ADR-0410, section 7) |
| wah | wah | `EffectKind::Wah`, `WahParameter`, `WahMode` | One resonant band-pass swept from 350 Hz (heel, closed) to 2.2 kHz (toe, open) by a position: set, following the wah marks or the notes, or opened by the level (ADR-0431) |
| pedal de volumen | volume pedal | `EffectKind::Volume` | The level set by a pedal's position (0 heel down, 100 toe down) along an audio (log pot) or linear taper; moved during the song by an effect change or a score lane it follows (ADR-0430) |
| preajuste | preset | `EffectPreset`, `effectPresets()` | A named set of values for some parameters of one kind of effect, applied as one edit: the compressor's `pedal` (ADR-0430) |
| limitador | limiter | `EffectKind::Limiter` | An effect that holds the sound under a ceiling, looking ahead so that the gain is down before each peak; at the end of the master it takes the soft limiter's place (ADR-0348) |
| pico real | true peak | `TruePeakMeter`, `RenderedAudio::truePeak` | The peak of the sound between its samples, as a converter rebuilds it, found four times oversampled (ITU-R BS.1770-4); in dBTP (ADR-0348) |
| sobremuestreo | oversampling | `detail::Oversampler` | Running a shaper at 2x, 4x or 8x the rate, so that the harmonics it makes above the Nyquist frequency are filtered off instead of folding back as aliasing (ADR-0344) |
| banda | band | `EqBand` | One filter of an equaliser: a shape (bell, low or high shelf, low or high cut, notch), a frequency, a gain, a Q and, for a cut, a slope of 12 to 48 dB per octave; counted from 0 (ADR-0341) |
| compresor | compressor | `EffectKind::Compressor` | An effect that turns the sound down by a ratio once it goes over a threshold, softly through its knee, after an attack and until a release; at a ratio of infinity, a limiter (ADR-0343) |
| reducción de ganancia | gain reduction | `EffectChain::gainReduction()` | How many dB a compressor takes off the sound; the most of its last block, for the meters (ADR-0343) |
| punto de medida | meter point | `MeterPoint` | A place in the song a meter reads: the master, a bus, a track, around an effect of a chain (ADR-0424), or in a rig its input, its output or around a block (ADR-0448) |
| recortes (de un rig) | rig clips | `RigClips`, `BlockClips` | The samples above full scale at a rig's input, in what each block gives and before each capture, counted until reset (ADR-0448) |
| central de medidores | meter hub | `MeterHub` | The window's one reader of the player's meters: one meter a point however many displays show it, read 30 times a second only while a display shows and the song plays or a tail sounds (ADR-0413) |
| carácter (del compresor) | character | `CompressorCharacter` | How a compressor works: clean, glue, punch or opto, each its own curve and timing (ADR-0343) |
| latencia (de un efecto) | latency | `EffectChain::latency()` | The frames by which an effect delays the sound it gives back: a lookahead, an oversampling filter (ADR-0343) |
| cadena de efectos | chain | `Song::effects(ChainPlace)`, `EffectChain` | The effects a track's sound goes through before its fader, or a bus's or the master's, in order; at most 16 (ADR-0340) |
| bus (de envío) | bus | `Bus::Reverb`, `Bus::Delay` | Where every track sends part of itself, after its fader and pan, to go through one chain and come back into the mix at unity (ADR-0340) |
| envío | send | `TrackSends` | How much of a track goes to the reverb or delay bus, 0 to 1; the gain is the level squared (ADR-0340) |
| máster | master | `Bus::Master` | The chain on the whole mix, before the soft limiter; the metronome's clicks go past it (ADR-0340) |
| rig incluido | built-in rig | `BuiltinRig` | One of the six rigs that come with the program (clean, crunch, lead, metal, bass, acoustic), each with four macros (gain, tone, ambience, level) and a snapshot or two; `rig-load <track> builtin:<name>` copies one into a track, `rig-replace` puts one in place of a track's rig keeping its identifier, and each carries a style tag (clean, crunch, lead, metal, bass, acoustic) and a gain tag (low, medium, high) for the rig browser (ADR-0437, ADR-0441) |
| gabinete incluido | built-in cabinet | `BuiltinCabinet` | One of the impulse responses that come with the program, seven designed (1x12, 2x12, 4x12 closed and open, a bass 4x10) and thirteen measured; a song names it by `"builtin"` and does not carry its bytes (ADR-0436, ADR-0521) |
| captura incluida | built-in capture | `BuiltinCapture` | One of the captures of amplifiers and pedals that come with the program, a file beside it; a song names it by `"builtin"` as it does a built-in cabinet (ADR-0521) |
| macro (de un efecto) | effect macro | `core::Macro` | One of up to four knobs on an effect's card that move several of its parameters together, each within a range its kind's table gives; keeps no value, its position is read from its lead parameter (ADR-0417) |
| cara (de un efecto) | face | `EffectFace.qml` | What an effect shows without its full view: its drawing and the controls that fit, in the chain and the inspector, or its macros on a rig's card (ADR-0413, ADR-0484) |
| disposición de los paneles | panel layout | `PanelLayout` | Where each panel docks, which one each edge shows and which are in a window of their own (ADR-0421) |
| borde (donde se acopla un panel) | edge | `PanelPlace` | The left, the right or the bottom of the score: its panels in order, showing one at a time or none (ADR-0421) |
| ventana propia | window of its own | `PanelWindow`, `PanelEntry::detached` | A panel taken out of the main window; closed, it goes back to its edge, hidden (ADR-0421) |
| raíl | rail | `PanelRail.qml` | The strip at the left or the right of the window with a button for each panel docked at that edge (ADR-0421) |
| macro (de un rig) | rig macro | `RigMacro`, `Rig::macros` | A named control, 0 to 1, in one of 8 slots of a rig, driving up to 8 parameters of its blocks each through a range (a larger `from` inverts it); a parameter it drives takes its value from the macro alone. Lanes, snapshots and a MIDI pedal move the macro (ADR-0434) |
| instantánea (de un rig) | snapshot | `RigSnapshot`, `Rig::snapshots` | A named set of only what differs from the rig as it stands (values of parameters and of macros, blocks switched on or off, never the files a block plays), in one of 8 slots of a rig; played by a rig change, its values gliding over 256 frames and its switches crossfading over 64, nothing reset (ADR-0434) |
| cambio de rig | rig change | `RigChange`, `Track::rigChanges()` | A track changing to another of its rigs, or to another snapshot of its rig (the light case, drawn lighter), at a place in the song: named above its first staff by the rig's name and its snapshot's, the sound moving over in 64 frames while the rig before rings on (ADR-0410, ADR-0432) |
| vista rápida (de un rig) | quick view | (planned, ADR-0441) | A rig as a strip in a fixed order (input, pedals, amp, cabinet, after the amp) with its main knobs, macros and snapshots: what the Rig tab opens with |
| tablero (de un rig) | board | `RigBlock::at`, `BoardCell` (the view planned, ADR-0441) | The same rig as blocks on a grid of cells joined by visible cables, opened by "Edit rig"; where a block stands on it never changes the sound |
| escucha previa (de un rig) | audition | (planned, ADR-0441) | Another rig, or another snapshot, heard on a track in place of the song's, with the song unchanged and nothing to undo |
| captura (de un amplificador) | capture | `EffectKind::Capture`, `audio::Capture` | A small neural network that copies what an amplifier or pedal at fixed settings does to a guitar's signal, read from a `.nam` file (ADR-0212, ADR-0410) |
| respuesta al impulso | impulse response | `AssetKind::ImpulseResponse` | What a cabinet and its microphone answer to one click, as a WAV file; convolving a sound with it gives that cabinet's sound (ADR-0410) |
| fin de la mezcla | end of the mix | `detail::Buses`, `open()`, `end()` | What follows a block's tracks, the same in playback and an export: the buses they send to and what comes back, the master's chain, the clicks delayed with it, the guard at full scale (ADR-0387) |
| anulado (efecto) | bypassed | `Effect::bypassed` | An effect kept in its chain that leaves the sound as it comes; flipped while playing, it crossfades over 64 frames (ADR-0340) |
