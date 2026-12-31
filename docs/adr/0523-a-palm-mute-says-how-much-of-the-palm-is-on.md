# 0523. A palm mute says how much of the palm is on

- Status: Accepted
- Date: 2026-12-31

## Context

A palm mute was on or off. Players also open it little by little over a run of strokes, and
rest the palm lightly for a note between muffled and open. A sampled guitar has one
recording of the muffled string, at most two, so there is nothing to play for those.

## Decision

- **A palm mute has a percent**, 1 to 100 (`core::PalmMute`), and 100 is the palm mute there
  was: it is written, drawn, saved and played as before. The file keeps `palmMute` as it is
  and says `palmMutePercent` only when it is not 100, so an older Ghostnote reads a palm mute.
- **The palette has 75, 50 and 25 %, one that opens and one that closes.** The last two go
  over the notes chosen, from all of the palm to none or back, shared out evenly by beat, as
  one undo step.
- **The score says the percent when it is not 100**, "P.M. 70 %", or the first and the last of
  a run that changes, "P.M. 100–7 %".
- **All of the palm plays the library's own mute. Part of it plays the open string**, damped
  as it sounds: the whole of it loses `palm_loss` dB a second and its highs `palm_damp` more,
  through four shelves alike at `palm_damp_freq`, each times the part of the palm that is on.
  The stroke itself loses nothing: a mute is as bright as an open string for its first
  hundredth of a second. The noise of the finger as it leaves the string has lost by then
  what the string has, for whole it stands out over a string nearly still. A region with no
  such numbers plays the mute, as before.
- **In MIDI it is a controller, 0 to 127**: the library's own for a palm mute, else 21, which
  General MIDI leaves free. 21 is written only for a track with a palm mute that is not
  whole. Imported, a note of a fretted staff struck while 21 is above 0 has that palm mute.

## Alternatives

- Playing the mute and the open string together, each in part: they are two takes, and beat
  against each other.
- Moving through recordings of several depths: nothing has them, and four of them would take
  four times the memory.
- A palm that closes while a note rings: not asked for by the scores that need this one.
- Filters at frequencies of their own: no nearer to the recorded mutes than four alike.

## Consequences

- A palm mute at 99 % and one at 100 % are not the same recording: a change of colour may be
  heard between the two.
- A voice with part of the palm on costs four one-pole filters. No other voice does.
- A MIDI file that uses controller 21 on a guitar for something else gets palm mutes.
- MusicXML and MIDI as written have no place for the percent: they carry, or drop, a plain
  palm mute, as before. The MusicXML export says so.
- The libraries without the numbers sound the same at any percent, though the score says it.
