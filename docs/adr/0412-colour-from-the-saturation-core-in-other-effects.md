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
  core's and back, along a raised cosine, which leaves no corner where it
  starts or ends; no jump in level, nor of its few frames' latency. Turned
  on, the core starts from a reset state and hears 64 frames first while the
  sound passes as it came, so that its filters have settled on the sound
  before it is heard (a straight crossing from a cold core showed its
  filters' start as a kink on a quiet sine; section 6). A colour turned on while the chain sleeps
  or after a jump stands there at once. (Amended 2026-12-25: only out of
  silence or after a jump. A chain whose effects all leave the sound as it is
  sleeps while the sound passes: where the frame before the one it wakes at
  was not silent, one turned on crosses in as any other, where it left a gap
  of a few frames.) A change of style is at once, as a
  choice's always is; a drive glides over the grid's 256 frames. (Amended
  2026-12-25: the core's curve, drive, bias and makeup change as one, the
  sound bent as before crossing into the sound as it is to be over the grid's
  256 frames (ADR-0344, section 2). That holds for a style that changes and,
  here and below, wherever a colour's drive is said to glide.)
- **Its tail and latency follow the values.** Each time its effect takes its
  values (on the grid of ADR-0342), it works out its tail: the core's and
  the crossing's, if it was on then or the time before (a crossing out lasts
  less than a grid block), else none. It counts as changing the sound on the
  same terms, so a chain never stops running it in the middle of a crossing
  that another split of the frames would have finished.
- **The clip has no DC blocker.** Unbiased, it makes no offset of its own;
  the blocker would only swing a sound clipped unevenly the other way.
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

### 6. The transient shaper's clip and its lows left alone

- **Its clip is the saturation core's** (clip, undriven, at 2x) instead of
  the soft knee at 0.75 of ADR-0349: what is under full scale passes, but
  for the core's few frames of latency (now reported while it clips) and
  its filters' phase; what is over is clipped without the knee's colour
  below it. A hard clip, band-limited, rings past full scale: on a guitar
  note raised 24 dB the saturation itself peaks at 1.9. The shaper's clip
  has promised never to go beyond full scale, so what still is after the
  core is held there, a clamp on the frames that the core's antialiasing
  leaves for the rare ringing. The switch keeps its name and place; saved
  songs with it on now hear the core's clip.
- **`lows`**, from 0 (none, the default) to 500 Hz, at the end of its list:
  below it the sound is left as it is and only the band above is shaped,
  split by the utility's Linkwitz-Riley crossover of the fourth order
  (ADR-0386) on each side. The detector still listens to the whole sound, so
  a kick's start still opens the attack of what is above. The output gain
  and the mix apply to the lows as to the rest. Its frequency glides on the
  state-variable filters and, turned on or off, it fades in or out over the
  grid's 256 frames, as the utility's does. It adds no latency, and its
  tail is the crossover's ringing at its frequency
  (`crossoverTail()`, now in `effect_parts.hpp` for both).
- Measured in `tests/audio/test_transient_shaper.cpp`: with the sustain
  lowered 12 dB, a 50 Hz part's tail moves less than 0.2 dB with the lows
  left alone below 200 Hz and 12 dB without, the 3 kHz part's 12 dB either
  way; turned on, moved and off while a sine plays, no frame steps more than
  1.5 times the sine's own step; the clip holds a pluck raised 24 dB at full
  scale and leaves its tail within 0.05 dB; its output is the same whatever
  the blocks, with its lows moving.

### 7. The delay's warm or tape repeats, its wow and a time that glides

Four parameters go at the end of `DelayParameter` (ADR-0346), each named in
nine letters at most, the width of the listing's column:

| Parameter | Unit | Range | Default |
|---|---|---|---|
| `character` | choice | clean, warm, tape | clean |
| `drive` | dB | 0 to 24 | 6 |
| `wow` | % | 0 to 100 | 0 |
| `glide` | ms | 0 to 1000 | 0 |

- **The colour in the loop.** Warm and tape are the saturation's styles
  through `Colour`, on what is written into the line: the input and the
  feedback's share of the echo, after the cuts. The first echo is driven
  once, and every repeat once more, as a tape's record head does. The
  loop reads one frame at a time, as short as a millisecond, and the core
  runs on blocks: the delay colours in pieces of at most 256 frames, each
  ending before a read would reach a frame written within it, the echoes of
  a piece read first, the piece coloured, then written back. The core is
  its latency late (5 frames at 48 kHz), so the read comes that much sooner,
  and each echo still lands on its time (within a frame of the core's
  filters); the delay itself reports no latency.
- **Never louder in the loop** (`Colour::Level::Unity`). The level match the
  other colours use (ADR-0344) keeps a sine at -12 dBFS at its level, so it
  raises quieter sounds: the warm style's small signals come out 0.6 dB up
  at its default drive of 6 dB and 9.7 dB up at 24 dB, the tape style's 0.2
  and 5.5 dB. With a feedback of 95 % even the first is a gain above 1 a
  pass: the repeats would grow until the curve held them, a loop that never
  dies away and a tail no value can give. In the loop the makeup is instead the drive undone (the curve's
  slope is at most 1, where it crosses 0) and the head bump goes (a band
  raised 3 dB a pass): no frame comes out steeper than it went in. Quiet
  repeats fall by the feedback, loud ones are held down and bent more each
  pass, and the tail the feedback gives still holds. The warm style's bias
  leaves its quiet repeats 0.5 dB a pass below the feedback's share.
- **The drive is its own**, 0 to 24 dB, gliding on the grid, rather than
  tied to the feedback: the feedback already drives the later repeats harder
  (each passes the core once more), and the drive sets how hard the first
  is driven, as a tape's input level does.
- **Wow** moves the read position by up to 1.6 ms each way at 100 %: a sine
  of 0.7 Hz and a twentieth of one at 6.1 Hz (flutter), together up to about
  1 % of pitch. Its phase comes from the frames run since the delay was
  reset, never the clock, its sines worked out afresh every 256 of them and
  turned a frame at a time between, so a render wobbles as playback does,
  whatever the blocks. It is its own control on every character (a tape's
  sound is its style and some wow), and the line holds its swing past the
  longest time.
- **A time that glides** (`glide` above 0): a new time, from the tempo, a
  note value or milliseconds, moves the read head from where it stands
  instead of crossfading (ADR-0346, section 2): three time constants of a
  one-pole in the glide's time, 95 % of the way, the head never faster than
  half a frame a frame (an octave down to a fifth up), landing on the time
  once within a thousandth of a frame. Its speed changes by at most what
  reaches full speed in 20 ms (or what the glide's own slowing down needs):
  a speed that jumped would bend the pitch with a corner, which the
  measures below heard as five times a sine's second difference. A repeat
  read again while the head still slides is bent again, as on tape: a
  slide to a shorter time raises the later repeats by more than a fifth. While it slides, and while the wow
  moves, the read falls between samples: a cubic through four (Catmull-Rom),
  which damps the highs on each pass far less than a straight line would
  (0.5 dB at 10 kHz at worst). The price ADR-0346 named is the character
  asked for: every echo held in the line bends while it moves. A glide
  turned off during a slide finishes it at the crossfade's speed.
- **Off, nothing.** Clean with no wow and no slide runs the delay as it was,
  bit for bit, the drive and glide unread; the core is made with the delay
  (about 3 KiB, its pieces 2 KiB more).
- **Its tail and latency follow the values**: the echoes counted from the
  feedback, as before, each at the longest time it stands at or moves to,
  the wow's swing and the core's latency added, plus the core's tail; a
  slide's position is taken on the grid with the values. No latency.

### 8. The delay's echoes ducked while the track plays

Two more parameters at the end of the delay's list:

| Parameter | Unit | Range | Default |
|---|---|---|---|
| `duck` | dB | 0 to 24 | 0 |
| `release` | ms | 10 to 2000 | 250 |

- **What it hears**: the delay's own input, the louder side's level,
  followed as it rises within 5 ms and as it falls by the release. On the
  delay bus that input is what the tracks send to it, so "while the track
  plays" needs no side chain from elsewhere.
- **What it lowers**: only the echoes heard, by the duck's depth times
  level / (level + -30 dBFS): half the depth at an input of -30 dBFS, most
  of it above (at -12 dBFS, 12 dB of duck takes 9.3 dB off). The echoes in
  the loop are left as they are, so they come back as the input stops, as a
  ducking delay's do, and the tail, which counts the loop's echoes, is the
  same with any duck. It adds no latency.
- **Linear in gain, not in decibels**: the gain moves between 1 and the
  depth's floor in a straight line, one multiply and a division a frame,
  no power or logarithm. The depth glides on the grid like any value.
- **Off, nothing**: a duck of 0 is not run at all (one comparison a block),
  and turned on, its follower starts from silence.

## Consequences

- The compressor's items under the roadmap are done but for its interface:
  the side chain heard on demand and the character from the saturation's
  core.
- The equaliser's warm character is done but for its interface (section 5).
- The transient shaper's items are done but for its interface (section 6).
- The delay's warm or tape repeats, wow, gliding time and ducking are done
  but for the interface (sections 7 and 8).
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
  colour's core (about 3 KiB) beside its 24 bands; a transient shaper 1
  more value, and the core with its processor (a shaper is now made in
  about 6 µs instead of a few hundred ns).
- Measured in `tests/audio/test_delay.cpp` (section 7): clean with no wow
  and no glide, the drive changes nothing, bit for bit; warm or tape, an
  echo's peak comes within a frame of its time at 1, 23.5 and 375 ms, and
  the chain reports no latency; with 90 % feedback and 24 dB of drive,
  quiet repeats fall by 0.898 (tape) and 0.845 (warm) of the last against
  the feedback's 0.9, loud ones by 0.66 at first and never by more than
  0.9; driven hardest at 95 % with no cuts, wow and a slide, the tail ends
  (10.8 s) with no denormal and no NaN; it sleeps with its echoes more than
  130 dB down; the wow strays a 1 kHz echo's period by 0.49 % at 50 % and
  0.97 % at 100 %, the same on every run; a slide to a longer time moves
  no faster than the sine (0.94 times its second difference), to a shorter
  one under 4 times; the character turned on and off moves no faster than
  0.9 times the sine; after a slide an echo comes exactly on its new frame;
  the output is the same whatever the blocks, mono and stereo, with the
  character, the wow and the glide changing during the song; on a mono
  chain it is a stereo delay's left side.
- Measured for ducking (section 8): a 1 kHz sine at -12 dBFS with 12 dB
  of duck hears its echoes at 0.342 of their level (-9.3 dB) while it
  plays (stereo and ping-pong), and back to 0.998 of it once it has
  stopped for five releases; ducked by 24 dB, the chain falls asleep on the same frame as
  with none; turned on and off while a sine plays, it moves no faster than
  0.89 times the sine; its output is the same whatever the blocks, its duck
  changing during the song.
- A delay holds 6 more values in the model, and its processor the colour's
  core (about 3 KiB) and its pieces (2 KiB) beside its lines; the lines
  grow by the wow's swing (78 frames at 48 kHz).
- Costs are in `docs/performance.md` ("The compressor's colour and its side
  chain heard", "The equaliser's warmth", "The transient shaper's clip and
  lows").
