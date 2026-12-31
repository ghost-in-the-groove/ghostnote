# 0515. A track sets how loud the microphones of its sampled kit are

- Status: Accepted
- Date: 2026-12-29

## Context

Some drum kits keep apart what each group of microphones recorded: those close to each
drum, those over the kit and those of the room. An SFZ kit of this kind has a region for
each group in every stroke and a controller that turns it up, which it names:

```
<control> label_cc23=Close microphones set_cc23=40 label_cc25=Room set_cc25=40
<region> sample=kick-close.wav amplitude_oncc23=317.5
<region> sample=kick-room.wav amplitude_oncc25=317.5
```

The sampler played those controllers where the kit leaves them, so the only way to a
drier or a larger sound was another file.

## Decision

- **A group of microphones is a controller the kit names and turns the amplitude of some
  region up with** (`SoundChoice::microphones`): `label_ccN` with `amplitude_onccN`. No
  opcode is new and any kit that does so has them. The pedal of the hi-hat is none.
- **The song keeps only those it moves** (`DrumKit::microphones`), as the controller and
  its value, 0 to 127. The others follow the kit, and a kit without that controller leaves
  it aside. They are part of the track's kit: in the native file, in one undo step, and
  taken along when a drum goes to a track of its own.
- **It is heard as the fader moves, on what already rings too.** The control thread
  writes the values as atomics and the voices go to their new gain in 10 ms, frame by
  frame, so a render does not depend on its blocks. As with a track's volume, the edit
  makes no new sequence, and no cymbal is cut.
- **A group at nothing takes no voice**, as any region its controllers turn down. Raised
  again, it is heard from the next stroke on. Its samples are in memory all the same
  (ADR-0512).
- **The level Ghostnote gives a kit (ADR-0506) is measured with its microphones as the kit
  has them**: it would undo what a fader does.
- **Mix, in the percussion panel, has a fader for each**, in decibels as they sound: 0 is the
  recording as it is. They move while the song plays.

## Alternatives

- A track for each group: three times the notes to edit, and the kit's own groups would
  not choke across them.
- Three fixed names in the model: kits have two groups, or five.
- Sends of each group to a bus with effects of its own: not asked for, and it needs a
  sound of several outputs.

## Consequences

- A voice takes four more numbers and a kit with microphones a comparison for each a block. A kit without such controllers renders what it did.
- MIDI and MusicXML do not keep the levels, and the export says so with those of the drums.
- Any other volume a kit names so, as that of its snare, has its fader too.
- Automation of these levels along the song is not there.
