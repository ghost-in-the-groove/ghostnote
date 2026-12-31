# 0473. Sampled libraries: SFZ in full and Decent Sampler presets, one sampler

- Status: Accepted
- Date: 2026-12-21 (revised the same day after the first sweep of SL-01)

## Context

Ghostnote plays sampled instruments with a sampler of its own (ADR-0066). It
was made for what a guitar library needs of SFZ, and that is what it plays:
regions picked by key, velocity, controller, keyswitch and round robin, one
amplitude envelope, loops, release samples, exclusive groups, and the
library's own techniques and strings (ADR-0068, ADR-0070, ADR-0468).

The free libraries a player can download go well beyond guitars: pianos,
orchestras, drum kits, and the large catalogue made for Decent Sampler, a
second open text format. Most of them load today and sound wrong, or do not
load at all. Reading the code and both formats for this plan showed why:

- **Everything is mono.** A sample's channels are averaged when it is read
  (`readSamples()` in `sfz_bank.cpp`), and `pan`, `width` and `position` are
  not played. A piano or a string section recorded in stereo loses its width
  before the mixer sees it. `TrackSound` already has a stereo render, used by
  the SoundFont.
- **No filter and no crossfade.** `cutoff`, `fil_type`, `resonance`, the
  filter envelope and the `xfin_`/`xfout_` families are kept as "not played".
  Libraries use them for dynamics: soft layers are darker, and layers fade
  into each other instead of switching.
- **Controllers stand still.** A controller keeps its `set_ccN` value;
  `TrackSound` has no call to move one. The sustain pedal works because the
  sequence lengthens the notes itself (ADR-0092), so a library's pedal
  samples and `sustain_sw` never play. (Its pedal samples do since ADR-0516.)
- **One instrument per family, not per track.** The app and `ghostnote-cli`
  offer three places: every pitched track, the guitars, the basses
  (`SfzTracks`). A song with a piano, a violin and a cello cannot give each
  its library, and a percussion track never reaches the sampler.
- **Samples are whole in memory as mono floats**, within a budget of 1 GiB
  (`SfzBudget`). A 16-bit stereo library kept in stereo as floats would take
  four times its size on disk.
- **The report names opcodes, not what they cost.** `ghostnote-cli sfz` lists
  each opcode that is not played once; it does not say how many regions each
  one touches, so there is no number that says how much of a library plays as
  written.
- **Decent Sampler** (its developer guide, read on 2026-12-21; 1.39 is the
  newest version it mentions) writes a preset as XML: a `<DecentSampler>` root
  with `<groups>`, `<group>` and `<sample>` elements whose attributes map
  closely onto SFZ regions, samples in WAV, AIFF or FLAC beside the file, and
  four things SFZ has no word for: tags that silence and limit each other,
  effects, modulators, and controls on a drawn panel whose starting values
  change the sound when the preset loads. The guide states no licence for the
  format and no rule about other players. It contradicts itself in places
  (`previousNotes` or `previousNote`, a `rootNote` that is a number in the
  table and a note name in an example), and leaves some defaults unsaid.
- **The module rules** keep XML and archive readers out of `ghostnote_audio`,
  which uses only the standard library, `core`, `files` and pffft.
- The local bank reader planned in Milestone 14 (RSE-05, RSE-06) feeds the
  same sampler from recordings decoded in memory, and RSE-07 and RSE-09 plan a
  sound chosen for one track. Both are the same needs seen from another
  format.
- sfizz, the reference player of SFZ, is archived (ADR-0066). It is not a
  dependency, but its command-line renderer still serves as something to
  compare a note with on a contributor's machine.

## Decision

### 1. One sampler, several readers

**There is one sampler. A format is a reader that writes regions for it.**
SFZ text, a Decent Sampler preset and a local bank all become the same list
of regions and the same samples; the voice, the envelope, the glides per note
and the techniques are written once.

- The region and the program leave the SFZ parser's header and take names of
  their own (`SampleRegion`, `SampleProgram`, `SampleBank`). `sfz.hpp` keeps
  the text: headers, `#include`, `#define`, opcode names.
- A bank is loaded from a `SampleFiles` source, an interface of
  `ghostnote_audio` with one job: give the bytes of the sample a region
  names. A folder (through `SfzRoot`, which already keeps every name inside
  the library's folder) and an archive are two sources. Recordings decoded
  beforehand, as the local bank reader hands them, are a third. The loader
  keeps its parallel read and its byte budget for all three.
- A decoder is passed in the same way: WAV, FLAC and AIFF are read by
  `ghostnote_audio` itself; `ghostnote-cli` and the app add Ogg Vorbis through
  the libsndfile backend they already link.
- The Decent Sampler reader lives in a backend of its own,
  `src/audio/backend_decent` (std, core, files, audio, io for its bounded
  archive reader, pugixml): a row in `scripts/module_table.py`, no XML type in
  its public header. It is the second reader beside the SFZ parser, not a
  second sampler.
- What a format says that the sampler does not play is never dropped in
  silence: it is kept by name and reported (section 2).

### 2. What is measured: regions played whole

Nobody can listen in CI, so the work is steered by a count.

- **A region is played whole** when every opcode or attribute that reaches it
  (its own, those of the headers or elements above it, a `<control>` before
  it) is played, idle, or on a short list of things ignored on purpose, each
  with its reason (`bend_*`, because the score bends each note itself;
  `hint_*`, `sample_quality`, labels, `*_smoothccN`; Decent Sampler's
  `playbackMode`, and `glideTime`, because Ghostnote glides from the score).
  `lochan`/`hichan` are not on that list: a library that splits instruments
  by channel would sound wrong.
- **An opcode is idle** when it changes nothing at the instrument's standing
  controller values (`set_ccN`, else 0), the values the score leaves the
  controllers at: a modulation by a controller standing at 0
  (`lfo1_pitch_oncc1=50` with controller 1 at 0), the speed, wave or delay of
  an LFO or envelope whose every depth is nil at those values, a curve or a
  smoothing of a controller nothing listens to. The first sweep counted
  these as not played; it found 0.4 % of 110 553 regions played whole, most
  of the rest spoilt by vibrato and filter LFOs on a modulation wheel at
  rest (`docs/performance.md`). Idle opcodes are counted apart and reported
  by name, so nothing is hidden.
- `ghostnote-cli instrument FILE --json` reports the regions, how many are
  played whole, and for each thing not played its name and the regions it
  touches, most first. Elements of a Decent Sampler preset that are skipped
  (`<oscillator>`, a modulator, an effect with no counterpart) are listed the
  same way.
- **A reference set** of libraries is named in SL-01: the guitars and basses
  of ADR-0066, a grand piano, two orchestras, two drum kits, and six Decent
  Sampler presets of different kinds. They are downloaded by whoever runs the
  sweep, each under its maker's licence, and never enter the repository, the
  tests or the packages, as with the Guitar Pro sweep. `scripts/` gains a
  sweep that prints one table for the set; only its totals are committed, in
  `docs/performance.md` beside the other measurements.
- **The target:** at least 95 % of the set's regions played whole before 1.0,
  idle opcodes counting as played, and every thing still not played named
  with its count. Each pull request
  of sections 3 and 4 records the count before and after.
- Where sfizz's renderer or Decent Sampler itself is installed, a contributor
  can render one note with it and with `ghostnote-cli render-audio` and compare
  level, length, brightness (spectral centroid) and left-right balance. It is
  a local aid, like the comparison script of Milestone 14: never in CI, and no
  rendered audio of another program is committed.

### 3. SFZ in full

In this order, which SL-01's counts may change. Each group is one pull
request, tests first, on generated samples.

1. **Stereo.** A stereo sample stays stereo when its channels differ; a file
   whose channels are equal is kept once. `pan`, `width`, `position`, and
   their `_onccN` forms at the controller's standing value. A bank with no
   stereo region and no pan keeps the mono voice and the mono render of today,
   unchanged in cost. A track with a rig plays its instrument into the rig
   as it does today (ADR-0410).
2. **Filters.** `fil_type` (one-pole and two-pole low-pass, high-pass,
   band-pass, band-reject; the four- and six-pole forms as two-pole stages in
   series), `cutoff`, `resonance`, `fil_keytrack`, `fil_keycenter`,
   `fil_veltrack`, `fil_random`, `cutoff_onccN`, the filter envelope
   (`fileg_delay` to `fileg_release`, `fileg_depth`), the second filter
   (`fil2_type`, `cutoff2`, `resonance2`) and the three peaks `eqN_freq`,
   `eqN_gain`, `eqN_bw`. The filter is the state-variable core the equaliser
   already uses (ADR-0341), one per voice and channel, made only for a region
   that asks for one. The touch that darkens a palm mute stays as it is.
3. **Layers that fade.** `xfin_lovel`/`xfin_hivel`/`xfout_lovel`/
   `xfout_hivel`, the same for keys, and for controllers at their standing
   value; `xf_velcurve`, `xf_keycurve`, `xf_cccurve` (gain or power);
   `pitch_veltrack`, `ampeg_vel2delay` to `ampeg_vel2release`,
   `ampeg_attack_shape`, `ampeg_decay_shape`, `ampeg_release_shape`,
   `ampeg_start`.
4. **Chance and time.** `delay`, `delay_random`, `delay_onccN`,
   `offset_random`, `offset_onccN`, `pitch_random`, `amp_random`. Chance comes
   from the generator `lorand`/`hirand` already use, seeded per track, so the
   same song renders the same samples twice (the export tests compare sample
   by sample).
5. **Which region, and how many.** `sw_previous`, `sw_lolast`/`sw_hilast`,
   `sw_down`/`sw_up`, `loprog`/`hiprog` (a library of several programs plays
   the track's own), `on_loccN`/`on_hiccN` at note start, `rt_dead`,
   `trigger=release_key`, `note_polyphony`, `polyphony`, `note_selfmask`,
   `loop_crossfade`, `loop_type`, `loop_count`, `direction`, `count`,
   `note_offset`, `octave_offset`, and ARIA's `global_`/`master_`/`group_`
   forms of volume, amplitude and tune. Exclusive groups become sets, so a
   region can belong to several and be silenced by several (section 4 needs
   it). The voices of a track's sound go from 64 to a number the bank asks
   for, at most 256, the quietest released voice taken first.
6. **A sampled kit for the percussion tracks.** A fourth place beside
   pitched, guitars and basses: `percussion`. A stroke plays its General MIDI
   key; a kit's source and stroke (ADR-0458) pick the key when the pitch alone
   does not; an open, half-open or closed hi-hat sets controller 4 for that
   note where the kit listens to it; chokes are the kit's own groups.
7. **AIFF and Ogg Vorbis samples** (section 7).
8. **LFOs and envelopes at the standing values.** SFZ's fixed LFOs and pitch
   envelope (`amplfo_`, `pitchlfo_`, `fillfo_`, `pitcheg_`) and its numbered
   ones (`lfoN_`, `egN_`) towards pitch, volume, amplitude, cutoff and pan,
   each voice its own, their depths and speeds worked out when a note starts
   from the standing controller values, `<curve>` headers and `_curveccN`
   included. A library whose vibrato is always on keeps it; one whose
   vibrato waits for a wheel stays still unless the score asks (section 4b).
   Decent Sampler's `<modulators>` read into the same stage (SL-13 on).
9. **Includes as libraries write them.** The include budget counts the
   files a program reaches apart from the `#include` lines it follows (the
   full kits of the reference set include the same few hundred maps from
   many places), each file read once, with limits that fit the largest kit
   of the set twice. Includes are still looked for from the program's folder
   only: the programs under `Programs/default/` of Big Rusty Drums name their
   maps and samples from the folder above, so they are copies to move there,
   not programs to open where they lie.
10. **After 1.0: controllers that move during a note** (section 8).

Since 2026-12-30 three opcodes are Ghostnote's own: `ampeg_release_tail=P` and
`ampeg_release_tail_time=S`. A finger takes a string some 30 dB at once and the rest
slowly, which one release cannot say. The note falls at the pace of `ampeg_release` to P %
of the level it was let go at, and from there as one that takes S seconds to -80 dB. SFZ
would need a numbered envelope (`egN_`) for each region, which is not played yet; other
players pass over both and release at the one pace. The third is `drag_follow=F`, on the
sounds of a finger that drags to the next fret: each starts as loud as its string is by
then, and at the least F dB under its own level. A finger strikes nothing as it slides, and
with a level of its own every fret was a small stroke.

`<effect>` headers and the `effectN` sends stay not played: a track's effects
are Ghostnote's own chain (section 5).

### 4b. The score says what is played; the library says how it sounds

A library's maker recorded and tuned it for the techniques it offers; the
score says which technique each note asks for. For every technique, Ghostnote
looks for the library's own way first, and never plays two at once:

1. **Samples recorded with the technique**, reached by the library's
   keyswitch or controller for it, for that note alone (as palm mutes, dead
   notes, harmonics and legato already are, ADR-0068, ADR-0070), or by a
   region the library marks for it (`trigger=legato`).
2. **The library's own control for it**, set as far as the score asks.
3. **Ghostnote's own imitation**, as today, when the library offers neither.

Vibrato, as the rule applies to it:

- A note with no vibrato mark plays as the library writes it: a vibrato that
  is always on stays, one that waits for a wheel stays still.
- A vibrato mark first picks the library's vibrato articulation when it has
  one (a keyswitch named "vib", or a program switch such as VSCO 2's
  `Sus`/`Vib` pairs written as one instrument).
- Else, when the library has a pitch LFO, the mark deepens that LFO for that
  note: to at least the depth Ghostnote's own vibrato would have for the
  mark's width (normal or wide), keeping the library's speed and shape. An
  LFO whose depth a controller sets is reached by setting that controller for
  that note's voice only, so a chord's other notes stay still.
- Else, Ghostnote's own vibrato plays, and the library's LFO is held at zero
  depth for that note, so two vibratos never beat against each other.

Dynamics: the score's velocity picks the library's layers, crossfades and
filter as written (SL-07, SL-08). Dynamics sent to a controller a library
fades its layers by waits for controllers that move (section 8).

What stays Ghostnote's own, whatever the library writes:

- Pitch the score defines exactly: bends and their curves, slides and their
  targets, glides between joined notes. The library's bend range is ignored
  on purpose (section 2).
- The mix: a track's level, pan and effects are the track's (section 5); the
  stereo image inside the instrument is the library's (section 3.1).
- Controllers the score does not name stay at their standing values.

The techniques are found by the names a library gives its keyswitches and
controllers (`sw_label`, `label_ccN`, a Decent Sampler control's label). A
library that names them otherwise falls back on step 3, and SL-22 lets a
player point a technique at a control by hand.

### 4. Decent Sampler presets

A `.dspreset` file is read into the same regions. What each attribute
becomes (S: `<sample>`, G: `<group>`, GS: `<groups>`):

| Decent Sampler | Becomes | Note |
|---|---|---|
| `path` | the region's sample | relative to the preset, kept inside the library as an SFZ name is |
| `rootNote`, `loNote`, `hiNote`, `loVel`, `hiVel` | key centre, key and velocity range | numbers and note names both read, since the guide shows both |
| `start`, `end` | `offset`, `end` | frames |
| `loopStart`, `loopEnd`, `loopEnabled` | loop points, `loop_continuous` | the WAV's own loop when none is written, as today |
| `loopCrossfade`, `loopCrossfadeMode` | `loop_crossfade` | section 3.5 |
| `tuning`, `groupTuning`, `globalTuning` | `tune` | semitones to cents, added across the three levels |
| `pitchKeyTrack` | `pitch_keytrack` | 0-1 to cents per key |
| `volume` at S, G, GS | `volume` | a number 0-1 or a value in dB ("-3dB"); the levels multiply |
| `pan`, `groupPan`, `globalPan` | `pan` | the nearest `pan` wins, then the two others add, within ±100 |
| `ampVelTrack` | velocity curve | 1 is a straight line from silence to full, written as two `amp_velcurve` points |
| `attack`, `decay`, `sustain`, `release` and the `ampEnv` names | the amplitude envelope | the `ampEnv` name wins over the short one; nearest level wins |
| `ampEnvDelay`, `ampEnvHold` | envelope delay and hold | |
| `attackCurve`, `decayCurve`, `releaseCurve` | envelope shapes | section 3.3 |
| `ampEnvEnabled="false"` | `one_shot` | |
| `trigger` | attack, release, first, legato | `continuous` is not played |
| `releaseTriggerDecay` | `rt_decay` | a positive dB value is a loss |
| `seqMode`, `seqPosition`, `seqLength` | round robin in turn or by chance | a length of 0 is counted from the group |
| `loCCN`, `hiCCN` | `loccN`, `hiccN` | |
| `onLoCCN`, `onHiCCN` | `on_loccN`, `on_hiccN` | section 3.5 |
| `tags`, `silencedByTags`, `silencingMode`, `silencingDecay` | the group sets of section 3.5 | |
| `<tag polyphony volume enabled>` | `polyphony` of a set, a gain, regions left out | |
| `previousNotes`/`previousNote`, `legatoInterval` | `sw_previous` and its kin | both spellings read |
| `delay`, `delayUnit` | `delay` | seconds and samples; `beats` is not played, the sampler knows no tempo |
| group `enabled="false"` | regions left out | after the controls of the panel are applied, below |

Beyond the regions:

- **The panel's starting values are applied, the panel is not drawn.** A
  control of `<ui>` has a `value` and bindings; unless `triggerOnLoad` is
  false, each binding sets its parameter when the preset loads. The reader
  works these out once (`linear` with its output range and `translationReversed`,
  `table`, `fixed_value`, `factor`; a button's state and a menu's option fire
  their own bindings) and folds the results into the regions, the tags and
  the effects. Images, fonts, colours and layout are never read.
- **`<effects>`** are split as section 5 says.
- **`<modulators>`** go into the modulation stage of section 3.8 at the standing
  values (SL-25); **`<midi>` bindings** wait for section 8.
- **Not played, and said:** `<oscillator>`, `sampleMode="slice_stretch"` and
  its attributes, `retriggerEnabled` and its interval, the `outputNTarget`
  routing (everything goes to the track), `.dssnapshot` files, MPE sources.
- **A library packed in one file** (`.dslibrary`) is read in place through
  io's bounded archive reader, made public for this instead of written a
  second time: a member is decoded straight into the bank, nothing is
  unpacked to disk. `DSLibraryInfo.xml` names the library and its presets; a
  preset inside a library is addressed as `LIBRARY#preset path`. Whether a
  `.dslibrary` is always a plain zip, and what a `.dsbundle` folder holds, is
  confirmed in SL-15 on a library made with the maker's own tools, since the
  guide does not say.
- **Defaults the guide leaves unsaid** (`ampVelTrack`, the envelope's times,
  `loopEnabled`) are taken from the guide's examples, checked against the
  player on a contributor's machine, and written down in the reader's README
  with the date they were checked.

### 5. What belongs to a voice, and what becomes the track's effects

A library's effects are part of how its maker meant it to sound, and a track
already has a chain of Ghostnote's own (Milestone 8). Two reverbs, one hidden
inside the sampler, would be a sound nobody can find to turn off.

- **Per voice, in the sampler:** a group's `lowpass`, `highpass`, `bandpass`,
  `notch`, `peak` and `gain` are the region's filter and gain of section 3.2.
- **Per instrument, on the track:** the preset's own `<effects>` are offered
  as effects of the track's chain when the instrument is chosen for that
  track, in the same undo step, each as the effect of Ghostnote's that does
  the job (filters and shelves as equaliser bands, `gain` as utility,
  `reverb`, `delay`, `compressor`, and `chorus` and `phaser` where the chain
  has them), with its values carried over as closely as the controls allow.
  They are ordinary effects from then on: seen, changed, removed. What has no
  counterpart (`convolution`, `pitch_shift`, `stutter`, `bit_crusher`,
  `wave_folder`, `wave_shaper`, `stereo_simulator`) is named in the report.
  The carried values are approximate, and the documentation says so.
- An instrument played from one of the four places (section 6), not chosen
  for a track, plays dry, and the report says its effects were not applied.

### 6. A sampled instrument for one track

- A track may name its own sampled instrument: the library's name and the
  preset's path inside it, never a path of the machine. The name travels in
  `core::Instrument`, which every sound bank already receives, so the player
  and the renderer resolve it the same way.
- It is found in the folders of sound libraries the audio preferences
  already scan. A song opened where the library is missing keeps the choice,
  plays the track through the place below (the guitars' or the pitched
  instrument, then the SoundFont), and says which track fell back and why.
- Choosing it is an edit step with a name (`ghostnote-cli edit`), one undo
  step, saved in the native format. Guitar Pro, MusicXML and MIDI files do
  not carry it.
- The four places stay as the defaults for tracks that name nothing.
- A bank is opened on a worker and handed to the player as the SFZ places are
  today; two tracks naming the same instrument share its samples.
- **These are RSE-07 and RSE-09 of Milestone 14, done once for every kind of
  bank.** Whoever takes them first claims both names.

### 7. Samples: formats, width and memory

- **AIFF** is read by a bounded reader of Ghostnote's own beside the WAV one
  (PCM of 8 to 32 bits, and AIFF-C's `NONE`, `sowt` and `fl32`), fuzzed from
  its first pull request. **Ogg Vorbis** comes through the libsndfile backend
  (section 1). MP3 samples are not read.
- **A sample is kept at the width it was recorded**, 16-bit integers for a
  file of 16 bits or fewer and floats otherwise, and in stereo only when
  section 3.1 needs it. The voice converts the four frames it interpolates.
  The budget counts bytes as kept. (Built 2026-12-29 by what a sample holds and
  not by what its file says: 16 bits when they give every frame back exactly,
  each side of a stereo file on its own. Two sides of 16 bits averaged into one
  are mostly held in floats, which take as much as both: averaging makes room
  only for samples of more bits, and a library of 16 bits too large for both
  sides as floats, which was averaged, now keeps them and may take more of what
  the banks share.)
- **Streaming from disk is decided by a measurement, not assumed.** SL-06
  records, for each library of the reference set, its size as kept and the
  peak memory while it opens. If every one fits in the budget of 1 GiB,
  streaming (a head of each sample in memory, the rest read by a worker and
  handed to the voice without a lock) waits until after 1.0. If one does not,
  it is planned before 1.0 in an ADR of its own.
- Not done: loading only the keys a song's notes use. An edit that adds a
  note outside them would wait for the disk before it sounds. (Amended
  2026-12-30: done for the instruments of the app, ADR-0512. The song
  before plays on until the samples of an edit are read.)

### 8. After 1.0: controllers that move during a note, a library's controls

- `TrackSound` gains a call that moves a controller at a frame. The sequence
  sends the sustain pedal (controller 64) beside lengthening the notes, so
  `sustain_sw`, `sostenuto_sw` and pedal samples play, and a track's dynamics
  and hairpins to the controller a library names for them (`label_ccN`), for
  libraries that fade their layers by a wheel. Amplitude, volume, pan, cutoff
  and the controller crossfades follow a moving controller while a note
  sounds, smoothed (`_smoothccN`) and shaped (`<curve>`, `_curveccN`).
- The modulation stage of section 3.8 follows those moves: an LFO's depth
  and speed, a curve's point, Decent Sampler's `<midi>` bindings and its
  `midiCC` modulators, while a note sounds.
- A library's named controls (a `label_ccN`, a knob or a menu of a Decent
  Sampler panel) are listed by `ghostnote-cli instrument`, set per track and
  kept with the song, and shown in the app as plain sliders and choices in
  the track's sound. The library's drawn panel is never shown.

### 9. Read safely

Every reader here opens files a stranger made (the security study's rule for
readers):

- Decent Sampler XML within a budget of bytes, depth, elements, attributes
  per element and samples, set beside `SfzBudget` in `audio_budgets.hpp`;
  entity expansion off; numbers that are not finite refused; every value
  clamped where the region's bounds are (`clampRegionBounds`).
- Sample, image and impulse names resolved only through the library's root or
  the archive's member list: no absolute names, no `..`, no network paths. A
  preset never reaches outside its library.
- Archives through the one bounded reader (members, sizes, ratio).
- `fuzz_dspreset` and `fuzz_aiff` join `fuzz_sfz`, each with the reader's
  first pull request, under the `sanitize` preset.
- Nothing new on the audio thread allocates, locks or reads: filters and
  stereo voices are made when the sound is, and the real-time tests cover the
  new voice paths (RealtimeSanitizer, CI's `rtsan-tsan` job).

### 10. What it may cost

- A mono voice with no filter costs what it does today, within 3 %
  (`bench -- "sampler benchmarks"`: one second of 32 voices in about 10 ms in
  the release build).
- A stereo voice with one two-pole filter costs at most twice a mono one.
- A sound with no voice sounding stays as cheap as it is (4.1 µs a second).
- Opening a bank stays parallel, holds the samples once, and its peak is
  recorded for the reference set before and after sections 3.1 and 7.
- Each pull request that touches the voice or the loader puts its figures in
  its description and, when they move, in `docs/performance.md`.

### 11. Tested without hearing

- Unit tests on generated samples check what can be measured: a low-pass
  leaves less energy above its cutoff; a pan of 100 leaves the left silent;
  two crossfaded layers sum to a steady level; a round robin never repeats; a
  render is identical twice; a 16-bit sample and its float copy render within
  one bit of each other.
- Each Decent Sampler mapping has a preset written by hand for the test and
  the same instrument written as SFZ: both must make the same regions.
- `ghostnote-cli` cases (`tests/cli/cases/`) hold the report's JSON.
- Not verified by any of this: that a library sounds as its maker meant.
  Each pull request of sections 3 to 5 says which libraries of the set it
  changes and leaves a short render for a person to hear.

### 12. Names

Two formats make `--sfz` the wrong word, and nothing has to stay compatible
yet:

- `ghostnote-cli instrument FILE` replaces `sfz FILE`; `--instrument
  [PLACE=]FILE` replaces `--sfz` on `render-audio`, `play` and the MIDI
  export, with the places `pitched`, `guitars`, `basses`, `percussion`.
- The app's audio preferences say "sampled instrument" where they say SFZ,
  and take either format.
- `docs/glossary.md` gains *sampled instrument*, *region* and *place* with
  the pull request that introduces each.

### 13. The order of the pull requests

One branch and one pull request each. "Needs" names what must have merged.
The voice and the loader live in few files, so SL-05 to SL-10, SL-25 and
SL-26 go one after another; the Decent Sampler reader has a directory of its
own and can go beside them once SL-02 has merged. SL-24 and SL-27 need only
SL-01 and can go first, while SL-02 waits. Task numbers were kept when
SL-24 to SL-27 were added after the first sweep, so the table is in the
order of need, not of number.

| Task | What | Needs | 1.0 |
|---|---|---|---|
| SL-01 | Regions played whole counted by `ghostnote-cli`; the sweep; the reference set named and its first table | | before |
| SL-02 | The region and the bank under their own names; `SampleFiles` and the decoder passed in; budgets in one place | the local bank reader of Milestone 14 merged or dropped, since both reshape the loader | before |
| SL-03 | `instrument` and `--instrument` in `ghostnote-cli`, "sampled instrument" in the app | SL-02 | before |
| SL-04 | A sampled instrument named by a track: model, native format, edit step, player and renderer, fallback said (RSE-07) | SL-02 | before |
| SL-05 | Stereo voices, `pan`, `width`, `position` | SL-02 | before |
| SL-06 | Samples kept at their recorded width; the reference set's memory measured; streaming decided | SL-05 | before |
| SL-07 | Filters, the filter envelope, the second filter, the three peaks | SL-05 | before |
| SL-08 | Layers that fade, envelope shapes, velocity to pitch and envelope | SL-07 | before |
| SL-09 | Chance and time | SL-08 | before |
| SL-10 | Which region and how many: group sets, polyphony, loop crossfade, programs, more voices | SL-09 | before |
| SL-11 | A sampled kit for the percussion tracks | SL-10, the percussion kit of ADR-0458 | before |
| SL-12 | AIFF samples; Ogg Vorbis through the libsndfile backend | SL-02 | before |
| SL-13 | The Decent Sampler reader: its backend, the regions of a `.dspreset` in a folder, the report, the budget, the fuzzer | SL-02, SL-03 | before |
| SL-14 | Libraries in one file: `.dslibrary` read in place, `DSLibraryInfo.xml`, presets listed by the library scan | SL-13 | before |
| SL-15 | Tags, their polyphony and volume, true legato, envelope curves, loop crossfade from a preset | SL-10, SL-13 | before |
| SL-16 | The panel's starting values applied through their bindings | SL-13 | before |
| SL-17 | A group's effects in the voice; the preset's effects offered as the track's chain | SL-04, SL-07, SL-16 | before |
| SL-18 | The app: a track's sound lists the instruments of the libraries found, previews one, says what it loses (RSE-09) | SL-04, SL-13 | before |
| SL-19 | For players: what plays and what does not, where free libraries are, what they take in memory; the figures in `docs/performance.md`; the 95 % checked | all of the above | before |
| SL-24 | Idle opcodes counted apart: what changes nothing at the standing controller values counts as played and is reported by name | SL-01 | before |
| SL-25 | LFOs and envelopes at the standing values, `<curve>` and `_curveccN` (section 3.8); Decent Sampler's modulators into the same stage | SL-07, SL-13 for the modulators | before |
| SL-26 | The library's way first (section 4b): vibrato by articulation, by the library's LFO deepened or Ghostnote's own, never two; the rule checked for every technique already played | SL-25, SL-10 | before |
| SL-27 | Includes as libraries write them: files reached and lines followed counted apart, each file read once (section 3.9) | SL-01 | before |
| SL-20 | Controllers that move during a note: the pedal, dynamics to a controller, smoothing | SL-10 | after |
| SL-21 | Modulation that follows a moving controller; Decent Sampler's `<midi>` bindings and `midiCC` modulators | SL-20, SL-25 | after |
| SL-22 | A library's controls listed, set per track and shown as plain controls | SL-20, SL-18 | after |
| SL-23 | Samples streamed from disk | SL-06's measurement | after, unless SL-06 says before |

## Consequences

- The sampler grows from a guitar player into a general one, and stays
  Ghostnote's own: every opcode added is ours to test, bound and keep fast.
  The count of regions played whole says at any time how far it has got.
- A second format costs a reader, not a sampler. A third (the local banks of
  Milestone 14) arrives through the same door.
- Types named `Sfz*` that are not about SFZ text are renamed in SL-02, and the
  command line changes its words in SL-03. Branches open on those files then
  must rebase; SL-02 waits for the local bank reader for that reason.
- A song can name a library the machine does not have. It still opens and
  plays, through the place below, and says so.
- Stereo and filters cost time and memory only to the libraries that use
  them; the guitars of ADR-0066 keep their mono voice.
- Decent Sampler presets lose their drawn panel for good, controllers that
  move during a note until after 1.0, and a handful of effects with no
  counterpart. A preset built around those will sound plainer than in its own
  player, and the report says which.
- Samples of 24 bits are kept as floats, a third more than their size on
  disk. If the reference set shows that matters, streaming answers it.
- The reference libraries and anything rendered by another program stay on
  contributors' machines. Tests use samples generated by the tests and
  presets written for them.
- Ghostnote reads the Decent Sampler format from its public guide and names
  it only to say what it reads; it ships none of that program's code, art or
  libraries.
