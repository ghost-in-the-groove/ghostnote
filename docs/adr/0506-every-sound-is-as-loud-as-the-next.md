# 0506. Every sound is as loud as the next with its fader where it starts

- Status: Accepted
- Date: 2026-12-27

## Context

A new track's fader is at 0 dB and no sound had a level of its own, so a song's
first balance was whatever its samples were recorded at. We played one phrase at
mf on every General MIDI instrument, in the register it usually plays, and a
beat on the kits, and measured the integrated loudness (ITU-R BS.1770-4):

| Bank | Quietest | Loudest | |
|---|---|---|---|
| MuseScore General | −36.9 LUFS | −18.4 | grand piano −28.0, steel guitar −30.3, fingered bass −22.7, Standard kit −28.1 |
| Clean guitar library | −17.0 | −7.3 | clean, and through the bank's distortion |
| Built-in synthesizer | −27.7 | −19.5 | guitars and organs |

With the sounds the installer carries, a distorted guitar was 21 dB over the
drums and 15 over the bass: in real songs the kit, the bass and the piano sat
9 to 13 dB under the whole mix.

## Decision

- **One loudness for every instrument**, `kSoundLoudness`, −23 LUFS, near the
  middle of what the banks had and the programme level of EBU R 128. It is a
  neutral start: what stands out is the writer's to say with the fader, the
  dynamics and the mix changes, all of which work as before.
- **Measured, not listed.** `levelledBank()` wraps any `SoundBank`, and plays
  each instrument one gain up or down. It finds the gain the first time the
  instrument is made: four notes and a held one at mf in the register of its
  family, with a chord for those that play them, or two measures of kick, snare
  and hi-hat for a kit. A table would hold for one version of one SoundFont;
  this holds for a SoundFont, SFZ or Guitar Pro's sounds that the user brings.
- **After the bank's drive** (ADR-0203), which adds up to 10 dB, and without it
  for a track with a rig, which it feeds.
- **The overdriven and distortion guitars play the phrase 3 dB louder**
  (`kDrivenLift`). Drive holds a chord, or a loud note, to the level of a single
  one: at the same loudness for the phrase, chords strummed in eighths came out
  at −22.8 LUFS distorted and −19.4 clean. With the lift both are near −20.
- **The rigs that come with Ghostnote follow** (ADR-0437): the middle of each
  Level macro gives the loudness of the same track without a rig, and for
  crunch, lead and metal that of a distortion guitar.
- **A short sound is raised by its peak**: a wood block reads quiet on the meter
  and is not. The gain stops where the phrase peaks at −6 dBFS, or a kit at −3.
- **The levels a track gives its drums are not measured**: they are choices of
  the song, and stay heard.
- The app and the CLI wrap the bank they end up with, at one place each, so
  playback, exports and auditions agree. `SoundBank::choose()` answers as the
  bank inside does. The metronome keeps its level (ADR-0024).
- Mixes saved in imported files are read as before: their faders now act on
  sounds that start equal, which is what the program that wrote them assumed.

## Consequences

- Every instrument of MuseScore General plays the phrase between −26.6 and
  −21.1 LUFS, and its Standard kit the beat at −23.2; the built-in synthesizer
  between −25.9 and −22.5; the clean guitar library at −25.1, and at −20.5
  distorted. Only the two driven guitars stand 3 dB over the rest.
- In twelve measures of each of 12 real songs, where each part sits under the
  whole mix, as the median by instrument:

  | | Before | Now |
  |---|---|---|
  | Grand piano | −9.0 dB | −5.7 |
  | Standard kit | −13.0 | −10.2 |
  | Fingered bass | −9.6 | −12.1 |
  | Clean guitar | −4.6 | −6.3 |
  | Distorted guitar | −3.7 | −11.7 |
  | Choir | −17.8 | −12.3 |
  | Harp | −20.1 | −12.6 |

  The mixes as a whole are 1 dB louder.
- An instrument is measured once while its bank is open, on the thread that
  makes the sound, never on the audio one. The sound that plays is made first,
  so the one measured shares its samples.
- The gain costs nothing a frame: each kind of sound multiplies by one already,
  and is told its level once (`TrackSound::setLevel()`), after its drive where it
  has one. A pass over what the sound renders cost 2 to 4 % of the counted
  instructions of an export.
- Measuring costs some 26 million instructions an instrument with the built-in
  synthesizer and 38 with a SoundFont, once: tracks of one instrument made at
  the same time wait for the first to measure it.
- The loudness of one phrase is not that of every part: a part played at the top
  of an instrument's range, or all in chords, still differs by a few dB.
