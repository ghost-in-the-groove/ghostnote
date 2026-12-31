# 0516. The sustain pedal reaches a sampled library

- Status: Accepted
- Date: 2026-12-29

## Context

With the dampers up, every string of a piano answers the ones that are struck:
a note is another sound, not the same one for longer. Libraries record both and
tell them apart by MIDI's controller 64, `hicc64=63` for the pedal up and
`locc64=64` for it down. Ghostnote made the notes under a pedal mark longer
(ADR-0092) and told the sound nothing, so the second set never played
(ADR-0473).

## Decision

- **A note says whether it was struck with the pedal down**
  (`PlayedNote::sustained`, `NoteStrike::sustained`). It is a fact of the
  strike, as its stroke or its hi-hat's opening are, so a seek or a loop strikes
  it again the same way and no new event is needed. Both structures had the bit
  to spare.
- **The pedal is read 30 ms after the note.** The two are written on one beat,
  and a note may be played a little early or late: it still goes with the pedal
  it is written with.
- **The sampler reads controller 64 as 127 for that note**, for the regions it
  chooses and for what the controller moves, and as the library left it for any
  other. It needs no label: 64 is the pedal in every library.
- **A note the library does not have with the pedal down plays as with it up.**
- **When the note is let go the pedal is up**: it rang until then. The sound of
  the key coming up and the length of the release are those.

## Consequences

- A library recorded both ways plays both. One without `cc64` sounds as before.
- A pedal that goes down while a note already rings changes nothing in that
  note but its length: only the strings struck after it answer.
- Still not played: the noise of the pedal itself (`on_locc64`), half pedalling
  and `sustain_sw`. The SoundFont and the built-in sounds have one sound for
  both, and only make the note longer.
- A pedal played on a MIDI keyboard does not choose the regions yet.
