# 0510. A drummer plays the drum parts that are written plain

- Status: Superseded by 0513
- Date: 2026-12-29

## Context

A drum part is written with a sign for each stroke and, at most, an accent or a
ghost. Played as it stands, every hi-hat of a measure has one velocity and falls
on the grid, and no kit, however many takes it has (ADR-0507), hides that. The
manual humanize (ADR-0372) writes velocities and offsets into the song by chance,
one selection at a time: it knows nothing of the metre or the hands, and leaves
the score full of values nobody wrote.

## Decision

**A playing style for drums**, `PlayingStyle::Drummer`, beside those of the
strings (ADR-0495). `Auto`, the default, plays the part as it is written: no song
changes until someone turns it on, with a switch in the track's panel or
`playing-style <i> drummer`. It is saved and undone as the other styles.

**The score decides.** An accent, a ghost or a stress keeps its weight; a stroke
with a velocity of its own keeps it, and one moved by hand stays where it is. A
part recorded on an electronic kit has both, so it is played as it was.

**What the metre and the hands give** (`core::Drummer`), added to the velocity:

- the hand that keeps time, on the hi-hat or the ride, leans on the beat: +3 on it,
  -11 on its half or its thirds, -18 between those. Under 0.13 s between strokes
  two hands share it, and they lean by less: +3, -6 and -10;
- the kick +2, -2 and -8, with 2 more where the measure opens; the snare, the toms
  and the rest 0, -4 and -8; the crashes as written;
- a quick snare in a measure with its own beats on the snare is a light one, 10 less;
- three strokes or more in a row on the snare and the toms go hand by hand, the left
  5 less unless the score says which, the one on the beat 4 more, and a fill of
  four or more that lasts under half a measure grows by 8;
- a hi-hat opened between the beats is there to be heard: nothing taken from it.

**What a body adds**: each stroke strays by 4 ms of deviation at most, and by 4 % of
the time to the next stroke of the same limb when that is less, from a pulse that
drifts by some 3.5 ms over 1, 4 and 16 seconds. Velocities stray by 3.5, over a slow
drift of each limb. Of a professional's sixteenths at 96 a minute, the intervals
vary by 8.7 ms, each making up for the one before (Räsänen et al., 2015): strokes
that stray one by one from a pulse do that. Here by less, since the band beside the
drums is on the grid. A grace note strays with its beat.

**Nothing is drawn by chance.** Each number comes of the track, the limb, the measure
as it is played and the beat, so a song sounds the same every time, in the window, in
an export and from any place it is started at. A repeat is not a copy of the first pass.

**In the sequence**, as the strokes of the strings are: what plays the sound knows
nothing of it, and the MIDI export as it sounds writes it.

## Alternatives

- Learning it from recorded grooves: the data must be fetched, licensed and shipped,
  and a rule can be read, tested and argued with. Such a set can still set these values.
- A knob for how much: one more thing to choose before knowing how it sounds. It can
  come once someone asks for less or more.
- On by default: a change in how every saved song sounds that nobody asked for.

## Consequences

The values are the author's, within what is published. The ear has the last word on them.

A stroke may sound a few milliseconds before the bar line it is written on, as ones
moved by hand already may.
