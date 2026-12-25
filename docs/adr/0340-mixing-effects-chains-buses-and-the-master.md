# 0340. Mixing effects: chains, buses and the master

- Status: Accepted
- Date: 2026-12-08

## Context

Milestone 8 (`docs/roadmap.md`, "Mixing effects") puts equalisers,
compressors, saturation, reverb, delay, a limiter, a transient shaper, a
utility and multiband dynamics inside Ghostnote, as light as they can be
(`docs/effects-study.md`, `docs/depth-study.md`). Each effect is a task of its
own. They all need the same things first, which this ADR settles once:

- where effects run between a track's sound and the output, and how playback
  and the offline render keep playing the same samples (ADR-0287: one track
  engine; `audio.export matches playback`: not one sample differs);
- how a song holds them without a song that uses none growing, in the model
  and in the native format (ADR-0129, ADR-0139, ADR-0191's "only when there
  are some");
- how a setting reaches the audio thread, which never allocates, locks or
  waits (CONTRIBUTING, golden rule 3; RealtimeSanitizer and the block budget
  since LAB-12);
- how nothing is computed that does not change the sound;
- how a parameter changes during the song, as volume and pan do (ADR-0191,
  ADR-0297);
- how `ghostnote-cli` lists, sets and renders them, since nothing can be heard
  in CI (ADR-0003);
- in which order the effects come.

What exists: a track's sound renders mono or stereo frames (ADR-0207), an
overdriven guitar's drive inside it (ADR-0203); the track engine mixes them at
the fader's level, moved along the mix changes on a grid of 256 frames
(`detail::mixAlong()`, ADR-0191); the master's chain is a soft limiter
(ADR-0252); the player takes a fader's move through atomics (ADR-0039).
JUCE stays behind `ghostnote_audio_juce` (ADR-0002); the effects are written in
`src/audio`, with no JUCE and no Qt.

## Decision

### 1. Where effects run

```
track sound (drive inside) -> track chain -> fader and pan -> mix ----------+
                                          \-> reverb send -> reverb bus ----+
                                          \-> delay send  -> delay bus -----+
                                                                            v
                    mix + bus returns -> master chain -> metronome, count-in -> soft limiter -> out
```

- **A track's chain** runs after its sound, the drive included, and before its
  fader and pan, in place on the track's own frames: mono for a mono sound,
  stereo for a stereo one. A stereo-only setting (the utility's width) does
  nothing to a mono track; a mono track does not become stereo in this ADR's
  effects (an effect that would make it so, a stereo delay on a track, gets a
  right channel of its own when it comes).
- **Two buses, reverb and delay**, shared by every track: one reverb and one
  delay for the whole song, not one a track (`docs/effects-study.md`, 3). A
  track sends to each at a level from 0 to 1, its **send**, taken after its
  fader and pan: what the track adds to the mix times the send's gain (the
  level squared, so 0.5 is -12 dB and 1 is as loud as the track), so a muted
  track sends nothing and a panned one sends to its side. Each bus is stereo,
  runs its own chain, and returns into the mix at unity.
- **The master chain** runs on the mix and the returns, before the clicks of
  the metronome and the count-in, which are not part of the song, and before
  the soft limiter, which stays the last guard (ADR-0252). `--no-master`
  leaves out both, as it left out the limiter.
- A stem (ADR-0253) is the track alone as playback plays it soloed: its chain,
  its sends through the buses, and the master chain.
- Playback and the offline render run the same chains at the same places; the
  render's tracks run their chains on their own threads, and it mixes them
  into the mix and the buses in pieces of 2048 frames side by side, so that
  a piece stays in the cache while every track adds to it; each frame sums
  the tracks in the same order however many threads there are.

### 2. The model and the native format

- `core::Effect`: a kind (`EffectKind`), whether it is bypassed, and one value
  per parameter of its kind, in the order its kind lists them
  (`effectParameters()`): a name, a unit (dB, %, Hz, ms, a switch, a choice), a
  range and a default. A parameter's place in that list is its identifier in
  the model; new parameters go at the end. An effect never holds a pointer or
  state, only values, so it copies, compares and undoes as a value (ADR-0129).
- A chain is a `std::vector<core::Effect>`, at most 16 effects. A track holds
  its chain and its `TrackSends` beside its `TrackMix`; the song holds the
  chains of the reverb bus, the delay bus and the master (`core::Bus`). A
  song that uses none holds three empty vectors and, on each track, one empty
  vector and two zeros: 72 bytes a song and 40 a track, nothing on a note.
- `Song::setEffects()` and `Track::setSends()` check what they are given (a
  known kind, a value for each parameter in its range, a whole number for a
  switch or a choice, a send from 0 to 1) and throw `std::invalid_argument`
  otherwise. `checkEffects()` is the same check for the importers' invariants.
- Edits are core's checked edits, each one undo step, returning null when
  nothing changes: `addEffect()` ("Add effect"), `removeEffect()` ("Remove
  effect"), `moveEffect()` ("Move effect"), `bypassEffect()` ("Bypass effect",
  "Turn effect on"), `setEffectParameter()` ("Change effect") and
  `changeTrackSends()` ("Change sends"), through two commands, `SetEffects`
  (a chain swapped whole) and `SetTrackSends`. They change the sound and not
  the notation.
- In `song.json`, still `formatVersion` 1 (ADR-0139): a track's `"effects"`
  (an array, only when it has some) and `"sends"` (only the sends above 0); the
  song's `"buses"` with `"reverb"`, `"delay"` and `"master"` arrays, each only
  when it holds an effect, and the key only when one does. An effect is
  `{"kind": "utility", "bypassed": true, "gain": -6}`: its kind, `"bypassed"`
  only when it is, and only the parameters away from their default, by name, so
  a file stays small and a parameter added later reads as its default. An
  effect of a kind this Ghostnote does not know, or a parameter it does not
  know, is left out with a warning, as a newer Ghostnote's file says it may lose
  data (ADR-0139); a value out of range fails as any other.

### 3. Settings reach the audio thread without a lock

- `audio::EffectChain` turns a chain of the model into processors on the
  control thread (or the preparer's worker, ADR-0112), allocating there, and
  the player's prepared song holds each track's chain, the buses and the
  master. Nothing of the model is read on the audio thread.
- Each processor holds its parameters as atomics and a version.
  `Player::updateEffects(song)` writes the new values, the bypass flags and the
  sends, then bumps each version (release); the audio thread reads a version
  at the start of a block (acquire) and, when it moved, the values, and works
  its coefficients out again then, never per sample. A change of structure
  (an effect added, removed, moved, or a bus that nothing used being used)
  returns false: the caller loads the song again (ADR-0112), as a sound change
  does.
- A value that moves glides over the block (a gain, a width) so it never
  clicks; a bypass that flips crossfades over 64 frames. Playback reads
  values only as the control thread sets them, so offline renders, whose
  values never move, are untouched by it.
- Denormal numbers: each processor that keeps state flushes its state below
  1e-20 to zero, as the drive does (ADR-0203), rather than setting the
  processor's flush-to-zero mode, which differs between the audio thread and
  the render's threads and would make a render differ from playback.

### 4. Nothing computed that does not change the sound

- A bypassed effect, and one whose settings leave the sound as it is (a
  utility at 0 dB, 100 % wide, not mono, not inverted; later an EQ band at
  0 dB), is skipped. (Amended 2026-12-25: heard again after it was skipped, an
  effect that holds sound, a delay line or a tail, starts from a reset state,
  as after a bypass, whatever else keeps its chain awake.)
- **A chain asleep once its input and its tail are silent.** Each effect
  gives its tail in frames, worked out from its decay to -100 dB (none for the
  utility); a chain's tail is the sum. A chain runs a block from its first
  sounding frame (when it was asleep) to its tail's end after the last
  sounding frame, and falls asleep when that end comes before the block's;
  waking, it starts from a reset state. The frames it skips hold silence
  already. Where it sleeps and wakes depends only on the samples, so playback,
  in blocks of any size, and the render, in blocks of its own, still give the
  same samples. Every effect keeps one rule for this: from a reset state,
  silence in is silence out.
- A bus nothing sends to and whose chain is asleep costs nothing; a bus that
  nothing sends to and that holds no effect gets no buffers at all. An empty
  chain is one test.
- The player's "nothing ringing" (ADR-0222) waits for every chain to sleep, so
  a tail rings out after a pause and an idle player still costs nothing.

### 5. Parameters during the song

Planned for the task "every parameter can change during the song", after the
equaliser, so it is built on an effect with many parameters:

- An effect holds its own changes, of the same shape as a mix change
  (ADR-0191): a place, the parameter by its index, a value, gradual or not.
  They move with the effect when the chain is reordered and go with it when it
  is removed; they move with their measures as mix changes do.
- Core's questions on mix changes (ADR-0297) are made generic over the change,
  not copied. The sequencer turns them into points in seconds; the track
  engine copies them at load, as it copies the volume and pan curve, and gives
  a processor its values on the grid of 256 frames counted from the start of
  the song, so a render is what playback plays. Coefficients are worked out
  once a grid block, with the per-sample glide inside it.
- No step enables them: every parameter has a lane in the lower panel
  (`ghostnote-cli edit`: `effect-change <chain> <n> <parameter> <m>
  <value|none> [at <n/d>] [gradual]`).

### 6. `ghostnote-cli`

- `ghostnote-cli effects` lists the kinds, each parameter's unit, range and
  default; `ghostnote-cli effects SONG` lists a song's chains and sends, each
  with `--json`.
- `ghostnote-cli edit` steps, in a help section of their own, where `<chain>`
  is a track's number, `reverb`, `delay` or `master` and effects count from 0:
  `effect-add <chain> <kind> [at <n>]`, `effect-remove <chain> <n>`,
  `effect-move <chain> <n> <to>`, `effect-bypass <chain> <n> on|off`,
  `effect-set <chain> <n> <parameter> <value>` and `send <track> reverb|delay
  <level>`. A switch takes `on` or `off`.
- `render-audio` plays them, the mix and each stem, as the app does; each
  effect is tested by rendering it, since nothing can be heard in CI.

### 7. The pull requests, in order

Each measured with `ghostnote.py bench` and recorded in `docs/performance.md`
(processor and memory), each `render-audio`-tested, none touching the lower
panel until the chain's interface:

1. The chain, end to end (this ADR): model, format, the player's and the
   render's chains, the buses, the master chain, the edits, the steps, the
   `effects` command, and the utility (gain, phase, mono, width) to prove it.
2. The equaliser's filters and bands, headless: bell, shelves, cuts from 12 to
   48 dB/oct and notch, matched to the analog response (Vicanek) on
   state-variable filters retuned without zipper noise, up to 24 bands.
3. Parameters during the song (section 5).
4. The compressor: feedforward, the gain in decibels from a smooth detector
   (Giannoulis, Massberg and Reiss), knee, range, mix, auto gain, characters.
5. The saturation core and its oversampling: the polyphase half-band
   allpasses written here, measured against `juce::dsp::Oversampling` first,
   and JUCE's used behind an interface of Ghostnote's own if ours does not
   clearly win (ADR-0002); the drive moved onto it.
6. The reverb on the reverb bus: a feedback delay network of 8 to 16 lines in
   SIMD lanes, diffusion, modulation, decay per frequency.
7. The delay on the delay bus, its time in note values from the tempo map.
8. MIDI's reverb and chorus sends (controllers 91 and 93) and Guitar Pro's
   track and master effects read and written where Ghostnote has the effect.
9. The limiter on the master (lookahead, true peak on export, loudness).
10. The transient shaper.
11. The utility's swap, the lows kept mono, and the meters (loudness, stereo
    correlation, the spectrum) from a ring the audio thread fills, read only
    while shown.
12. Multiband dynamics, last.

The interface (the chain in the lower panel beside the piano roll, each
effect's face and full view, presets, A/B, the cards' small curves and meters)
follows the headless effects, in the lower panel's order, once the piano
roll's work there has landed.

## Consequences

- A song with no effects plays and renders exactly as before: the same
  samples, the same summation order (the clicks were already mixed last), and
  a chain-less track costs two tests a block.
- Measured on the large song (`docs/performance.md`, "Mixing effects"): a
  utility on each of 20 tracks, every track sent to both buses and a utility
  on each bus and the master add about 2 % to playing it, less than the
  noise, and 7 % to rendering it once the render mixes in pieces (21 % when
  it mixed each track over the whole block). A utility at unity costs
  nothing; one runs at about 9 µs per second of stereo frames. Each effect
  holds a 576-byte processor in the player; a `Track` grows by 40 bytes and
  the `Song` by 72.
- Every later effect is a processor and a row of parameters: the model, the
  format, the undo, the steps, the `effects` listing, playback, the render
  and stems need no new code for it.
- A structure edit reloads the song in the player; a value edit, a bypass
  and a send move live. Amended: a track's chain made anew by a reload keeps
  the processors of the effects the edit left in place, by identifier and
  kind, so their tails ring on (`EffectChain::keep()`, ADR-0410 section 4);
  an effect of another kind, or one taken out, starts silent. The send
  buses' and the master's chains do the same: the player keeps the buses of
  the song it loaded last (shared, by pointer, with the song that holds
  them) and the worker makes the next song's from them, each chain keeping
  its place's effects and the master the line that delays the clicks past
  it. A bus the new song does not use keeps nothing. Only the audio thread
  runs a processor or the line, and it runs one song's buses a block, so no
  two songs run them at once; the offline render makes its own and never
  shares the player's.
- The app gets no interface for effects in this ADR's first pull request:
  songs that hold chains play them in the app, and the chain's interface
  wires `Player::updateEffects()` to the gestures that move a value.
- Values are doubles in the model and floats on the audio thread; a parameter's
  index is its identifier, so parameters are only ever added at the end of a
  kind's list.
