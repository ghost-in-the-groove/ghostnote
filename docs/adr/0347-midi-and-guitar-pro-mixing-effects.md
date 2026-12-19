# 0347. The reverb send in MIDI and Guitar Pro, and what else their effects hold

- Status: Accepted; a send that moves during the song is kept since ADR-0456
- Date: 2026-12-09

## Context

The eighth pull request of the mixing effects (ADR-0340, section 7) maps the
effects to and from the formats that hold some: MIDI's reverb and chorus sends
(controllers 91 and 93) and Guitar Pro's track and master effects, "read and
written where Ghostnote has the effect". ADR-0277 left them out until the
sends existed: the chorus and reverb of a track and its mix tables waited for
them, the phaser and the tremolo for the modulation pedals (Milestone 9), and
the sound settings (the RSE banks, effect chains, the master reverb) were
dropped without a word. Ghostnote now has a reverb bus every track sends to
(ADR-0340, ADR-0345), a send per track (`TrackSends`), a master chain and
effects with parameters that change during the song (ADR-0342), but a send
itself does not change during the song.

What the formats hold was read from their writers' published fields, from the
public files that exercise them (alphaTab's test data, read locally and never
committed: 246 files, 98 of them Guitar Pro 7 and 8) and from files made for
the corpus:

- **MIDI.** Controller 91 is the channel's reverb send (renamed "Effects 1
  Depth" in General MIDI 2, still the reverb's), 93 the chorus's, 0 to 127.
  There is no controller for a delay.
- **Guitar Pro 3 to 5** keep, for each of 64 channels, a chorus, a reverb, a
  phaser and a tremolo as bytes from 0 to 16 (as the volume and balance are),
  beside a mix table on any beat that may set any of the four again. Guitar
  Pro 5.10 adds a master equalizer (ten bands and a gain, bytes, 0 for flat), a
  master volume and, from 5.00, a master reverb. Of 90 public files, one
  (`fade-to-black.gp4`) has any channel effect set, a chorus; none a reverb,
  none a master equalizer that is not flat.
- **Guitar Pro 6 to 8 (`score.gpif`)** keep a track's channel strip as
  sixteen unnamed numbers from 0 to 1, of which only the pan (11) and the
  volume (12) are known (ADR-0191), the effects of a track's sound (pedals,
  amps, an equaliser, a compressor, a reverb from its preset) by their
  identifiers with unnamed parameters, and a master chain of four effects: a
  compressor, a reverb, a ten-band graphic equaliser and the master fader.
  The scales of these numbers are not published and no public file sets
  them away from Guitar Pro's own defaults: in all 98 files the master
  compressor and reverb are bypassed (`<ByPass/>`), the equaliser is bypassed
  or flat (all eleven values after its first two at 0.5) and the fader is at
  0.76.

## Decision

### 1. MIDI

- **Import.** The last controller 91 of a channel before its first note is its
  track's `TrackSends::reverb`: the value over 127, as a level (the send's gain
  is the level squared, ADR-0340, as a fader's is). A value other than the one
  in force set after the first note is a change of the send during the song,
  which the model does not hold: the first value stays and the track reports
  "reverb send changes dropped". A controller 93 above 0 reports "chorus send
  dropped": Ghostnote has no chorus (the modulation pedals are Milestone 9).
  A file without controller 91 (or with it at 0) reads as it did.
- **A send needs its reverb.** A send into a bus with no effect returns the
  track dry on top of itself (the bus returns at unity), so a song read with a
  reverb send and an empty reverb bus gets one reverb at its defaults (a hall,
  all wet) on the bus: what a General MIDI player puts there. A song whose
  bus already holds an effect is left alone. Every reader that sets sends does
  it through `detail::addReverbForSends()`.
- **Export.** A track's send above 0 is written as controller 91 at the start of
  each of its channels (a channel a string writes it on each), after the
  program, volume and pan: `round(send * 127)`, left out when it rounds to 0. A
  song with no sends writes the very bytes it wrote before (the existing test
  that compares a whole file is unchanged). Reported as dropped, as a track's
  mute and solo are: a delay send ("delay send dropped"), a track chain that
  changes the sound ("effects dropped") and the settings of a bus or the master
  ("reverb effects dropped", "delay effects dropped", "master effects
  dropped"): MIDI carries how much of a track goes to the reverb, not what the
  reverb is, and the player's own reverb answers controller 91. The one reverb at its
  defaults that an import adds for the sends is not reported.
- A reverb send that moves during the song is not written either: the model has
  none (see Consequences).

### 2. Guitar Pro 3 to 5

- **Reverb.** A track's channel's reverb, from 0 to 16, is the track's send
  (over 16, the same scale as the volume's sixteenths) and the song gets its
  reverb bus effect as above. Two tracks on one channel share its value.
- **Dropped with a warning**, per track: a chorus, phaser or tremolo above 0
  ("chorus dropped", "phaser dropped", "tremolo dropped") and any of the four
  that a mix table sets to a value other than the one in force ("reverb
  changes dropped", "chorus changes dropped", ...). A mix table that sets what
  is already so is no change. For the whole song: "master equalizer dropped" when
  Guitar Pro 5.10's master equalizer is not flat and "master reverb dropped"
  when its master reverb is above 0. The master volume is not read; its scale
  is not known (public files hold 13 and 100).
- The phaser and tremolo move from "silently dropped" (ADR-0277) to a warning;
  Milestone 9 may take them.
- The master equalizer is **not mapped** to an equaliser on the master chain
  although Ghostnote has one: the byte's scale and sign are unverified (no public
  file sets one; a wrong sign would invert the curve) and a warning does less
  harm than a wrong sound. It is the first thing to map once a file that sets
  one can check it.

### 3. Guitar Pro 6 to 8

Parameters of unknown scale are not turned into a sound that may be wrong, so
nothing of the RSE chains is mapped. The master chain is read for what the
song loses: a master effect without `<ByPass/>` that is a compressor ("master
compressor dropped"), a reverb ("master reverb dropped") or an equaliser whose
values are not flat ("master equalizer dropped"). The default master chain of
Guitar Pro, which every public file holds, says nothing, so no file's import
changes. The channel strips' other parameters, the pedals and amps of a sound
and the master fader stay in "sound settings" of ADR-0277: Ghostnote's sound is
its own (ADR-0043), and the sound-level pedals wait for Milestone 9.

### 4. Writing Guitar Pro

Ghostnote has no Guitar Pro writer: `guitar_pro.hpp` only reads. Writing a
Guitar Pro file is the whole of the notation, not a mapping of effects, so a
Ghostnote to Guitar Pro to Ghostnote round trip cannot be tested and none of
the writing half of the task is done; the sends do round trip through MIDI
(Guitar Pro to Ghostnote to MIDI to Ghostnote keeps the reverb send, to 1/127).
A Guitar Pro writer, when it is made, writes the reverb send as the channel's
reverb (`round(send * 16)`) and the chorus, phaser and tremolo at 0.

### 5. Tests, corpus and costs

- `tests/io/test_midi_effects.cpp` and `test_guitar_pro_effects.cpp`;
  `tests/corpus/gp/channel-effects-v4.gp4` and `-v5.gp5`, made by
  `generate_binary.py` (CC0): four tracks with reverbs, a chorus, a phaser, a
  tremolo, mix tables that move or repeat them, and in 5.10 a master equalizer
  and master reverb, with their import and render snapshots.
- `tests/cli/cases/effects-import-export.toml`: import of the Guitar Pro file,
  the sends listed, the file written as MIDI and read back, and what MIDI
  drops from a song with effects.
- A file without sends reads and writes as before: the same notes and warnings,
  no controller 91, no reverb on a bus. The cost is a controller test per MIDI
  controller event, four bytes read instead of skipped per Guitar Pro channel,
  four comparisons per mix table and one pass over the tracks: the io
  benchmarks of the large song, before and after, moved within the noise of the
  machine (`docs/performance.md`, "MIDI and Guitar Pro, the sends").

## Consequences

- A MIDI file from a notation program or a sequencer with a reverb send now
  sounds with the reverb bus: the notes, tempo and every other import are
  unchanged.
- **A send does not change during the song.** MIDI files (and Guitar Pro mix
  tables) that move the reverb send lose the movement, and say so. Sends
  changing during the song need a `MixParameter` of their own in core, the
  sequencer, the player and the lanes of the lower panel, which is its own task
  (the model's integrity work is another lane's, ADR-0340 section 2).
- **Mapping Guitar Pro's RSE effects** (the master equaliser, compressor and
  reverb, the pedals) waits for a source of their scales: a file that sets them
  and a way to hear what Guitar Pro does with it.
- A Guitar Pro writer, the delay's and chorus's controllers (MIDI has none that
  General MIDI names) and the modulation effects are left for later.
