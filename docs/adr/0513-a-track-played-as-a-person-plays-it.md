# 0513. A track can be played as a person plays it

- Status: Accepted
- Date: 2026-12-29

## Context

Played as it is written, every note falls on the grid with the force of its
dynamic, a chord is one instant, and each vibrato is the same wave. ADR-0510 gave
the drums a player of their own. The owner asked for one for every instrument,
from a study of what musicians do: `docs/human-playing-study.md`, where each
figure used here has its source and says how sure it is.

The manual humanize (ADR-0372) is another thing: it writes velocities and offsets
into the song by chance, one selection at a time.

## Decision

**A switch for each track**, `Track::humanTouch()`, off at first: in the track's
panel, as the step `human-touch <i> <on|off>` and saved as `"humanTouch"`. It takes
the place of the playing style `drummer`, which no release had. A trial file with
that style opens with the switch on.

**The score decides.** An accent, a ghost or a stress is not weighed again, a note
with a velocity of its own keeps it and one moved by hand stays where it is, a
strum or an arpeggio that says how long it takes lasts that, and an ornament, a
bend or a vibrato is the one written. The player fills in what is not there, and has
the time of a note back when it is put where it is written again.

**One performer**, `core::Performer`, reads the part of each player a measure at a
time and says of each note how much later or stronger it is and how it is let go.
What it reads by is the family of the instrument: plucked strings, a piano, an
organ, a bow, breath, mallets, a harp, a synthesizer, drums. An orchestra hit and the
sound effects have nobody to play them, and their tracks show no switch.

- **Time.** One pulse for the whole song wanders slowly by some 4 ms, and each movement
  of a hand strays from it by some 3. The pulse is still when a track keeps to the grid.
  A chord is one movement: a pick crosses its strings in order, with the beat in the
  middle, fingers pluck together, a pianist's top note comes first by as much as it is
  struck harder. A flam lands on its beat with its grace just before.
- **Quick runs are even.** Under 0.19 s between strokes all of that shrinks with the cube
  of the time (`looseness()`), to a tenth for sixteenths at 170, up to the beat the run
  ends on; a chord starts on its beat, as the notes between chords do.
- **Force.** The metre, the shape of the line, the way the pick goes, the hands of a
  drummer, and what strays around all of it. Under mf all of it is less, in proportion.
- **Slurs and quick picking** (2026-12-30). From the second note hammered on or pulled off, a
  string loses half a decibel a note, two and a half at most, until it is picked again. A
  single note picked inside a run quicker than 0.13 s is only brushed (`NoteStrike::eased`): a
  sampled one goes through a low-pass at 7 kHz, by as much as a guitar we measured loses from
  one recorded force to the one below, 1.3 dB from 4 kHz up. Not the first of the run nor the
  one it ends on, nor a palm mute, an accent or a chord.
- **Ends.** A hand leaves a string or a key before it plays it again, a tongue and a
  bow stop between notes, and a slur does not. The strings of a chord are left one after
  another, as a palm rolls over them. A string is cut dry or left with care
  (`NoteStrike::leaves`), a short note more often dry: a sampled string that dies by itself
  (`ampeg_release_tail`) then falls faster or slower, with less or more rub.
- **Pitch.** `core::pitchLine()` takes how the hand strays (`PitchTouch`): no cycle of
  a vibrato is like the one before, a string pushed across the neck only goes up, a
  bend misses by a few cents, and bows, voices and winds are never quite on a key.

**Four rules it keeps.**

1. What is written wins.
2. The same song always sounds the same: in the window, in an export, in MIDI as it
   sounds, from wherever it is started. Nothing is drawn by chance. Each number
   comes of the track, the place in the measure and the count of measures played,
   so a repeat has the shape of the first pass and not its details.
3. A change in one measure leaves the others as they were: each is read alone, at the
   written tempo, but for how soon its first stroke follows the measure before and for a slur
   that goes on into it. A measure
   put in or taken out renews the details of those after it, never their shape, and a track
   put in, taken out or moved those of the tracks under it.
4. A track without the switch plays bit by bit as before.

**In the sequence**, as the strokes of the strings are (ADR-0495): what plays the
sound knows nothing of it but the force that was written. The piano roll draws the notes
as they are played, and MIDI as it is written has none of it.

**A note a little early is not lost.** Started on a beat, playback strikes the note
due there though its attack came some milliseconds before, and a loop or a range that
ends there does not have it. `Sequence::dueAt()` says when each is due. It was the bar
line for every note, for the sake of those moved by hand (ADR-0306).

**No note comes before its own sound.** Where the track changes its rig, its snapshot or
its instrument, or goes from plucked to bowed, what is written from there on waits for it.
Only the light strokes of a flam come before, so that the beat is left to the one they
lead to.

**The hardest stroke of a string stays an accent.** Sampled guitars answer velocity
127 with a sound of its own, so no note gets there or leaves it by straying.

**A melody keeps to the recorded force that is written.** The samples of one force can be
16 dB louder than those of the one below, and in most of the banks of winds and bowed
strings measured the step is just over mf: a flute would jump from note to note by straying
one velocity. `NoteStrike::written` is the velocity of the score and chooses the samples; the
one played says how loud they are, by its square, as where one stands in for another. It
makes an event of the player 32 bytes, eight more. A drum has the samples of each stroke,
softer or harder, as kits are made for. FluidSynth takes one number for both, and the
layers of the SoundFont measured step by 5 dB at most.

## Alternatives

- Learning it from recorded performances: the data must be fetched, licensed and
  shipped, and a rule can be read, tested and argued with. Such a set can still give
  these figures.
- Independent deviations for each track, as most programs do: the parts of a band
  drift apart. Where listeners liked a slow wandering, every part had the same one.
- Quick runs that stray too: at a third of what a professional was measured to, a double
  kick sounded out of time.
- A knob for how much: one more thing to choose before knowing how it sounds. It can
  come once someone asks for less or more.
- On by default: a change in how every saved song sounds that nobody asked for.

## Consequences

The figures are what is published, or the author's within it. The ear has the last
word on them, and each is a constant with a name.

A note may sound a few milliseconds before the bar line it is written on, as ones
moved by hand already may. Two voices that share a key at one time are one stroke, as
they were.

An edit that adds to the velocity or the length of a note adds to those that are heard,
and writes the sum: from then on they are the score's. Adding to the written ones would
take a phrase that breathes and leave it flat.

The player is that of the instrument the track starts with. One that changes program in
the middle of the song keeps its hands.
