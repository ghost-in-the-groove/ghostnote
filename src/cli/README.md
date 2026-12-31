# ghostnote-cli

Headless command-line front end (ADR-0003). Tests and CI cannot hear audio or
look at a score, so every capability must be observable from here:

```text
ghostnote-cli [--json] version                         # with --json, the commit it was built from too
ghostnote-cli mcp                # relay standard input and output to the running window
                                 # the window supplies GHOSTNOTE_MCP_SOCKET and GHOSTNOTE_MCP_TOKEN
                                 # outside tools use the private discovery file while enabled
ghostnote-cli mcp --in SONG [--out FILE.ghost] [--requests FILE]
                                 # JSON-RPC on stdin or a recording, one JSON reply per line
                                 # edits stay in memory until file/save, which needs --out
ghostnote-cli [--json] chat-replay FILE [--loop] [--session ID] [--context TEXT] [--prompt TEXT] [--allow | --cancel]
                                 # recorded ACP replies, one JSON object per line, up to 8 MiB
                                 # print the requests and events, with a dummy relay token
                                 # deny by default, allow once or stop at the first request
ghostnote-cli [--json] update-check --releases FILE [--main FILE] [--main-link LINK]
                                 [--build-version V] [--build-commit SHA] [--build-time T]
                                 # what a check for a newer Ghostnote finds in GitHub's
                                 # answers saved in files (ADR-0192); no network
ghostnote-cli [--json] render-tone --out tone.wav [--frequency 440] [--seconds 1] [--sample-rate 48000] [--force]
ghostnote-cli [--json] devices                         # outputs and inputs
ghostnote-cli [--json] midi-inputs                     # the MIDI inputs connected
ghostnote-cli [--json] pedal [--map ACTION=TRIGGER]... [--macro SLOT=SOURCE]... (--messages "B0 40 7F"... | --listen SECONDS [--input ID])
ghostnote-cli [--json] tone [--frequency 440] [--seconds 1] [--device "TYPE / NAME"] [--buffer 256]
ghostnote-cli [--json] tune <FILE.wav/.flac> [--a4 440] [--tuning guitar]   # the tuner's reading of a recording
ghostnote-cli [--json] listen [--seconds 5] [--a4 440] [--tuning guitar] # tune from the default input
ghostnote-cli [--json] pitch <PITCH|MIDI> [--flats] [--a4 440]
ghostnote-cli [--json] fret --string N --fret N [--tuning guitar] [--capo 0] [--flats]
ghostnote-cli [--json] positions <PITCH> [--tuning guitar] [--capo 0] [--max-fret 30]
ghostnote-cli [--json] tunings
ghostnote-cli [--json] instruments                     # presets a track starts from, the drum kit's pieces
ghostnote-cli [--json] keys                            # every key, as --key and the key step take them
ghostnote-cli [--json] effects [FILE]                  # the kinds of mixing effects, or a song's chains and sends
ghostnote-cli [--json] rigs FILE [--costs FILE] [--rate HZ] [--budget PERCENT] [--clips] [--measure]  # a song's rigs: blocks, cables, costs, captures' sizes
ghostnote-cli [--json] rigs --library FOLDER [--search WORDS] [--style S] [--gain G] [--favourites] [--recent]
                 [--add RIGFILE] [--rename FILE NAME] [--tags FILE STYLE GAIN] [--favourite FILE]
                 [--unfavourite FILE] [--use FILE] [--remove FILE]  # the player's own rig files, their index, filters and edits (ADR-0441)
ghostnote-cli [--json] rig-probe FILE --costs FILE [--rate HZ] [--again]  # time the heavy blocks on this machine
ghostnote-cli [--json] rig-save FILE TRACK RIG OUT [--force]  # one rig and its files as a rig file
ghostnote-cli [--json] presets [--kind K] [--chains] [--search WORDS] [--folder DIR] [--remove FILE]  # Ghostnote's presets and the player's (ADR-0457)
ghostnote-cli [--json] preset-save FILE CHAIN [EFFECT] --name N [--tags T] (--folder DIR [--replace FILE] | --out PATH [--force])  # an effect or a chain as a preset
ghostnote-cli [--json] meters FILE [--at master|reverb|delay|<track>[:before|after:<id>]|<track>:rig:<rig>:in|out|before:<block>|after:<block>]... [--from S] [--length S] [--every S] [--block N] [--timeline] [--spectrum]
ghostnote-cli [--json] eq-curve FILE AT ID [--points 31]  # an equaliser's response as its view draws it
ghostnote-cli [--json] compressor-curve FILE AT ID [--points 13]  # a compressor's transfer curve as its view draws it
ghostnote-cli [--json] transient-curve FILE AT ID [--points 41]  # a transient shaper's response as its view draws it
ghostnote-cli [--json] saturation-curve FILE AT ID [--band mid] [--points 13] [--level -12]  # a saturation's curve and harmonics as its view draws them
ghostnote-cli [--json] reverb-decay FILE AT ID [--points 13] [--measure 0]  # a reverb's decay by frequency as its view draws it
ghostnote-cli [--json] delay-repeats FILE AT ID [--measure 0]  # a delay's repeats as its view draws them
ghostnote-cli [--json] key <KEY>                       # e.g. "D major", "Bb minor"
ghostnote-cli [--json] spell <MIDI> [--key "C major"]
ghostnote-cli [--json] meter <N/D> [--bpm 120] [--beat-unit quarter|dotted-quarter|eighth|...]
ghostnote-cli [--json] rests <N/D> <DURATION>...      # e.g. rests 6/8 8 -> 8 8 4.
ghostnote-cli [--json] chord (<NAME> [--search [--tuning T] [--capo N] [--max-fret N] [--preset P] [--min-fret N] [--max-span N] [--max-fingers N] [--from N] [--page-size N] [--max-nodes N] [--max-candidates N] [--song FILE [--track N] [--staff N] [--measure N] [--beat N] [--voice N]] [--rank easy|minimal-movement|balanced] [--prev-shape SHAPE] [--next-shape SHAPE]] | --vocabulary | --library FILE | --song FILE [--track N] [--staff N] [--measure N] [--max-fret N] | --identify (--notes PITCH... | --song FILE [--track N] [--staff N] [--measure N] [--to-measure N] [--beat N] [--voice N] [--combine-voices]) | --shape SHAPE [--tuning T] [--capo N] [--max-fret N] [--song FILE ...] | --keys PITCH_OR_MIDI...)   # chord analysis, bounded shape search, ranking, vocabulary, a chord library file, instrument resolution, identification, or reverse shape lookup
ghostnote-cli [--json] chord-filters [--preset beginner|intermediate|advanced|custom] [--strings N]
                                   [--capo N] [--max-physical-fret N] [--min-fret N] [--max-fret N]
                                   [--max-span N] [--max-fingers N] [--barres allow|require|forbid]
                                   [--open allow|require|forbid] [--muted allow|require|forbid]
                                   [--mute-string N]... [--require-string N]...
                                   [--min-sounding N] [--max-sounding N] [--no-require-bass]
                                   [--no-require-essential] [--inversion N] [--allow-omit N]...
ghostnote-cli [--json] fingering <SHAPE> [--tuning guitar] [--capo 0] [--chord NAME]
                               [--max-span 4] [--max-fingers 4] [--max-fret 24]
                               [--forbid-barre] [--reserve-string N]... [--flats]
ghostnote-cli [--json] new <FILE> [--title T] [--template ID [--library FOLDER_OR_FILE]] [--track PRESET]... [--measures 4] [--time 4/4]
                       [--key "C major"] [--tempo 120] [--force]
                       # a template sets its own music: none of --track, --measures, --time, --key, --tempo with --template
ghostnote-cli [--json] templates [--library FOLDER_OR_FILE]  # list built-in song templates and structures, or a folder's personal ones
ghostnote-cli [--json] dump <FILE>                    # with --json: the whole model
ghostnote-cli [--json] read <FILE> [--measures FIRST LAST] [--tracks T...]  # measures as edit steps
                       [--max-bytes N] [--from N]  # a page and where it starts
ghostnote-cli [--json] find <FILE> [--notes N] [--technique T] [--section NAME] [--sections]
                       [--outline] [--issues] [--measures FIRST LAST] [--tracks T...]
                       [--max-bytes N] [--from N]
ghostnote-cli [--json] lyrics <FILE> [--track N] [--staff N] [--syllables spanish|hyphens]  # the words as lines, a note a syllable
                       [--max-bytes N] [--from N]
ghostnote-cli [--json] import <FILE> [--out FILE.ghost] [--force] [--tuning T]... [--time N/D] [--beat-columns N]  # .musicxml, .xml, .mxl, .mid, .midi, .smf, .kar, .gp, .gpx, .gp5, .gp4, .gp3, .txt
ghostnote-cli [--json] export <FILE.ghost> <OUT> [--force]        # .musicxml, .xml, .mxl, .mid, .midi
                       [--string-channels]  # MIDI: each guitar's strings a channel each (ADR-0258)
                       [--as-it-sounds]     # MIDI: the notes as playback plays them (ADR-0440)
                       [--sfz [TRACKS=]FILE]...  # with --as-it-sounds: the library's keyswitches (ADR-0445)
ghostnote-cli [--json] edit [--in FILE] [--out FILE] [--from FILE]... [--presets DIR]
                       [--changes [--max-bytes N]] <STEP>...   # undoable edits
ghostnote-cli [--json] edit --help [SECTION]       # the steps by section, or one section's forms
ghostnote-cli [--json] app-commands               # the app's commands and the steps that do each
ghostnote-cli [--json] fretting <FILE> [--measures FIRST LAST] [--track T]...
                                 # strings and frets that keep the hand from jumping
ghostnote-cli [--json] font [--metadata FILE] [--glyph NAME | --glyphs]  # the notation font
ghostnote-cli [--json] sound-libraries [--only] [FOLDER...]
ghostnote-cli [--json] sfz FILE.gp7bank  # local bank, only with rights to use it
ghostnote-cli [--json] render-audio SONG --gp-bank guitars=FILE.gp7bank
ghostnote-cli [--json] play SONG --gp-bank basses=FILE.gp7bank
ghostnote-cli [--json] play SONG --gp-auto  # opt in for authorised local banks
ghostnote-cli [--json] render-audio SONG --gp-auto  # gpRoutes and gpSampleBytes in JSON
ghostnote-cli [--json] sequence <FILE> [--notes] [--events] [--speed 100] [--metronome]
                             [--count-in-at SECONDS]
ghostnote-cli [--json] render-audio <FILE> [--out FILE.wav|.flac|.mp3|.ogg] [--sample-rate 48000]
                                 [--tail 2] [--events] [--speed 100] [--metronome]
                                 [--soundfont FILE.sf2] [--sfz [TRACKS=]FILE.sfz]...
                                 [--format wav16|wav24|wav32f|flac16|flac24|mp3|ogg]
                                 [--quality 0.8] [--no-dither]
                                 [--measures FIRST LAST | --loop-named NAME] [--stems]
                                 [--no-master] [--normalize peak|loudness [--target T] [--ceiling C]]
                                 [--audition TRACK builtin:NAME|FILE.ghostrig [--audition-snapshot SLOT]]
                                 [--recording FILE | --no-recording] [--recording-volume V]
                                 [--recording-mute] [--recording-a4 HZ] [--sync-point MEASURE=SECONDS]...
                                 [--force]
ghostnote-cli [--json] play <FILE> [--from 0] [--seconds S] [--speed 100] [--metronome]
                         [--count-in] [--loop FROM TO | --loop-named NAME] [--soundfont FILE.sf2] [--sfz [TRACKS=]FILE.sfz]...
                         [--recording FILE | --no-recording] [--recording-volume V]
                         [--recording-mute] [--recording-a4 HZ] [--sync-point MEASURE=SECONDS]...
                         [--device "TYPE / NAME"]   # as devices lists it; NAME alone for any type
ghostnote-cli [--json] trainer <FILE> (--loop FROM TO | --loop-named NAME) [--speeds 50 100] [--step 5] [--every 1]
                            [--passes N] [--metronome]
                            [--recording FILE | --no-recording] [--recording-volume V]
                            [--recording-mute] [--recording-a4 HZ] [--sync-point MEASURE=SECONDS]...   # the speed trainer, with no device
ghostnote-cli [--json] soundfont <FILE.sf2>                       # a SoundFont's presets
ghostnote-cli [--json] sfz [--no-samples] <FILE.sfz>              # what Ghostnote plays of an SFZ
ghostnote-cli [--json] render <FILE> [--track 0] [--staff 0 | --tracks all|0,2] [--first 0]
                           [--count N] [--view standard|tab|both] [--track-view TRACK=VIEW,...]
                           [--tab-rhythm auto|show|hide] [--track-tab-rhythm TRACK=MODE,...]
                           [--symbols SYMBOL=DRAWING,...] [--played-strokes] [--symbol-colours PALETTE|SYMBOL=COLOUR,...]
                           [--layout line|page|scroll|strips]
                           [--paper a4|letter] [--staff-space 1.75] [--fit-staves] [--margin 15]
                           [--width W] [--strip-height H] [--measures-per-system N] [--no-credits]
                           [--svg OUT] [--pdf OUT] [--force] [--metadata FILE]
                           [--score-style NAME] [--staff-stroke auto|straight|fine|heavy]
                           [--cursor-at SECONDS] [--time-at PAGE X Y]
                           [--symbol-at PAGE X Y] [--note-at PAGE X Y]
                           [--issues] [--marks] [--gaps]
```

`play`, `render-audio` and `trainer` use the score's saved recording by
default when playing or rendering the mix. A native project can reference an audio
file or the Guitar Pro file that contains its recording. `--no-recording` disables the attachment and
`--recording FILE` selects an explicit audio file. Relative recording paths in
native projects are resolved from the project's folder.

`pitch` accepts text (`F#3`, `Bb2`, `Cx4`) or a MIDI number and prints the
spelling, MIDI number and equal-tempered frequency. `chord` analyses a chord
symbol (root, quality, seventh, extensions, added tones, alterations, omissions,
slash bass, inversion, and spelled tones), searches bounded deduplicated shapes
with `--search` (`--preset`, `--min-fret`, `--max-fret`, `--max-span`,
`--max-fingers`, `--from`, `--page-size`, `--max-nodes`, `--max-candidates`;
with `--song` it reads the place the app's chord search reads, `--track`, `--staff`,
`--measure`, `--beat` and `--voice`: it leaves out the strings other voices hold
there and spells from the key signature, and `--json` lists `reservedStrings`),
lists the built-in chord vocabulary with `--vocabulary`, lists a chord library file
as the app keeps it with `--library` (its personal chords, favourite built-ins and the
entries it could not take, ADR-0459), identifies chords from `--notes` or a
`--song` beat or passage with `--identify`, or searches backwards from a
fretboard shape with `--shape` (with optional `--tuning` and `--capo`) or
keyboard keys with `--keys`. `--tuning` takes a preset
name from `tunings` or open strings from the lowest tab line, e.g.
`"D2 A2 D3 G3 B3 E4"`. Durations are written as in `rests`: `4` quarter, `8.`
dotted eighth, `8*3:2` triplet eighth, `breve` double whole note.

Every name a command takes is listed by a command (ADR-0230): `tunings` the
tuning presets, `instruments` the instrument catalogue of `new --track` and
`add-track` (`{"families": [{"id", "name", "presets"}], "instruments": [{"id",
"name", "family", "kind", "program", "writtenOffset", "staves", "clefs",
"tuning", "strings", "aliases"}]}`, the drum kit with its `"drums"`, `{"key",
"name"}`, the keys the `drum` step takes), `keys` every key (`{"keys": [{"name", "fifths"}]}`),
`font --glyphs` the SMuFL names `--glyph` takes, `devices` and `midi-inputs`
what `--device` and `--input` take, `effects` the kinds of mixing effects and
each parameter's unit, range and default (`{"kinds": [{"kind", "parameters":
[{"name", "unit", "min", "max", "default"}]}]}`, ADR-0340; a choice gives its
`"choices"` and its default by name, and the parameters a kind repeats, the
eq's 24 bands, come once under `"repeated": {"prefix", "count", "parameters"}`,
named `band<n>-shape` and so on, ADR-0341); `edit --help`
spells the words each step takes (`strum <down|up|none>`), and a step whose
names are listed elsewhere says where when it fails.

`effects FILE` lists a song's mixing effects (ADR-0340): each track that has
a chain or sends, its effects numbered in the order the sound goes through
them with the values not at their defaults, then the reverb bus's, the delay
bus's and the master's chains. With `--json`: `{"tracks": [{"track", "name",
"effects": [{"id", "kind", "bypassed", "values": {name: value}}], "sends":
{"reverb", "delay", "changes": [{"measure", "offset", "send", "value",
"gradual"}]}}], "buses": {"reverb", "delay", "master"}}` (a track's sends
that move during the song, ADR-0456, under `"changes"` and in text as
`send change:` lines; measures count from 0 in both), every value
by name, a choice by its name, each effect's `"id"` the one it keeps in its
chain when it moves or another is removed (ADR-0415; the steps still name an
effect by its place); an eq's bands that are not at their defaults
come under `"bands": [{"band", "shape", "frequency", "gain", "q", "slope",
"bypass"}]` (in text, `band0 shape bell, frequency 300 Hz, ...`). A
compressor's ratio of infinity, a limiter's, is `inf` in the steps, the
listings and `--json` (ADR-0343).

`presets` lists the preset files (ADR-0457): Ghostnote's own, an effect's or a
whole chain's, after the named values of each kind's code presets (ADR-0430),
and with `--folder DIR` the player's files there, a file that cannot be read
with its problem. `--kind K` keeps one kind's, `--chains` the chains',
`--search W` those whose name, id or a tag has the word; `--remove FILE`
deletes a file of the `--folder` first. With `--json`: `{"total", "shown",
"presets": [{"source": "ghostnote"|"player", "id"|"file", "name",
"kind"|"chain": [kinds], "tags", "problem"}]}`. `preset-save FILE CHAIN
[EFFECT] --name N [--tags "a, b"]` saves effect `EFFECT` of a chain, or the
whole chain, as a preset: into `--folder DIR` under a name made from the
preset's (`--replace FILE` writes over one), or to `--out PATH`; with `--json`
`{"saved", "name", "kind"|"effects"}`.

`meters FILE` plays the song as the app does, through the player, and meters
its master (after the master's chain, before the clicks and the last guard),
its reverb or delay bus (what each returns) or a track (after its chain,
before its fader) through the same rings the app's meters read (ADR-0386):
the audio thread copies a point's frames only while a meter reads it, and the
meter works the readings out on its own thread every `--every` seconds of
sound (0.05, as a display would). It reports the integrated loudness, the
loudest momentary (400 ms) and short-term (3 s) loudness, the sample peak and
the true peak, the stereo correlation of the last 400 ms, how many frames it
measured and how many it missed, read too late for the ring (about 170 ms:
`--every 1` misses most of each second, on purpose), and the most each effect
of the point's chain took off, band by band for multiband dynamics
(ADR-0389). A point inside a chain is the chain's name, then `:before:` or
`:after:` and an effect's identifier as `effects` lists it (ADR-0424):
`--at 0:before:3` meters what reaches effect 3 of track 0's chain,
`--at 0:after:3` what leaves it, as the equaliser's view shows its spectra;
the effect is followed by its identifier when the chain is reordered.
A point in a rig is the track's number, `:rig:`, the rig's identifier and a
place in it (ADR-0448): `--at 0:rig:1:in` its input after the trim, `:out` its
output, `:before:3` and `:after:3` around its block 3, on any of its paths, the
identifiers as `rigs` lists them. Its output says what each block took off,
with their identifiers in `"blocks"`.
`--spectrum` adds the mean spectrum in third
octaves, `--timeline` every read's readings. With `--json`: `{"file", "from",
"length", "rate", "every", "reads", "meters": [{"at", "integrated",
"momentaryMax", "shortTermMax", "peak", "truePeak", "correlation", "frames",
"missed", "gainReduction": [dB...], "blocks": [id...], "bandReduction": [[dB...]...], "spectrum": [{"hz", "db"}]}],
"timeline": [{"seconds", "meters": [{"at", "momentary", "shortTerm",
"integrated", "peak", "leftPeak", "rightPeak", "truePeak", "correlation"}]}]}`, a level null where
there is nothing to measure. The master's integrated loudness is the one
`render-audio` reports for the same song (below the soft limiter's knee).

`compressor-curve FILE AT ID` works out what the compressor `ID` of the chain
`AT` does to a steady level, as the app's view draws it (ADR-0442): at `--points`
levels from -60 dB to 0 dB (13, every 5 dB), the level out and what the curve
takes off, with the knee its character gives and the makeup (auto makeup
included), the mix blended in. With `--json`: `{"file", "at", "effect",
"threshold", "knee", "range", "makeup", "curve": [{"in", "out", "reduction"}]}`.

`transient-curve FILE AT ID` works out what the transient shaper `ID` of the
chain `AT` asks for, as the app's view draws its response (ADR-0449): the gain
in dB at `--points` differences of its fast follower over its slow one, from
-10 dB to +10 dB (41), nothing within the dead zone, the attack's value from
where it is all the way in up, the sustain's from where it is down. With
`--json`: `{"file", "at", "effect", "attack", "sustain", "deadZone",
"attackFull", "sustainFull", "curve": [{"difference", "gain"}]}`.

`saturation-curve FILE AT ID` works out what the saturation `ID` of the chain
`AT` does to a steady sample, as the app's view draws it (ADR-0444): the
shaper's output at `--points` inputs from -1 to 1 (13), with the band's style,
drive, knee (the input in dB where the gain into the curve is 1), makeup and
mix, and the harmonics of a sine at `--level` dB (-12): the first eight, the
fundamental first, in dB full scale. `--band low|mid|high` picks the band
(`mid`, the default, is the whole sound while the saturation has one band);
`heard` says whether the band is left out by a mute or a solo and `filtered`
whether more than the curve shapes the sound (a tone, the cuts, the dynamics
or a style's filters, which are not on the curve). With `--json`: `{"file",
"at", "effect", "band", "bands", "heard", "filtered", "style", "drive",
"knee", "makeup", "mix", "output", "curve": [{"in", "out"}], "level",
"harmonics": [{"n", "level"}]}`.

`reverb-decay FILE AT ID` works out the seconds the reverb `ID` of the chain `AT`
takes to fall 60 dB at `--points` frequencies from 20 Hz to 20 kHz (13), as the
app's view draws them (ADR-0446): the processor's own design, with the decays
and crossovers that make it, and the pre-delay at the tempo of `--measure` (0; a
measure the song does not have is refused).
With `--json`: `{"file", "at", "effect", "type", "space", "decay", "lowDecay",
"highDecay", "lowCrossover", "highCrossover", "preDelay", "sampleRate",
"curve": [{"hz", "seconds"}], "bands": [{"hz", "seconds"}]}`, the bands the
tail's three lines are for (100 Hz, 1 kHz, 8 kHz).

`delay-repeats FILE AT ID` lists the repeats of the delay `ID` of the chain `AT`
that a sound in the middle comes out with, at the tempo of `--measure` (0; a
measure the song does not have is refused), as
the view draws them (ADR-0446): when each comes, its level in dB, what the cuts
have taken from the highs (8 kHz) and the lows (100 Hz) of it, and its side in
ping-pong; the list ends 60 dB under the first or at 32. With `--json`:
`{"file", "at", "effect", "measure", "time", "feedback", "mode", "lowCut",
"highCut", "repeats": [{"n", "seconds", "level", "highs", "lows", "side"}]}`.

`eq-curve FILE AT ID` works out the response of the equaliser `ID` of the
chain `AT` (master, reverb, delay or a track's number) as the app's view draws
it (ADR-0424): every band's response summed at `--points` frequencies from
20 Hz to 20 kHz on a logarithmic scale (31, about third octaves), with its
output and, while its `auto-gain` is on, the auto gain over them. The auto
gain is an estimate of how much louder or softer the bands make pink noise,
taken back (at most 24 dB either way); it is reported whether it is on or
not. With `--json`: `{"file", "at", "effect", "bands", "output", "autoGain":
{"on", "db"}, "curve": [{"hz", "db"}]}`, `bands` the bands that change the
sound.

`tune` reads a WAV file (PCM or float) or a FLAC file (channels mixed to mono), detects the
pitch in windows half a window apart (ADR-0028) and reports the median of the
windows that have a clear one: `{"file", "sampleRate", "windows", "pitched",
"a4", "frequency", "note", "cents", "clarity"}`, and with `--tuning` also
`"tuning", "string", "stringPitch", "stringCents"` for the nearest open string.
It fails when no window has a clear pitch. `listen` opens the default audio
input (ADR-0029) and prints each change of the tuner's reading as it happens;
with `--json`, at the end: `{"device", "sampleRate", "seconds", "peak",
"dropped", "readings"}`, each reading `{"time", "note", "cents",
"frequency"}` (plus `"string", "stringCents"` with `--tuning`) or `{"time",
"note": null}` when the note stops. `devices` lists `"outputs"` and `"inputs"`.

A foot pedal through MIDI (ADR-0199): `midi-inputs` lists `"inputs"`, each
`{"name", "id"}`. `pedal` binds each `--map` action (`play-pause`,
`next-page`, `previous-page`) to a trigger (`"cc 64 ch 1"`, `"note 60 ch
10"`, `"program 3 ch 1"`) and reports, for each message given in hexadecimal
or heard from an input for `--listen` seconds, `{"message", "trigger",
"action"}`: the trigger it presses (none for a release) and the action that
asks for (a controller presses once until it goes below 64 again). Each
message also says its `"source"` (a controller, `"bend ch 1"` or `"pressure ch
1"`), and with `--macro SLOT=SOURCE` (a slot from 0 to 7, a source such as
`"cc 74 ch 1"`, then perhaps `"from 20 to 80"`, the macro's percent at the
pedal's heel and toe, the toe lower to invert) the `"macro"` it moves and its
`"value"` from 0 to 1; a controller is one thing, so a macro takes it from an
action (ADR-0441).

`read` prints measures in a compact notation (ADR-0231), every line an edit
step: a `tuning` for each fretted staff, `tempo` when the range starts the song
at another tempo than 120 to the quarter, then for each measure what its
header holds (`time` and `key` where they change and at the first measure read,
`feel`, `tempo-from`, `repeat`, `ending`, `sign`, `jump`, `barline`,
`section`, the `mix-change`s of the tracks read) and a `write` step for each
staff. `--measures` counts from 0 and includes the last; `--tracks` keeps
those tracks. Run by `edit` on the same song, the lines change nothing; on a
song with the same tracks and as many measures, they give the measures back.
With `--json`: `{"measures", "first", "last", "lines"}`. On the corpus it
prints 0.07 to 0.32 of the bytes `dump --json` takes for the same measures.
A reply longer than 4096 bytes is cut into pages (ADR-0234): the lines that
fit, then `more: 437 lines, 23172 bytes: --from 78`, the lines left, their
bytes and where the next page starts; with `--json`, `"more": {"count",
"bytes", "from"}`, there only when there is more. `--max-bytes` (512 to
32768) asks for a larger or smaller page, `--from` for the page that starts
at that line; `find` pages its matches the same way:

```text
$ ghostnote-cli read tests/corpus/gp/guitar-techniques.gp --measures 0 1
tuning 0 D2 A2 D3 G3 B3 E4 capo 2
tempo 100
key 0 G major
repeat 0 start
write 0 0 4 6:0/pm[chord="D5":000xxx] 8*3:2 5:0 5:2/h 4:0 4 3:2/b=0:0;60:200/v[cresc] 2:12/lr/hm=natural:12[cresc]
tempo-from 1 80 at 1/2
repeat 1 end 3
ending 1 1 2
write 0 1 2 f 1:3[chord="A":x02220@2] 4 1:3/t ff 6:0/x/ac
```

A measure is its clef, tuning and simile changes (`clef=bass`,
`tuning=D2,A2,D3,G3,B3,E4`, `simile=one`), then its voices, separated by
`|`. A duration (`4`, `8.`, `8*3:2`) holds until the next, a dynamic
(`ppp` to `fff`) too, from `mf`; a beat is `r` or its notes joined by `+`:
`string:fret` on a fretted staff (`=A#2` after it when the pitch is spelled
otherwise than in the key), a pitch elsewhere (`C#4`), a drum's key on a drum
kit (`d38`); its grace notes before it in braces (`{8,5:2}`, `{8,5:2,on}`).
A note's marks follow it after `/`, a beat's in brackets:

| Note's mark | | Beat's mark | |
| --- | --- | --- | --- |
| `t` | tied | `pick=down` | pick stroke |
| `h` | hammer-on, pull-off | `strum=up`, `strum=down:arpeggio:240@50` | strum; its style, ticks and per cent before the beat |
| `b=bend:200`, `b=0:0;60:200` | bend, its curve | `tremolo=16` | tremolo picking |
| `sib` `sia` | slide in from below, above | `whammy=dive:200` | whammy bar |
| `ss` `sl` `sod` `sou` | slide out | `bass=slap` | slap, pop, tap, left-tap |
| `hand=right` | the hand of a drum stroke | `bar=wide` | vibrato of the whammy bar |
| `hat=60` `hat=20:127` | a hi-hat's pedal, 0 open, 127 shut, and where it goes as the hat rings | | |
| | | `scrape=down` `golpe` | pick scrape, golpe |
| | | `fade=in` `stress=sfz` | volume within the beat, sforzando |
| | | `pizz=pizzicato` `buzz` | plucked or bowed, buzz roll |
| `v` `vw` | vibrato, wide | `cresc` `dim` | hairpins |
| `pm` `x` `g` `lr` | palm mute, dead, ghost, let ring | `fermata=long` | fermata |
| `pm=70` | a palm mute with that per cent of the palm on, 1 to 100 | | |
| `st` `sti` `ten` `ac` `mc` | articulations | `slur` | slur |
| `turn`, `mordent`... | ornaments | `ottava=8va` | ottava |
| `tr=2:16` | trill | `pedal=down` | sustain pedal |
| `hm=natural:12`, `hm=natural` | harmonic, touched there or at its own fret | `breath=comma` | breath |
| `fi=1`..`fi=5`, `pl=p` | fingering | `chord="Am7":x02010@5` | chord and diagram |
| `vel=95`, `vel=+15`, `vel=-20` | per-note velocity | `text="let ring"`, `lyrics="Hel"-;"Oh"_/` | text, a syllable a verse (`/` ends a line) |
| `off=+120`, `plen=480` | played timing | `wah=open`, `wah=closed` | wah pedal mark |
| `ff` | its dynamic | `room=0.5` | room before it |

`find` prints the beats that hold `--notes` (a pitch `E4`, a pitch in any
octave `E`, a string and fret `6:3`, a drum's key `d38`) or `--technique` (a
mark above, a dynamic or `grace`), `--sections` (each with its measures),
`--outline` (the sections with the tempo, the time signature and the key that
change where each starts, and the measures between where one changes, as the
song panel lists them), `--issues` (validation's), within `--measures`,
`--tracks` and `--section NAME`, then how many: each beat as
`<track>[.<staff>] <measure> <beat>[ v<n>]:` and the beat in the notation, the
beat counted from 0 as the `caret` step counts it. With `--json`:
`{"sections", "outline": [{"measure", "name", "last", "tempo", "beat", "time",
"key"}], "beats": [{"track", "staff", "measure", "voice", "beat", "text"}],
"issues", "count"}`, `count` of every match, those of the page in the arrays;
an outline's `beat` is what its tempo counts, given when it is not a quarter.
Asking for nothing, or a technique or section not in the song, fails with the
names there are.

`lyrics` prints the lyrics of one staff (`--track`, `--staff`) as the rows of
its lyric sheet (ADR-0480): a line of the words, or a phrase of the music where
none is written, in the order they are sung. With `--json`: `{"track", "staff",
"syllables", "rows": [{"row", "section", "verse", "played", "first", "last",
"notes", "text", "syllables", "at", "leftover", "settled"}]}`. `verse` counts
from 0, `played` is there and false for a verse no repeat sings, `first` and
`last` are measures, and `at` the note of the row each syllable is on;
`leftover` syllables have no note and are kept on the last one, and `settled`
says that none was placed by hand. `--syllables spanish|hyphens` chooses how
words are parted; left out, the words the staff has tell.

`new` creates a `.ghost` song (ADR-0006). No command that writes a file (`new`,
`import`, `export`, `render`, `render-audio`, `render-tone`, `rig-save`,
`preset-save --out`) replaces one without `--force`, and none writes over the
file it reads, with `--force` or without; `edit` and `mcp` save where `--out`
says, the song they read included. `dump --json` prints `{"file", "warnings", "song", "durationSeconds",
"issues"}` where `song` is the file's complete `song.json`: the model snapshot
later tests compare against; `warnings` says when a newer Ghostnote saved the file,
whose additions saving here leaves out (ADR-0139), which `edit --in` also says
on stderr. `import --json` prints `{"file", "format", "out", "warnings",
"song", "durationSeconds", "issues"}`, with `format` `musicxml`, `midi`, `guitarpro`
or `text`: `warnings` lists what the file had that the model cannot hold yet (ADR-0007,
ADR-0009), and for text tablature what was guessed (ADR-0209); `--out` also saves the
song as `.ghost`. A text tab's guesses can be told instead (ADR-0256): `--tuning` (a
preset or open strings, repeated for staves of other sizes), `--time` for every measure
and `--beat-columns` (1, 2, 3, 4, 6, 8, 12 or 16) to place the notes by their columns;
other files refuse them. `export --json` writes
MusicXML (compressed for `.mxl`) or MIDI and prints `{"file", "out", "format",
"compressed", "bytes", "warnings"}`, where `warnings` lists what the format
could not hold (ADR-0008, ADR-0009). `--string-channels` writes each guitar's
strings on a MIDI channel of its own, with their frets, tuning and capo, and
bends, slides and vibrato as pitch bend; it is refused for MusicXML (ADR-0258).
`--as-it-sounds` writes the notes as playback plays them, for a DAW (ADR-0440):
let ring, staccato and tenuto in the lengths, tremolo picking, trills, mordents,
turns and strums as the notes they make, accents, ghost notes, hairpins and each
note's own velocity in the velocities, and each note's own played start and
length; the file is not the one that reads back as the score, and what it does
not carry yet is still in `warnings`. It is refused for MusicXML. With
`--string-channels` each string's bends, slides, vibrato and whammy bar are its
channel's pitch bend, its range (RPN 0) as wide as the song needs, and a
hammer-on, a pull-off or a legato slide has no new attack (ADR-0443). Palm
mutes, dead notes, harmonics, tapping, slap and pop are written before their
notes (ADR-0445): with `--sfz [guitars=|basses=]FILE` (repeatable, as in
`render-audio`) as the keyswitches and muting controller of that SFZ library,
read without its samples, for the tracks it plays, the notes after them taken
back to plain by the library's default keyswitch; for the other tracks as
General MIDI's programs (28 muted guitar and 31 guitar harmonics on a guitar,
36 and 37 for slap and pop on a bass), the program in force put back after the
note. What neither carries (a dead note or tapping without a library, a bass's
palm mute, a library with no keyswitch back to plain) stays in `warnings`. A
file made with no `--sfz` has no keyswitch notes.

Every `issues` list of the song's validation (`edit`, `import`, `dump`) holds
`{"kind", "track", "staff", "measure", "voice", "beat", "note"}`; a
`voice-incomplete` or `voice-overfull` one adds `"gap"`, the time the voice is
short (`"5/8"`) or long (`"-1/8"`), and `"rests"`, the rests that would fill a
short voice (`["8", "2"]`), null for a long one or a gap no such rests write
(after an unfinished 5:3 tuplet). The text output ends such a line with
`: 5/8 short, rests 8 2` or `: 1/8 long`.

`font` shows what the notation engine reads from the SMuFL font (ADR-0011),
by default `fonts/Bravura.json` next to `ghostnote-cli`: `--json` prints `{"name",
"version", "metadata", "glyphs", "described", "missing", "defaults"}`, and
with `--glyph noteheadBlack` one glyph's `{"glyph", "codepoint", "bbox",
"advanceWidth", "anchors"}` in staff spaces, y up.

`render` lays out one staff of a `.ghost` file or of any file `import` reads,
as the notation engine does (ADR-0012, ADR-0013), from measure `--first`
(0-based) for `--count` measures: in standard notation, as tablature
(`--view tab`, fretted staves only) or both, notation above tablature.
`--tracks` takes whole tracks instead (every staff of each, tablature only where
a staff has a tuning); `--track-view 0=tab,2=both` shows some of them another
way than `--view`, as each track of the app shows its own way (ADR-0418).
`--symbols` chooses the drawing of the symbols that have several (ADR-0476):
`vibrato` (`string`, `above`), `bend` (`height`, `level`), `legato` (`letter`,
`arc`), `slide` (`straight`, `curved`), `tie` (`number`, `arc`), `ornament`
(`fret`, `sign`), `palm-mute` (`bar`, `dashes`, `sleeve`), `let-ring` (`line`,
`arcs`) and `stroke` (`signs`, `arrows`), the first of each unless given;
`"symbols"` then says what each is drawn as. `--played-strokes` shows, faint
and with the role `playedStroke`, the pick strokes and fingers that each
track's playing style decides where none is written (ADR-0495).
`--symbol-colours` gives symbols a
colour of their own in SVG and PDF: a palette (`notes`, `family`, `two-inks`,
`varied`, `warm`, `cold`, `blue-amber`, `grey`) or `SYMBOL=COLOUR` pairs, the
symbols those above and `whammy`, `harmonic` and `articulation`, the colours
`notes`, `grey`, `blue`, `green`, `amber`, `red`, `pink` or `#rrggbb`, which is
darkened until it can be read on the paper; `"symbolColours"` says each. `--layout line` (the default) puts the measures on one
line at their natural spacing; `--layout page` breaks them into systems on
pages of the song's layout settings (ADR-0153), or of `--paper` with staff
spaces `--staff-space` mm apart and `--margin` mm margins where those are
given, with the title and credits on the first page (unless `--no-credits`);
`--fit-staves` makes the staff space smaller when the staves shown would not
leave two systems a page, as the app does for every track at once (ADR-0171),
or when a measure would be wider than the page (ADR-0176), and reports it as
`"staffSpace"`;
`--layout scroll` stacks the systems on one page as long as the music,
`--width` staff spaces wide (ADR-0014); `--layout strips` stacks the systems
straight into strips of whole systems no higher than `--strip-height` staff
spaces (the paper's height by default), that stacked are that page, one
display list and, with `--svg`, one file each (ADR-0057, ADR-0245). `--measures-per-system` fixes how many
measures each system holds. `--json` prints `{"file", "track", "staff",
"first", "count", "svg", "pdf", "view", "layout", ...}` (`"tracks"` instead of
`"track"` and `"staff"` with `--tracks`) followed, for a line, by the display
list `"width", "top", "bottom", "counts", "systems", "staves", "measures",
"columns", "glyphs", "lines", "beams", "texts", "curves", "polygons"` and, for pages, by
`"pages"`: one display list per page. Lengths are in staff spaces, y down from
the top line of the first staff on a line and from the top of the page on a
page; `counts` are per role (noteheads, fret numbers, bends, measure numbers,
credits...); a glyph drawn at another size than the staff's has a `"scale"`;
a text says its `"face"`, `"regular"`, `"italic"` or `"bold"` (ADR-0133);
`columns` say where the notes starting at each time of a measure
are placed (`measure`, `start` in whole notes, `x`), as the editor finds its
beats (ADR-0032). `--svg OUT` also writes SVG, loading the music font from `fonts/`
next to `ghostnote-cli`; pages go to `OUT-1.svg`, `OUT-2.svg`... when there are
several. `--pdf OUT` writes every page (or the line) as one PDF document, the
glyphs drawn from `Bravura.otf` next to the metadata (ADR-0074); `"pdf"` is then
`{"file", "pages", "bytes"}` instead of `null`.

For PDF with the default metadata, `--score-style` selects Bravura, Leland,
FinaleMaestro, Petaluma, MuseJazz or FinaleBroadway. `--staff-stroke` defaults
to `auto` (the face's own lines). With a non-default choice the PDF report
includes `scoreStyle` and `staffStroke`. The layout, SVG and picking coordinates
stay the same (ADR-0455).

The playback cursor and clicks on the score (the app's transport): with
`--cursor-at SECONDS`, `--json` adds `"cursor": {"seconds", "played",
"measure", "page", "x", "y", "height", "notes"}` before the display lists: the
measure played then (`played` counts repeats, `measure` is the written one), the
line across its system, standing on each column of notes as it starts, and the
MIDI keys of the notes the app lights there (ADR-0476), those of the tracks that
sound; `null` after the end; `"jumpsTo"`, after `notes`, is the written measure played
next when playback leaves the order of the page there (a repeat going back,
an ending skipped, a sign; ADR-0198), which the text adds as "then measure
N". `--time-at PAGE X Y` (the page from 0, x and y as the cursor
gives them) adds `"timeAt": {"page", "x", "y", "measure", "seconds"}`: where a
click there starts playback, on the column of notes under it the first time
its measure plays; `measure` and `seconds` are `null` away from every measure.
`--symbol-at PAGE X Y` adds `"symbolAt": {"page", "x", "y", "role", "measure",
"box", "staff"}`: the symbol drawn there among those that are edited where
they are drawn (a clef, a key or time signature, a tempo mark, a section, a
chord symbol, a beat's text; ADR-0130), the measure it was laid out for, the
box round its ink as `[x, y, width, height]` and the staff it is on as
`{"track", "staff"}`; `role` is `null` where there is none. Of the symbols of a
guitar (a vibrato, a bend, a palm mute; ADR-0476) it says as well which it is,
`"symbol"`, and the note it is written for, `"note": {"measure", "voice",
"beat", "string"}`.
`--note-at PAGE X Y` adds `"noteAt": {"page", "x", "y", "written", "track",
"staff", "measure", "beat", "head"}`: the note a click there puts on a
standard staff (ADR-0200), `written` as the staff writes it (`"E5"`), on the
beat `caretAt()` picks, with the centre of its notehead as `[x, y]`;
`written` is `null` on tablature, on a drum staff and away from the music.
`--issues` adds `"issues": [{"kind", "page", "measure", "roles", "box"}]`: what
the layout could not keep (ADR-0150). An `overlap` names the two roles whose
ink goes into each other (notes, the marks round them, rests, dots, signatures,
repeats, tempos, names, numbers) from the left, and the box they share; a
`measureTooWide` (only on pages) has no roles and the part of its system past
the right margin as its box; a `keepBroken` (only on pages) is a system that
starts at a measure kept with the one before (ADR-0152), its box the system's
left edge. Stored breaks are kept by the page layout: those of the track when
one track is shown, the song's otherwise. Measures count from 0 in JSON; the text output
prints one line per issue, measures and pages from 1, or `issues: none`.
`--marks` adds `"marks": [{"kind", "page", "measure", "x", "y", "value"}]`:
where the layout is adjusted, as the app marks it over the pages (ADR-0152).
A `room` stands at its column with its quarter staff spaces as `value`, a
`spacing` at the end of its measure with its percent, a `systemBreak`,
`pageBreak` or `keep` at the start of its measure; each on the top of its
system's ink. The text output prints one line per mark, or `marks: none`.
`--gaps` adds `"gaps": [{"page", "track", "staff", "measure", "voice", "x",
"y", "width", "height"}]`: where the short voices of the tracks shown leave a
gap, as the app marks it over the pages (ADR-0021), from the free slot after
the last beat to the barline, across every view of the staff. In a measure
with several voices each gap also gives `barY`, the centre of its voice bar,
and `barHeight`, its maximum height including the number, in staff spaces.
A zero height means no room for a bar. A long voice has no gap. The text output prints one line per gap, tracks, staves, voices,
measures and pages from 1, or `gaps: none`.

`edit` applies quoted steps to a new song, or to `--in FILE`, through the undo
history, saves the result to `--out FILE` if given, and prints the song, its
validation issues and the undo/redo state:

`rigs --library FOLDER` lists instead the player's own rigs: the `.ghostrig`
files of FOLDER beside their `index.json` (ADR-0441), each with the name it is
shown by (rigs of one name told apart as `Name (2)`), its file, style, gain,
favourite mark, recent number and size, or why it cannot be read; the files
that did not change since the index was written are not opened. `--search
WORDS`, `--style S`, `--gain G`, `--favourites` and `--recent` filter, and the
edits `--add RIGFILE` (saved into the library under its rig's name, keeping the
tags it carries), `--rename FILE NAME`, `--tags FILE STYLE GAIN` (`-` for
none), `--favourite FILE`, `--unfavourite FILE`, `--use FILE` and `--remove
FILE` are done, in that order, before the list is made. With `--json`:
`{"folder", "total", "shown", "opened", "rebuilt", "problem"?, "rigs":
[{"name", "rigName", "file", "style", "gain", "favourite", "recent", "bytes",
"error"?}]}`.

`rigs FILE` lists a song's rigs (ADR-0410): each track that has some, its
rigs by identifier and name (the first is its sound from the start), each
block by identifier with its kind and the values not at their defaults, the
cables written into it, where two sides are summed into it or a mono sound
made two sides before it, and its place on the board when it has them. With
`--json`: `{"tracks": [{"track", "name", "rigs": [{"id", "name", "paths",
"nextId", "blocks": [{"id", "kind", "bypassed", "values": {name: value},
"from": ["input" | block | {"block", "port", "into"}], "stereo", "summed",
"widened", "at": {"x", "y"}, "circuit", "files": [{"hash", "kind", "type", "name",
"author", "licence", "missing", "bytes", ...}]}]}]}]}`, where `from` holds the cables as they
run, a block with none written taking the one before it, a cable from or
into a port other than 0 written as an object (`port` the output it comes
from, `into` the input it goes into; a split's outputs 0 and 1, a mix's
inputs 0 to 3); `stereo`, `summed` and `widened` give the width over a mono
sound, as a guitar's: what the block gives has two sides, two sides reaching
a kind that runs in mono are summed into it, or a mono sound is made two
sides before it. A file that could not be read is `missing` (ADR-0447): it
stays by name and hash, and a block none of whose files is here passes the
sound through. Each other file says what it is, read without playing it: a
capture as `"capture": {"name", "modeledBy", "gearType", "gearMake",
"gearModel", "toneType", "architecture", "rate", "sizes": ["light", "full"]}`,
an impulse response as `"response": {"rate", "channels", "bits", "frames",
"seconds"}`, or `"unreadable"`, why it is neither. A track that changes rig (ADR-0432) lists its changes
(`measure M[ at O]: rig ID NAME`); with `--json` its entry holds
`"changes": [{"measure", "offset", "rig", "name", "snapshot"}]` and
`"plays"`, the identifiers of the rigs it plays, which are all it prepares.
A rig lists its macros and snapshots (ADR-0434): with `--json`
`"macros": [{"slot", "name", "value", "targets": [{"block", "parameter",
"from", "to"}], "changes"}]` and `"snapshots": [{"slot", "name", "values",
"macros", "switches"}]`, and a block's `"changes"` during the song. The `edit`
steps (slots count from 0) edit them:
`macro-set <track> <rig> <slot 0..7> <name> <0..1>`,
`macro-clear <track> <rig> <slot>`,
`macro-assign <track> <rig> <slot> <block> <parameter> <from> <to>` (a
larger `<from>` inverts the macro; the parameter then has no lane,
followed lane or snapshot value of its own),
`macro-unassign <track> <rig> <slot> <block> <parameter>`,
`macro-change <track> <rig> <slot> <m> <0..1|none> [at <n/d>] [gradual]`,
`block-change <track> <rig> <block> <parameter> <m> <value|none> [at <n/d>] [gradual]`,
`snapshot-store <track> <rig> <slot 0..7> <name>`,
`snapshot-set <track> <rig> <slot> <block> <parameter> <value|none>`,
`snapshot-set <track> <rig> <slot> macro <macro> <0..1|none>`,
`snapshot-set <track> <rig> <slot> switch <block> bypass|play|none`,
`snapshot-values <track> <rig> <slot> <block> <parameter> <value> ...` (several values of a
block as one step; one that is the rig's own is taken out, as a snapshot holds only what differs,
and one a snapshot cannot hold is written to the rig),
`snapshot-reset <track> <rig> <slot>` (the snapshot keeps its name and holds nothing of its own:
"Store the rig as it stands"),
`snapshot-give <track> <rig> <slot> <block> <parameter>` (the snapshot's value becomes the rig's
own and the snapshot, now as the rig, holds none: "Give it to the whole rig", ADR-0441),
`snapshot-clear <track> <rig> <slot>` and
`rig-change <track> <m> <rig|none> [at <n/d>] [snapshot <slot>]`.
Playback and `render-audio` play a track's sound through its first rig,
undriven, then its chain (ADR-0410): blocks in a row in place, paths side
by side each in a buffer of its own, put in step where they meet; at a rig
change the sound moves to the next rig over 64 frames while the one before
rings on.

`render-audio --audition TRACK builtin:NAME|FILE` renders the song as the window
hears a rig before it is chosen (ADR-0441): the track plays that rig, one that
comes with the program or a rig file's, from the first note to the last, from
the snapshot `--audition-snapshot` names when it does, and changes rig nowhere
(`core::songWithRig()`). The song is not edited: the render is the one of the
song after `rig-replace TRACK RIG` (or `rig-load` for a track with no rig) with
no rig change and no lane in the track's rigs, byte for byte.

`rigs FILE --clips` renders the song and counts the samples above full scale
at each played rig's input, in what each of its blocks gives and before its
captures (ADR-0448): with `--json`, `"clips": {"input", "blocks": [{"id",
"over", "captured"}]}`, `captured` for a capture only. A bypassed block counts
none. `rigs` shows each rig's trim and what its instrument's probe measured and
the gain it set, whether that gain reached its limit (`limited`) and whether the
sound is silent (`silent`); `render-audio` reports each track's clips summed as
`"rigClips": {"input", "blocks", "captures"}`.

`rigs FILE --measure` renders the song with each block of every played rig
timed on the thread that runs it, as the player times a rig on screen
(ADR-0410, section 12), and shows each block's share of a core and the rig's
sum (`measured` in `--json`: the frames, readings dropped, and each block's
`id`, `kind`, `seconds` and `share`). The figures are of this machine and
this run.

`rigs FILE --costs COSTS` adds what the rigs are predicted to cost
(ADR-0410, section 12). `rig-probe FILE --costs COSTS` times each heavy block of
the song's rigs that `COSTS` does not hold (a capture at both sizes, a
cabinet by the length of its response, an amp by voicing, a reverb by type,
whatever else costs something) on this machine, for `--rate` (48000), and
keeps the figures in the file, a share of one core for each key; `--again`
times what the file holds again. Run it while the machine is idle. With
`--costs`, `rigs` shows each block's share and each rig's sum, the size each
capture block plays and why, and the song's total against `--budget` (percent
of one core, 50): an automatic capture plays Full where the song stays within
the budget, in track order, Light elsewhere, and "will not fit" when even the
smallest choices pass it. With `--json`: each capture block gains `"capture":
{"quality", "size": "light" | "full", "why": "chosen" | "exporting" |
"unmeasured" | "fits" | "over-budget"}`, each block with a cost a `"cost"`
(a number, null when not measured), each rig `"cost": {"share",
"unmeasured"}`, the reply `"costs": {"rate", "budget", "share",
"unmeasured", "fits"}`, and each rig with a capture block `"problems"`, what
its captures could not do (a file the reader refuses, no source). Without
`--costs` the sizes are Light, `why` is `unmeasured` and no cost is shown.

`rig-save FILE TRACK RIG OUT` writes one of a track's rigs and the files its
blocks play as a rig file (`.ghostrig`, ADR-0414); with `--json`, `{"saved",
"rig", "bytes"}`. The `edit` steps `block-file` (a block's file read from a
path) and `rig-load` (a rig file's rig added to a track) are its other half.

```text
ghostnote-cli --json edit "add-track electric-guitar" "append-measures 4" \n    "time 2 6/8" "note 0 0 6 3 4" "fill 0 0" undo redo save
```

`edit --help` names the sections of the steps (ADR-0232), each with what its
steps do and their verbs: `song`, `effects`, `rigs`, `measures`, `layout`, `notes`, `caret`,
`techniques`, `history`, and `notation`, the measure `write` takes;
`edit --help SECTION` prints a section's forms, one a line, and how its steps
count, and a step's verb shows its section (`edit --help tempo-from`). With
`--json`: `{"sections": [{"name", "about", "verbs"}]}` and `{"section",
"about", "forms", "notes"}`.

`app-commands` lists every command of the app (ADR-0233): the menus' ids,
the menu items without one (`menu: Sound > Saved loops > a loop`) and the
command palette's own (`symbol.slide.*` for a family), each with the steps that do
it (`edit.pasteAsNew  paste <m> [track <t>] insert`) or the reason it needs
the window (`playing`, `view`, `files`, `settings`, `help`), and the
`ghostnote-cli` command that does the same outside the window, if any. With
`--json`: `{"commands": [{"id", "steps" | "window", "command"}], "bySteps",
"window"}`. The case `cli.app_commands_match_the_window` reads the window's
QML and fails when a command there is not in the table.

`--changes` replies with what the steps changed in place of the song:
`{"changed": {"measures": [[1, 1], [3, 3]], "tracks": [], "song":
["credits"]}, "issues": {"raised": [...], "cleared": [...]}`, then the caret,
the input duration, the history and the reports below, as the whole reply
ends. `measures` are spans of the song after whose header or staves differ;
`measureCount` and `trackCount`, `[before, after]`, are there when they
changed; `tracks` are `{"track", "parts"}` for those that changed, `parts`
of `name`, `instrument`, `icon`, `staves` (clefs, tunings, capos), `colour`, `mix`,
`mix-changes`, `sends`, `effects`, `rigs`, `rig-changes`, or `new`; `song`
names the `credits`, `tempo`, `loops`, `layout`, `recording`, `reverb-bus`,
`delay-bus` and `master-bus` when they changed (`other`: a difference none of
these names); the issues are validation's,
raised in the song after and cleared from the one before. They are listed
while the reply keeps under 4096 bytes (`--max-bytes`, up to 32768), then
counted: `more: 467 raised, 0 cleared, not listed (find --issues lists the
song's)`, with `--json` `"more": {"raised", "cleared"}` in `issues`
(ADR-0234). Without `--json`:

```text
changed: measures 1, 3; credits
raised: voice-incomplete (track 0, staff 0, measure 3, voice 0): 1/2 short, rests 2
cleared: voice-incomplete (track 0, staff 0, measure 1, voice 0): 3/4 short, rests 4 2
caret: track 0, staff 0, measure 0, voice 0, beat 0, string 1; input 4
undo: Edit song info (3 step(s)), redo: - (0 step(s)), modified
```

Steps: `add-track <preset> [at]`, `remove-track <i>`, `rename-track <i> [name]`
(the name to the end of the step; none leaves the track without one),
`short-name <i> [name]` (the optional `shortName` in the output, cleared
when omitted, ADR-0460),
`track-icon <i> [key]` (the optional `icon` in the output, for example
`guitar_body_sg`, cleared when omitted, ADR-0474),
`playing-style <i> <auto|pick|pick-alternate|pick-down|fingers|fingers-alternate|hybrid|slap|three-finger|clawhammer|thumb>`
(how its strings are plucked, of those its instrument is
played in, or `auto` for the instrument's own; each fretted track of the output
says the one it plays in as `playingStyle`, ADR-0495),
`vary-takes <i> <on|off>` (whether a sampled instrument varies its repeated
notes, on at first; a track with it off says `"variedTakes":false`, ADR-0495),
`doubled <i> <on|off>` (whether a sampled instrument plays other takes than a track
on the same library, so that two on one part sound as two players, off at first; a
track with it on says `"doubled":true`, ADR-0495),
`human-touch <i> <on|off>` (whether the track is played as a person plays it, no
two notes quite alike in time and force, off at first; a track with it on says
`"humanTouch":true`, ADR-0513),
`smart-articulations <i> <on|off>` (whether the player chooses the articulations
the score leaves open, such as where a hi-hat is struck or a vibrato on a long
note, off at first; a track with it on says `"smartArticulations":true`,
ADR-0514),
`program <track> <0..127>` (its General MIDI program, counted from 0; not on
drums; each track of the output says its `kind`, `program` and `sound`,
ADR-0206), `track-colour <i> <#rrggbb>` (the colour the window shows it in;
each track of the output says its `colour`, ADR-0419),
`insert-measures <at> [n]`,
`append-measures <n>`, `remove-measures <at> [n]`, `time <m> <N/D>`,
`key <m> <key>`, `mix <track> <volume 0..1> <pan -1..1> [mute] [solo] [mono]` (pan -1 left to 1
right; `mono`, its two sides heard as one, and its `mix` in the output says
`"mono":true`, ADR-0020),
`effect-add <track|reverb|delay|master> <kind> [at <n>]` (an effect at its
defaults at the end of a track's chain, a bus's or the master's, or before its
effect `<n>`; ADR-0340), `effect-remove <track|reverb|delay|master> <n>`,
`effect-move <track|reverb|delay|master> <n> <to>`,
`effect-bypass <track|reverb|delay|master> <n> on|off` (on: the effect leaves
the sound as it comes), `effect-set <track|reverb|delay|master> <n> <parameter> <value|on|off>`
(a parameter by its name, as `effects` lists it; a switch on or off, a choice
by its name; a value as a number or written in its unit as the app takes it:
`-6dB`, `2k`, a frequency as a note `A4`, a time as a note value `1/8.` at the
song's tempo, ADR-0413), `effect-preset <track|reverb|delay|master> <n> <preset>`
(a named set of values of the effect's kind applied at once, one undo step; `effects`
lists each kind's presets, ADR-0430; a preset file of Ghostnote's by its id, or a
`.ghostpreset` file by its path, sets every value, the ones it does not name back
to their defaults, ADR-0457), `chain-preset <track|reverb|delay|master> <preset>`
(the chain replaced by a chain preset's effects, Ghostnote's by its id or a
`.ghostpreset` file, one undo step; `presets --chains` lists them), `effect-reset <track|reverb|delay|master> <n> [parameter...] [factory]`
(every value of effect `<n>` back to its default, or those of the parameters
named, one undo step; at its defaults it changes nothing; with `--presets DIR`
the default is the player's own for the kind, their preset of it tagged
`default`, when there is one, and a step that ends with `factory` goes to the
kind's own values, ADR-0457), `effect-macro <track|reverb|delay|master> <n> <macro> <position 0..1|0%..100%>`
(a macro of effect `<n>`'s card moved to a position from 0 to 1 or `0%` to `100%`,
every parameter it moves set at once, one undo step; `effects` lists each kind's
macros and what they move, and `effects FILE --json` says where each stands,
ADR-0417), `effect-change <track|reverb|delay|master> <n> <parameter> <m> <value|none> [at <n/d>] [gradual]`
(sets or removes a change of effect `<n>`'s parameter in measure `<m>`, `at`
whole notes into it, ADR-0342; gradual glides from the value before, which a
switch or a choice never does), `eq-band-add <track|reverb|delay|master> <n> <shape> <frequency> [gain <dB>] [q <q>] [slope <12|24|36|48>]`
(a band of eq `<n>` in its first free place past the four its macros use,
then among those, of 24, ADR-0341, ADR-0424: `bell`,
`low-shelf`, `high-shelf`, `low-cut`, `high-cut` or `notch`; the slope is a
cut's, in dB per octave),
`eq-band-set <track|reverb|delay|master> <n> <band> <shape|frequency|gain|q|slope|bypass> <value> [...]`
(any of a band's values, in pairs, as one undo step), `eq-band-remove <track|reverb|delay|master> <n> <band>`
(the band's place freed, its values back to their defaults), `send
<track> reverb|delay <0..1>` (how much of the track, after its fader and pan,
goes to the bus; the gain is the level squared): each one undo step, refused
when a value is out of its range; a track's rigs (ADR-0410), named by
identifier and never by place: `rig-add <track> <name>`,
`rig-copy <track> <rig> <name>`, `rig-rename <track> <rig> <name>`,
`rig-trim <track> <rig> <dB>` (the player's trim of the level into the rig,
within 24 either way),
`rig-remove <track> <rig>` (the changes to it go with it),
`rig-change <track> <m> <rig|none> [at <n/d>] [snapshot <slot>]` (the track
plays that rig, in that snapshot if one is named, from there on, its sound moving over to it in 64 frames while the rig before rings
on; `none` takes the change away, ADR-0410 section 5, ADR-0432),
`block-add <track> <rig> <kind> [before <block>|last]`
(a block at its defaults in front of `<block>`, taking what it took, or
last; an `octaver` or a `whammy` goes to the rig's input, the only place it
may stand, ADR-0410 section 7), `block-remove <track> <rig> <block>` (the cables through it joined),
`block-move <track> <rig> <block> before <block>|last`,
`block-move <track> <rig> <block> onto input|<block>[:<port>] <block>[:<port>]`
(the block taken out of its place, its neighbours joined, and put into that cable, forgetting its cell; ADR-0441),
`block-set <track> <rig> <block> <parameter> <value|on|off>`,
`block-follow <track> <rig> <block> <parameter> notes|wah|whammy-bar|none` (the parameter
follows the track's notes, 0 for its minimum between them and its maximum
while one sounds, its wah marks, 1 from one that opens the pedal and 0 from
one that closes it, or its whammy bar, 0.5 at rest and 0 and 1 two octaves
down and up, or stops following, ADR-0427, ADR-0429, ADR-0410 section 7),
`block-values <track> <rig> <block> <parameter> <value|on|off> [<parameter> <value|on|off>...]`
(several values of a block as one undo step; a value out of its range is refused and none is set),
`block-macro <track> <rig> <block> <macro> <position 0..1|0%..100%>` (a macro of the block's
card, its main knobs as `effects <kind>` lists them, which now covers the kinds that only sit in
a rig, moved: every parameter it moves set at once, ADR-0441),
`block-preset <track> <rig> <block> <preset>`, `block-reset <track> <rig> <block> [parameter...] [factory]`
(every value, or those named, back to their defaults, by the same rule as `effect-reset`; its
switch, place, cables, followed lanes and changes stay) and `block-kind <track> <rig> <block> <kind>` (the block becomes a block of
that kind in the same place, at its defaults, what named the old kind's parameters going; refused,
naming the reason, when the rig would not hold),
`block-bypass <track> <rig> <block> on|off`,
`block-file <track> <rig> <block> 1|2 <path>|builtin:<name>|none` (a file the block
plays in that place, at most 8 MiB, named after it; `builtin:<name>` is one of the
cabinets or captures that come with the program, which `effects` lists and a song names
without carrying its bytes; `none` takes it away, ADR-0414, ADR-0436, ADR-0521),
`file-find <path>` (a file the song misses, known by its hash, into every block that
misses it as one undo step; any other file is refused with the names of those missing, and
only `block-file` puts one in, ADR-0447),
`file-about <track> <rig> <block> 1|2 name|author|licence [<text>]` (what the file in that place
is called, who made it or its licence, as the player says: one undo step, the same file in
another block keeping what it says; empty clears it, ADR-0441),
`rig-load <track> <path>|builtin:<name>` (a rig file's rig, or one of the rigs that
come with the program, which `effects` lists with their style (clean, crunch, lead, metal, bass,
acoustic) and gain (low, medium, high) tags; last of the track's, ADR-0437),
`rig-replace <track> <rig> <path>|builtin:<name>` (the rig becomes that one in place and keeps its
identifier, so the rig changes that name it stay; each macro takes the lane the old rig's macro in
its slot had, other lanes go, a change naming a snapshot the new rig lacks plays the rig as it
stands, ADR-0441), `rig-order <track> <rig>...` (the track's rigs in this order, each named once;
the first is the sound from the start, ADR-0441),
`cable-add <track> <rig> input|<block>[:<port>] <block>[:<port>]` and
`cable-remove <track> <rig> input|<block>[:<port>] <block>[:<port>]` (a cable
from the rig's input or an output of a block before it into an input of the
block, summed with what that input takes; ports count from 0 and default to
0: a split's outputs 0 and 1, below and above its crossover, a mix's inputs
0 to 3), each one undo step, refused when a cable would run backwards, a
port is not one its block has, a block would reach no output or more than 4
paths would run side by side; what a board does with a gesture, each one undo
step and refused, naming the reason, when it would close a loop, write a
cable twice, leave a block taking nothing or pass the limits above (ADR-0441):
`block-insert <track> <rig> <kind> input|<block>[:<port>] <block>[:<port>]`
(a block into that cable: the cable now runs into it and out of it into the
block), `block-insert <track> <rig> <kind> output` (a block into the cable that goes into the rig's
output: after the last block, refused for an `octaver` or a `whammy`), `cable-connect <track> <rig> input|<block>[:<port>] <block>[:<port>]`
(as `cable-add`, and where the cable comes from a block that stands later it
moves the block and what it feeds to behind that one),
`cable-move <track> <rig> input|<block>[:<port>] <block>[:<port>] from input|<block>[:<port>]`
and `cable-move <track> <rig> input|<block>[:<port>] <block>[:<port>] to <block>[:<port>]`
(the cable's start or its end put somewhere else), `path-add <track> <rig> <first block> <last block>` (a
split in front of the first, a mix behind the last taking it and the split's
second output, the new path an empty wire), `block-place <track> <rig> <block> <x> <y>|none` (the block's cell on the board, -1000 to 1000, which never
changes the sound) and `rig-layout <track> <rig>` (every block's cell forgotten,
for the board to lay them out again); `mix-change <track> <m> <volume|pan|program|reverb-send|delay-send>
<value|none> [at <n/d>] [gradual]` (sets or removes a change of the volume or
pan at that place, `at` whole notes into the measure, ADR-0191, of the
track's reverb or delay send, 0 to 1, ADR-0456, or of the
General MIDI program 0 to 127 the track plays from there, never gradual and
not on drums, ADR-0208), `tempo <bpm> [beat <d>]`, `tempo-from <m> <bpm|none>
[at <n/d>] [beat <d>] [gradual]` (ADR-0042: on measure 0 without `at`, as `tempo`, the tempo the first measure plays, in the beat named or the one the song counts in: a change at its very start when it has one, as Guitar Pro files do, otherwise the song's own; `edit --json` reports it as `"tempo"`; `at` whole notes into the measure, `beat` the duration it counts, by default the one before it, `gradual` moving on to the next, ADR-0231), `tempo-gradual <m> <on|off>` (ADR-0082), `feel <m> <none|eighth|sixteenth|dotted-eighth|dotted-sixteenth|scottish-eighth|scottish-sixteenth>` (ADR-0104), `title <text>`, `credit <title|subtitle|artist|album|words|music|copyright|transcriber|notes>
[text]` (any line of the credits; no text clears it, ADR-0059),
`write <track>[.<staff>] <m> [<measure>]` (the staff's measure replaced by
the one written in `read`'s notation, as one undo step "Write measure";
nothing written empties it, ADR-0231),
`note <track> <m> <string> <fret> <duration>`, `rest <track> <m> <duration>`,
`fill <track> <m>`, `fill-rests <track> <first> [last]` (fills with rests every
short voice of the track's staves in measures first to last, as one undo step
"Fill with rests"; the output's `restsFilled` says how many voices it
`filled` and how many it `left` short because rests cannot write their gap),
`copy <m> <n> [track <t> [<count>]] [from <song>]`,
`paste <m> [track <t>] [insert]`,
`transpose <semitones> [measures <m> <n>] [tracks <t>...]`,
`fretting [measures <m> <n>] [tracks <t>...]`,
`roll-add <track> <m> <at> <pitch|midi> <duration> [voice <1-4>] [staff <n>] [string <s>]`,
`roll-move <track> <m> <beat> <note> <to-m> <to-at> <pitch|midi> [voice <1-4>] [staff <n>]`,
`roll-length <track> <m> <beat> <note> <duration> [voice <1-4>] [staff <n>]`,
`roll-remove <track> <m> <beat> <note> [voice <1-4>] [staff <n>]`,
`tuning <track> [<preset>|<notes>|none] [capo <n>] [staff <s>] [from <m>] [frets]`,
`sign <m> <segno|segno-segno|coda|double-coda|fine|to-coda|to-double-coda>...`
or `sign <m> none`, `jump <m> <da-capo|dal-segno|dal-segno-segno|none>
[al-fine|al-coda|al-double-coda]`, `repeat <m> [start] [end <times>]` or
`repeat <m> none`, `ending <m> <time>...` or `ending <m> none`,
`barline <m> <double|single>`,
`section <m> [name]`, `loop <first> <last> <name>` (saves measures first to
last as a named loop, in place of one of that name, "Save loop"; the JSON then
lists the song's `"loops"` after `"measures"`, the text a line each, ADR-0197),
`unloop <name>` (takes it away, "Remove loop"; a name the song has no loop of
is an error), `break <m> <system|page|keep|auto> [track <t>]` (a system
or page break before the measure, or keeping it beside the one before, in the
measure layouts of the track when it is shown alone or of the song when several
tracks are, ADR-0152), `measure-spacing <m> <percent 50..200|none> [track <t>]` (the
measure's ideal spaces at 50 to 200 percent in the same measure layouts, none
for 100; the song report lists them as `spacing`), `reset-layout <first> <last>
<room|spacing|breaks|all> [track <t>]` (clears those adjustments of measures
first to last in the same measure layouts, room before the beats of the
track or of every track; the output's `cleared` counts what it cleared), `lock-breaks [<first> <last>] [track <t>]` (lays the
song out on its layout settings as the app's view does, the track as notation
and tablature or every track, at the staff space that fits them (ADR-0243), and keeps each system of measures first to last, every measure without
them, where it is: a system break at its first measure and a keep at the
others, a page break staying, as one undo step "Lock system breaks"),
`unlock-breaks [<first> <last>] [track <t>]` (system breaks and keeps of the
range back to auto, page breaks staying), `layout-settings paper <a4|letter|<width>x<height>>` (the song's paper, a size in
mm, ADR-0153), `layout-settings
<staff-space|margin|density|staff-distance|staff-gap|system-distance|system-gap|last-system-fill>
<value>` (its other layout settings: `staff-space` and `margin` in mm, `density` 70 to 150 %, `staff-distance`, `staff-gap`,
`system-distance` and `system-gap` in staff spaces, `last-system-fill` 0 to
1), `layout-settings density default` (its measures as wide as whoever reads it
likes, ADR-0505), `undo`, `redo`, `save`. A malformed step exits with 2, a step the song rejects
(missing track, nothing to undo) with 1. `time` and `key` change the signature
from measure `m` until the next change of it, as the app does; a step that
changes nothing adds no undo step. Steps and reports name the model's
enumerations (signs, jumps, triplet feels, credits, effects and their kinds)
as `ghostnote_core` does (`core::nameOf()`, `names.hpp`), as the native file does.

`feel` changes the triplet feel from measure `m` until the next change of it,
one undo step, "Change triplet feel" (ADR-0104); the measures list it as
`"tripletFeel":"eighth"`, and `sequence` plays it.

`break` sets the break before measure `m` as one undo step, "Change breaks",
that changes what is drawn and never what sounds (ADR-0152): `system` or `page`
starts a system or a page there, `keep` keeps the measure on the system of the
one before while it fits, `auto` leaves it to the line breaker. Without `track`
it is the song's break, used when staves of several tracks are shown, and the
measures of `edit` list it as `"break":"system"`; with `track <t>` it is that
track's own, used when its staves are shown alone, and the tracks list theirs
as `"breaks":[{"measure":4,"break":"page"}]`. `dump --json` shows both as the
`"layout"` arrays of `song.json`.

`sign` gives measure `m` exactly the signs and closing marks it lists (`none`
clears them) and `jump` its jump, with what ends the music after it (ADR-0049).
The measures of `edit` and `dump` list them as `"signs":["segno","to-coda"]`,
`"jump":"dal-segno"` and `"jumpThen":"al-coda"`; `sequence` plays them.
`repeat` gives measure `m` exactly a start repeat, an end repeat played
`times` times (2 to 255), both or neither, and `ending` the times through the
repeat that play it (1 to 8); each is one undo step, "Change repeats"
(ADR-0016). The measures list them as `"repeatStart":true`, `"repeatTimes":3`
and `"endings":[1,2]`. `barline` closes measure `m` with a double barline or
a single one, one undo step, "Change barline" (ADR-0103); the measures list
the double one as `"doubleBar":true`. These steps go through the core edits that
check each group of marks (`changeNavigation()`, `changeRepeats()`,
`changeBarline()`, ADR-0123): a number of times or an ending core refuses is a
malformed step, with core's reason. `section` names the section that starts at measure `m`
(no name takes it off), one undo step, "Change section" (ADR-0062); the
measures list it as `"section":"Chorus"`.

`copy` keeps `n` measures from `m` of every track, or of `count` tracks from
`t` (one when `count` is left out), for later `paste` steps; it is not an
undoable edit. `paste` puts them over the measures from `m` of track `t` and
the tracks after it, appending measures past the end, or into new measures
before `m` with the copied time and key signatures (`insert`). Fretted notes
find strings again on another tuning or capo, and lose their frets on a staff
without one; drums paste only into drum tracks (ADR-0027). `from <song>`
copies from a song open beside the one edited instead: `--from <file>` opens
one, the first being song 1, and repeated opens several, all at once on the
shared workers (ADR-0160).

`transpose` moves pitched notes up (or down, when negative) by that many
semitones, over every measure or `n` measures from `m`, of every track or the
listed ones (ADR-0026). Notes keep the degree of their spelling in the key the
interval leads to: C# up a semitone in C major is D. Key signatures move when
every pitched track does; drums never move. A fretted note keeps its string when
its new fret is on the neck, else takes the nearest free string; a note no
string can play rejects the step. Chord symbols move with the notes: their root
and bass by the same interval, their diagrams along the neck (ADR-0080).

`fretting` chooses a string and fret for every note of the fretted staves,
over every measure or `n` measures from `m`, of every track or the listed ones,
so that the fretting hand shifts least and least far and stretches least,
moving as few notes as it can (ADR-0196): one undo step, "Choose strings and
frets". Natural harmonics, notes with their finger written and notes tied to or
from a note outside the measures keep their places; the measures on either
side are joined as they are. The output's `fretting` says how many notes it
`moved`, and how the hand moved `before` and `after`: its `shifts`, the `frets`
it went over and its `stretches` over more than four frets. The `fretting`
subcommand reports the same for a song file, with every note it would move
(`moves`: where it is, `from` and `to`), and changes nothing.

Piano roll note editing (`roll-add`, `roll-move`, `roll-length`, `roll-remove`)
places and edits notes on the written grid by measure, whole-note offset (e.g.
`1/4`), voice `1..4`, staff, and pitch (`C#4`) or MIDI key (`60`), filling
leading gaps and freed tails with rests, splitting rests around notes, joining
matching chords, writing cross-barline ties, and placing fretted notes near the
hand (ADR-0196) or keeping finger-locked strings.

`tuning` gives a fretted staff (the track's first unless `staff`) another
tuning, a preset such as `guitar-drop-d` or open strings from the lowest
(`D2 A2 D3 G3 B3 E4`), and capo (ADR-0046); either left out stays as it is.
Notes keep their pitches and move to frets that play them, as `transpose`
places them; with `frets` they keep their frets and sound what those play
now, spelled in the key. A note the new tuning cannot play rejects the step.
The tuning is the one the staff starts with, until its first change; with
`from <m>` the strings change from measure m to the next change instead
(ADR-0201), the same two ways, as many as the staff has, and `none` (or the
tuning in force before m) takes the change at m away; a change keeps the
capo. The output gives each track's `tuning` (its first staff's; `null`
without strings), `capo` and `tuningChanges`, each `measure` and its
`tuning`; the text form adds each change as `D2 A2 D3 G3 B3 E4 from measure
8`.

Keyboard entry steps work at a caret, as the editor's keys do (ADR-0021):
`caret <track> <m> <beat> [string]` places it in the first voice, `voice <1-4>`
takes it to that voice of its measure (typing then goes there),
`swap-voices <1-4> <1-4>` exchanges two voices in the caret's measure,
`move-voice <1-4> <1-4>` moves one voice's beats into another without notes and clears the source,
`clear-voice` empties the caret's current voice in its measure, `right`, `left`, `up`, `down`,
`next-measure` and `previous-measure` move it, `fret <n>` types a fret on its
string (adding a beat of the input duration on the free slot after the last
beat of a short measure), `pitch <C|D|E|F|G|A|B>[octave] [add] [string <n>]` types a note name,
without an octave in the octave nearest the previous note (with `add`, above the beat's highest
note), and with an octave (`pitch E5 [add]`) puts the note where the staff writes it, as a
click does, joining a chord in its place among the notes (ADR-0200). On
tablature the note goes on the string that moves the hand least from the
notes before it, on no string of another voice or of the chord it joins;
`string <n>` puts it on that one, and is refused when its open string is
higher than the note (ADR-0503). `shift
<semitones>` moves the caret's note, `string <up|down|n>` moves it to the
nearest free string above or below that plays its pitch, or to string `n`,
with the notes tied to it, the caret following, `shift-string <up|down>` moves the caret's note
and its tied continuation chain to the next reachable free string above or below
("Move note to another string"), `duration <d>` sets the input duration and
the caret beat's (moving the caret to a beat gives the input duration that
beat's, as in the app; the free slot leaves it as it was, ADR-0127), `delete` removes the note on the caret's string (on a staff
without strings, the beat's notes; on a rest, the rest), `delete-beat` the
whole beat, and `insert-rest` adds a rest before it. `typing <insert|overwrite>` sets how
they type on a beat: `typing insert` makes
`fret` and `pitch` (without `add`) on a beat put a new beat of the input
duration before it, pushing the rest of the measure on, and `typing overwrite`
makes them change the beat again; while insert mode is on, the JSON output has
`"typing": "insert"` and the text a line `typing: insert`. On a percussion staff the
caret's string is a drum lane, from the crash at the top to the hi-hat pedal
(ADR-0035): `drum [key]` toggles the lane's piece on the caret's beat, with a
key that General MIDI key's lane (moving the caret to it), and `delete` removes the
lane's piece only. `effect
<tie|legato|slide|bend|vibrato|palm-mute|dead-note|let-ring|harmonic|ghost|accent|staccato|tenuto|staccatissimo>`
toggles a note effect on the caret's notes (ADR-0037): `tenuto` with
`staccato` is portato (ADR-0088), and `staccatissimo` takes the place of a
staccato (ADR-0094). `palm-mute <1..100|none>` says what per cent of the palm is
on them (ADR-0523).
`bend <none|bend|release|pre-bend|pre-release> [cents]` sets a bend on them
(ADR-0055), `release` a bend and its release, `pre-release` a pre-bend and its
release, up by
`cents` (a full step, 200, by default).
`strum <down|up|none> [brush|arpeggio|rasgueado] [ticks] [percent before]`, `pick
<down|up|none>` and `tremolo <8|16|32|none>` set the strum, the pick stroke and
the tremolo picking of the caret's beat (ADR-0056). A strum is a brush unless
it says `arpeggio` or `rasgueado`, and may say how many ticks it takes (480 a
quarter note) and the per cent of them before the beat: `strum down arpeggio 120
50`. `scrape <down|up|none>`, `golpe <on|none>`, `fade <in|out|swell|none>`,
`stress <sf|sfz|fp|none>`, `bar-vibrato <slight|wide|none>`, `bowing
<pizzicato|arco|none>` and `buzz-roll <on|none>` set the other marks of the beat,
`sticking <right|left|none>` the hand of a drum stroke, `hat-pedal <0..127|none> [0..127]`
how far open a hi-hat is, from 0, open, to 127, shut (ADR-0508), and where its pedal goes
while it rings (ADR-0511), and `grace <flam|drag>`
the small strokes before it (ADR-0478). `slide-in
<from-below|from-above|none>`, `slide-out <shift|legato|downwards|upwards|none>`,
`vibrato <slight|wide|none>`, `accent <accent|marcato|none>` and `harmonic
<natural|artificial|pinch|tapped|semi|none>` set those effects of the caret's
notes to any of their kinds (ADR-0058). `whammy <dive|dip|pre-dive|return|none>
[cents]` gives the caret's beat a whammy bar (a step down by default, up for
positive cents) and `bass <tap|left-tap|slap|pop|none>` a bass technique (ADR-0060).
`hairpin <crescendo|diminuendo|none>` puts the caret's beat under a hairpin;
neighbouring beats with the same one share a wedge (ADR-0078).
`slur <on|none>` slurs the caret's beat to the next beat of its voice: a slur
runs over the beats slurred in a row to the beat after the last (ADR-0086).
`fermata <short|normal|long|none>` holds the caret's beat, a note or a rest,
half as long again, twice or three times as long (ADR-0085).
`ottava <8va|8vb|15ma|15mb|none>` puts the caret's beat under an octave line:
standard notation writes its notes one or two octaves nearer the staff, and
neighbouring beats with the same one share a line (ADR-0089).
`trill <on|semitones|none> [16|32|64]` trills the caret's notes: `on` each to
the next step up in the key, a number that many semitones up (or down when
negative, at most 12), at thirty-seconds unless a speed says otherwise
(ADR-0090). `ornament <mordent|upper-mordent|turn|inverted-turn|none>` gives
them a mordent or a turn (ADR-0091).
`fingering <1|2|3|4|5|t|none>...` gives the caret's notes their fingers, one for all or
one per note from the lowest up: `1` to `5` from the thumb, or on a fretted
staff `t` and `1` to `4` from the index, `none` for none; `pluck
<p|i|m|a|c|none>` gives them the finger that plucks them on a fretted staff
(ADR-0093).
`pedal <down|change|none>` puts the caret's beat, a note or a rest, under the
sustain pedal: beats under it in a row share a pedalling, and `change` lifts
the pedal and presses it again where the beat starts (ADR-0092).
`breath <comma|caesura|none>` puts a breath mark or a caesura after the
caret's beat, whose notes then end a little early (ADR-0095).
`wah <open|closed|none>` marks the wah pedal fully open (`o` above the staff) or
fully closed (`+`) from the caret's beat on, a note or a rest, until the next
mark (ADR-0429).
`grace <semitones> [duration] [on]` adds a grace note that many semitones from
the caret's note (on its string on a fretted staff, the lane's hit again on a
drum staff), an eighth before the beat unless a duration or `on` says
otherwise, and `grace none` removes the beat's grace notes (ADR-0079).
`chord <name|none>` names the caret's beat with a chord symbol, its diagram
from the beat's frets on a fretted staff when two or more notes have one, and
`none` takes it away (ADR-0080). `text <words|none>` writes words above the
caret's beat, and `none` takes them away (ADR-0081). `room <spaces|none>` gives the
caret's beat room before its column, a multiple of 0.25 staff spaces from -2 to
10 (less room stops at the ink), and `none` takes it away (ADR-0152).
`clef <treble|treble-8vb|bass|bass-8vb|alto|tenor>` changes the clef of the
caret's staff from the caret's measure on; the staff keeps its octave, so `clef
bass` on a guitar is the octave bass clef, and the clef of the measure before
removes the change. Drum staves keep their clef (ADR-0087).
`simile <1|2|none>` writes a repeat sign: `simile 1` makes the caret's measure
repeat the measure before it, `simile 2`
the caret's measure and the next repeat the two before them; their own music
goes. `simile none` takes the sign away, from both measures of a two-measure
repeat, and writes out the music it played. Nothing changes without enough
measures of the same length before (ADR-0102).
`lyrics <verse> <measure> <text>` types verse `verse` (0 for the first) of the
caret's staff from measure `measure` on, a syllable for each note of its first
voice: spaces and hyphens part the syllables, one more space leaves a note
blank, `_` after a syllable holds it and `+` is a space inside one. What the
verse held from there on is replaced, syllables after the last note are dropped
with a warning, and `lyrics <verse> none` takes the verse away (ADR-0084).
`lyric` edits the rows `ghostnote-cli lyrics` prints for the caret's staff
(ADR-0480), its words parted by the rules of Spanish or only at hyphens.
`lyric <spanish|hyphens> line <row> <text|none>` types a row, a note for each
syllable. `lyric <spanish|hyphens> move <row> <syllable> <note>` puts a syllable
on a note of the row, which it shares with the one before when that is there.
`lyric <spanish|hyphens> <cut|push> <row> <syllable>` ends the line before a
syllable: `cut` leaves what follows on its notes and `push` sends it to the next
row. `lyric <spanish|hyphens> <settle|join|run-on|split-note> <row>` places the
syllables by themselves again, makes one line of the row and the one before it
or, for a line with more syllables than notes, goes on over the next row when it
is empty or parts the row's longest note in two.
`lyric <spanish|hyphens> pour <row> <line / line ...>` spreads a text over the
phrases from a row on, `[headings]` to their sections, with a warning for each
line without notes. `lyric <spanish|hyphens> <part|clear>` parts every line
again by the rule named, or takes every verse away.
`dynamic voice <ppp|pp|p|mp|mf|f|ff|fff|clear>` changes the passage in the
current voice. `dynamic voice clear` restores the level preceding the
current mark. Both follow ties and leave the other voices untouched.

`dynamic <ppp|pp|p|mp|mf|f|ff|fff>` sets a dynamic from the caret's beat until the next change
of dynamic, over every voice of the staff (ADR-0047); notes typed later take the
dynamic in force at the caret.
`velocity <1..127|+n|-n|dynamic>` sets a per-note velocity override (`1` to `127`) or
offset (`+n` or `-n`, `-127` to `+127`) on the caret's notes and any notes tied to
them, or `dynamic` to inherit written dynamics and accents again (ADR-0303).
`timing start <+n|-n|0>`, `timing length <1..61440|written>`, and `timing written`
set or reset per-note played start offsets (`-7680..+7680` ticks) and hand-set
played lengths (`1..61440` ticks, or `written` to follow notation and
articulations again) on the attack note of the caret's tied chain (ADR-0306).
The output includes `"caret"` and `"input"`.

`sequence`, `render-audio` and `play` play a song for practice (ADR-0024):
`--speed` from 25 to 200 percent of the written tempo, and `--metronome` clicks
every beat on a track after the song's last. Their JSON says `"speed"` (1 for
the written tempo) and `"metronome"`; `sequence` puts them after
`"duration"`, the others at the end. `sequence --count-in-at SECONDS` adds
`"countIn": {"clicks", "interval"}` after them: the count-in for playback
from there. `play --count-in` clicks it before playing, and `--loop FROM TO`
loops a passage, or `--loop-named NAME` one of the song's named loops, from
the first time its first measure plays to the end of its last measure played
from then on (ADR-0197); without `--seconds`, a looped `play` stops after
going round the loop twice. When blocks were rendered, `play` prints an
`audio-blocks:` line (sample rate, block size, budget, median, 99th percentile,
worst, and overruns) and includes `"blocks"` in its `--json` output. `trainer` takes `--loop-named` too.

`trainer` plays a loop pass after pass with the speed trainer (ADR-0195), on a
player rendered block by block with no device: the first pass at the first of
`--speeds`, then a step of `--step` percent towards the second every `--every`
passes. `--loop` is in seconds at the first pass's speed; each pass loops the
same place in the music. The song of a pass at another speed is handed over
while the pass before plays, by the `TrainerSession` the app uses (ADR-0404). It plays up to the first pass at
the last speed, that one too, or `--passes`. The JSON has `"trainer"` (with
`"length"`, the first pass at the last speed), `"seconds"`, `"peak"` and
`"passes"`: each `{"pass", "speed", "from", "to", "handedOver", "played",
"peak"}`, `played` being the seconds the pass lasted, which is its loop's
length at its speed.

A song whose tracks change volume, pan, a send or program as they play (ADR-0191,
ADR-0208, ADR-0456) gets `"mixPoints"` at the end of `sequence`'s JSON: each change
every time it is played, as `{"track", "parameter", "time", "value"}` and
`"gradual": true` for one that moves on to the next; `import`, `dump` and `edit` count each track's
`"mixChanges"`.

`render-audio` writes the song to `--out` as it renders it, a second at a
time, so its memory does not grow with the song (ADR-0210). `--format` is
`wav16` or `wav24`, both dithered (TPDF, from a fixed seed: the same song
makes the same file; `--no-dither` rounds without it), `wav32f`, the samples
as they are, `flac16` or `flac24`, lossless, rounded and dithered as WAV is,
or `mp3` (LAME) or `ogg` (Ogg Vorbis), at a variable bit rate whose
`--quality` goes from 0 to 1 (0.8 for MP3, 0.6 for Vorbis; ADR-0251). Without
`--format` it is the one `--out`'s extension names (16 bits for WAV and FLAC),
`wav16` for any other; a `--format` that another extension contradicts is
refused. MP3 takes 8 to 48 kHz. `--measures FIRST LAST` (written measures, from 1)
or `--loop-named NAME` renders only that passage, from the first time it
plays, as playback plays it from its start, paused at its end, with the tail
after it. `--stems` writes one file per track heard (mute and solo), and the
metronome's when it clicks, beside `--out`: `song.wav` gives
`song-2-Bass.wav`; while the mix stays under the limiter's knee they sum to
it. The tracks' effects, the sends and the buses (ADR-0340) are heard, in the
mix and in each stem, as playback plays them. `--no-master` leaves out the
master: its chain of effects and the soft limiter every mix goes through: the
tracks and the buses summed and nothing else, so stems always sum to the
mix. `--normalize peak` brings the largest sample to `--target` dBFS (-1 by
default); `--normalize loudness` brings the integrated loudness (ITU-R
BS.1770-4, gated as EBU R 128) to `--target` LUFS (-14 by default), the gain
stopping where the true peak reaches `--ceiling` dBTP (-1 by default; the
peaks between the samples, four times oversampled, ADR-0348). The song
renders once, into a scratch file beside `--out` that is measured, read back
and scaled; stems take the mix's gain, so they keep their balance
(ADR-0252). Every file is written under another name and renamed once all are
whole. Every render measures the mix's loudness and true peak, and the text
says them as written: `loudness -14.0 LUFS, true peak -1.0 dBTP`. A limiter
at the end of the master (ADR-0348) takes the soft limiter's place, and its
lookahead is made up for: the file starts where the song does. The JSON adds
`"format"`, `"bits"` (null for MP3 and Vorbis), `"dither"`, `"quality"` (null
for WAV and FLAC), `"master"`, `"normalize"` and `"target"` (null when not
normalised), `"ceiling"` (null unless normalised to a loudness), `"range"`
(`{"from", "to"}` in seconds, or null) and `"files"`, each `{"path", "track",
"name", "frames", "peak", "rms", "loudness", "truePeak", "gain"}` (`"track"`
null for the mix, `"loudness"` in LUFS, null for silence, `"truePeak"` as a
gain like `"peak"`, `"gain"` 1 unless normalised); `"peak"`, `"rms"` and
`"truePeak"` are then the loudest file's, and `"loudness"` the mix's (null
for stems alone). Events are logged only with `--events`.

`render-audio` and `play` play the tracks through the built-in synthesizer, or
through a SoundFont (SF2 or SF3) with `--soundfont` (ADR-0043): each track
plays its instrument's General MIDI preset. `render-audio --json` says
`"soundFont"` (the file, or null) and each track's `"sound"`: the timbre's name,
or the preset's. A track that does not sound as it should says why: `"reason"`
is `"nearest"` when the SoundFont has not its preset, or `"unavailable"`, with
the `"detail"`, when its own instrument did not open, and `"missingSamples"`
counts the samples of its instrument that could not be read; the text says the
same beside the sound. `render-audio` and `play` also name each of those samples
as a warning. `soundfont FILE --json` lists the presets as
`{"bank", "program", "name"}`, by bank and program.

With `--sfz` an SFZ instrument plays every track but the percussion ones,
which stay on the SoundFont or the built-in synthesizer (ADR-0066).
`--sfz guitars=FILE` plays only the tracks of a General MIDI guitar (programs
25 to 32 as GM numbers them), `--sfz basses=FILE` only the basses' (33 to 40),
`--sfz percussion=FILE` a sampled kit on the percussion tracks (ADR-0507), and
`pitched=FILE` is the same as `FILE`. The option repeats: a later
instrument takes its tracks from the earlier ones, and a file named twice is
read once. `render-audio --json` says `"sfz"`, a list of `{"file", "tracks"}`,
and the tracks an instrument plays sound as its name. `sfz FILE --json` reads the instrument and its
samples: `{"file", "name", "regions", "samples", "sampleBytes", "lowestKey",
"highestKey", "missingSamples", "asWritten", "skippedHeaders", "techniques",
"loadSeconds"}`. `asWritten` says how much of the file plays as it is written
(ADR-0473): `{"regions", "playedWhole", "notPlayed": [{"opcode",
"regions"}], "idle": [{"opcode", "regions"}], "ignored": [{"opcode",
"why"}]}`, counted over the regions with a sample before any is read; a
region is played whole when every opcode that reaches it, from its headers or
a `<control>` before it, is played, idle or left out on purpose (`ignored`,
with the reason). `idle` names the opcodes that change nothing at the
controllers' standing values (a vibrato on a wheel at rest, an LFO's speed
when its every depth is so); `notPlayed` names each other opcode; both by
kind, numbers as `N`, with the regions each reaches, most first.
The text form prints the same counts. With `--no-samples` it reads the text
only and prints `{"file", "name", "regions", "asWritten", "skippedHeaders"}`,
fast enough to sweep a folder of libraries. `techniques` gives the library's control
for `"palm-mute"`, `"dead"`, `"harmonic"`, `"tap"`, `"slap"` and `"pop"`
notes, the `"plain"` keyswitch that a MIDI export brings plain notes back with
and the `"legato"` one: `{"keyswitch"` or `"cc": N, "label"}`, or null when the
library names none (the sampler then imitates a touch and plays the bass
techniques plain; ADR-0068, ADR-0070, ADR-0445); it fails when no sample can be read.
`sequence --notes` prints each played note's time, location, sounding MIDI key
and final velocity; when a note carries a per-note velocity override or offset,
`--json` adds `"velocityMode"` (`"offset"` or `"value"`) and `"velocityValue"`,
and the text appends `(offset +15)` or `(value 110)` after the velocity.
When a note carries a played timing override, `--json` adds `"startOffset"`
and/or `"playedLength"`, and the text appends `(start +120)`, `(len 480)`, or
`(start -120 len 480)`. After the string comes what strikes it, as written or
as the track's playing style gives it (`"stroke"` in `--json`, ADR-0495):
`down`, `up`, `finger`, `middle`, `slap`, `pop` or `tap`; on drums, where its
player chose to strike (ADR-0514): `edge`, `rimshot` or `off-centre`.
`sequence --events` prints each event's `time`, `kind` (`on`, `off`,
`legato`, `pitch`), `track` and `key`, then the `velocity` of an attack or
release, the `cents` and `velocity` of a note joined to the key (a hammer-on
or pull-off), or the `cents` and `glide` seconds of a pitch change. An attack
with the sustain pedal down adds `"sustainPedal": true` (ADR-0516).
In a track that sounds one key on two strings at once, where the key does not
tell the two notes apart, each event also says its `string` (ADR-0486); so do
those of `render-audio --events`.

Run it with `python scripts/ghostnote.py cli -- <args>`. Conventions:

- `--json` prints exactly one JSON object on stdout, a failure too; human text
  otherwise.
- Exit code 0 on success (and `--help`), 1 on a runtime error, 2 on bad arguments.
- A failure says how to put the call right (ADR-0230). With `--json` it is
  `{"error": {"message", "hint", "valid"}}` on stdout: `hint` says how the
  call is written (a step's forms, then what else puts it right; the command
  whose `--help` shows a call the parser refused), `valid` the names allowed
  where the call gave another (every instrument preset, tuning preset, key,
  or word a step takes there; the nearest steps to a verb not known), each
  null when there is none. Without `--json` it goes to stderr as
  `error: <message>`, then `hint: ...` and `valid: a, b, c` when there are.
  A command builds one as a `Failure` (`src/common.hpp`), a step as a
  `StepSyntaxError` carrying the names; the names come from where they are
  read (`src/names.hpp`, `core::EnumNames`), never from a list of their own.
- A subcommand that reads a song declares its file with `addSongFile()` and
  opens it with `openSong()` (`src/common.hpp`): a `.ghost` file or any file
  `import` reads. A failure names the file, and gives the extensions read
  when it has another; what opening it could not keep (what a newer
  Ghostnote added, ADR-0139, or what the format imported holds and a song
  does not) goes to stderr as `warning: <file>: ...`, which leaves `--json`'s
  output alone.
- A time signature, a tuning, a key and a duration are read from words by
  `src/values.hpp`, in the steps library, the same for a command's option and
  an edit step's word, each failing with how it is written; `--measures FIRST
  LAST` counts both from 0 wherever it does (`readMeasures()`, ADR-0263).
- Arguments, file paths and output are UTF-8 on every platform. On Windows an
  application manifest (`ghostnote-cli.manifest`) makes UTF-8 the process code page,
  so paths such as `canción-曲.gp` reach the commands intact.
- New features add a subcommand here *and* cases in `tests/cli/cases/`: what
  to run, the exit code and the output it must give, as data (ADR-0213).
- Subcommands are grouped in `src/*_commands.cpp` (audio, theory); each registers
  itself with a callback that stores its exit code in the shared `Context`.
- The steps of `edit` are parsed and run in `../steps/src/edit_steps.cpp`, in the
  shared `ghostnote_steps` library (ADR-0218, ADR-0452): `runStep()` throws `StepSyntaxError` for a step that
  is not well formed (exit 2) and lets what the song refuses through (exit 1).
  The caret and the input duration of a run of steps are a `core::EditSession`,
  the one the app's keys use (ADR-0127).
  Each step is declared once, as a row of the table `kSteps` at the end of
  that file: its verb, its forms and the function that reads its words and
  runs it. The function's shape says what the step reads: the song, what the
  run carries (`StepState`), the caret, the session it changes, or the undo
  history. `stepForms()` lists the forms of every row, which `edit --help`
  prints, and a verb no row declares is unknown. A new step is a function
  and a row; one that reports something also adds a field to `StepState`,
  which `edit_commands.cpp` prints in JSON and in text.
  An entry step core refuses fails with `refused: <name>`, the `Refusal`'s
  name (`off-the-neck`, `needs-strings`, ...); one that nothing at the caret
  takes is a warning on stderr, and the steps go on (ADR-0180).
  `tests/cli/test_edit_steps.cpp` runs steps against a song with Catch2; the
  `cli.edit_rejects_*` cases check the message each step fails with.

- **May depend on:** every Ghostnote module except `app`. **Must not include:** Qt.

### Replay a streamed completion

`ghostnote-cli --json chat-replay --loop tests/chat/streams/read.sse`
consumes a recorded server stream. Each `data:` line is a completion chunk
or `[DONE]`. Lines starting with `prompt: ` and `reply: ` supply player text
and tool replies. `cancel` stops a turn. An optional initial `address: ` line
tests destination checks. The command sends nothing and executes no tool.
The trace includes the outgoing requests, calls and answer. A turn allows
16 calls. Before a request, older tool results are shortened first, then
whole turns are removed. The window estimate counts three UTF-8 bytes per
token including JSON, with one eighth reserved for the answer (ADR-0452).
## Percussion (ADR-0458)

The caret accepts `percussion hit <id>`, `percussion extract <group>`,
`percussion mix <group> <volume> <pan> <mute> <solo>`,
`percussion brushes <0|1>`, `percussion assign <source> <id>` and
`percussion microphone <controller> [level]`: how loud, 0 to 127, a sampled
kit plays the microphones of that controller; as the kit has them with no level
(ADR-0515).
In compact notation, `d46/hit=92/src=2` keeps MIDI 46, the half-open
hi-hat and the second entry of the track's source kit.

`--json instruments` lists stroke IDs, playback keys and group numbers. Edit steps include `percussion hit 92`, `percussion assign 1 42` (one-based source slot), `percussion brushes 1`, `percussion mix 9 75 -25 0 0` (group, volume, pan, mute, solo), and `percussion extract 9` (congas).
