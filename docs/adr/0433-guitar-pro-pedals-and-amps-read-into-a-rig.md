# 0433. Guitar Pro's pedals and amps read into a rig

- Status: Accepted
- Date: 2026-12-11

## Context

Task 21 of the guitar rig's plan (ADR-0410, section 15): a Guitar Pro file
holds the sound of an instrument as pedals and an amp, and Ghostnote has the
same as blocks of a rig. Until now an import dropped them without a word.

## What the files hold

Read from the public alphaTab test files (110 `.gp` and `.gpx` files that name
effects among 147; none is committed), and from what the importer already reads.

- **Guitar Pro 3 to 5** hold no pedal and no amp. A track carries its channel's
  chorus, reverb, phaser and tremolo levels (ADR-0347), the name and category
  of its RSE instrument (strings like a soundbank patch's) and an equaliser
  of the Rhythm Section Engine, none of them a chain of effects. Nothing is
  read here.
- **Guitar Pro 6 (`.gpx`), 7 and 8 (`.gp`)** keep a track's sounds under
  `<Track><Sounds><Sound>`, and the chain of the sound under
  `<RSE><EffectChain>`: `<Effect id="…">` entries in running order, each with
  `<Parameters>` (numbers from 0 to 1 whose scales Guitar Pro does not
  publish), an empty `<ByPass />` when the effect is switched off and
  `<Automations>` when a parameter moves. An unused slot is an empty
  `<Effect />`. The `.gpx` container holds the same `score.gpif` as a `.gp`.
  Guitar Pro 8's files differ from 7's only in having more ids.
- **The track's `<RSE><ChannelStrip>`** is its mixer (ADR-0191) and is not part
  of the chain.
- **An id is a category and a number, `_`, and a name.** Met so far, in the
  files:

  | Id | What it is | Values |
  |---|---|---|
  | `A01_ComboTop30`, `A02_ComboAmericanClean`, `A05_StackBritishVintage`, `A06_StackBritishStack`, `A10_StackClassic` | an amp, with its cabinet | 5 to 8, the first the gain |
  | `E03_OverdriveScreamer` | an overdrive pedal | 3, the first the drive |
  | `E23_TremoloOpto` | a tremolo pedal | 2 |
  | `E30_EqGEq` | a seven-band equaliser pedal | 7 bands and a level, 0.5 flat |
  | `E31_EqBEq` | a bass equaliser pedal | 8, layout not known |
  | `I01_VolumeAndPan` | the input's level and pan | 2 |
  | `M01` to `M05` `…StudioReverb…` | the studio reverbs | 5 or 6 |
  | `M06_DynamicAnalogDynamic`, `M07_DynamicClassicDynamic` | the studio compressors | 8, 3 |
  | `M08_GraphicEQ10Band`, `M09_GraphicEQ15Band` | graphic equalisers | 2, the bands, a gain |
  | `M13_ModulationDigitalChorus` | the studio chorus | 4 |

  The categories are `A` amps, `E` pedals, `I` the input and `M` the studio
  chain, which most sounds carry (an equaliser, a compressor and a reverb,
  often bypassed) whatever the instrument.

## Decision

1. **A sound's chain is a rig.** The sound a track starts with (the one a
   `Sound` automation at the very start names, else its first) becomes the
   track's first rig, named after the sound, its blocks in the chain's order
   with no cable written (a row). A track whose chain holds no pedal or amp
   (nothing outside the `M` category) gets **no rig**, as does a chain that is
   heard as nothing: plain tracks are unchanged.
2. **What an id reads as** is decided by its name, so that ids not seen in
   public files work when they say what they are: `A…` an amp followed by a
   **cabinet with no file** (Guitar Pro's responses are not ours: the CLI says
   "no file"); overdrive, distortion, fuzz, wah, chorus, flanger, phaser,
   tremolo, rotary (or Leslie), gate, delay (or echo), reverb, compressor (or
   dynamic), volume and equaliser each the kind of that name. `I01_VolumeAndPan`
   is the input's level and the track's fader says the same: no block, no loss.
3. **Settings** are mapped only where a value's meaning is certain or
   consistent in every public file; the rest stay at the kind's defaults.
   - An amp's **gain** is its first value, over 0 to 100 %; its **voicing** is
     guessed from the name (clean, jazz: clean; metal, high, modern, lead,
     recto, brutal, insane, dual: lead; the rest crunch). Its tone and master
     values are not mapped: the order of its knobs is not published, and the
     files disagree.
   - An overdrive, distortion or fuzz pedal's **drive** is its first value
     over 0 to 48 dB.
   - A **graphic equaliser** (ten bands from 31.5 Hz, fifteen from 25 Hz; ADR-0347
     counted the same eleven values after its first two) and the seven-band
     **pedal equaliser** (100 Hz to 6.4 kHz by octaves, the tuning of the
     Boss GE-7) become an equaliser with a bell for each band that moves, over
     12 dB and 15 dB either way respectively: guesses, taken from the
     hardware. A flat one is heard as if it were not there and gives no block.
4. **Switched-off effects** (`<ByPass />`), empty slots and the input's level
   are not blocks and not losses.
5. **Dropped and reported:** a chain with more than 24 blocks, an id with no
   counterpart (`E99_PitchOctaver`), and an equaliser that moves its bands but
   whose layout is not known (`E31_EqBEq`) are import warnings, `<track>:
   effect <id> dropped`, once per id on a track. The studio chain of a track
   with no pedal or amp is not read and not reported: it was silent before, and
   a default compressor or reverb guessed onto every track would change the
   sound of every plain import (a task of its own, with the master chain's).
6. **Sound switches are not read.** A `Sound` automation later in the song
   names another sound, whose chain would be a second rig and a rig change; they
   wait for the rig changes (task 17, ADR-0432). The importer already keeps
   those automations' program changes (ADR-0208).

## Consequences

- 147 public files import with no failure; 46 of them gain a rig on 59 tracks,
  117 blocks (22 amps with their cabinets, 16 overdrives, 43 equalisers, 5
  compressors, 9 reverbs), and three effects are reported dropped, all
  `E31_EqBEq`. Importing the largest file takes as long as before (about
  0.4 s, dominated by its audio).
- The corpus has `tests/corpus/gp/rig-chain.gp`, self-made by `generate.py`.
- The ids above are all the public files hold. The Guitar Pro catalogue has
  more (modulation, delay and pitch pedals); those are read by name or reported.
