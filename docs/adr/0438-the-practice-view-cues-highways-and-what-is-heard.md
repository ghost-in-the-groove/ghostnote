# 0438. The practice view: cues, highways, what is heard and the order of the work

- Status: Accepted
- Date: 2026-12-12

## Context

Milestone 13 (`docs/roadmap.md`, "The practice view") lets a player learn,
rehearse and polish a song on the instrument: the notes of a track come
towards the player along a highway made for that instrument, in step with
the score, the tablature and the sound, and a player who plugs in a MIDI
instrument or a microphone has the playing heard and judged. Players know
the idea from Rocksmith (guitar and bass), Synthesia (keys), Clone Hero
(drums and guitars with buttons) and SingStar (the voice). Each of those
needs songs prepared for it. Ghostnote already holds the song as it is
written and as it is played, so any song it opens can be practised with
nothing made by hand. The look, the colours and every asset are Ghostnote's
own; nothing is taken from those programs (golden rule 6).

What exists:

- the song as it is played, `audio::Sequence`: measures in play order with
  repeats unrolled and notes in seconds, each `PlayedNote` (64 bytes) knowing
  its string, whether it is struck or joined to the note before it, and the
  written note it comes from (ADR-0017, ADR-0023, ADR-0211); playback holds
  one and shares it with the lower panel (ADR-0405);
- the transport: `Player::position()` from an atomic count of frames, the
  speed from 25 to 200 %, the count-in, the A-B loop, loops saved with the
  song by name, the speed trainer and the session that hands it each pass
  (ADR-0024, ADR-0195, ADR-0197, ADR-0404), a recording played along
  (ADR-0380);
- the fretboard and the keyboard in the lower panel, drawn from the same
  played notes, with the next notes, the scale and a left-handed neck
  (ADR-0377, ADR-0378), and the piano roll (ADR-0300);
- the techniques of a note and of a beat in `core/effects.hpp`: bends,
  slides, notes joined, vibrato, harmonics, palm mute, dead and ghost notes,
  let ring, tremolo picking, trills, tap, slap and pop, pick strokes and
  strums, accents, a finger for each hand, grace notes, pedal marks and
  spans, breath marks, lyrics by syllable, dynamics and a note's own
  velocity; a drum kit as General MIDI keys by piece;
- the strings and frets that keep the hand from jumping (`chooseFrets()`,
  ADR-0196), tunings that change during the song (ADR-0201), capos, up to
  twelve strings;
- a pitch detector (YIN) that says how clear its answer is, a microphone
  input of its own device with a ring the audio callback fills without
  locks, and a tuner on top (ADR-0028, ADR-0029); the attacks of a
  recording found in a file (ADR-0380);
- a MIDI input port read through a queue, used by the pedal (ADR-0199);
- panels that move between the window's edges and float in a window of
  their own (ADR-0421); four themes, one of high contrast; a colour for
  each track (ADR-0419).

What is missing:

- anything that turns the played notes into what to play on an instrument
  and when, apart from the two views above, which keep it to themselves;
- a clock finer than the audio block: the window reads the position on a
  16 ms timer, enough for a cursor and not for notes that must move
  smoothly at any refresh rate;
- drawing on the graphics card: the score, the piano roll and the
  instrument view are painted on the processor, the app links neither Qt
  Quick 3D nor shaders of its own, and continuous integration has no
  graphics card;
- the latency of a device, going out or coming in, which nothing reports
  or measures;
- notes found in live sound (the attacks, the ends, several at once), and
  MIDI notes kept with their time: a note from the port is only matched
  against the pedal's triggers;
- anything that compares what was played with what is written, and
  anywhere to keep how a player did.

The milestone is large, and its parts are tasks of their own. They need the
same decisions first, which this ADR settles once, as ADR-0340 did for the
mixing effects and ADR-0410 for the guitar rig: what a highway is and where
its code lives, the clock everything reads, how it is drawn without costing
the editor or the audio thread anything, how playing is heard and judged
without one depending on the other, where a player's history is kept, and
the order of the pull requests.

## Decision

### 1. One view, panes and highways

The request behind the milestone lists eight ways to look (classic,
instrument, highway, waterfall, hybrid, immersive, split screen, band) and
ten ways to practise. Built as modes they would be eighteen states to keep
in step. They are instead a few choices that do not depend on each other:

- **The practice view** is one panel (ADR-0421). It docks at an edge beside
  the score, floats in a window of its own, which may stand on another
  display, or fills the window, on request the whole screen.
- It holds one or more **panes**. A pane shows one track on one
  **highway**; several panes stand side by side or stacked.
- A highway has a **kind**, taken from the track: strings, keys, drums,
  fretless, pitch, or generic for anything else. Each kind draws in depth
  (the cues come towards the player) or flat (they fall), the same data
  through another projection.

So the classic view is the window as it is, with the cursor on the score;
the instrument view is ADR-0378's; hybrid is the panel docked; immersive is
the panel filling the window; split screen and band are several panes. Every
pane and the score read one transport, so changing any of this while the
song plays cannot lose the place: there is no second position to keep.

The view only reads. Nothing it does edits the song or marks it as changed.

### 2. Where the code lives

A new module, `src/practice` (`ghostnote_practice`): std, core,
`ghostnote_audio` and yyjson; never Qt or JUCE. It holds what is musical and
can be tested without a window: the kinds, rows and cues (section 3), the
judge and its verdicts (section 10), the rules of practice (sections 11 and
13) and the practice log (section 12). Its first pull request adds its rule
to the architecture guard and its row to the module table.

- `ghostnote_audio` gains what is signal or transport: the song's clock
  (section 4), the heard notes and the detector that finds them in sound
  (section 9), the hold of the wait (section 11).
- `ghostnote_audio_juce` gains what touches a device: latencies reported,
  a chosen input channel, MIDI messages stamped where they arrive.
- `ghostnote_app_view`, which has no Qt Quick, gains each kind's geometry,
  as `instrument_view.cpp` holds the fretboard's: where a row and a cue
  stand, as numbers a test reads.
- `src/app` gains the drawing and the panel.
- `ghostnote-cli` reaches everything but the drawing (section 16).

The request's nine engines map onto these without a class for each: the
timeline is the sequence read through `cues()`; the practice engine is the
transport that exists plus section 11; the visualisation engine is section
5; the analysis, feedback and adaptive engines are the judge, its verdicts
and the trainer's rule; analytics is the log.

### 3. Cues and rows

A **cue** is one thing to play: `practice::Cue` holds its start and end in
seconds, its **row**, the marks that say how it is played, and the index of
the played note it comes from, through which the written note, its string,
fret and finger are read when needed. A row is one string, one key, one
piece of the kit or one pitch, as the kind decides.

- **Nothing held twice.** `cues(sequence, song, track, from, to, out)`
  finds the played notes of a span by their time, as the lower panel does,
  and writes cues into a vector the caller keeps, so a steady state
  allocates nothing. No list of the whole song's cues is ever built. What a
  kind needs for a whole track (the hand's place along a neck, a
  keyboard's range) is worked out when a pane first shows the track and
  again when the sequence changes, a few bytes per played measure.
- **One cue for one written note.** Every attack of a tremolo, a trill or
  an ornament is a played note of its own that points at the same written
  note: they make one cue with the mark of the technique, since nobody
  reads or judges thirty-second notes one by one. A tied chain is one
  played note already. A note joined to the one before it (`struck`
  false) is a cue with the mark of a hammer-on, a pull-off or a slide.
- **Marks from one table.** A table gives each technique of the model its
  mark; a test holds every technique to be on it or on a list of those not
  shown, with why, so that a technique added to the model is not silently
  missing from the highway (as ADR-0233 holds the app's commands).
- **Kinds from the track**, as `InstrumentViewKind` is chosen today: a
  fretted staff gives strings; percussion gives drums; a keyboard gives
  keys, a staff a hand (the upper the right, the lower the left: the model
  holds no hand, and none is added); a bowed or fretless instrument gives
  fretless; a voice or a wind instrument gives pitch; anything else, and
  any track on request, generic, whose rows are pitches. Generic comes
  with the first task, so every track of every song has a highway from the
  start. A new kind is a function from played notes to rows and a
  drawing; nothing else changes, and a test adds a kind to prove it.
- **Strings.** A cue's row is its string and it carries its fret. The
  hand's place (the lowest fret of a window of four) is read from the
  frets the song holds, with a move told before it comes; a tuning that
  changes during the song and a capo are read where the instrument view
  reads them. Left-handed is the drawing's choice, never the cues'.
- **What comes after the loop's end is the loop's start.** A span that
  crosses B continues at A, and with the speed trainer in the sequence of
  the next pass. Seconds are those of the written tempo, as the lower
  panel's time axis counts them (a sequence's own times its speed), so a
  change of speed moves no cue.

### 4. The song's clock

Everything that shows or judges reads one clock, and that clock is the
audio's: where the song is counts in frames played, never in frames drawn
or in time passed since a start.

- The player stamps each block: the frame it starts at, the steady clock's
  time, the speed and whether it plays, written by the audio thread for
  any reader without a lock and without waiting (two numbers under a
  sequence count; the writer never retries). A reader asks where the song
  is at a moment and gets the stamp carried forward, by at most one block.
- The output device reports its latency, so the clock can answer where
  the song is *heard* at a moment, which is what a highway shows and what
  a player plays to.
- A highway asks for the moment its frame will show. Its motion is then
  smooth at any refresh rate, the same whether a frame is late or
  dropped, and in step with the sound to within the device's reported
  latency and the offset the player sets (section 9).
- Nothing else changes for the audio thread: it allocates, locks and waits
  on nothing new, and plays the same samples with the view open.

### 5. Drawing: time is one number

A frame must cost the song nothing. So the work is split by how often it
happens:

- **When the window of time moves on** (a few times a second), the cues of
  the span in view plus a margin are read on the main thread, turned into
  instances by the kind's geometry (a row, a start and an end in seconds,
  a shape, a colour index, flags) and handed to the graphics card.
- **Every frame**, the drawing sets one number, the song's time from the
  clock, and the projection. Where a cue stands, and whether it is
  coming, sounding or past, is worked out on the graphics card from its
  start, its end and that number.
- **When a verdict lands**, the flag of its instance changes.
- **While the song is stopped or the view is hidden**, no frame is asked
  for. A hidden view gives its buffers and textures back.

Depth is the projection, not a scene: a highway is a few thousand boxes on
a plane, a neck or a keyboard, and lines. The flat form is the same
instances through an orthographic projection.

**The backend is chosen by measurement**, in a task and an ADR of its own
before anything is built on it. Three candidates draw the same 5,000 cues:

1. a Qt Quick item that draws through QRhi into the scene (`QQuickRhiItem`,
   or a render node), with its own instanced draw and three or four
   shaders compiled when Ghostnote is built;
2. Qt Quick 3D, with instancing and custom materials;
3. scene graph geometry with every vertex placed on the processor each
   frame, which needs nothing new and is the baseline.

They are compared on: the time of a frame (median, 99th percentile, the
worst) at 1080p and 4K, at 60 Hz and at the display's own rate, on the
reference machine and on the integrated graphics of the oldest systems
Ghostnote is offered for (The lab); the processor used while it plays; the
size it adds to each package and to memory; what start-up pays with the
view closed; that it draws on every backend Qt Quick picks on the three
systems; and how much code Ghostnote must keep. The first is expected to
win: it adds no module to the package, loads nothing while the view is
closed and fits the split above exactly; Qt Quick 3D brings a scene,
lights and materials a highway does not need, and its cost in the package
must be measured before it is taken. The same task says what is drawn
where Qt Quick has no graphics card to draw with (its software backend):
the flat highway by the painter, or the view not offered there.

**Quality adapts.** Three levels (plain, the default, fine) differ in
antialiasing, the fade of far cues and the light of a row; the view steps
down after frames that keep missing their time and up only after a long
calm stretch, never back and forth. Reduced motion (section 8) holds it at
plain.

### 6. The practice view in the window

- A panel like the others, with a name in the View menu, its keys from the
  key map, and a command for each of its choices; `app.smoke` loads it
  with no warnings and holds its controls to the accessible walker
  (ADR-0235) in every theme.
- **Nothing while it is closed**: no QML of it loaded, no thread, no
  device opened, no file read; start-up and memory as before. Hidden
  after use, it stops asking for frames and frees what the graphics card
  held for it.
- Simple first: it opens on the caret's track with its kind's highway,
  and plays with the transport that is already there. Deep on demand,
  under "Show" as in the instrument view: the kind, depth or flat, how
  far ahead, the colours, the panes.
- `docs/interface.md` says nothing moves while the window is at rest and
  no animation outlasts `calm`. A highway moving while the song plays is
  the music's own motion, as the score's scrolling is; the task that adds
  the panel writes that into `docs/interface.md`. Nothing in the view
  moves while the song is stopped.
- The score stays the product (interface principle 1): docked, the view
  never covers it; filling the window is asked for and left with Esc.

### 7. The highways, kind by kind

Each is a function to rows (section 3), a geometry and a drawing; each
shows only what the model holds.

- **Strings**: a neck in depth with the track's strings and frets; cues
  with their length on their string, the fret on them, chords as one
  shape across their strings with their name where the song has a chord
  symbol; the hit line; the string and fret lit while a note sounds; the
  view moving along the neck ahead of the hand. Marks: bends, pre-bends
  and releases as the cue's own curve, slides, hammer-ons and pull-offs,
  vibrato, tap, slap and pop, palm mute, dead and ghost notes, the five
  harmonics, tremolo picking, let ring, trills, the whammy bar, pick
  strokes and strums, fingers.
- **Keys**: a keyboard with cues falling on it or coming to it, their
  length to scale, a colour for each hand, fingers where written, the
  pedal's spans, loudness in the cue's own look; the range fitted to the
  track or set; one hand practised while Ghostnote plays the other.
- **Drums**: a row for each piece of the kit in use, the bass drum as a
  bar across; open, closed and pedalled hi-hat as shapes of one row;
  ghost notes and accents; flams and drags from grace notes, rolls from
  tremolo; a kit drawn and lit on request. Sticking and which foot are not
  in the model: a task adds them to it, with the formats that carry them,
  before they are shown.
- **Fretless**: a fingerboard without frets, pitch continuous along it,
  positions and their changes, slides and vibrato as curves, up-bow and
  down-bow from the stroke marks.
- **Pitch**: a line of pitch over time for a voice or a wind instrument:
  height, length, loudness, bends and vibrato as the line's own shape,
  the lyrics' syllables under it, breath marks, the range fitted to the
  track; sounding pitch drawn, written names for an instrument that
  transposes (`Instrument::writtenOffset`). Fingering charts for winds
  wait until there is a chart to draw.
- **Generic**: rows by pitch, by voice or by track, flat or in depth, for
  every track that has no kind of its own.

### 8. The look

- Colours come from the themes, as everywhere: a set for strings, one for
  hands, one for the kit's pieces, each checked for contrast in the four
  themes, with sets that hold for the common kinds of colour blindness. A
  shape or a pattern always says what a colour says.
- On request, colour by scale degree, by interval or by the chord's notes,
  from the key and the chord symbols, as the instrument view's overlays.
- Coming, sounding and played cues differ by more than their place.
  Measures, beats and their divisions are lines across the highway;
  sections, tempo and meter changes are written where they fall.
- How far ahead shows is set in seconds or in beats; by default slowing
  the song slows the highway, and on request it keeps its own pace.
- Reduced motion (plain level, no camera travel beyond the hand's moves,
  no flash) and no distractions (nothing but rows, cues and the hit
  line) are settings; high contrast is the theme's.
- A look is kept per kind, and a player's own looks are saved by name.
- Light that says something (a row lit while its note sounds, a hit) is
  part of the highway. Particles and glow are decoration (interface
  principle 5): they come last, off by default, inside the frame's
  budget, and not at all with reduced motion.

### 9. What is heard

Hearing does not depend on drawing, and the practice view works in full
with no input at all.

- **A heard note** (`audio::HeardNote`) is what any input gives: a time on
  the steady clock, a key that may fall between two keys (cents), a level,
  how sure it is, and whether it starts, moves or ends. The song's clock
  turns its time into a place in the song.
- **MIDI.** Messages are stamped on the thread they arrive on. One owner
  in the app opens ports, several at once, and serves both the pedal and
  the practice view; nothing is opened until a pane listens. A MIDI note
  is a heard note with full confidence. A guitar that sends a channel per
  string (ADR-0257) says its string too.
- **Sound.** `audio::NoteDetector`, in `ghostnote_audio` and tested from
  files: attacks found as the sound arrives (the method that finds a
  recording's, made to run on a stream), the pitch by the detector the
  tuner uses over a window sized by the lowest note the track can play
  (not by the lowest any instrument can), ends, and for each how sure it
  is. An attack's time is its own, so the wait for a pitch delays the
  mark on screen and never the judgement of the timing. It reads a chosen
  channel of the input, not the loudest, so that two players on one
  interface are told apart.
- **Told what to listen for.** The judge may give the detector the keys
  it expects next. Then several notes at once are checked against what is
  written (is there energy where this chord's notes and their overtones
  should be?), which is far more robust than naming every note of an
  unknown chord. The detector works without being told; blind detection
  of several notes at once is not planned, and a learned model for it is
  a study of its own if ever wanted.
- **Latency is measured, not guessed.** For sound: clicks played and
  found in the input give the round trip of the two devices, which is
  exactly what separates a note played in time with what is heard from
  where it arrives; kept for each pair of devices and buffer size. For
  MIDI: the output's reported latency, and a test of taps on the
  instrument against clicks for the rest. For the screen: an offset the
  player sets against a moving line and a click.
- **Threads.** Inputs fill queues without locks; a listener off the audio
  threads and off the main thread drains them while a pane listens, and
  only then. The budget: from a string struck to its mark on screen,
  50 ms beyond the device's own latency and the pitch's window.

### 10. The judge

`practice::Judge` takes cues and heard notes and gives verdicts. It knows
nothing of devices or of drawing, and runs the same on a file as live.

- **Targets.** The cues of one track that start together are one target
  (a note or a chord). A cue not struck is a target only for an input
  that can hear it arrive.
- **Verdicts**: hit, early, late, wrong, missed, extra, and **not
  judged**. Each carries the offset in milliseconds and, where the input
  hears them, the distance in cents, the length held against the length
  written and the level against the dynamic.
- **Each input says what it hears** (attacks, pitch, several notes,
  length, level, the string), and only that is judged. A pad says nothing
  of length; a microphone nothing of a dead note's pitch.
- **Never punished for what could not be heard.** A heard note under the
  confidence asked for, a target the input cannot hear, a stretch where
  the input was too loud or silent beyond belief: not judged, shown as
  such and left out of every figure.
- **Windows** in real milliseconds, whatever the speed, in three presets
  (relaxed, normal, strict) that open into their numbers; pitch within
  the cents asked for, octaves forgiven for sound on request.
- **Drums** are judged by piece through the map of the player's kit, with
  the pieces that stand for each other (the hi-hat's states, a rim).
- It runs as the notes come, constant work for each, and gives the same
  verdicts for the same input whatever the size of the blocks it came in.

### 11. What the transport does

Each is a change to what exists, not a second transport.

- **Wait.** The player takes a place to hold at: on reaching it the audio
  thread stops there by itself, to the frame, lets what sounds ring, and
  goes on when told. The judge sets the next hold a target ahead and
  releases it on a hit. A hold set from the main thread once the place is
  reached would always come a block late and let the next notes sound.
- **Passages.** A riff is a loop, by hand or saved by name (ADR-0197); the
  player's own marks for hard passages are those named loops.
- **The trainer by result.** The session that hands the trainer its
  passes (ADR-0404) takes the next pass's speed from its owner; a rule in
  `ghostnote_practice` gives it from the pass just judged: up after
  passes over a mark, down after passes under another, as ADR-0195 steps
  by count.
- Speed, count-in, metronome, the recording played along, mute and solo,
  the backing's level, the MIDI pedal: as they are.

### 12. The practice log

How a player did belongs to the player, not to the song: it is never
written into the song's file, which may be shared.

- A file for each song under the app's data folder, written when a pass
  or a session ends, on a worker, published whole (ADR-0391). Its own
  task and ADR set its format and how a song is told from another: an
  identifier the native format gives a song and keeps through every edit,
  a file of another format by its path.
- It holds sessions (when, track, input, speed, the measures played, how
  long) and, for each written measure, what was judged: counts by
  verdict and the mean and spread of the offsets. From these come the
  heat over the score's measures, the highest speed at which a passage
  was played well, the passages that go wrong most, time practised, and
  one session beside another. Bounded: old sessions fold into sums.
- A player's choices for a song (its panes, its look, its speed) are kept
  there too.
- Exported as JSON and CSV; removed from one place in the settings.
- Heat on the score is a tint the app lays over measures, as it outlines
  the loop (ADR-0172); it lays nothing out.

### 13. Ways to practise

The ten ways are presets of four choices, each of which can also be set
alone, so two ways never contradict each other:

| Choice | Values |
|---|---|
| Who listens | nobody, a MIDI input, a sound input |
| What the transport does | plays on, waits, loops with the trainer by count or by result |
| What shows | everything, less at each good pass, nothing but the hit line |
| When verdicts show | as played, at the end, never |

Free play: nobody listens. Follow along: listens, plays on. Wait: waits.
Speed trainer and riff trainer: a loop with the trainer, as today, now
judged. Adaptive: the trainer by result. Memory: less shown at each good
pass. Performance: verdicts at the end, the whole song. Band: several
panes that listen (section 14). Sight reading (passages not seen before,
shown once) needs passages to draw from and comes with Milestone 11's
lessons.

### 14. Several players

A pane has its own track, kind and input, and so its own judge and its own
part of the log; all read one transport. One interface's channels and any
number of MIDI ports can be heard at once; two sound devices at once are
not opened (each would run on a clock of its own). What each player did
and what all did together are both shown. Playing together from several
machines is not planned; nothing above stands in its way, since a pane's
heard notes could as well come from elsewhere.

### 15. The game

Points, streaks, multipliers, records by song and by passage, medals and
challenges are sums over verdicts, made in `ghostnote_practice` and tested
from files. Off, which is how it starts, nothing of it is computed, shown
or kept, and the view is the plain tool; it is the last thing built.

### 16. `ghostnote-cli` and the tests

Everything but the drawing is reached from the command line (ADR-0003),
names to be settled by each task:

- `cues SONG`: the kind, the rows and the cues of a span, with `--json`;
- `perform SONG`: a stand-in player. It writes what a player with given
  faults would play (late or early by so much, so unsteady, so many notes
  missed or wrong, from a seed) as MIDI or as sound through Ghostnote's
  own renderer;
- `hear FILE`: the notes found in a sound file;
- `judge SONG --heard FILE`: the verdicts for a MIDI or a sound file;
- `latency`: the round trip of two devices (needs them; not run in CI);
- `practice-log`: a song's log listed, exported and removed.

What the tests hold:

- **The loop closed.** A song rendered by Ghostnote and heard by Ghostnote
  is judged without a fault; the same render shifted, detuned or
  transposed is judged late, flat or wrong by that much; noise added
  lowers confidence before it makes a wrong verdict.
- **Faults put in are the faults found.** What `perform` was told to play
  wrong is what `judge` reports, note for note.
- Cues across tempo and meter changes, repeats, endings and jumps, the
  loop's end, a change of speed, the trainer's passes, tunings that
  change, capos, seven to twelve strings, chords, every technique.
- The clock: never backwards while playing, exact across a loop and a
  seek, the same place for any block size.
- The geometry of each kind as numbers (`tests/app`), which is the
  regression test of the drawing: the same instances for the same song on
  every system. Pictures differ between graphics drivers and CI has no
  graphics card, so images are compared only where the lab runs a real
  backend (LAB-11), and hold no merge.
- How well sound is heard (attacks found, pitches right, how late) kept as
  a table in `docs/performance.md`, by instrument and by noise; a change
  that lowers it says why.

### 17. Budgets

Measured with `ghostnote.py usage` and `bench` before and after each task
and recorded in `docs/performance.md`:

- view closed: no figure moves (start-up, memory, idle wake-ups, typing,
  playback);
- view open, song stopped: no frame, no wake-up;
- playing: 60 frames a second without a missed one over ten minutes of
  the large song on the oldest systems named, the display's own rate on
  the reference machine; the main thread's work for the view under
  0.5 ms each time the window of time moves on; no allocation per frame;
- memory: no copy of the song or of its sequence; the buffers of the
  span in view; what a track's hand places and range take;
- an hour of playing with the view open: memory, threads and handles
  flat;
- hearing: nothing while no pane listens; the detector under 2 % of a
  core for one input on the reference machine;
- the judge: under a microsecond for a heard note on the large song.

### 18. The pull requests, in order

Each with its tests and, until the view is in the window, headless. The
order differs from the request's phases in four places: the generic
highway, the judge's core and the stand-in player come first, since they
shape what a cue is and prove every later part without a device; the
flat highway comes before the one in depth, as the proof of the path from
song to screen and the form for weak graphics; latency comes before the
first live verdict, since even MIDI is judged against what is heard; and
chords by ear are checked against the score rather than guessed.

Ground:

1. The module, kinds, rows and cues over a span, the generic kind,
   `cues`; its benchmark and its memory (sections 2 and 3).
2. Strings: string and fret, the hand's place and its moves, tunings
   that change, capos.
3. The table of marks and its test; one cue for a tremolo, a trill, an
   ornament.
4. Cues across the loop's end, jumps, the count-in and the trainer's
   passes.
5. The song's clock and the output's latency (section 4).
6. Heard notes, the judge and its verdicts, `perform` and `judge` with
   MIDI files (sections 9, 10 and 16).

Drawing:

7. The backend measured and chosen, frames timed by `usage` (section 5).
8. The practice view in the window: the panel, one pane, the flat
   highway for every kind's rows, its commands, the place kept, nothing
   while closed (section 6).
9. The string highway in depth: neck, strings, frets, cues, chords, the
   hit line.
10. The view following the hand; left-handed; any number of strings.
11. The marks drawn on strings, pitch marks first, then touch marks.
12. Beside the score, filling the window, the whole screen, floating on
    another display; changed while playing.
13. The look: colour sets, shapes beside colours, colour by degree, the
    grid, how far ahead, reduced motion, no distractions, looks by name.
14. Quality that adapts, the budgets measured on the oldest systems, the
    hour's run.

The other kinds:

15. Keys. 16. Drums, then sticking and feet in the model. 17. Pitch.
18. Fretless. 19. A kind added by a test; generic by voice and by track.

Heard through MIDI:

20. MIDI notes stamped, ports shared with the pedal, live into the judge.
21. Verdicts on the highway and on the score, as played or at the end.
22. The offsets for MIDI and for the screen, their tests, kept by device.
23. The wait (section 11).
24. The practice log, its format, the song's identifier, `practice-log`.
25. The pass's summary; heat on the score; a hard passage looped from it.
26. The kit's map learned; a guitar's string from its channel.
27. The ways to practise as presets in a menu (section 13).

Heard through a microphone:

28. The round trip measured, the input's channel chosen, `latency`.
29. Notes found in sound, `hear`, the table of how well.
30. Judged by ear in the app: the listener, the level and its threshold,
    cents shown live on the pitch and fretless highways.
31. Chords checked against what is written, kept if the table says so.
32. Techniques heard (a bend reached, vibrato, a slide), each kept only
    if it measures.

Practice that adapts:

33. The trainer by result. 34. Hard passages found and offered as loops;
the speed a passage is mastered at. 35. Help that fades; a performance
judged at the end. 36. Time practised, goals, a session beside another,
today's passages.

Several players, and the game:

37. Several panes. 38. An input and a judge for each pane; each player's
figures and all together; a band's session by name. 39. The game
(section 15), then the decoration of section 8. 40. Checked with a screen
reader on each system; sight reading with the lessons.

## Consequences

- Any song Ghostnote opens can be practised as it is: a track with no
  kind of its own still has the generic highway, and nothing is written
  by hand or into the song.
- One position, one clock: the score's cursor, every pane and the judge
  cannot drift apart, and a change of view, layout or kind while playing
  has nothing to carry over.
- A frame costs one number. A long song costs what its span in view
  costs; a faster display costs the graphics card, not the song.
- A new instrument is a function to rows and a drawing. The module, the
  clock, the judge and the log do not change for it.
- Hearing, judging and drawing meet only in cues, heard notes and
  verdicts, three plain values, so each is tested from files and the
  view works with none of the others.
- The stand-in player and the closed loop let the whole chain be proved
  in continuous integration with no instrument, microphone or screen.
  What they cannot prove: how real instruments in real rooms are heard,
  how a highway feels to play to, and frame times on graphics cards
  nobody measured. The first needs recordings made for Ghostnote and
  free to share (`tests/corpus/README.md`); the others a player.
- The app gains its first drawing on the graphics card with shaders of
  its own, compiled at build time; the build gains Qt's shader tools.
  Whether the package gains a module is the backend task's to measure.
- `docs/interface.md` gains the rule for motion that is the music's.
- The practice log is a second file a player may want to back up or move
  with a song; it is exported and removed from one place.
- Not verified here: that `QQuickRhiItem` holds the frame budget on
  integrated graphics; what Qt Quick 3D adds to each package; the
  latency of the attack detector made to run on a stream; how often a
  chord checked against the score passes when it is wrong; that every
  output device reports a latency worth using. Each is measured in its
  task, which amends this ADR if the answer changes a decision.
