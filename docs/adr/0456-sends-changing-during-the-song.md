# 0456. Sends changing during the song

- Status: Accepted
- Date: 2026-12-19

## Context

ADR-0347 read MIDI's controller 91 and Guitar Pro's channel reverb as a track's
send, and said what it could not keep: a send that moves during the song. A
MIDI file from a sequencer rides the reverb send as it rides the volume, and
Guitar Pro's mix tables set the reverb on a beat (and over some beats) as they
set the volume and the balance, so the song lost the movement and said so
("reverb send changes dropped", "reverb changes dropped"). A track's volume and
pan already change during the song (ADR-0191), and an effect's parameters too
(ADR-0342); a send is the one level of the mix that did not.

## Decision

### 1. The model: two more mix parameters

A send is a mix parameter like the volume: `MixParameter::ReverbSend` and
`MixParameter::DelaySend` (named `reverb-send` and `delay-send`) join the volume,
the pan and the program. A `MixChange` of one is a level from 0 to 1, in
`TrackSends`' range, sudden or gradual (a line in the score's time to the next
change of the same send), and before a send's first change `Track::sends()`
holds. Nothing else in the model changes: the track's list of mix changes is
still one list in order of measure, offset and parameter, so measures inserted
or removed, undo, templates, `Song::setMixChanges()` and `well_formed` all
handle them as they handle the others; the song refuses a send outside 0 to 1,
as it refuses a volume outside its own range.

`hasLevelChanges()` keeps meaning "the fader moves" (volume or pan: what a lane
of the mix draws), and `hasSendChanges()` says a send moves. The app draws no
lane for a send yet (it is the lower panel's work); `laneParameter()` refuses
the two names so that nothing draws them as a pan.

`settleMixChanges()` (the one rule for every format) settles them as it settles
the others, with the track's `TrackSends` in `SettledMix::sends`: a send change
at the very start of the song is the track's own send, a sudden one that leaves
the value in force is none. `MixSettling::keepRepeatedLevels` (Guitar Pro's
mix tables, ADR-0194) keeps a repeated volume or pan but not a repeated send:
no gradual move depends on it.

### 2. The native format

A send change is a `mixChanges` entry whose key is the parameter's name:
`{"measure": 1, "offset": "1/4", "reverb-send": 0.8, "gradual": true}`, the
way a volume's holds `"volume"`. A change names exactly one of `volume`, `pan`,
`reverb-send` and `delay-send` (what reads it as before for the first two).

### 3. Playback and the render

`Sequence::mixPoints(track, ReverbSend | DelaySend)` gives the points in
seconds, every time their measure is played, as the volume's. A track's
`MixCurve` holds them beside its volume and pan. The send's gain, the level
squared (ADR-0340), is worked out at the edges of the same grid of 256 frames
(`kMixFrames`) the volume and pan use, and the track goes into the bus at its
level times that gain, in a straight line between the edges: a change at
frame f is heard as a glide over the block that ends at or after it. Until its
first change a send stands where the control thread put it, so a send edited
while playing is still taken, as before.

The player and the offline render both mix through the same `mixAlong()`, so a
render is what playback plays, sample for sample, whatever the block size (a
test plays and renders a song whose sends move on both buses, suddenly and
gradually, with chains on the buses and the master).

A bus is used (it holds frames and its chain runs) when a track sends to it at
the start or in a change above 0: a song whose send only opens later gets
its bus, as `fits()` and `Buses` ask `sentTo()`.

A song with no send changes costs nothing more: its tracks' curves have no
send points, so the paths taken are the ones taken before (the check is an
empty vector per bus, on the control thread when the curve is made and a
branch per block on the audio thread). `Sequence` holds five lanes per track
that has mix changes instead of three, 48 bytes more for those tracks only.

### 4. MIDI

- **Import.** A controller 91 after the channel's first note is a change of its
  track's send, `value / 127`, settled as a volume's are (one that repeats the
  value in force, or sets it twice at one place, is none). The "reverb send
  changes dropped" warning is gone. A song whose reverb send only comes after
  the first note still gets its reverb on the bus (`addReverbForSends()` looks
  at the changes too).
- **Export.** A track's reverb send changes are written as controller 91 every
  time their measure is played, a gradual one stepping the controller on one
  value at a time as volume and pan do. A delay send that moves is reported as
  "delay send dropped", as one that stands still is (MIDI has no controller for a
  delay).

### 5. Guitar Pro

Guitar Pro 3 to 5's mix table sets the channel's reverb (0 to 16) on a beat,
taking some beats to get there as for the volume and the balance: it is read
as the track's send changing, `value / 16`, from what the channel held
(ADR-0347), in a line when it takes beats ("gradual send changes written as
sudden ones" when the transition cannot be placed, as for volume and pan). A
table on the very first beat sets the track's own send, as it sets its volume.
The "reverb changes dropped" warning is gone; the chorus, phaser and tremolo
changes are still reported. Guitar Pro 6 to 8 keep no named reverb send
(ADR-0347, section 3), so nothing is read from them.

### 6. `ghostnote-cli`

`edit` has `mix-change <track> <m> <volume|pan|program|reverb-send|delay-send>
<value|none> [at <n/d>] [gradual]`; `effects SONG` lists each track's send
changes (`send change:` lines, and `"changes"` under `"sends"` in `--json`);
`sequence --json` gives them in `"mixPoints"` as `"reverb-send"` and
`"delay-send"`.

### 7. What a mix parameter is, said once

Adding the two sends meant adding a case to eight `switch`es on
`MixParameter`, and the range 0 to 1 was written four times (the song, the
validator, the native reader, the track's own sends). `MixParameterFacts`
(`mix_parameter_facts.hpp`, `mixParameterFacts()`) is now one `constexpr` row
per parameter in core: its range (`low`, `high`) and whether it takes only
whole numbers or may move gradually, its `MixRole` (a level of the fader, a
send, or the sound: what `hasLevelChanges()` and `hasSendChanges()` mean) and
where its value stands before the first change (`TrackMix`'s or `TrackSends`'
member, or the instrument's program). A parameter without a row, or out of
order, does not compile. The song's refusal, the validator, `startValue()`,
`settleMixChanges()`, the native reader, the track's own mix and sends
(`checkMix()`, `checkSends()`), the MIDI and Guitar Pro readers' clamps and the
window's lane height and rounding read the row. What stays in the formats is
what is theirs: a MIDI controller's number and scale (`controllerOf()`,
`mixValueOf()`) and the lists of which parameters a format writes. One test
walks every parameter (`core.mix parameters`, and the native format's round
trip at both ends of each range). A new parameter is a row, a name and the
formats' own cases.

### 8. Not done

- MusicXML holds no send, so a send change is not written to it (as a send is
  not).
- The lower panel's lane for a send, and the track card's editing of it, are
  the interface's work; the roadmap keeps them.
- Guitar Pro's master equalizer, compressor and reverb stay unmapped
  (ADR-0347, sections 2 and 3): the survey of public files that ADR made found
  none that sets them away from Guitar Pro's own defaults (the master
  compressor and reverb bypassed, the equaliser flat), so neither the byte's
  scale and sign (3 to 5) nor the unnamed numbers of 6 to 8 can be checked
  against a file, and a wrong sign would invert a curve. They are still
  reported as dropped. Nothing here changes that: it waits for a file that
  sets one.
- Guitar Pro's writer (ADR-0347, section 4): there is none.

## Consequences

- A MIDI file that rides controller 91 and a Guitar Pro file that moves the
  reverb on a beat now sound with the movement, and write it back to MIDI.
- A song with no send changes reads, saves, plays and renders as before. Files
  are not compatible backwards for a song that has them: an older Ghostnote
  refuses the entry whose key it does not know (no migration is kept, the
  project has no users yet).
- How the reverb sounds as its send opens is not judged by ear: the tests check
  that the render and the player agree sample for sample and that the send's
  ramp is the mix's own.
