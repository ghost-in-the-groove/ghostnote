# 0412. Colour from the saturation core in other effects

- Status: Accepted
- Date: 2026-12-10

## Context

Milestone 8's effects run headless (ADR-0340 to 0349, 0386, 0389). Four of the
roadmap's items left under them reuse the saturation's core (ADR-0344) inside
another effect: the compressor's character "before or after the compression,
its drive linked in reverse to the threshold so that one move trades
compression for saturation", the equaliser's warm character, the transient
shaper's clip, and the delay's warm or tape repeats. The compressor also left
its side chain "heard on demand" open (ADR-0343, Consequences). ADR-0343
marked a seam for the colour, a `colour` field of 0 in each character, and no
shaper.

Each of these effects must keep its own promises: a render sounds as playback
does (ADR-0342: a tail and a latency that follow the values, never the
state), it costs nothing while the colour is off, and it never allocates,
locks or waits on the audio thread.

## Decision

### 1. One shared part: `detail::Colour`

`src/audio/src/colour.hpp` wraps a `SaturationCore` as the character of
another effect, and every effect that colours its sound uses it:

- **The styles are the saturation's own.** A colour is `core::EffectColour`:
  none, tube, tape, warm or clip, the four of `SaturationStyle` after none. Its
  settings are the saturation's for that style at its defaults, all of it
  wet, no tone, its level matched (an estimate, ADR-0344): what a saturation
  of that style and drive would do, so that the two never drift apart. The
  saturation's `saturationSettings()` is the one place they are worked out.
- **2x, in playback and in exports.** A saturation exports at 4x (ADR-0344,
  section 3) and so differs from what was heard; a colour must not, so it
  stays at 2x both ways. Its latency is the core's to the nearest frame, 5 at
  48 kHz, reported while it is on.
- **Off until asked, and free while off**: a colour of none is not run at all
  (one comparison a block), and the effect's other settings that would leave
  the sound alone still skip it. Its core is made with the effect (about
  3 KiB at 2x), since an effect's values change on the audio thread, where
  nothing may be made.
- **On and off cross over 64 frames**, from the frames as they came to the
  core's and back, the core starting from a reset state; no jump in level,
  nor of its few frames' latency. A colour turned on while the chain sleeps
  or after a jump stands there at once. A change of style is at once, as a
  choice's always is; a drive glides over the grid's 256 frames.
- **Its tail and latency follow the values.** Each time its effect takes its
  values (on the grid of ADR-0342), it works out its tail: the core's and
  the crossing's, if it was on then or the time before (a crossing out lasts
  less than a grid block), else none. It counts as changing the sound on the
  same terms, so a chain never stops running it in the middle of a crossing
  that another split of the frames would have finished.
- The core's header stays inside `colour.cpp`: an effect that colours sees
  only `Colour`, and the core's `Curve` and `Oversampler` never meet the
  compressor's own.

### 2. The compressor's colour

Five parameters go at the end of `CompressorParameter` (ADR-0340, section 2):

| Parameter | Unit | Range | Default |
|---|---|---|---|
| `colour` | choice | none, tube, tape, warm, clip | none |
| `colour-drive` | dB | 0 to 24 | 6 |
| `colour-place` | choice | after, before | after |
| `colour-link` | % | 0 to 100 | 100 |
| `listen` | switch | what the detector hears, heard | off |

- **The drive linked to the threshold.** The drive set is the colour's drive
  at a threshold of -18 dB (the threshold's default); each decibel the
  threshold rises above it adds the link's share of a decibel of drive, each
  it falls takes it off, the sum kept between 0 and 48 dB (the saturation's
  range). At a link of 100 %, raising the threshold by 12 dB takes less off
  and drives the colour 12 dB harder: one move trades compression for
  saturation. At 0 % the two are apart. The threshold's moves during the song
  move the drive with them, gliding as it glides.
- **Before or after.** *After* bends what comes out, its mix and makeup
  included, so that a parallel compression is coloured as a whole. *Before*
  bends what goes in: the detector hears the coloured sound, and its dry
  share in a parallel mix is coloured too. Either way the colour bends the
  whole sound, so a colour changes it even at a mix of 0, and
  `changesSound()` says so.
- When the colour is on and the compression would leave the sound alone (a
  mix of 0, a ratio of 1, a range of 0 and no makeup), the detector does not
  run; neither its lookahead nor its oversampling add their latency then.
- **The seam** ADR-0343 left in `kCharacters` goes: a colour is its own
  parameter, not a character's, so that any character takes any colour.

### 3. The side chain heard (`listen`)

With `listen` on, what the detector hears comes out in place of the sound:
each side through the side-chain high-pass when there is one (the sound
itself, filtered, not the level or power it measures), as late as the sound
would come (its lookahead and oversampling included), nothing taken off.
The detector still runs and still reports its gain reduction, so the meters
show what it would do. A colour before it is heard, as the detector hears
it; a colour after it is not. It is a switch, at once, during the song as by
hand.

### 4. What goes past the master follows its latency on the grid

The metronome's clicks, and any sound the master must not colour, go past
its chain delayed by the chain's latency (ADR-0348). That latency was read
once a block, after the chain ran: a latency that changes during the song
(a colour turned on, a lookahead moved, a compressor's mix gliding to 0)
then moved the clicks on the first frame of the next block, which is not
the same frame in playback and in a render. The colour made that happen
for the first time in a test, so this pull request mends it:

- the master's chain notes, for each piece it runs (pieces end on the grid
  of its changes, ADR-0342), its latency once its effects have taken their
  values there (`EffectChain::followLatency()`, `latencySteps()`), into
  room made with it for 256 changes a block;
- the clicks are delayed by the latency where each frame's piece took its
  values, so they move on the same frame in playback and the render.

### 5. The equaliser's warmth

The equaliser gets one control, `warmth`, from 0 (off, the default) to
100 %, at the end of its list after the 24 bands. The warmth is the
saturation's warm style (the lows driven most) after the bands and before
the output gain, and the amount moves two things at once:

- its share of the sound, the rest as it came, mixed inside the core's
  oversampling so that the two stay in phase (`Colour::set` takes a mix);
- its drive, up to 12 dB (`EqParameter::kMostWarmthDrive`) at 100 %.

A drive alone was too coarse for an equaliser: the warm style is already
-18 dB of distortion on a sine at -12 dBFS and 100 Hz at a quarter of a
24 dB drive, and its level match falls 5.5 dB short at the top. Moving the
share with it, a little is gentle: at 25 %, 50 % and 100 % that sine shows
-33, -25 and -13 dB of distortion, its level within 0.2, 0.6 and 3 dB. It
glides, as a lane, both share and drive on the grid. Off, the equaliser has
no latency and runs no core; on, it is 5 frames late at 48 kHz, as the
compressor's colour.

## Consequences

- The compressor's items under the roadmap are done but for its interface:
  the side chain heard on demand and the character from the saturation's
  core.
- The equaliser's warm character is done but for its interface (section 5).
- The transient shaper's clip and the delay's warm or tape repeats are to use
  `Colour`, each its own parameters at the end of its list.
- A compressor holds 5 more values (40 bytes) in the model, and its processor
  the colour's core (about 3 KiB at 48 kHz) beside its own 10 KB.
- Measured in `tests/audio/test_compressor.cpp`: with no colour and nothing
  heard, a compressor's output is what it was, bit for bit, whatever the
  colour's other values; each colour bends a sine as the saturation's style
  does (the tube's second harmonic first, the clip's odd ones), its level
  within a few decibels; raising the threshold by 24 dB at a link of 100 %
  takes less off and adds harmonics, at 0 % the distortion stays within 1 dB;
  before, the detector's reduction moves, after it does not; turning it on
  and off while a sine plays never steps more than twice the sine's own step;
  listening through a high-pass at 300 Hz takes 40 Hz down by more than 30 dB
  and leaves 3 kHz within 0.1 dB; its output is the same whatever the blocks,
  coloured before or after, listening or not.
- Measured in `tests/audio/test_equalizer.cpp`: the warmth's distortion grows
  with it and is larger at 100 Hz than at 2 kHz, its level kept; it reports
  its latency and crosses in and out without a jump; its output is the same
  whatever the blocks.
- An equaliser holds 1 more value in the model, and its processor the
  colour's core (about 3 KiB) beside its 24 bands.
- Costs are in `docs/performance.md` ("The compressor's colour and its side
  chain heard", "The equaliser's warmth").
