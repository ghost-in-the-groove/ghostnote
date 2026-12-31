# ghostnote_audio / ghostnote_audio_juce / ghostnote_audio_fluid / ghostnote_audio_nam / ghostnote_audio_sndfile

`scanLibraries()` (RSE-04) lists candidate files on a worker without
reading their contents. It skips symbolic links and overlapping directories,
stopping at depth 8, 50,000 visits or 4,096 candidates. Inspect
`truncated` and `unavailable` before treating a result as complete. A
`.gp7bank` entry is a candidate until it opens. The scan reports
set filenames under the standard library, without parsing them. On Windows
the default installation can report the registered package version.
An empty version means unknown. Matching filenames do not imply matching
contents.

`openSampleBank()` in the audio file backend reads a selected local
`.gp7bank` on a worker or delegates to the SFZ reader. For GP banks,
`SfzBank::fromSamples()` accepts recordings by opaque identifier and
builds the same playback indices without filesystem lookups. See
[ADR-0471](../../docs/adr/0471-local-sample-banks.md) for limits and mapping.

With explicit local matching, `resolveGpSounds()` prepares the track banks
and kits before playback. The same routes serve offline rendering. Recorded
pick directions, finger alternation, slap, pop and harmonics travel with
the note. See [ADR-0472](../../docs/adr/0472-local-instrument-resolution.md)
for priorities, fallback and memory limits.

For string-specific SFZ samples set `label_cc71=StringNumber` under
`<control>` (any free controller works). Use `locc71=1 hicc71=1` for the
first string, `locc71=2 hicc71=2` for the second and so on. The string
comes from the tablature, even when two positions sound the same pitch.
See ADR-0468 for fallback and release behaviour.

A controller labelled `Stroke` does the same for the hand that strikes: 1 is a
down stroke, 2 an up stroke, 3 a finger and 4 the second finger. Where the
score writes none, down and up go by turns, or the two fingers when `set_ccN`
is 3 or more. `amp_random`, `pitch_random` and `offset_random` make two takes
of a note differ. See [ADR-0493](../../docs/adr/0493-sfz-strokes-and-chance.md).

On a percussion track a stroke plays the key the kit names after it, as
`label_key91=Rimshot` under `<control>` (the names of `core::drumSound()`), or
else its General MIDI key. A note on a key General MIDI has no drum for, under 27
or over 87, plays that key (`PlayedNote::kitKey()`), and `SoundChoice::kit` lists
the keys of the kit with what `label_key116=High crash: bell` says of each:
the stroke, and which take of it. The kit's own groups say what a choke or a closed
hi-hat stops. See
[ADR-0507](../../docs/adr/0507-stereo-samples-and-sampled-kits.md).

A controller labelled `HiHatPedal`, as `label_cc4=HiHatPedal`, is the hi-hat's
pedal, 0 up and 127 pressed shut. Each hi-hat plays with it at its own value
(`PlayedNote::hatPedal`), or at the one its sign stands for, and
`KitKey::pedal` tells the keys it opens. When the pedal moves while the hat rings
(`TrackSound::pedal()`), the sample of the opening it comes to takes over from the one that
rings, no louder than it. See
[ADR-0508](../../docs/adr/0508-how-far-open-a-hi-hat-is.md) and
[ADR-0511](../../docs/adr/0511-a-hi-hat-that-moves-while-it-rings.md).

The sustain pedal is controller 64, with no label: a note struck under a pedal
mark (`NoteStrike::sustained`) plays the regions of `locc64=64` where the
library has them, and those of `hicc64=63` when it does not. See
[ADR-0516](../../docs/adr/0516-the-sustain-pedal-reaches-a-library.md).

The sequence tells every note its stroke, as written or as the track's playing
style has it, and whether repeated notes vary (`NoteStrike::varied`, ADR-0495). On a
track with a human touch the times, the velocities, the ends and the pitch are already
its player's (`core::Performer`, ADR-0513), and `dueAt()` says from when a start of
playback has still to strike a note that came early. Where a drummer chose to strike a
drum goes with the strike as an `Attack`, which a kit with a key for it plays (ADR-0514).

## FreePats dynamics

The optional `scripts/rse_dynamics.py` experiment fits the level of three
dynamic markings to the dry.gp reference passes in ADR-0467. It works only
with the CC0 FreePats bridge instrument shipped with Ghostnote (ADR-0072).
The input folder must contain the SFZ file, samples and licence. The
script verifies each digest and creates a separate, local instrument.

From the repository root with the scores in `build/rse`, put three WAVs
in that folder as `a.wav`, `b.wav`, `c.wav`. These commands assume the
packaging download folder and 44.1 kHz references.

    python scripts/ghostnote.py cli -- --json sequence build/rse/calibration/dry.gp --notes > build/rse/notes.json
    python scripts/ghostnote.py cli -- --json render-audio build/rse/calibration/dry.gp --sfz "build/downloads/guitar-sfz/FreePats Clean Guitar.sfz" --out build/rse/before.wav --sample-rate 44100 --format wav24 --no-master --no-recording
    python scripts/rse_dynamics.py build/downloads/guitar-sfz build/rse/adjusted build/rse/notes.json build/rse/before.wav build/rse/a.wav build/rse/b.wav build/rse/c.wav
    python scripts/ghostnote.py cli -- --json render-audio build/rse/calibration/dry.gp --sfz "build/rse/adjusted/FreePats Dynamics.sfz" --out build/rse/after.wav --sample-rate 44100 --format wav24 --no-master --no-recording
    python scripts/rse_compare.py build/rse/after.wav build/rse/a.wav build/rse/b.wav build/rse/c.wav

Use the same comparison on `before.wav`. A fit uses the whole one-second
window per stroke, including release. It pools two strings at each
velocity and limits gain. It may still fail the level check. It changes
neither timing nor pitch and cannot establish a timbre match. Select the
result with the guitar SFZ control to try it on other music.

## Targets

Five targets with different rules:

| Target | Files | May depend on | Must not include |
|---|---|---|---|
| `ghostnote_audio` | `include/`, `src/` | std, `ghostnote_core` | Qt, JUCE |
| `ghostnote_audio_juce` | `backend_juce/` | std, `ghostnote_core`, `ghostnote_audio`, JUCE | Qt; JUCE types in its public header |
| `ghostnote_audio_fluid` | `backend_fluid/` | std, `ghostnote_core`, `ghostnote_audio`, FluidSynth | Qt, JUCE; FluidSynth types in its public header |
| `ghostnote_audio_nam` | `backend_nam/` | std, `ghostnote_core`, `ghostnote_audio`, NeuralAmpModelerCore, Eigen, nlohmann-json, r8brain-free-src | Qt, JUCE, FluidSynth, libsndfile; any of its libraries in its public header |
| `ghostnote_audio_sndfile` | `backend_sndfile/` | std, `ghostnote_core`, `ghostnote_audio`, libsndfile | Qt, JUCE, FluidSynth; libsndfile types in its public header |

`ghostnote_audio` holds code that is easy to test without a sound card:

- the sequencer (`Sequence`: a song's measures in play order, its notes and
  note events in seconds, kept by track as playback reads them, ADR-0017, and
  `passage()`, when a named loop's measures play, ADR-0197, and `jumpAfter()`, where
  playback leaves the order of the page, ADR-0198, and `performance()`, the notes as
  `core::PerformedNote`, which the MIDI export as it sounds writes, ADR-0440, and `performedPitch()`,
  what moves each voice's pitch as `core::PerformedPitch` (kept only with `SequenceOptions::keepPitch`),
  for the strings' bends, ADR-0443, each note's `Technique` for the keyswitches, ADR-0445; gradual tempo changes speed up or slow
  down along the score, ADR-0082, fermatas hold every voice, ADR-0085, and a
  triplet feel plays pairs long and short, ADR-0104), with accents, ghost notes,
  per-note velocity overrides and offsets (ADR-0303), per-note played start offsets and hand-set lengths overriding articulations and let ring (ADR-0306), staccato, let
  ring and harmonics applied (ADR-0022), portato notes three quarters long (ADR-0088), staccatissimo ones a quarter (ADR-0094), a sixteenth or an eighth taken off the notes before a breath mark or a caesura (ADR-0095), bends, slides and vibrato sent as
  pitch events (ADR-0023), hammer-ons, pull-offs and legato slides as legato
  events (ADR-0070), and strums and tremolo picking
  spreading and repeating attacks (ADR-0025), for as long as a strum says and
  before the beat when it does, `swell()` the volume its fades and fortepianos
  move within a beat (ADR-0478), trills repeating them on the
  note and the other note by turns (ADR-0090), and mordents and turns
  starting their notes with quick notes on the steps of the key (ADR-0091),
  and the sustain pedal holding every note of its track on until it comes up
  (ADR-0092). For practice it plays at 25 % to
  200 % of the written tempo and adds a metronome on a track after the song's
  (`SequenceOptions`, ADR-0024), which `OfflineRenderer` and `Player` play on
  wood blocks at a fixed level. `carriedPosition()` finds where playback
  goes on in a new sequence: the same place in the music after another speed
  or a tempo edit. `secondsIn()`, `secondsAt()` and `shareAt()` turn a place
  written in a measure into the time it plays and back, through its fermatas,
  tempo changes and triplet feel: what the cursor and starting from a note
  use. What a measure holds past its end sounds over the measures played after
  it. Each `PlayedNote` knows where it is written: its measure,
  beat, grace, note and string, the first note of a tied chain and the one
  note every attack of a tremolo, trill or ornament and every pass of a repeat
  is played from, in the 64 bytes it took before (ADR-0211);
- the built-in synthesizer (`Synth`: one track in one `Timbre`, picked from the
  instrument by `timbreFor()`; plucked timbres also play each note's `Touch`:
  palm mute, dead note or harmonic, ADR-0022; `glide()` moves a sounding
  voice's pitch, ADR-0023) and `OfflineRenderer`, which plays a sequence
  through one sound per track into stereo, with an event log (ADR-0018). Each
  track sits in the stereo mix at its volume and pan, and mute and solo
  silence tracks (ADR-0020): the sound of a track they keep quiet does not
  run, its events are only counted and logged, so the output is the same
  byte for byte (ADR-0222); its mix changes move them as it plays, from the
  sequence's `mixPoints()` and `mixValueAt()` (ADR-0191). It renders a range
  as playback plays it from its start, paused at its end, or one track alone
  as a stem (`RenderOptions::range`, `track`, ADR-0210), making only that
  track's sound (ADR-0253); `renderedLength()` says how many frames it
  renders before one is made. It, playback and export run at
  `kDefaultSampleRate` (`sample_rate.hpp`, 48 kHz, ADR-0283) unless told otherwise;
- export as audio (ADR-0210): `renderInto()` writes what a renderer has left
  into an `AudioSink`, a `WavFileWriter` or a file `ghostnote_audio_sndfile`
  encodes (ADR-0251), a block at a time, each block written on a thread of
  its own while the next renders, so memory stays flat however
  long the song, with its progress and a stop; `stemPath()` names a track's
  file beside the mix's. `exportAudio()` writes the mix or a file a track
  heard (`exportFiles()`) as `RenderOptions` says, with or without the
  master's chain (`RenderOptions::master`), normalised to a peak or to a
  loudness when asked (`Normalisation`): measured as it renders into a
  scratch file of floats, then read back, scaled by one gain (the mix's for
  stems) and encoded, so the song renders once. Several files render side
  by side, a stem on each core, the same bytes as one after another
  (ADR-0253). Each file is written under a temporary name and renamed once
  every one is whole; a stop or a failure leaves none (`ExportProgress`,
  ADR-0252, ADR-0293). It reports whether every file was written and the
  mix as written (`ExportReport`): beside stems normalised, the mix measured
  for their gain, so that a caller tells the export's peak and loudness,
  not the first stem's. Every file's loudness and true peak are measured as
  it is written (`RenderedAudio::loudness`, `truePeak`, ADR-0348), and a
  loudness's gain stops where the true peak reaches `Normalisation::ceiling`
  (dBTP);
- loudness (ADR-0252): `LoudnessMeter` measures the integrated loudness of
  ITU-R BS.1770-4, gated as EBU R 128 says (K-weighting, blocks of 400 ms
  every 100 ms, -70 LUFS and 10 LU below), holding a number every 100 ms,
  not the audio; `peakGain()` and `loudnessGain()` give the gain that brings
  a render to a peak, or to a loudness with its peak kept under a ceiling;
  `TruePeakMeter` finds the true peak of BS.1770-4, Annex 2, four times
  oversampled, the limiter's interpolator (ADR-0348);
- meters (ADR-0386, `meters.hpp`, `src/meters.cpp`, `src/meter_taps.hpp`):
  `Player::meter()` gives a `Meter` of a `MeterPoint` (the master after its
  chain, a bus's return, a track after its chain, before its fader), up to
  16 at once. The audio thread copies a read point's frames into a
  `SampleRing` of the meter's own tap, made at the tap's first meter and
  sized for about 150 ms, and with no meter loads one mask a block; a full
  ring drops the newest frames and the reading counts them (`dropped`). A
  generation in each tap's request tells the audio thread where a new
  meter's frames begin, so it never reads its predecessor's. `Meter::read()`
  works them out with `MeterAnalysis`: momentary, short-term and integrated
  loudness from `LoudnessMeter`, sample peaks for each side and their maximum,
  true peaks from `TruePeakMeter`,
  the sides' correlation over 400 ms, the gain reduction of each effect of
  the point's chain and of each band of a multiband one (ADR-0389), and on
  request a spectrum in 31 third octaves. A reading names those effects by
  their place in the chain; `Player::effectIds()` gives their identifiers
  (ADR-0415) in the song last loaded, for the chain of `MeterPoint::place()`,
  so that a display names an effect by its identifier (ADR-0413). A point
  inside a chain, `MeterPoint::before(place, id)` or `after(place, id)`
  (ADR-0424), is fed by an `EffectTap` the chain copies frames into before
  or after the effect, which the audio thread finds by its identifier at
  each block (`MeterTaps::Block::hook()`), following it when the song loads
  again with the chain reordered; with no such point asked for, no tap runs.
  A point inside a rig, `MeterPoint::rigInput(track, rig)`, `rigOutput()`,
  `beforeBlock()` or `afterBlock()` (ADR-0448), is fed the same way by the rig
  (`Rig::tap()`), on any of its paths; its output carries what each block
  takes off, named by `MeterReading::blocks`;
- sound banks (ADR-0043): a `SoundBank` gives each track a `TrackSound`, the
  real-time-safe interface the renderer and the player strike notes on.
  `builtinBank()` wraps the built-in `Synth`; `RenderOptions::bank` and
  `Player::setSoundBank()` choose another, such as a SoundFont. The player
  keeps a track's sound across loads while its instrument stays the same,
  and across banks that make it the same (`SoundChoice::sources`, ADR-0120).
  `SoundBank::choose()` says which sound plays an instrument and why, the one
  answer the app, the CLI and the MIDI export read: its name, whether it is
  the synthesizer's, a SoundFont's or a library's, whether it is its own, the
  nearest there is or what it plays because its own did not open, its drive,
  its techniques and the samples it lacks; `make()` gives that sound.
  `levelledBank()` (`sound_level.hpp`, ADR-0506) wraps the bank the app and the
  CLI play through, so that every instrument is as loud as the next at the same
  fader: it measures each the first time it is made, once, and plays it at one
  gain, the driven guitars 3 dB over the rest;
  A sound with two channels of its own (`TrackSound::stereo()`, a SoundFont's)
  renders them with `renderStereo()` into a right buffer the song is loaded
  with; the mix takes each at twice its side's level, so that the track's pan
  balances them and the middle is as loud as a mono sound's (ADR-0207).
  A track in mono (`core::TrackMix::mono`) has them made one after its effects
  (`EngineTrack::join()`), and `soundsInStereo()` says whether it has two.
  A note goes to its sound as one value, a `NoteStrike`: its key, velocity,
  touch, string and attack, and the velocity written where a player strays from
  it (ADR-0513), which the sequence's events, the notes held over a
  jump and every sound carry whole. `TrackSound` (`track_sound.hpp`) answers
  none of its calls itself, so a sound made of others cannot forget one: a
  sampler or a synthesizer starts from `InstrumentSound`, a sound heard through
  something from `WrappedSound`, and several sounds that share a track's notes
  from `SoundSet`, which is stereo when any of them is.
  A strike keeps an identity from its attack to its release (`NoteStrike::id`,
  ADR-0486), and what follows it names it by a `NoteRef`, so one key on two
  strings is two notes. A bank makes each sound inside one of two adapters:
  `soundByString()`, where striking a string ends what that string was playing
  and, within 50 ms, what it still sounds of the notes let go before (a ghost
  note also has the finger leave it in silence, `NoteStrike::hushed`),
  or `soundByKey()`, for sounds that know a note by its key alone (SoundFonts,
  pianos, percussion). Whoever holds notes holds them in a `NoteTable`.
  A track whose program changes during the song (ADR-0208) plays a set of
  the bank's sounds, one per program (`src/program_set.hpp`): playback turns
  the sequence's program points into `EventKind::Program` events, after the
  releases at their time and before the attacks, that choose the sound the
  next notes are struck on (`TrackSound::changeProgram()`); a note's release
  goes to the sound that struck it, every sound renders, and a seek or a
  loop chooses the program in force where it lands. The player keeps the
  set while the programs stay the same;
- SFZ instruments (ADR-0066): `parseSfz()`/`readSfz()` read the text format
  into regions (`SfzProgram`, `SfzRegion`), counting how much plays as
  written (`SfzCoverage`, ADR-0473: the regions every opcode of which is
  played, idle at the standing controller values or left out on purpose, and
  each opcode not played or idle with the regions it reaches), and `SfzBank`
  plays them through a sampler of Ghostnote's own: preprocessing
  enforces explicit budgets (`src/audio_budgets.hpp`: 16 include depth, 1024
  distinct included files read once each, 4096 `#include` lines, 32 MiB total
  preprocessed bytes, 64 KiB line length, 4096
  `#define`s with single-pass substitution and length ordering maintained once,
  65536 regions), clamps numeric opcodes and rejects non-finite values;
  `#include`s and samples are resolved through one path guard (`src/sfz_path.hpp`)
  that refuses absolute/rooted/drive/UNC paths and NUL bytes, resolves symlinks
  inside the instrument's folder or its immediate parent, and reads only regular
  files within per-file byte limits (16 MiB for SFZ text, 128 MiB for samples);
  sample paths, resolved on every core, deduplicate after `lexically_normal()`
  and canonical resolution within bank-wide sample limits (16384 files, 1 GiB of
  samples as they are held); WAV
  and FLAC samples read into memory on every core, those of two channels that
  differ kept as two sides (ADR-0507), the others averaged to one in place by
  the task that read them (`WavAudio::intoMono()`), as are all of a bank that
  would not fit otherwise; each side held in 16 bits when they lose nothing, as
  those of a file of 16 bits, or in floats, so that loading
  holds the final samples and only the files in flight, or, with
  `LoadLimits::asPlayed`, one for each key, and the others with the song that
  strikes them (`detail::rehearse()`, ADR-0512), regions picked by
  key, velocity (`NoteStrike::written` when it has one),
  controllers, keyswitch and round robin (in turn, shuffled on a percussion
  track, or at random with `lorand`/`hirand` from a generator of each sound's own,
  the same sequence every time; a doubled track starts on another take,
  `NoteStrike::player`), the amplitude envelope, whose release can slow down on
  its way (`ampeg_release_tail`, % of the level it starts at, and `ampeg_release_tail_time`,
  seconds to -80 dB from there), loops (wrapped in O(1) with `std::fmod`
  and bounded playback step),
  release samples and exclusive groups, 128 voices per track, each note glided
  on its own. While only the position and the level of a voice move, as in most
  of a note, its frames are made four at a time (`steady()`), bit for bit those
  made one by one. The groups of microphones a kit names (`KitMicrophone`) are
  as loud as the track has them, and what rings follows a fader
  (`TrackSound::setMicrophones()`, ADR-0515).
  An `SfzBank` plays every track it is asked for; `sound_bank_chain.hpp`
  (`stackSoundBanks()`, `openSoundBankChain()`) puts instruments over a base
  bank, each for every pitched track or only the guitars, the basses or the
  percussion (`SfzTracks`; a kit read from a bank of recordings always for the
  percussion), by one rule for both the CLI
  and the app: duplicate paths read once, the last layer that claims a track
  plays it. A program opens them through one `BankLoader` (`bank_loader.hpp`,
  ADR-0481): each file read once while anyone plays it, the samples of two
  instruments of one library included (`SharedSamples`, ADR-0509), a reading no
  one waits for stopped, all of them within one budget of memory, in which
  `keep()` holds
  those an open song may play again until one asked for needs the room, and
  `held()` tells whose going may make room for one refused. Palm
  mutes, dead notes, harmonics, taps, slaps and pops (`techniqueOf()` a note's
  strike)
  play on the library's own keyswitch or controller for them, found by name
  (`techniques()`, ADR-0068); without one the first three are imitated and
  the others play plain. A palm mute with part of the palm on (`NoteStrike::palm`)
  plays the open string and the finger that leaves it, damped as their regions say
  with `palm_loss`, `palm_damp` and `palm_damp_freq`, or the mute where none does
  (ADR-0523). The same numbers stop a string the palm comes down on as its note ends
  (`PlayedNote::palmed`: an open one before a rest, with its chord), and a `HandDown`
  keyswitch (`trigger=release`) is that palm as it lands (ADR-0524). Fretted banks can give a
  keyswitch the exact
  `sw_label` of `HammerOn`, `PullOff`, `SlideUp` or `SlideDown`. The sampler
  chooses by the direction from the last fret of the same strike, starts the
  sample past its lead-in, so that the note comes on time, and in step with the
  wave of the note before, and uses the destination key for release. A string
  the whammy bar moves (`NoteStrike::barred`) dies at its own pace, its sample
  read from further in as it falls behind, under a pickup whose resonance
  (`pickup_resonance`, Hz, and `pickup_resonance_q`) stays put; `BarRattle` and
  `BarReturn` (`trigger=release`) are its string on the frets, from 600 cents
  down, and the springs as the bar comes back. A slide in can use `SlideIn`, or be a whole
  sample of `SlideInUp` (from below) or `SlideInDown`, whose pitch stays as
  recorded, in a note of 0.16 s or more struck by the pick, or by a finger where
  their regions name its strokes; a `DragUp` or `DragDown` region with `drag_follow`
  starts as loud as the string is by then (ADR-0473), and where these have the finger's
  noise alone on every fret of the way (`trigger=release`), the note that rings slides
  by itself under it to one struck again, and to one that is not each drag starts in
  step with the wave of the one before; a slide
  off can add one `SlideOut` sample during the glide, or be a whole sample of
  `SlideOutUp` or `SlideOutDown`, which starts as loud as the note is and rings
  on past it until the staff's next stroke, or to its own end; and artificial, tapped
  and pinch harmonics can use `Pinch`. A plain attack at velocity 127 can
  use `Accent`. When a directional join has no matching region, joined notes
  try a keyswitch named for legato or the `trigger=legato` regions, and
  glide when the library has neither (ADR-0070); a fretted track's picked
  notes are never legato. `sfzTechniques()` and `readSfzTechniques()` find the library's
  techniques without its samples (they also find the keyswitch of plain notes,
  which only the MIDI export writes), and
  `trackTechniques()`, from the bank that plays or from libraries read without
  their samples (`readSfzLibraries()`), makes, per track, the table of
  keyswitches and controllers the export as it sounds writes (ADR-0445). Overdriven and distortion guitars (programs 29
  and 30) play through a `Drive` after the sampler, an amplifier's high-pass,
  clipper and cabinet (`driveFor()`, `drivenSound()`,
  `SoundChoice::drive`, ADR-0203) run on the saturation core (ADR-0344), unless the library's name
  says it is driven already;
- `SpeedTrainer`, `trainerSpeed()` and `trainerLength()`: the speed of each
  pass of a loop, stepping from one speed towards another every few passes
  (ADR-0195);
- `TrainerSession`: the speed trainer on one `Player`: which pass is next, at what
  speed, when its song is asked for and when it is handed to the player
  (`publishAtLoop()`); its driver, the app or the CLI, supplies what plays and
  how a pass's song is made (ADR-0404);
- `PedalMap`, `PedalTrigger`, `pressOf()` and `MidiMessage`: what a foot
  pedal's MIDI messages press, and the action (play or pause, next or
  previous page) each press asks for, once per press (ADR-0199); and
  `PedalSource`, `PedalMacro` and `sourceOf()`/`positionOf()`: a controller
  (below 120), a pitch bend or a channel pressure that moves a rig's macro
  slot by a range in whole percent at the heel and the toe, inverted when the
  toe is lower, every message moving it, one source doing one thing
  (`PedalMap::bindMacro()`, `move()`; ADR-0441). A pair of controllers making
  a 14-bit value is not read;
- `Player`, the same in real time: songs are handed to the audio thread through
  atomic pointers and the transport is a set of atomics (ADR-0019); a song can
  be prepared on another thread (`preparer()`, `PreparedSong`) and published
  on the control thread (`publish()`, ADR-0112); and
  `updateMix()` changes the track levels while it plays, from a song or from
  the tracks' mixes alone (a moving fader, ADR-0039). While a track's fader
  stands still, its mix changes move it along the offline renderer's grid,
  held where playback pauses or ends (`detail::mixAlong()`, ADR-0191), so a
  render, or an export, is what it plays, sample by sample. For practice it counts
  in before it starts (`play(CountIn)`, a measure or more from
  `Sequence::countInAt()`, the clicks as loud as `setClickGain()` says) and
  loops a passage (`setLoop()`, ADR-0024), counting the passes
  (`loopPasses()`); a song handed over with `publishAtLoop()` takes over as
  playback goes back to A, with its own loop, so the speed trainer's next
  pass starts at its speed (`atLoop()`, `dropAtLoop()`, ADR-0195). A player made at a device's new
  sample rate goes on from another's place (`takeOver()`: position, loop,
  playing or paused). Play commands carry a generation so the callback can
  start a new count-in after a pause even if both arrive between callbacks.
  A trainer handover preserves a newer loop value, and `tidy()` settles its
  mix targets before freeing the previous song (ADR-0294). Paused with no
  voice sounding, it fills its blocks
  with silence without running any track's sound. A track that mute or solo
  keeps quiet runs no sound once it reaches silence and its sound has ended
  the voices that silenced: its events are followed, and the notes it holds
  (`detail::HeldNotes`, with their pitch and program) are struck again when
  it is heard again, a drum kit's hits excepted, so a long note is not lost
  (ADR-0222). `updateEffects()` hands the values and bypasses of a song's
  effects and its tracks' sends to the audio thread without loading it again,
  and says when a chain changed in kind or order needs a load (ADR-0340). It
  is an `AudioSource`, the interface a device plays;
- mixing effects (ADR-0340): `EffectChain` runs a chain of a song's effects
  (`core::Effect`) over blocks of frames in place, mono or stereo: made on
  the control thread or a worker, its values handed over through atomics
  (`update()`, a value gliding over 256 frames, a bypass crossfading over
  64 frames), never allocating, locking or waiting on the audio thread. An
  effect that changes nothing (bypassed, or a utility at unity) is skipped,
  and the chain sleeps once its input has been silent for longer than its
  tail, waking on the samples alone, so its output does not depend on how the
  frames are split: playback and the offline render give the same samples.
  The kinds (`src/effect_processor.hpp`, `detail::EffectProcessor`) are the
  utility (gain, polarity, mono, width, swap and the lows kept mono below a
  frequency by a Linkwitz-Riley crossover on the side, ADR-0386) and the
  equaliser (ADR-0341,
  `src/equalizer.cpp`): up to 24 bands of one to four second-order sections,
  each designed to match its analog prototype up to the Nyquist frequency
  (`core/eq_design.hpp`, after Vicanek, in core so that the response the
  view draws, `core/eq_response.hpp`, is that of the filters heard) and run
  as a trapezoidal
  state-variable filter whose coefficients glide over 256 frames when a band
  moves; only the bands whose values moved are designed again, a band that
  changes nothing runs nothing, and the state is flushed on a grid of 64
  frames counted from its reset, the same however blocks split the frames;
  its warmth, the saturation's warm style after the bands, its share and
  drive one amount (ADR-0412); its auto gain, the opposite of
  `core::eqAutoGain()`'s estimate added to its output (ADR-0424); and a band
  heard alone (`EffectChain::solo()`, `Player::soloEffect()`, a preview never
  in the song: a band-pass at the band's frequency and width of the
  equaliser's input, crossfaded over 256 frames, ADR-0424);
  and the compressor (ADR-0343, `src/compressor.cpp`): feedforward, the
  static curve with its knee worked out in dB and smoothed by a branching
  peak detector (or decoupled, or on the power, by its character), a slow
  stage for a release that follows the music, link, a side-chain high-pass,
  hold, a lookahead delay line and 2x oversampling through a half-band filter
  of 63 taps; `EffectChain::latency()` sums the frames effects delay the sound
  by, and `EffectChain::gainReduction()` reads, from any thread, the most a
  compressor took off in its last block (an atomic the audio thread stores);
  a compressor's colour from the saturation's core, before or after it, its
  drive linked to the threshold, and its side chain heard on demand
  (ADR-0412: `detail::Colour`, `src/colour.hpp`, the core in one of the
  saturation's styles at 2x, crossing in and out over 64 frames, shared by
  the effects that colour their sound);
  and the saturation (ADR-0344, `src/saturation.cpp`): seven styles voiced on
  `detail::SaturationCore` (`src/saturation_core.hpp`: an emphasis and its
  inverse, gain and bias into a smooth, hard, folding or stepped shaper with
  antiderivative antialiasing; the fuzz the fuzz pedal's voicing, a low and a
  high cut on the shaped sound only, a drive that follows the level, and up
  to three bands split by the multiband's Linkwitz-Riley crossovers, each
  through its own core, ADR-0425, a DC blocker, high loss, head bump and tone, dry and wet
  mixed in phase at the high rate), run inside `detail::Oversampler`
  (`src/oversampler.hpp`: polyphase half-band allpasses in SIMD lanes, 2x,
  4x or 8x in stages of two, its latency reported); a mix of 0 leaves the
  sound bit for bit, and the offline render runs every saturation at 4x (`EffectChain::forExport()`);
  and the reverb (ADR-0345, `src/reverb.cpp`, its design in
  `src/reverb_design.cpp`): low and high cuts, brightness, a pre-delay, ten
  early reflections a side and four diffusers before a late tank, sixteen
  lines mixed by a Hadamard matrix in SIMD lanes (`src/lanes4.hpp`: SSE2,
  NEON or plain floats) for a room or a hall, Dattorro's plate for a plate,
  each loop's decay set per band by its absorbent filter (Jot), read between
  samples by an allpass and slowly modulated; all its buffers one block made
  with it; `reverbDecay()` gives the decay a reverb's filters make at a
  frequency, for a display; and the delay (ADR-0346, `src/delay.cpp`): a
  line a side, echoes at a time in ms or in note values, each the
  feedback's share of the last through a low and a high cut in the loop,
  stereo or ping-pong, width and mix; a new time crossfaded from the old over
  20 ms, so the echoes keep their pitch, or with a glide slid to, the read
  head between samples (a cubic) and its pitch bending; a warm or tape
  character, a `Colour` at its `Unity` level in the loop, coloured in pieces
  of frames written before them and read its latency sooner, and wow, a
  wobble of the read head from the frames run since reset (ADR-0412,
  section 7); the echoes heard ducked by a follower of its input's level,
  the loop left as it is (section 8); its lines sized with
  the chain for a whole note at the song's slowest tempo, up to 4 s; and the
  limiter (ADR-0348, `src/limiter.cpp`): a brickwall that looks 5 ms ahead,
  the least gain the peaks ask for over the lookahead held (a moving
  minimum), let go at the release (a slow stage too with auto release) and
  smoothed by two moving means as long as the lookahead together, so the
  ceiling is never passed; the peaks the samples', or the true peak between
  them from a 4x interpolator (`src/true_peak.hpp`, four phases in SIMD
  lanes) that the export's meter shares; its latency the same whatever its
  values. At the end of the master's chain (`EffectChain::limits()`) it takes
  the soft limiter's place, a clip at full scale left as the guard; the
  offline render makes up for the master chain's latency
  (`OfflineRenderer::latency()`), and the metronome's and count-in's clicks
  are delayed as long, in playback and the render, so they stay on the beat.
  The parts the time-based effects share (glides, flushing, the cuts, note
  values) are in `src/effect_parts.hpp`, with a logarithm and a power of two several times as
  fast as the library's. The transient shaper (ADR-0349, `src/transient_shaper.cpp`): two
  followers of a sound's power, the second chasing the first, whose ratio in dB past a dead zone
  sets the gain of the attack (it is above) or the sustain (below), the same at any level, with no
  lookahead and so no latency; its sides linked or not, a mix, an output gain and a clip (the
  saturation core's at 2x, its latency reported, what rings past full scale held there, ADR-0412);
  its lows left alone on demand below a Linkwitz-Riley crossover, only the band above shaped;
  it runs all the time when any of its values moves during the song, and its tail is four times
  its slow follower's. Multiband dynamics (ADR-0389, `src/multiband.cpp`): each side split in
  three by two of the utility's Linkwitz-Riley crossovers (`CrossoverState`), the lows through
  the high one's allpass so the bands add up flat, each band compressed by the compressor's
  curve and detector (`src/dynamics.hpp`, shared with `src/compressor.cpp`) on the louder
  side's peak, one depth scaling what every band takes off, a gain a band; two bands join the
  high band to the middle one, so the number of bands changes without a click. Each band's
  reduction reaches the meters (`EffectChain::bands()`, `bandReduction()`). A chain sleeps and wakes on the frame, inside a
  block as across blocks, so its output does not depend on how the frames
  are split, and an effect that `followsTempo()` is handed the seconds per
  whole note of the song's tempo map (`Sequence::tempi()`, `perWholeAt()`)
  at each grid block, as lane values are.
  Parameters that change during the song (ADR-0342) come from the
  sequence's lanes (`Sequence::effectLanes()`, points in seconds every time
  their measure is played), which a chain copies when it is made: it then
  runs on the song's frames (`process()` with a frame, or held at one) and
  takes each lane's value at the end of each grid block of 256 frames
  counted from the start of the song, gliding to it over the block; it
  stands at once where nothing could hear a step (asleep, after a jump,
  held). The offline render and the player give it the same frames, so
  they give the same samples, but for a saturation left at 2x;
- the guitar rig (ADR-0410): `Rig` (`rig.hpp`) runs a track's first rig after
  the track's sound and before its chain. It makes a plan in one pass over
  the blocks: blocks in a row run as one `EffectChain` (the same atomics,
  bypass crossfade, tail, latency and sleep) in place in the track's frames
  with no copy; each path side by side runs in a buffer of its own, made
  with the rig, and the frames go through in pieces of 256. A split
  (`split`) gives its frames to two outputs, both whole, shared by a balance
  or below and above a crossover (Linkwitz-Riley, summing flat); a mix
  (`mix`) adds up to four inputs, each at its level and pan, onto two sides.
  Where paths meet, the earlier ones go through a delay line, made with the
  rig, as long as the latest is late, so they meet in step
  (`blockLatencies()`, `pathLatency()`). Widths (`kindWidth()`, read from core's `effectKindFacts()`;
  `rigWidths()`): a kind that makes two sides (a delay, a reverb, a mix)
  widens mono frames half on each side as a stereo sound's are; two sides
  reaching a kind that runs in mono (the drives, the amp, the cabinet) are
  summed first, and a rig ending mono over a stereo sound is widened at its
  end. A track whose rig makes two sides is a stereo track; one that widens
  and sums again over a mono sound keeps a right side of its own. A track
  with a rig plays its sound without the bank's drive
  (`SoundBank::make()`, not `driven`, ADR-0203). A track whose rig (along its
  longest path) and chain are late, as their values stand when it loads
  (`Rig::latencyOf()`, `EffectChain::latencyOf()`, the export's values for a
  render), plays its events that many frames early (`EngineTrack::early`),
  in playback and the render alike, so it stays in time with the others;
  after a start or a seek the events of those first frames are struck at
  once, and `Player::updateEffects()` asks for a load when a value would
  change it (ADR-0410, section 8);
- what a rig reads from the score (ADR-0427): `Sequence::scoreLane()` gives
  the notes lane (0 between notes, the velocity over 127 while one sounds) to
  a track whose rigs hold a gate or a block with a followed parameter; `Rig`
  takes it with the track's `early` (`RigLanes`); the wah lane (ADR-0429: 1
  while the pedal is marked open, 0 while closed, from the first mark's value
  at the start) is built for a track whose rigs follow it. A `gate` (`src/gate.cpp`)
  keyed by the notes reads the lane as spans of frames (`detail::noteSpansOf()`)
  and its gain is a pure function of the song's frame (up over the attack to
  be fully open at the note's first frame, open to the release and the hold,
  down over the release), `early - u` frames on where `u` is the latency
  ahead of it on its path, so it is the same samples however the frames are
  cut, after a seek and across a loop; on a threshold it follows the level
  with hysteresis, hold and release. A followed parameter takes the lane
  moved earlier by the same lead on the chain's 256-frame grid
  (`EffectChain::follow()`); `EffectChain::keyTo()` and
  `detail::EffectProcessor::position()` tell a keyed effect where it is;
- pitch made from the notes (`src/source_layers.hpp`, ADR-0410 section 7): a
  rig's octaver and whammy pedal are layers of the track's sound, not
  processors in the rig, where they pass the sound through
  (`makeSourceBlock()`). `detail::sourceLayersOf()` reads their layers
  (`SourceLayers`, the octaver's dry sound and layers times the whammy's,
  each pair whose level is not 0) and `detail::layeredSoundFor()` makes a
  `LayeredSound` of one bank sound per layer, each striking the notes on the
  key its interval moves them to and gliding the rest; the bank's samples are
  shared, so a layer costs voices. The whammy's position follows its lane
  (the `whammy-bar` lane of the sequencer, 0.5 at rest, or another score
  lane) on a 256-frame grid of the song that the engine gives each sound
  (`TrackSound::position()`), the same samples however the frames are cut;
  a seek or a loop is a jump it stands at once at. A track that changes rig
  (ADR-0432) gets one `LayeredSound` of all its rigs' layers
  (`detail::trackLayersOf()`, `TrackLayers`), one sound for each distinct
  layer, each sounding at its rigs' levels times their shares of the sound
  (`RigShare`, as `TrackRigs` feeds them); a layer no fed rig makes is cut
  and runs no voice, and strikes the notes held when one of its rigs is fed
  again. When the rig in force as a note starts has a whammy that follows
  the bar, the sequencer does not bend that note with it;
- the tracks both play (`src/track_engine.hpp`, ADR-0287):
  `detail::makeTracks()` makes a song's tracks once for `OfflineRenderer` and
  `Player`: each track with something to play, then the metronome's, with its
  events in frames, its sound (`SoundOf`: the player keeps the sounds that
  stay the same, the render makes each anew), its program changes, its curve
  of volume and pan, its rig and chain (shared, so the player keeps them:
  `KeepEffects`), the headroom and a stem's track alone. A track
  (`detail::EngineTrack`) seats itself on the program in force at a frame
  (`ProgramChanges`), plays a block, letting every note go where a range
  ends, runs its rig and its chain of effects (`runEffects()`) and gives its
  level at a frame. `detail::Buses` is the end of the mix both make, the same way: the
  reverb and delay buses each track sends to, after its fader and pan, and
  the master's chain; a bus no track sends to and with no effect holds no
  frames. A block opens (`open()`, the buses the tracks send to in it,
  silenced), the song's tracks mix into it (`mixTrackAlong()` along their
  mix changes), and `end()` does the rest in order: what the buses give
  back, the master's chain, what goes past every effect (the metronome's
  and count-in's clicks, the recording) but delayed as the master's chain
  delays the mix, also across a seek or a loop,
  and the
  guard, `detail::master()`, the soft limiter, or `clip()` after a limiter.
  The offline render mixes its tracks in pieces
  of 2048 frames side by side, every track in order within a piece, so a
  frame's sum does not depend on the threads. The player keeps what only
  real time needs: its faders, the chase of a track heard again, the
  count-in, the loop's handover and the sounds kept, with each the rig and
  chain of a track an edit left alone (`EffectChain::carries()`,
  `Rig::carries()`), handed the new song's values on the worker and not put
  to sleep when the song is taken, so their tails ring on (ADR-0410); a rig
  or a chain made anew (a track's, a bus's, the master's, the last two on
  every load) runs the processors of the blocks or effects the change left
  in place, shared with the one it replaces, the master's line of clicks
  with them, and decided on
  the worker (`Rig::keep()`, `EffectChain::keep()`), taking as it first
  runs whether they rang (ADR-0410, section 4); a rig's blocks are timed on
  the audio thread only while it is measured (`Rig::measure()`,
  `Player::measureRig()`), read through a ring as the meters are
  (`Rig::takeCosts()`, `Player::rigCosts()`; ADR-0410, section 12); a knob
  of a rig being dragged (`RigKnob`: a block's parameter, a macro, the trim)
  is held with `Player::previewRig()` and let go with `endRigPreview()`
  (ADR-0441, section 10): one atomic a parameter, beside the value the song
  has and over the lane that moves it, so that a snapshot's lane or an edit
  never takes it from the hand, and either takes over, gliding, once it is
  let go; `EffectProcessor::hold()` in the rig's blocks,
  `LayeredSound::holdPosition()` and `holdLevels()` for what the track's
  sound plays;
- `OutputDevice`, the interface of the device the transport plays through
  (open a device by `OutputDeviceChoice`, with the size of its buffer, list the outputs, its sample rate,
  the source it plays, the test tone, and block budget timing via
  `blockTiming()` / `resetBlockTiming()`) and the threads it may be used from
  (ADR-0122, ADR-0126). `SystemAudio` is the one that plays through the sound
  card and times each active callback block with `BlockTimer` against the
  device's frame budget (`blockSize / sampleRate`). Only the callback that
  finishes the current test-tone generation can report it ended (ADR-0294).
  The app tests play through a device of their own.
- the tone generator, fade envelope and the WAV writers (whole buffers, or
  block by block with `WavFileWriter`; 16 or 24 bits, with TPDF dither or
  without, or 32-bit floats, ADR-0210, and `PcmQuantizer`, which rounds
  samples as they do for another file to encode, ADR-0251), `readWav()`/`decodeWav()` for
  PCM and float WAV files, `readFlac()`/`decodeFlac()` for FLAC files, decoded
  by Ghostnote from RFC 9639 (ADR-0067), and `readAudioFile()` for either, each
  validating sample rates (1000 to 384000 Hz), rejecting non-finite decoded
  samples and capping decoded output at 64M samples per file;
- the tuner's `PitchDetector` (YIN, ADR-0028) and `tunerReading()`, which names
  the nearest note, its cents and the nearest open string; `Tuner`, which
  turns a stream of samples into steady readings and reports `stable()` once
  recent estimates agree, and `SampleRing`, the
  lock-free queue the audio input fills (ADR-0029);
- streaming recordings (`recording_stream.hpp`, ADR-0380): `RecordingReader`,
  a chunked seekable recording decoder; `RecordingStream`, which reads a
  `RecordingReader` on a dedicated worker into a preallocated three-slot
  lock-free stereo ring buffer with generation-tagged seeks so the audio thread
  never allocates, locks, waits on condition variables or does I/O; any thread
  posts a seek, the audio thread included, and the worker serves the latest
  (ADR-0409);
  `recordingFileSha256()` (streaming 64 KiB SHA-256 content hash),
  `computeRecordingPeaks()`, `writeRecordingPeaks()`/`readRecordingPeaks()`
  (`GNPK0001` compact 2-byte/bucket binary sidecar), and
  `detectRecordingAttacks()`, a streaming onset detector;
- recording sync map (`recording_sync.hpp`, ADR-0381): `RecordingSettings`,
  `RecordingSyncPoint`, `RecordingPosition`, and `RecordingSyncMap` solve a
  piecewise-linear mapping between the song's anchors (by written measure, or
  following the play order through the repeats) and the song's
  played measures at its written tempo (`core::TempoMap`, repeats, jumps,
  gradual tempo changes and fermatas; ADR-0392), asked at written-tempo
  seconds with the practice speed beside, compute `stretchRate`
  (`[0.125, 4.0]`) and fine tuning `pitchSemitones` (`[415, 466]` Hz relative
  to 440 Hz) via lock-free zero-allocation `O(log N)` binary search (`at()`),
  a played measure read whole (`measure()`), where the next piece starts
  (`nextPiece()`) and inverse play-order lookup (`secondsFor()`). `findRecordingFile()` relocates moved or
  renamed recordings by SHA-256 content match without throwing, and
  `suggestSyncPointNear()` proposes non-binding attack snap candidates;
- pitch-preserving recording time-stretching (`recording_stretch.hpp`, ADR-0382):
  `RecordingStretcher`, wrapping Signalsmith Stretch behind a PIMPL with
  preallocated STFT and planar scratch buffers for RTSan-safe processing and
  semitone fine-tuning, and `RecordingStretchDriver`, which tracks fractional
  input-frame phase across fixed audio blocks without cumulative drift;
- synchronized recording playback (`recording_playback.hpp`, ADR-0384):
  `RecordingPlayback`, coordinating `RecordingStream` (live) or
  `RecordingReader` (offline) with `RecordingSyncMap`, `RecordingStretcher`, and
  `RecordingStretchDriver` across sample rates, Speed Trainer tempos, fine
  tuning, pre-downbeat count-in silence, EOF tails, discontinuous seeks or A-B
  loop wraps (posted to the stream, whose worker serves them, ADR-0409), and
  click-free 5 ms gain/mute smoothing, with a 5 ms fade where the song stops
  playing (`stop()`);
- the slot handover (`slot_handover.hpp`, ADR-0403): `detail::SlotHandover`,
  three preallocated payloads that one writer fills and publishes and the
  audio thread pins and confirms, holding nothing when it cannot confirm one.
  `RecordingStream` hands its ring slots to the audio thread through it and
  `RecordingPlayback` its sync maps; every new handover of a preallocated
  payload to the audio thread goes through it.

`ghostnote_audio_juce` opens the
system audio device through JUCE (ADR-0002) and exposes a plain C++ API
(`ghostnote::audio::SystemAudio`, an `OutputDevice`, and `listOutputDevices()`);
`SystemAudio::setSource()` plays an `AudioSource` such as a `Player`. `open()`
takes an `OutputDeviceChoice`, a driver type and a device name or the
system's default, and the size of the buffer (a smaller one than the shared
mode of Windows has opens the device's low-latency mode), and with `outputDevices()` may run on a worker while the
main thread leaves the object alone (ADR-0122). `MicrophoneInput` (and
`listInputDevices()`) listens to the default input on a device of its own and
queues the loudest channel's samples in a `SampleRing` (ADR-0029); like the
output, it is made and destroyed on the main thread and its `open()` and
`close()`, which `MicrophoneSource` declares, may run on a worker.
`MidiInputPort` (and `listMidiInputs()`) listens to one MIDI input and queues
its short channel messages in a lock-free ring for the interface thread
(ADR-0199).

`ghostnote_audio_fluid` reads SoundFonts (SF2, and SF3 with compressed samples)
through FluidSynth (ADR-0043): `SoundFont::open()` loads the presets once and
lists them, and `presetFor()` picks each instrument's General MIDI preset. A
track's sound is a FluidSynth synth of its own that plays the SoundFont's one
loaded copy (ADR-0146) on the track's presets only, sixteen MIDI channels so
each note takes one (a glide bends only its key), and a guitar's muted and
harmonics presets for palm mutes, dead notes and harmonics. It renders in
stereo, as the SoundFont pans its zones (ADR-0207). FluidSynth comes
from the overlay port in `cmake/vcpkg-ports/fluidsynth`, built without audio
drivers and patched so that synths on different threads can share a font.

`ghostnote_audio_sndfile` encodes and decodes audio files through libsndfile
(ADR-0251): `createAudioFile()` opens a WAV, FLAC, MP3 (LAME) or Ogg Vorbis
file by its extension or as asked, an `AudioSink` that `renderInto()` fills a
block at a time. WAV stays `WavFileWriter`; FLAC is rounded by `PcmQuantizer`
first, so it decodes to the WAV file's very samples; MP3 and Vorbis encode at
a variable bit rate from a quality between 0 and 1. `readRecording()` decodes
any of them into floats, and `openRecordingStream()` opens them as a
`RecordingReader` streamed a block at a time for Milestone 6 (ADR-0380).
libsndfile, with libFLAC, libvorbis, Opus, LAME and mpg123,
comes from vcpkg.

The same target owns the audio export request (ADR-0401, `export_request.hpp`):
`ExportRequest` is everything an export asks for (the file, the format, the
range as written measures, a named loop or seconds of what plays, sample rate,
the sound bank, stems, the master's chain, normalising, an optional recording)
and `runExport()` resolves it against a song (`chooseFormat()` from the file's
name or the choice, a loop's name into the seconds its measures play) and
writes it through `exportAudio()`, returning an `ExportResult` or an
`ExportFailure` (a loop the song has not, with the names it has, measures never
played, a format the file's name contradicts, no audible track, a write
failure). The window and the CLI only parse their input into a request and
word the result; `tests/audio/test_export_request.cpp` tests the policy.

The guitar rig's cabinet convolves through `detail::Convolution`
(ADR-0410, `src/convolution.hpp`): a uniformly partitioned convolution with
no latency, the response's first partition worked directly in SIMD lanes and
the rest in equal partitions of 128 frames through the FFT, on a grid counted
from its reset, so the output does not depend on how the frames are split;
the later partitions' products are spread over the frames of the partition
before. A `detail::ConvolutionResponse` holds a response's spectra, immutable,
shared by every convolution that plays it. The FFT is pffft's, behind
`detail::Fft` (`src/fft.hpp`), the one file that names it; pffft comes from the
overlay port in `cmake/vcpkg-ports/pffft`, which builds the maintained fork's
single-precision transforms.

The cabinet (`detail::Cabinet`, `src/cabinet.hpp`, ADR-0410 section 10) plays
the response its block's one or two impulse responses make. `cabinetSamples()`
prepares it on the thread that prepares the song: each file read
(`decodeWav()`), its microphones summed, its silence before and the tail no one
hears trimmed (500 ms at most), resampled to the song's rate by
`detail::resample()` (`src/resampler.hpp`, a Kaiser-windowed sinc of our own)
and levelled by its A-weighted energy; the two blended and levelled again.
`cabinetResponse()` keeps the result by the files' hashes, blend and rate, held
weakly, so that every track playing the same cabinet shares one.
`Rig::offerResponses()` hands it to the cabinet through ADR-0403's slots, and
the audio thread crossfades it in over 64 frames; a block with no file, or
whose file it cannot read, passes the sound through. One whose files are
missing from the song is as if it were off, and one of two missing leaves the
other alone (ADR-0447). `wavInfo()` (`wav_reader.hpp`) says what a response is
from its headers, without decoding it.
`cabinetCurve()` (`cabinet_curve.hpp`) is the response the window draws: the level of
what `cabinetSamples()` makes at sixth-octave steps from 62.5 Hz to 12 kHz, in dB against
the A-weighted level each response is levelled to, so that two read against each other
as they sound (ADR-0441, section 7); a worker's call, not the audio thread's.

A capture block (`EffectKind::Capture`, ADR-0410 section 9) plays a capture of
a real amp or pedal through `audio::Capture` (`capture.hpp`): a block of mono
frames processed in place at the song's rate, its settle time, latency, rest
output, loudness and what its file says of it. A `CaptureSource` makes them;
the player (`Player::setCaptureSource()`) and the render
(`RenderOptions::captures`) are handed one as they are a sound bank, and
`Rig` prepares each block's capture on the thread that prepares the song, for
blocks of `kCaptureFrames`. With no source, or a file it refuses, the block
passes the sound through and `Rig::problems()` says why. `detail::CaptureBlock`
(`src/capture_block.hpp`) adds the input and level gains, levels a capture
whose file gives its loudness to `kCaptureLoudness`, and sleeps with the
chain: asleep, a capture is not reset but settled (`Capture::settle()` runs
silence through it until its settle time has gone by), so that silence in
stays silence out and what comes out depends only on the samples. A change of
file or size is a change of structure; its gains are not. A capture's
latency counts in the track's (`Rig::latencyOf()`) from its source's
`latencyAt()`, without its file.

`ghostnote_audio_nam` is the source that plays Neural Amp Modeler files
(`namCaptures()`, ADR-0212). NeuralAmpModelerCore reads a capture from the
bytes the rig carries (`nam::get_dsp()` on parsed JSON), never from a path.
`describeCapture()` reads what a file says of itself and which sizes it has
without preparing it (ADR-0447): the weights are passed over, and a file that
nests past `kMaxCaptureDepth` or holds no network is refused, as it is to play.
A capture runs at 48 kHz; for a song at another rate two r8brain-free-src
resamplers go around it, linear-phase while the pair is late by less than 256
frames (minimum-phase otherwise), with a ring that plays it late by the most
it ever falls behind, so that every frame has an answer whatever the blocks.
Its rest output (what it gives for silence) is measured when prepared and
taken off at 48 kHz. Slimmable WaveNets are refused (they free memory inside
`process()`); a file of two sizes (`SlimmableContainer`) plays the size asked
for (`Rig` decides it, below). The libraries are pinned in
`cmake/GhostnoteDependencies.cmake` and compiled without the project's
warnings into `ghostnote_nam_core`, linked whole so that NeuralAmpModelerCore's
network kinds stay registered.

### What a rig costs, and the size a capture plays

`rig_cost.hpp` (ADR-0410, section 12) predicts what a rig takes of the audio
thread and uses it to choose the size an automatic capture plays. A
`CostStore` keeps timings, a share of one core, by `costKey()` (a block's kind,
what changes its cost, the rate and the block size 128); `MemoryCostStore` reads
and writes them as text, and the app keeps one with its settings.
`probeCosts()` times the blocks a store lacks, on the calling thread, off the
audio thread and while the machine is idle; `predictedCost()` sums a rig's.
`chooseCaptureSizes()` decides when the song is prepared (`Player::setCostStore()`
for playback, always Full in a render to a file): capture by capture in track
order, Full while the song stays within the budget (`kRigBudget`, half a core)
with the rest on Light, Light where nothing is measured, and a `fits` that is
false when even the smallest choices pass the budget. `RigLanes::sizes` hands
the choice to each rig, and a rig carries over from the song before only when
it is still the same.

### The level into a rig

`input_level.hpp` (ADR-0410, section 12) sets the gain into each rig. When a
song is prepared, `probeInputLevel()` renders four loud notes of the track's
instrument off the audio thread and measures them; the gain that brings them
to `kRigReferenceDb` (-18 dB, what a capture's output is brought to) is
kept by `InputLevels` by bank and program, so that a second track or song with
the same instrument does not probe again. `Rig::setInputLevel()` holds that
gain times the player's trim (`core::Rig::trim`), fixed, so that playback and
a render agree; a trim edited is handed over live with the rig's values
(`Rig::update()`), and one dragged is held in its place (`Rig::holdTrim()`).
The rig counts the samples above full scale at its input, in what each block
gives and before each capture (`Rig::clips()`, ADR-0448) with atomics any
thread reads; `Player::rigClips()` and `OfflineRenderer::rigClips()` give a
song's by rig and block, and they stand, also through an edit that makes the
rig anew, until `Player::resetRigClips()`. `Player::rigLevels()` gives what the
probe found for each rig, the gain it set, whether that reached its limit or
the sound was silent, and the trim.

## Real-time rule

Code that runs inside the audio callback (`ToneGenerator`, `fadeGain`,
`Synth` and every `TrackSound` after construction, `Player::render()`,
`RecordingStream::readStereo()`, `RecordingStream::framePosition()`,
`RecordingStream::endOfStream()`, `RecordingStream::ready()`,
`RecordingSyncMap::at()`, `RecordingSyncMap::secondsFor()`, `RecordingSyncMap::measure()`,
`RecordingStretcher::process()`, `RecordingStretcher::seek()`,
`RecordingStretcher::reset()`, `RecordingStretcher::setSemitones()`,
`RecordingStretchDriver::nextInputFrames()`,
`RecordingPlayback::renderLiveBlock()`, `RecordingPlayback::reset()`,
`RecordingPlayback::setVolume()`, `RecordingPlayback::setMuted()`,
`RecordingPlayback::setReferenceA4Hz()`,
`PitchDetector::detect()`,
`SampleRing::write()`, `SampleRing::writeFrames()`, `BlockTimer::record()`, the callbacks in
`system_audio.cpp` and `microphone_input.cpp`) must not allocate, lock, log, throw or do I/O.
Exchange data with the audio thread through atomics or lock-free queues only.

## Verifying without listening

`ghostnote-cli render-tone --json --out tone.wav` renders the same DSP offline and
reports frames and peak level; `ghostnote-cli sequence FILE --json --events` prints
what the sequencer would play; `ghostnote-cli render-audio FILE --json --events
[--out song.wav]` plays it through the built-in synthesizer (or a SoundFont
with `--soundfont FILE.sf2`) and prints the level, each track's timbre and
sound and every event with the frame it was dispatched at. `ghostnote-cli
soundfont FILE.sf2 --json` lists a SoundFont's presets. `ghostnote-cli play FILE` plays it on the default device. All three take
`--speed PERCENT` and `--metronome`; `sequence --count-in-at SECONDS` prints a
count-in, and `play` takes `--count-in` and `--loop FROM TO`. `ghostnote-cli tune
FILE.wav --json [--tuning guitar]` reports the pitch a tuner would show for a
recording. Tests in
`tests/audio/` check pitch, glides, envelopes, touches, voice stealing, event frames and the
player's transport by calling `render()` as an audio callback would, and that
the files an export writes hold what the player plays, the whole song, a
range and each stem, with the built-in synthesizer; tests in
`tests/cli/` run the commands on corpus files. SoundFont tests write a tiny
SoundFont of their own (`tests/audio/test_soundfont.hpp`): one sine wave
that each preset plays from a different root key, so the pitch shows which
preset sounded.
## Percussion (ADR-0458)

A played drum note keeps its output key and strike identity. The built-in synthesizer and FluidSynth resolve the strike and mix its group. The pedal cuts off a ringing hi-hat within its kit. The built-in sound also models the half-open hat and brushes.
