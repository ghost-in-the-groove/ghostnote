# 0346. The delay

- Status: Accepted
- Date: 2026-12-09

## Context

The seventh pull request of the mixing effects (ADR-0340, section 7) is the
delay, meant for the delay bus every track sends to. The roadmap asked for
its time in note values (straight, dotted, triplet) from the song's tempo
map, or in milliseconds; feedback, with a high-pass and a low-pass in the
repeats (`docs/effects-study.md`, 5: guitarists use a dotted eighth, a
high-pass at 200-400 Hz and a low-pass at 4-6 kHz in the repeats); stereo and
ping-pong; mix. Its memory is to be allocated with the chain, never on the
audio thread, and bounded; a change of tempo or of time during the song must
make no click and no zipper noise; its tail must depend on its values alone,
so that the offline render gives what playback gives (ADR-0287); and its
parameters must change during the song like any effect's (ADR-0342). The
reverb (ADR-0345) already hands the song's tempo to the effects that time
something in note values; the delay uses that path, not a second one.

## Decision

### 1. The effect

`EffectKind::Delay` ("delay") lists eight parameters (ADR-0340, section 2);
`DelayParameter` places them, `DelayMode` names its modes and `TempoSync`
(ADR-0345) its note values:

| Parameter | Unit | Range | Default |
|---|---|---|---|
| `time` | ms | 1 to 2000 | 375 |
| `time-note` | choice | off, 1/64, 1/32t, 1/32, 1/16t, 1/16, 1/16., 1/8t, 1/8, 1/8., 1/4t, 1/4, 1/4., 1/2t, 1/2, 1/2., 1/1 | 1/8. |
| `feedback` | % | 0 to 95 | 35 |
| `mode` | choice | stereo, ping-pong | stereo |
| `low-cut` | Hz | 0 to 2000 | 200 |
| `high-cut` | Hz | 1000 to 20000 | 6000 |
| `width` | % | 0 to 100 | 100 |
| `mix` | % | 0 to 100 | 100 |

- **Time-note**, when not off, replaces the time in milliseconds with a
  note value of the song's tempo where it plays (`tempoSyncLength()`). The
  default is the guitarist's dotted eighth, 375 ms at 120 quarter notes a
  minute, which the time in milliseconds also defaults to.
- **Feedback** is each echo's level as a share of the one before; it stops
  at 95 %, which takes 225 repeats to fall 100 dB, so that the tail is always
  finite (a frozen loop, 100 % and more, is left for later).
- **Stereo**: each side echoes itself. **Ping-pong**: both sides' sum goes
  into the left, and each echo then crosses to the other side, so the first
  echo is on the left at one time, the second on the right at two, each the
  feedback's share of the last. **Width** narrows the echoes by mid and side,
  to mono at 0, which is the delay's mono mode. On a mono chain (a mono
  track's) the delay echoes its one side, as a stereo one's left would when
  both sides are equal; the modes and the width then do nothing (ADR-0340,
  section 1: a mono track does not become stereo in these effects).
- **Low-cut** and **high-cut** are Butterworth filters of 12 dB an octave
  (Simper's state-variable form, the reverb's) in the loop, off at 0 and
  20000 Hz: what goes into the line is the input plus the feedback's share
  of the echo, through the cuts, so the first echo passes them once and each
  repeat once more, darker and thinner as it goes, as tape and analogue
  delays do.
- **Mix** goes from dry to all echoes; on a bus it stays at 100 %. A delay
  changes the sound unless its mix is 0 (`changesSound()`). Every parameter
  changes during the song (ADR-0342): the time, the feedback, the cuts, the
  width and the mix gradually, the note and the mode at once, as choices do.

### 2. A new time: two taps crossfaded, not a glide

When the time changes, from the tempo, a new note value or a time in
milliseconds, the delay crossfades from a tap at the old time to a tap at
the new one over 20 ms (a smooth step, its slope 0 where it starts and where
it ends), in the loop as in the output; a time that changes during a
crossfade is taken when it ends, the latest one only, so that no crossfade is
ever cut short and the output never steps. Gliding the read position, as a
tape delay does, was the other way: it bends the pitch of every echo held in
the line for as long as it glides. A glide short enough to keep the echoes
on the beat (the grid's 5 ms from 375 to 400 ms reads the line five times
too fast) shifts them by octaves, a smear heard as a click; one long enough
not to be heard as a pitch bend (hundreds of milliseconds) puts the echoes
off the new tempo for as long, and needs a read between samples, which in a
loop damps the highs on every pass (the reverb, ADR-0345, section 3). The
crossfade keeps every echo at its pitch and lands the next one on the new
beat; it reads whole samples, so a time is exact to the sample; and it costs
a second read only while it runs. Its price: a time that glides during the
song is heard as a run of crossfades, not as a tape's pitch bend; that
character is left for a tape mode.

### 3. Its memory, from the tempo map

Each side's line is one block of floats allocated when the delay is made,
with the chain, never on the audio thread. It holds the longest of the time
in milliseconds (2 s) and a whole note at the slowest tempo of the song, the
longest note value at the longest whole note, up to 4 s: a chain is given
the song's tempo map when it is made (`Sequence::tempi()`, ADR-0345), and a
new tempo, a new speed or another song makes a new chain. So any note value
and any time the song may change to while it plays fits, and a song at 120
quarter notes a minute holds 2 s: 750 KiB at 48 kHz, 1.5 MiB at 96 kHz;
slower than 60 quarter notes a minute, 4 s, 1.5 MiB at 48 kHz. A note value
longer than 4 s (a whole note slower than 60 quarter notes a minute) stops
there. The lines are not rounded up to a power of 2, which at 2 s would have
added a third: the write position wraps by a compare.

### 4. The tail, the sleep and the tempo

- **The tail** is worked out from the values alone: the echoes at the
  longest time the delay stands at or moves to, as many as the feedback
  needs to take them 100 dB below the first (one with none), and the
  crossfade. It is worked out only where values are taken, on the grid,
  never where a crossfade ends, which falls between grid points: the chain
  sums its effects' tails at the start of each run, so a tail that shrank
  there would put it to sleep on a frame that depended on how the frames
  were split. The chain sleeps once its input has been silent that long
  (ADR-0345, section 6), so the render and playback stop it on the same
  frame.
- **The tempo** comes as the reverb's does: the chain hands it at the end of
  each grid block of 256 frames, at once asleep, after a jump or held, else
  through the crossfade. The values from lanes come on the same grid. Every
  step of the crossfade and the glides goes a frame at a time, so the output
  does not depend on how the frames are split into blocks.
- **Denormals**: every value written into a line or a filter state below
  1e-20 is written as 0.

### 5. Its cost

The delay reads two taps (four while it crossfades), runs four cuts and its
glides a frame: about 0.85 ms a second of stereo at 48 kHz, under a tenth
of a percent of a core (`docs/performance.md`). Its state stays in members:
kept in locals for a run and written back at its end, as the compressor
does (ADR-0343), it measured no faster over seven alternating rounds of two
release builds (0.84 against 0.79 ms a second, within the machine's noise).

## Consequences

- **Figures**, measured by `tests/audio/test_delay.cpp` at 48 kHz:
  - An echo in milliseconds comes exactly on its frame at 44.1 and 48 kHz
    from 1 to 2000 ms, the impulse itself, moved; in note values, at 45, 60,
    97, 120 and 180 quarter notes a minute, from a sixty-fourth to a whole
    note (stopped at 4 s at 45).
  - Across a tempo change from 120 to 80 quarter notes a minute, an impulse
    before it echoes at the old tempo and one after it at the new; a sine of
    220 Hz through the change moves no faster (its second difference) than
    1.5 times the sine itself, where a jump of the read position moves by
    up to its whole amplitude. The same holds for a time in milliseconds
    gliding from 120 to 400 ms and jumping to 90 ms with 40 % feedback.
  - Each echo is the feedback's share of the last to a millionth, at 10,
    50 and 95 %, stereo and ping-pong; with the cuts at 300 Hz and 5 kHz and
    90 % feedback, each repeat loses more energy than the feedback's 81 %,
    and not half again.
  - Every echo down to 100 dB below the first is heard before the chain
    sleeps; at 95 % feedback, cuts crossing (2000 and 1000 Hz) and a burst at
    +18 dBFS, no output is a denormal number or not finite.
  - Its output is the same however the frames are split (7, 37, 512, 2048),
    with a tempo change, gliding lanes and a change of mix; on a mono chain
    it is a stereo delay's left side, in either mode.
- **Costs** are in `docs/performance.md` ("Mixing effects", the delay).
- **Not heard.** The tests measure times, levels and smoothness; how it
  sounds is for listening, once the chain's interface lets it be heard.
- **Left for later**: the interface; ducking while the input plays; a warm
  or tape character (saturation and wow in the loop, and a time that glides
  as a tape's does); a frozen loop; a time of its own for the right side;
  modulation.
