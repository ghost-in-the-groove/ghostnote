# 0207. The SoundFont plays in stereo

- Status: Accepted
- Date: 2026-11-29

## Context

FluidSynth renders a left and a right channel. A SoundFont places each zone
of a preset with its `pan` generator: a drum kit spreads its toms, hi-hat and
cymbals from one side to the other, and some presets, often pianos and
string ensembles, hold samples recorded in stereo. Ghostnote's tracks render
mono (`TrackSound::render()`, ADR-0043): the SoundFont's sound handed
FluidSynth the same buffer for both channels, so the two were summed and the
track's pan then placed the sum (ADR-0020). Every drum kit played from the
middle, and stereo samples lost their width.

The built-in synthesizer and the SFZ sampler (ADR-0066) are mono by design:
the sampler averages each sample to one channel as it reads it, which halves
the memory a stereo library takes.

## Decision

- A `TrackSound` says whether it has two channels of its own (`stereo()`).
  Such a sound renders them with `renderStereo(left, right)`; the two add up
  to the frames `render()` gives, so what sounds in the middle is half in
  each, and so is all of a mono sound asked for two channels. FluidSynth's sounds are stereo; the built-in synthesizer, the SFZ
  sampler and the drive stay mono.
- The player and the offline renderer give a stereo sound a buffer for its
  right channel, made with the song on the control thread, never on the
  audio thread.
- The mix takes a stereo sound's channels each at twice the level of its side
  (`framesLevel()`). The track's pan is then a balance between the two: in the
  middle both sides go in as they are, and turned to one side the other side
  fades. What sounds in the middle of a preset is exactly as loud as before,
  wherever the track is placed, and a mono sound mixes as it did.

## Consequences

- Drum kits and stereo samples keep their place and width in `render-audio`,
  `play` and the app, with no setting to choose.
- A SoundFont whose presets are all in the middle sounds exactly as before.
- A track turned all the way to one side loses what its preset plays on the
  other side: a balance, as on a mixing desk's stereo channel. A track's pan
  cannot narrow a stereo sound or move it past the side it is turned to.
- A stereo track costs one more block of frames in memory and one more
  multiply-add per frame in the mix; rendering is otherwise the same work.
- SFZ libraries stay mono. Playing their stereo samples would double the
  memory they take; that waits for a library that needs it.
