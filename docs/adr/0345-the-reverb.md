# 0345. The reverb

- Status: Accepted
- Date: 2026-12-09

## Context

The sixth pull request of the mixing effects (ADR-0340, section 7) is the
reverb, meant for the reverb bus every track sends to. The roadmap asked for
a feedback delay network of 8 to 16 lines with diffusion before it, slow
random modulation of its lines against metallic ringing, a decay set per
frequency (Jot's absorbent filters), early reflections and a late tail; three
types, room, hall and plate, the plate on Dattorro's topology; a pre-delay in
milliseconds or in note values that follows the song's tempo map; the lines
in SIMD lanes if that measures faster; nothing allocated on the audio thread,
sleep once the tail has run, no denormal numbers. It also asked for the decay
per frequency to be exposed for a display to come, and for tests of the decay
per band, the echo density, ringing, decorrelation, the pre-delay, the tail
and a picked guitar phrase. This ADR records how it is built and what was
measured.

## Decision

### 1. The effect

`EffectKind::Reverb` ("reverb") lists sixteen parameters (ADR-0340,
section 2); `ReverbParameter` places them, `ReverbType` and `TempoSync` name
its choices:

| Parameter | Unit | Range | Default |
|---|---|---|---|
| `type` | choice | room, hall, plate | hall |
| `space` | % | 0 to 100 | 50 |
| `decay` | s | 0.1 to 20 | 1.8 |
| `pre-delay` | ms | 0 to 500 | 10 |
| `pre-delay-note` | choice | off, 1/64, 1/32t, 1/32, 1/16t, 1/16, 1/16., 1/8t, 1/8, 1/8., 1/4t, 1/4, 1/4., 1/2t, 1/2, 1/2., 1/1 | off |
| `brightness` | % | 0 to 100 | 70 |
| `distance` | % | 0 to 100 | 30 |
| `width` | % | 0 to 100 | 100 |
| `low-cut` | Hz | 0 to 1000 | 100 |
| `high-cut` | Hz | 1000 to 20000 | 20000 (none) |
| `low-decay` | % | 25 to 200 | 120 |
| `high-decay` | % | 10 to 150 | 60 |
| `low-crossover` | Hz | 50 to 1000 | 250 |
| `high-crossover` | Hz | 1000 to 16000 | 4000 |
| `modulation` | % | 0 to 100 | 50 |
| `mix` | % | 0 to 100 | 100 |

- **Space** scales every line, from half to one and a half times its length
  (`reverbSize()`); **decay** is the time the middle band takes to fall
  60 dB; **low-decay** and **high-decay** are the lows' and the highs'
  decay as a share of it, split at the two crossovers.
- **Pre-delay-note**, when not off, replaces the pre-delay in milliseconds
  with a note value of the song's tempo where it plays (`tempoSyncLength()`:
  a triplet two thirds of its note, a dotted note one and a half); both stop
  at 500 ms.
- **Brightness** is a one-pole low-pass on the way in, its corner from
  1 kHz at 0 to 20 kHz, none at 100; **distance** lowers the early
  reflections (to 30 % at 100) and raises the tail (from 75 %);
  **width** narrows the wet sides by mid and side, to mono at 0; **low-cut**
  and **high-cut** are Butterworth filters (Simper's state-variable form) on
  the way in, off at 0 and 20000 Hz.
- `ParameterUnit::Seconds` ("s") is new, for the decay. A reverb changes the
  sound unless its mix is 0 (`changesSound()`). Every parameter changes
  during the song (ADR-0342); the type and the note value at once, as
  choices do. A change of type starts the new tank from silence.

### 2. The path

At the rate, per frame: the low and high cuts and the brightness; the
pre-delay line, read with a crossfade over 256 frames when its length
changes, so that a new tempo or value moves it without a click; an early line
with ten reflections a side, the first at no delay so that the pre-delay
alone sets when the reverb starts, at gains and times shaped per type; four
allpass diffusers a side (Dattorro's lengths) before the late part, read at
the type's late start; the late part (sections 3 and 4); width by mid and
side; the mix. The types differ in their early pattern (24 ms for a room,
72 ms for a hall, 6 ms for the plate), their late start, their diffusion and
their late tank; their output levels are set so that at the defaults their
energy is within 0.3 dB of each other (section 6), so switching type does
not jump in level.

### 3. The network: room and hall

- **Sixteen lines** whose lengths spread geometrically over 9 to 31 ms
  (room) or 29 to 97 ms (hall) at a space of 50 %, in an order that
  interleaves short and long (`reverbLineMs()`), scaled by the space.
- **Mixed by a Hadamard matrix of sixteen**, lossless, built as four
  four-point Hadamards within the four lanes of each vector and four across
  the vectors; its 1/4 is folded into each line's absorbent filter.
- **The lines are read between samples by a first-order allpass** (Laakso:
  the integer part less one, then 1 + the fraction through η = -f / (2 + f)),
  not by linear interpolation, which damps the highs on every pass through
  the loop and so shortened their decay by up to a fifth.
- **Modulation**: each line's length moves towards a new random target every
  0.29 s along a smooth step, up to 0.6 ms at 100 %, from its own xorshift
  generator; the generators are seeded the same at every reset, so a reverb
  is the same from one run to the next.
- **The decay per frequency (Jot)**: each line's absorbent filter is one
  biquad, the product of a first-order low shelf and a first-order high
  shelf at the crossovers (bilinear, prewarped), set from the decay gains its
  length needs at the lows, the middle and the highs (`decayGain()`: 10 to
  the -3 times its length in seconds over the decay). Two first-order
  shelves pull each other's plateau: the middle is then corrected in eight
  steps so that the filter loses exactly the middle's gain at √(fl·fh), which
  took the middle band's decay from 6 % off to within 1 %.
- **The lines run in SIMD lanes** (section 7): sixteen lines interleaved in
  rows of sixteen floats, four vectors of four; the filter states, the
  allpass reads' states and the matrix stay in registers along the block.

### 4. The plate: Dattorro

Dattorro's tank (1997) at his 29761 Hz, scaled to the rate and the space: two
halves, each a modulated allpass (672 and 908 samples, coefficient -0.7), a
delay (4453 and 4217), an absorbent filter, an allpass (1800 and 2656, 0.5)
and a second delay (3720 and 3163), each half feeding the other; seven
output taps a side from his table, at 0.6. The decay per frequency is set as
in the network, but from the half's whole length: each half's delays through
two second-order shelves (RBJ, slope 1, as the plate's long loop needs their
steeper split), and each allpass its own first-order absorbent biquad inside
its own loop, as the energy an allpass holds would otherwise ring on
undamped and lengthen the decay by half. The plate's tank runs in plain code:
its eight lines do not share one length or one read, so lanes would gain
nothing.

### 5. The decay per frequency, for a display

`audio::reverbDecay(effect, sampleRate, frequency)` gives the time a reverb
takes to fall 60 dB at a frequency, worked out from the absorbent filters it
designs (each loop's loss per second at that frequency, averaged over the
loops; for the plate, both shelves and both allpasses' filters over the
half's length). The tests check that the measured decay follows it; the
display of the chain's interface will draw it.

### 6. The tempo, the real time, the sleep

- **Tempo**: `TempoPoint` and `perWholeAt()` are public in `sequence.hpp`
  and `Sequence::tempi()` gives the song's tempo map in seconds. An
  `EffectProcessor` that `followsTempo()` is handed the seconds per whole
  note (`tempo()`), and a chain that holds one copies the map when it is made
  and hands it the tempo at the end of each grid block of 256 frames, as it
  hands lane values (ADR-0342): at once asleep, after a jump or held, else
  through the pre-delay's crossfade. The player and the offline render give
  every chain the map, so a note-valued pre-delay is the same in both.
- **Memory**: everything a reverb runs on is one block of floats allocated
  when it is made (or when the rate changes, which makes a new chain), carved
  into the tank, the pre-delay, the early lines and the diffusers, each a
  power of two for a mask in place of a modulo, the network's rows aligned
  to 16 bytes. Nothing is allocated on the audio thread.
- **Tail**: the frames it rings after the last sound are worked out from its
  values: the pre-delay, the early part and the diffusers at the largest
  space, the longest loop, and the longest band's decay times 100/60, to
  100 dB below. The chain sleeps once its input and that tail are silent.
- **Denormals**: every value written back into a line or a state below
  1e-20 is written as 0, so a long tail never reaches denormal numbers.
- **The chain sleeps and wakes on the frame** (`EffectChain::run()`), for
  every effect: it wakes at the first sounding frame, from a reset state, and
  falls asleep at the frame its tail has run, inside a block as across
  blocks. It used to decide per block, so a block that held both the end of a
  tail and a new sound ran on through, and its output depended on how the
  frames were split; the reverb, whose state is long and modulated, showed
  it. A chain now gives the same samples however the frames are split.

### 7. SIMD lanes against plain code

The network's lines run through `detail::f4::F4` (`src/audio/src/lanes4.hpp`):
four floats in an SSE2 or NEON register, or four plain floats when
`GHOSTNOTE_LANES_SCALAR` is defined, the same code either way.
Two release builds of the same code, one with `GHOSTNOTE_LANES_SCALAR`, run
in turns (`ghostnote.py bench -- "[reverb]"`, three rounds of 60 samples
each, under load from other work; the median of the rounds' means, per
second of a stereo sine at 48 kHz through the reverb at its defaults):

| | SIMD lanes (SSE2) | plain code |
|---|---|---|
| room | 8.12 ms | 10.88 ms |
| hall | 8.42 ms | 11.14 ms |
| plate (no lanes either way) | 10.20 ms | 9.90 ms |

The lanes take about a quarter less for the network, and are kept. The rest
of the time is the path every type shares (section 2), so the early taps
were then read at whole samples worked out once for each run of frames while
the space stands (`settle()`), and between samples only while it glides: a
run never crosses a grid block a value glides over (ADR-0342), so this does
not depend on how frames are split. That took a further quarter off (room
6.12 against 8.99 ms, hall 6.06 against 7.90, plate 7.91 against 9.85, the
same way measured); the final figures are in `docs/performance.md`.

The chain's frame-exact sleep (section 6) first looked at every frame with a
branch, which cost a chain of 16 utilities 0.34 ms a second against 0.21 and
the render with effects a tenth more; it now finds the next silent frame
four frames at a time with one compare (`f4::zeros()`), and costs the same
as deciding per block did, within the noise (0.175 against 0.166 ms; the
large song with effects 12.4 ms playing and 24.2 ms per 10 s rendered,
both builds).

## Consequences

- **Figures**, measured by `tests/audio/test_reverb.cpp` at 48 kHz:

  - The decay per band, the time the octave band's energy decay curve
    (Schroeder) takes from -10 to -40 dB, doubled, against `reverbDecay()`
    (both sides' energy):

    | | 125 Hz | 1 kHz | 8 kHz |
    |---|---|---|---|
    | room, 1 s | 1.398 / 1.389 s | 1.034 / 1.000 s | 0.481 / 0.451 s |
    | room, 2.5 s | 3.392 / 3.472 s | 2.466 / 2.500 s | 1.173 / 1.126 s |
    | hall, 1 s | 1.377 / 1.391 s | 1.002 / 1.000 s | 0.476 / 0.453 s |
    | hall, 2.5 s | 3.434 / 3.473 s | 2.549 / 2.500 s | 1.174 / 1.127 s |
    | plate, 2.5 s | 3.593 / 3.594 s | 2.501 / 2.500 s | 1.169 / 1.057 s |
    | plate, 5 s | 7.133 / 7.189 s | 4.949 / 5.000 s | 2.258 / 2.108 s |

    The tests hold 10 % (12 % for the plate). The plate is checked from
    2.5 s: below that, its highs decay within less than one pass round its
    tank (0.72 s at a space of 50 %), and a decay that short is not a slope
    the tank can be measured by.
  - The echo density (Abel and Huang's normalised echo density, a 20 ms
    window) at 12, 25, 50, 100, 200 and 400 ms: room 0.08, 0.10, 0.89,
    0.96, 1.02, 1.02; hall 0.04, 0.03, 0.08, 0.91, 1.00, 0.99; plate 0.08,
    0.25, 0.57, 0.73, 1.05, 0.99. It grows to that of noise (1) within
    100 to 200 ms; the test holds 0.9 to 1.1 at 400 ms.
  - Ringing, the most a bin of the tail's spectrum (Welch, 15 windows of
    4096) stands above the median of a third of an octave around it, 100 Hz
    to 10 kHz: room 5.7 dB, hall 4.7 dB, plate 4.6 dB, against a limit of
    8 dB. On a picked phrase (eight plucked notes, Karplus-Strong, then the
    tail), less what the phrase's own spectrum stood out where the tail
    does: room 3.3 dB, hall 5.0 dB, plate 4.2 dB, the limit 8 dB; a decaying
    1430 Hz tone of amplitude 0.003 added to the tail reads 8 to 18 dB.
  - Decorrelation: the sides' correlation over the tail is -0.02 at a width
    of 100 % for all three types, 0.59 at 50 % (two decorrelated sides
    narrowed so give 0.6), and the sides are equal at 0 %.
  - The energy of its response to an impulse, all wet: -7.7 to -5.2 dB
    across types and decays of 0.5 to 5 s, the three types within 0.3 dB of
    each other at the defaults.
  - The pre-delay is exact to the sample at 44.1 and 48 kHz from 0 to
    500 ms, and in note values across a tempo change; it rings no longer
    than its tail (1.1 s for a room of 0.5 s, 4.4 s for a plate of 2 s, each
    over 140 dB down by then), and its output is the same however the frames
    are split into blocks.
- **Costs** are in `docs/performance.md` ("Mixing effects", the reverb).
- **Memory**: a reverb holds about 848 KiB at 48 kHz in the player (the
  network's 8192 rows of sixteen lines, 512 KiB; the two pre-delay lines of
  32768 frames, 256 KiB; the early lines, 64 KiB; the diffusers, 16 KiB),
  1.7 MiB at 96 kHz; in the song, its sixteen values.
- **What is not checked**: how it sounds. The tests measure decay, density,
  ringing and width; whether a room sounds like a room is for listening, and
  the chain's interface will let it be heard.
- Left for later: the interface, with the chain's, and the decay drawn per
  frequency from `reverbDecay()`; freeze, ducking, gating; a shimmer; an
  early pattern taken from the song's other tracks; the plate's tank in
  lanes if reverbs on every track become usual.
