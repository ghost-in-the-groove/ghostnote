# 0446. The reverb's and the delay's own views

- Status: Accepted
- Date: 2026-12-16

## Context

ADR-0413 plans the effects in the window in twelve pull requests; the eighth is
"the reverb's and the delay's views: the decay drawn per frequency; the delay's
repeats on the song's grid". ADR-0413 already settles how a display is painted
(scene-graph geometry, section 5), that curves which do not depend on the sound
are worked out when a value changes (section 4, which names `reverbDecay()`), that
a drag is heard through `previewEffect()` and is one undo step when let go, and
ADR-0442 and ADR-0444 how the compressor's and the saturation's views did that.
Neither of these two effects has a live level worth drawing: a reverb's tail and
a delay's repeats are what the values make of a single sound. This record settles
where each is worked out, which numbers are drawn, and what a handle moves.

## Decision

1. **The reverb's curve is the processor's own design.** `audio::reverbDecay()`
   (ADR-0345) gives the seconds a tail takes to fall 60 dB at a frequency from the
   lines' absorbent filters; `reverbDecayCurve()` gives it at many frequencies with
   each filter designed once for all of them, and `reverbDecay()` is now the curve
   at one, so that the two are one number (equal, held by a test). The measured
   tail is held to it by `test_reverb.cpp`. The pre-delay is `reverbPreDelay()`:
   ms, or a note value at the tempo where the caret is, held to the 0.5 s the line
   holds, which the processor uses for its own. The curve is worked out at 48 kHz
   (it hardly moves with the rate) at 96 frequencies from 20 Hz to 20 kHz, and again
   only when the type, the space, the decay, its two shares or the two crossovers
   change (`ReverbEditor::work()`); a mix, a width or a pre-delay moved costs a
   comparison. Worked out again at each move of a drag: about the cost of one move
   (`docs/performance.md`).
2. **The reverb's view** draws two displays side by side. The decay by frequency:
   the frequency across and the seconds up, both on a log axis (20 Hz to 20 kHz;
   0.05 s to 40 s, three marks each), the curve and the two crossovers as lines.
   The tail: the level against time, a line each for the lows (100 Hz), the middle
   (1 kHz) and the highs (8 kHz), each from 0 dB after the pre-delay (shaded) to
   -60 dB in the seconds the curve gives at that frequency, the time axis the least
   of 0.5, 1, 2, 5, 10, 20, 50 and 100 s that holds the longest; what is under the
   lines in words. There is no early part to draw: the reverb has no early-reflection
   time of its own (its early reflections are in its design, and the "distance" knob
   sets their level), so the view shows the pre-delay and the three decays and does
   not invent one.
3. **Five handles on the reverb's curve**, one for each value it depends on that is
   a decay or a frequency: the decay (D) at the middle of the crossovers, the lows'
   share (L) at the left and the highs' share (H) at the right, and the two
   crossovers (squares) on the curve where they are. A decay is dragged up and down
   and a crossover along the curve, relative to where it was pressed, along its log
   axis: a value moves by the decades the pointer moves, three significant figures,
   within the parameter's own range. The wheel and the arrows (up and right raise)
   move a hundredth of the axis (a fifth of that with Shift) and settle after
   400 ms into one step; Escape gives a drag back. Heard at once through
   `previewEffect()` (in a rig, `previewRig()` through the same door), one "Change
   effect" when let go. The space and the type are knobs: they are not on the curve
   as handles, only in it.
4. **The delay's repeats are core's** (`core/delay_repeats.hpp`): the seconds
   between repeats (`delaySeconds()`: ms, or a note value at the tempo, held to the
   4 s the line holds) and, for a single sound in the middle of the field, each
   repeat's time, its level (the mix, the feedback its turn of the loop asks, the
   cuts' loss at each pass: repeat `n` has been through the cuts `n` times and the
   feedback `n - 1`), its side (in ping-pong, every second repeat is on the right)
   and the cuts' loss at 8 kHz and at 100 Hz. The cuts are second-order Butterworth
   filters (`delayCutsDb()`); the list ends 60 dB under the first repeat or at 32.
   `DelayRepeats::take()` works it out again only when the time, the note, the
   feedback, the mode, the cuts, the mix, the tempo or the rate change. The audio
   tests hold it to the delay's output for an impulse in ms and in note values at
   several tempi, both modes (times to the sample, levels to a millionth), and the
   cuts' loss to a sine through the loop (to 0.2 dB). The character's drive, the
   wow, the glide and the duck are not on it, which the view says when they act.
5. **The delay's view** draws the repeats as bars on the one decibel scale
   (`DecibelScale`), at their times over the beats (quarter notes) and the
   sixteenths of the tempo where the caret is, the span the least whole beats from 4
   to 64 that hold the last repeat and the second repeat's handle; the right side's
   bars in ping-pong paler; a tick on a bar where a cut has taken something from the
   highs or the lows of that repeat, and a caption that says what the ticks are and
   what is not drawn. `EffectEditor::secondsPerWhole()` gives the tempo and an open
   delay's or reverb's view hears of a change of it through `openValuesChanged()`.
6. **Two handles on the repeats**: the first repeat (T), dragged along the beats
   for the time, and the second (F), whose height is the feedback (the second
   repeat's level is the first's by the feedback's share, so the feedback is the one
   value that a repeat's height moves; the first repeat's height is the mix, a knob).
   A time that follows the tempo snaps to the note value nearest to the pointer and
   writes the note (the milliseconds are left as they were); a time in ms moves a
   millisecond at a time. The display keeps its span while a handle is held so that
   the pointer and the handle stay together. A feedback is dragged relative to where
   it was pressed, the decibels of the display's height, from 1 % when it was none,
   and below 1 % it is none. The arrows step a note value by its length (not by its
   name: the list is by name), a time by a hundredth, a feedback by a percent point.
7. **Headless**: `reverb-decay FILE AT ID [--points 13] [--measure 0]` prints the
   curve at the frequencies, the decays and crossovers that make it, the pre-delay
   and the three bands' seconds; `delay-repeats FILE AT ID [--measure 0]` prints
   the repeats; both in `--json` too.

## Consequences

- What the views draw and what the processors do are the same numbers, held by
  tests; nothing in either view runs on a timer or asks the meter hub for a point:
  a view closed makes none of this, and an open one paints again only when a value,
  the tempo or its size changes.
- `reverbDecay()` is no slower for the change (it is the curve at one frequency).
- The limiter's, the transient shaper's and the utility's views (ADR-0413, PR 9)
  are the next to reuse the editor's drag and settle pattern and the items'.
- Left for later: the decay's type and space dragged on the curve, a measured tail
  and spectrum drawn over the designed ones, the delay's character drive, wow and
  duck drawn, and the delay's two sides drawn as two lanes.
