# 0508. Each hi-hat says how far open it is, as MIDI's controller 4

- Status: Accepted
- Date: 2026-12-28

## Context

A sampled kit has its hi-hat recorded at several openings, by the tip, on the
edge and on the bell. ADR-0507 let a kit put each on a key of its own, and a kit
with eight openings at three places had 26 hi-hat rows in the piano roll. The
score knew three: closed, half-open and open. Electronic kits and the grooves
recorded on them say it another way: the key is the place struck and controller
4, the pedal, is how far open the hat is. Ghostnote dropped it.

## Decision

- **The opening is a value of the note**, `NoteEffects::hatPedal`, from 0, the
  pedal up and the hat open, to 127, pressed shut, as controller 4. It goes with
  the note when it is copied or moved, as its velocity does. Unset, the hi-hat is
  played as its sign says. Only a hat struck with a stick has one: strokes 42, 92
  and 46.
- **The sign follows the value**: closed from 88 up, half-open from 44, open
  below, since some electronic kits stop at 90 with the pedal down and others go
  on to 127 as it is pressed. A plain sign stands for 96, 48 and 32. A sign chosen
  in the score for a hat that has a value puts its value there; a value put on one
  changes its sign as it goes past a limit, and no more.
- **The pitch stays the place struck**: 42 the tip, 46 the edge, or a key of the
  kit's own, as 18 for the bell. A hat opened by its value keeps its pitch, so it
  can be an open one on the tip.
- **A kit says its controller**, `label_cc4=HiHatPedal` under `<control>`, matched
  as `Stroke` is, and has its openings as regions with `loccN` and `hiccN`. Each
  hi-hat plays with the controller at its own value, for that note alone. A key
  with such regions is a place of the hat (`KitKey::pedal`). A kit without the
  controller plays the sign.
- **The piano roll has a row for each place**, "Hi-hat: tip", and a lane, Hi-hat
  opening, drawn as the dynamics are: a stalk for each hat, as tall as it is
  open. It is dragged, drawn over several or moved with the arrows. It shows
  itself on a track with a value, as volume and pan do with their points. From
  one place to another a hat keeps its opening; off the hat it forgets it.
- **MIDI has it both ways.** Reading, a hi-hat takes the value controller 4 has as
  it is struck, on the drums' channel, and none before the first one. The value may
  be in a track of its own, as some electronic kits record it. Those kits have the
  edge on 22 and 26 and the bow on 42 and 46: a track with either edge key is read
  so, 46 the edge and 42 the tip. A track whose hats all have it at 0 was set up
  with it and not played: it has no values. Writing, a track with any value has controller 4 before each hat where it changes, plain ones included,
  and a track without one is written as before.
- **MusicXML writes the sign** and says that the openings are dropped.

## Consequences

The value counts as the stick lands. A hat that rings closes with a closed stroke
or the pedal's key, as before, and not by a value between two strokes.

The song's file has a new optional field: an older version ignores it and plays
the sign.

A General MIDI player that ignores controller 4 plays the key: an open hat on the
tip sounds closed there. A recording of an electronic kit whose edge is never
struck reads its open bow as the edge: nothing in the file tells them apart.
