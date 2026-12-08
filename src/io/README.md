# ghostnote_io

File formats: reading and writing songs. Everything here converts between bytes
and the `ghostnote_core` model; nothing is stored in this module.

| Header | What it gives you |
|---|---|
| `result.hpp` | `FormatError` (why a file could not be read), `ImportResult` (a song plus the warnings of what a foreign format had that the model cannot hold) and `ExportResult` (a file's content plus the warnings of what the format cannot hold). |
| `guitar_pro.hpp` | Guitar Pro files (ADR-0010): `importGuitarPro()`/`importGuitarProFile()` read Guitar Pro 7-8 (`.gp`), 6 (`.gpx`) and 3-5 (`.gp5`, `.gp4`, `.gp3`) with tunings (not the default one Guitar Pro gives flutes, pianos and other instruments it shows without tablature), capo, fret positions, staves, voices and techniques; `importGpif()` reads the GPIF score inside Guitar Pro 6-8 files. A Guitar Pro 3-5 keyboard whose notes reach into both clefs gets a grand staff split at middle C (ADR-0075). A Guitar Pro 6 drum note that names an element of the program's kit and a variation sounds that piece's General MIDI key (ADR-0177). A Guitar Pro 6 note of an instrument without strings, which names its pitch class and octave (`Tone`, `Octave`) rather than a MIDI number, keeps that pitch, spelled with the accidental it is written with or else in the key. A Guitar Pro 6-8 arpeggio becomes a strum: rolled upwards, it sounds from the lowest note as a downstroke does (ADR-0025), and keyboards draw it as an arpeggio line (ADR-0076). Guitar Pro 6-8 hairpins are kept on their beats (ADR-0078). Grace notes, as Guitar Pro 6-8 beats or as Guitar Pro 3-5 notes' effects, become the graces of the beat they lead into (ADR-0079). Chord names and diagrams, per beat in Guitar Pro 3-5 and from a staff's (or a Guitar Pro 6 track's) diagram collection in 6-8, become the beats' chord symbols, the beats that name one diagram sharing one symbol (ADR-0080). Beat texts become the beats' text (ADR-0081). Tenuto flags become the notes' tenuto (ADR-0088). The fingers of both hands of a Guitar Pro note become its fingering and plucking finger: numbers from the thumb in Guitar Pro 3-5, the letters P, I, M, A and C of `LeftFingering` and `RightFingering` in 6-8 (ADR-0093). A beat's `Ottavia` becomes its octave line (ADR-0089), and a Guitar Pro 7-8 beat a slur leaves (`Legato` origin) is slurred to the next (ADR-0086). A Guitar Pro 7-8 master bar's fermatas, each at an offset in quarter notes, hold the beats of every track that start there, or that hold the offset when none starts there (ADR-0276). A Guitar Pro 6-8 beat's whammy bar, a `<Whammy>` in 7-8 and `WhammyBar` properties in 6, becomes its whammy bar, and its vibrato with the bar the vibrato of its notes; a bend or whammy bar point whose offset Guitar Pro leaves out is at its default, the middle half-way (ADR-0275). Trills keep their other note, and their speed from Guitar Pro 3-5 (ADR-0090). A Guitar Pro 6-8 note's `Ornament` becomes its mordent or turn (ADR-0091). Lyrics become the beats' syllables: those Guitar Pro 7-8 dispatched to the beats, or the lines of text placed on the track's first staff (ADR-0084). A Guitar Pro 6-8 bar whose clef differs from the bar before changes the staff's clef, in the staff's octave (ADR-0087). A Guitar Pro 6-8 simile mark makes the bar a measure repeat of the bar or two bars before, dropping the rest it holds (ADR-0102). Large GPIF scores are read one staff per thread. What the reader still drops, each with its warning or its reason, is listed in ADR-0277. |
| `midi.hpp` | Standard MIDI Files (ADR-0009): `importMidi()`/`importMidiFile()` infer notation (rhythm grids per beat, exact for files from notation programs and fitted for played music; voices, ties, tuplets, spelling in the key; velocities as dynamics, played ones as a dynamic per measure with accents and ghost notes, ADR-0045; Lyric events on the notes they start with, and the words, title and artist of karaoke .kar files, ADR-0084; a guitar sent a channel a string, as MIDI guitars send it, as one fretted track with each note on its channel's string, the tuning found from the notes or named by a "tuning:" text event, ADR-0257); `exportMidi()`/`exportMidiFile()` write a format 1 file from the song's sounding notes, with repeats and jumps written as played (ADR-0083) and a Lyric event per syllable, each pass of a repeat singing its verse (ADR-0084); with `MidiOptions::stringChannels`, a fretted track's strings each on a channel of its own while MIDI's channels hold them, its tuning and capo named in a text event, and its bends, slides, vibrato and whammy bar written as each string's pitch bend over a range of 24 semitones, following the line playback sounds (`core::pitchLine`, ADR-0258). The sustain pedal is controller 64 both ways: imported, it goes on the beats it holds of the lowest staff with notes, a pedal lifted and pressed again around a beat becoming a change there (ADR-0092). |
| `musicxml.hpp` | MusicXML import (ADR-0007): `importMusicXml()` for text, `importMusicXmlBytes()` for text or compressed `.mxl`, `importMusicXmlFile()`. MusicXML export (ADR-0008): `exportMusicXml()` gives the text or, with `compressed`, an `.mxl` archive; `exportMusicXmlFile()` picks by extension and writes atomically. Wedges are hairpins both ways (ADR-0078). Grace notes go both ways: slashed ones before the beat, the others on it (ADR-0079). Chord symbols are `<harmony>` both ways, their names spelt as root, kind and bass and their diagrams as frames (ADR-0080). A direction's words are the text of the beat they start on, and a beat's text is written as words above its staff (ADR-0081). A chord symbol or words between beats split the beat sounding across them into tied beats so that they have one to go on, and over a measure rest written as one they write it out as a rest (ADR-0096). Lyrics are `<lyric>`s both ways: a verse per number, the syllabic worked out from the hyphens, extenders kept (ADR-0084). Fermatas on notes and rests are the beats' both ways, short, normal or long by their shape (ADR-0085). Tenuto marks go both ways, `<detached-legato>` read as tenuto and staccato (ADR-0088). Staccatissimo marks go both ways (ADR-0094). Breath marks and caesuras go both ways as the break after their beat (ADR-0095). Octave shifts of one and two octaves become the octave lines of the beats under them on every voice of their staff, and are written back once per staff (ADR-0089). Trill marks go both ways, to the next step of the key unless an accidental mark says otherwise, the wavy line after one being the trill's (ADR-0090). Mordents, inverted (upper) mordents, turns and inverted turns go both ways (ADR-0091). Fingerings and plucking fingers go both ways, a fingering read by the part's kind of instrument; a second fingering of a note warns (ADR-0093). Pedal marks become the sustain pedal of the beats under them on every voice of their staff, and are written back once per staff as "Ped." and a line; sostenuto marks warn (ADR-0092). Slurs go both ways: the beats from a slur's start to the one before its stop are slurred to the next, and each run of them is written as a slur numbered by staff and voice (ADR-0086). Clef changes go both ways as `<clef>` in a measure's `<attributes>`; one in the middle of a measure moves to the start of the next (ADR-0087). Tuning changes go both ways as `<staff-tuning>` in a later measure's `<staff-details>`, and the frets after one are read under it; one after a measure's notes starts the next measure (with a warning when notes of its staff follow it), and one with another number of strings, or a capo change, is dropped with a warning (ADR-0201). The notes and keys after a `<transpose>` that changes the part's transposition sound by the new one, while the track stays written in its first, with a warning (ADR-0278). Measure repeats go both ways as `<measure-repeat>` runs in a measure's `<measure-style>`: the music written out under the sign is dropped on reading and written out from the measures repeated on writing; repeats of more than two measures, and signs that do not count, warn (ADR-0102). The song's and the tracks' stored system and page breaks are not written, and warn (ADR-0152). Large documents are read and written one part per thread; a file is read part by part, each part parsed on its own and freed once read (ADR-0239). What the reader still drops, each with its warning or its reason, is listed in ADR-0279. |
| `native_format.hpp` | The native `.ghost` format (ADR-0006): `saveNative()`/`loadNative()` for files (atomic save), `encodeNative()`/`decodeNative()` for the zip bytes, `songToJson()`/`songFromJson()` for the `song.json` inside. `openNative()`, `readNative()` and `readSongJson()` read the same with a warning when a newer Ghostnote saved the song, since saving it here leaves out what that version added (ADR-0139). Beats that name equal chord symbols share one once read (ADR-0080). A staff's `"clefs"` lists the measures that change its clef (ADR-0087), its `"tunings"` those after the first that retune its strings, as many as the staff's tuning has (ADR-0201), its `"repeats"` the measure repeats (ADR-0102). A note's `"trill"` keeps its semitones and speed (ADR-0090), its `"ornament"` a mordent or a turn (ADR-0091), its `"fingering"` and `"pluck"` the fingers that play and pluck it (ADR-0093), and its `"velocity"` a custom per-note velocity offset or override (`{"mode":"offset"|"value","value":N}`, left out in `dynamic` mode, ADR-0303). A beat's `"pedal"` keeps the sustain pedal down or changed under it (ADR-0092), its `"breath"` a breath mark or a caesura after it (ADR-0095). The song and each track keep their measure layouts as `"layout"`, the measures whose break or spacing is not the default (`{"measure":12,"break":"system"}`), and write nothing for a scope that holds none, so a song without them is written as before (ADR-0152). A beat's `"room"` is the room before its column in staff spaces, a multiple of 0.25 from -2 to 10, left out at 0 (ADR-0152). The song's `"layoutSettings"` holds the layout settings that are not the default, and is left out when none is (ADR-0153). Errors come back as `FormatError` with the JSON path of the problem. |
| `text_tab.hpp` | Text tablature import (ADR-0209): `importTextTab()` for text, `importTextTabFile()` for a `.txt` file, in one pass over the lines. Staves are found among the prose as runs of four to eight lines of dashes and frets; the letters at their start (or a "Tuning:" line, or standard tuning, said) give the tuning, a "Capo" line the capo; staves with another tuning are another track. Bar lines make the measures, `|*` and `*|` the repeats, "x2" after a bar line the times played. Techniques as text tabs write them: `h`, `p`, `b` and `r`, `/`, `\` and `s`, `~`, `x`, `<12>` and `[12]` harmonics, `(5)` ghost notes, `t`, and "PM" or "let ring" over the staff. The rhythm comes from a rhythm line (`q e s`, `W H Q E S`) or is guessed from the spacing against the time signature written above (or 4/4), and chord names over the staff become chord symbols. ADR-0254 adds lyrics under the staff (each syllable on the note above it), triplets shown by the spacing, the time signature a rhythm line adds up to when none is written, pre-bends `(7)b9`, techniques written against a bar line (`5h\|7`, `7b\|9`: each string is read once across its staff), and runs of nine lines or more parted into staves that sound together (a guitar over a bass). Every guess is a warning; a text with no staff is an error. `TextTabOptions` tell it instead (ADR-0256): tunings for the staves with as many strings, a time signature for every measure, and the columns a beat takes, which places the notes by their columns. |
| `compression.hpp` | `zlibCompress()` and `zlibDecompress()` (with a size limit): zlib streams through miniz, for the PDF writer's streams (ADR-0074). |
| `open.hpp` | `openFile()`: any file Ghostnote reads, chosen by its extension in any case (`.ghost`, Guitar Pro, MusicXML, MIDI, text tablature as `.txt`); `openExtensions()` lists them. The CLI and the app open files through it. |

The `.ghost` file is a zip archive with a `mimetype` entry and a `song.json`
that uses the model's names and text forms (`"8."`, `"F#3"`, `"6/8"`) and omits
defaults; enumerations are written by their names in `ghostnote_core`
(`core::nameOf()`, `names.hpp`), and a header's signs as the flags `core::kSignFlags` lists (`signField()`), so renaming one there changes the format. Unzip a song to read or diff it. Any model change needs a matching
change here and in the round-trip test (`tests/io/test_native_format.cpp`).
yyjson reads `song.json`; it is written as the song is walked, in yyjson's compact
form, with no tree of values in memory (ADR-0147).

Every importer reads each track's starting volume, pan and, where the format
has them, mute and solo into its `TrackMix`; MIDI and MusicXML export write the
volume and pan back (ADR-0020). Guitar Pro's later volume and pan (GP6-8
automations, GP3-5 mix tables), MIDI's (controllers 7 and 10 after a
channel's first note) and MusicXML's (a `<sound>` setting a MIDI instrument's
volume or pan after the part's start) become the track's mix changes, which
the native format keeps under `"mixChanges"`, its program changes apart under
`"programChanges"` so that an older reader skips them (ADR-0208) (and the song's named loops under
`"loops"`, ADR-0197, which no other format has a place for), MIDI export writes back as those
controllers and MusicXML export as such `<sound>`s (ADR-0191). A GP3-5 table
that takes some beats is a gradual change from the value before it, reached
that many of the voice's beats later (ADR-0194). A GP3-5 table's instrument and
a GP6-8 Sound automation after the start, which names one of the track's
sounds by path, name and role, are the track's sound changes, at once; one
that keeps the program is none, and a drum track's are dropped with a warning
(ADR-0208). So are a MIDI channel's programs after its first note (the last
before it is the instrument's) and a MusicXML `<sound>`'s MIDI program after
the part's start; MIDI export writes them back as program changes and
MusicXML export as such `<sound>`s, warning of one at the very start, which
reads back as the instrument's.

Signs and jumps (ADR-0049) come from Guitar Pro's directions (`src/gp_directions.hpp`
maps all nineteen for both Guitar Pro readers) and from MusicXML's `<sound>`
attributes, `<segno/>` and `<coda/>` glyphs and navigation texts; MusicXML export
writes them back. Sections (ADR-0062) come from Guitar Pro's markers and
section marks, MusicXML's rehearsal marks and MIDI markers; both exports write
them back. Double barlines (ADR-0103) come from Guitar Pro 3-8 and from
MusicXML's `light-light` barlines, and MusicXML export writes back those that
show; the native format keeps a header's `"doubleBar"`. The triplet feel
(ADR-0104) comes from Guitar Pro 3-8 and from MusicXML's `<swing>`, which
MusicXML export writes where it changes; the native format keeps a header's
`"tripletFeel"`, and MIDI export plays it, swinging notes, syllables, the
pedal and mix changes alike through `core::playedOffset()`.

Importers are tested against the self-made corpus in `tests/corpus/`
(`SOURCES.md` lists every file).
`src/archive.hpp` holds the zip and file helpers (including atomic writes,
which put the data on the disk before the rename and let one writer at a time
hold a file's temporary copy, even across processes (ADR-0291), `readFile()`
refusing non-regular or oversized files, and
`writeZip()`, which
writes an archive straight into the bytes it returns and packs an entry given
in pieces without joining them, while `ZipReader` inflates entries into growing
buffers within their limits)
the formats share, `src/import_budget.hpp` the shared import limits every
reader checks before allocating or expanding a song (tracks, staves, measures,
their product, beats, graces, bend points, notes, file size and archive
bytes, failing with a `FormatError` that names the exceeded limit), `src/key_index.hpp` the lazy keyed index (linear up to 8 entries with no hash-table allocations, open-addressed above that), `src/chord_pool.hpp` the hash-indexed shared chord pool, `src/utf8.hpp` shared RFC 3629 UTF-8 validation and sanitization, `src/import_finish.hpp` the end every reader goes through once (ADR-0360): the song held to the invariants of `src/song_invariants.hpp`, so any imported song can save to `.ghost` and reopen cleanly, and what the parsing throws turned into a `FormatError` named after the format by one rule (`std::bad_alloc` thrown again; no reader names the path), `src/warnings.hpp` the warning list (keyed by part and message, with measure, line or track locations and a cap of 1,000 entries) and what the exporters say of the layout adjustments they leave out, `src/mix_settling.hpp` the step every importer ends a track's mix changes with (core settles what the file gave, ADR-0297), and
`src/musicxml_shared.hpp` the MusicXML vocabulary both directions use, `src/musicxml_parts.hpp`
where a MusicXML text keeps its parts; `src/smf.hpp`
reads and writes Standard MIDI File chunks and events, and `src/midi_shared.hpp`
holds what the MIDI reader and writer agree on. Every exporter is tested by
importing its output back (`tests/io/test_musicxml_export.cpp`, `tests/io/test_midi.cpp`).

MusicXML marks (articulations, ornaments, pick strokes, tremolo strokes and
dynamics) are one table per kind in `src/musicxml_shared.hpp`, from element
name to model value: the writer writes from it and the reader reads with it.
What only the reader accepts sits beside the tables (`<spiccato/>` and
`<detached-legato/>` as aliases, `<pppp/>` as ppp). A new mark goes in its
table, and `tests/io/test_musicxml_marks.cpp` checks that every mark comes back.

- **May depend on:** `ghostnote_core`, the standard library, yyjson, miniz and
  pugixml (private: they never appear in public headers).
- **Must not include:** Qt, JUCE.

Public headers live in `include/ghostnote/io/`, sources in `src/`, tests in
`tests/io/`.
