# 0419. A colour for each track

- Status: Accepted
- Date: 2026-12-10

## Context

The window shows each track in a hue: its row in the lists, its notes in the
piano roll, its card of effects. The hue came from the track's place:
`Theme.trackHue(index)` took the theme's eight hues in turn. So moving a track
changed its colour, two tracks eight apart shared one, and nobody could choose
one. Guitar Pro files carry a colour for each track; the readers skipped it.

The owner asked for track colours chosen from many colours and palettes, from
the track's panel and from the lower panel. Nobody uses the program yet, so
nothing is kept for files or settings written before this change.

## Decision

- **The song holds the colour.** `core::Colour` is red, green and blue as
  bytes, written `#rrggbb`. Each `core::Track` has one (`colour()`,
  `setColour()`); a track in a song always has one.
- **A track added takes a colour no other track has.** `Song::insertTrack()`
  gives a track without one `nextTrackColour()`: the first of
  `trackColours()`, twelve hues far apart of a middle lightness, that no track
  has; once each is taken, they come round by the track count. A copy of a
  track keeps its colour. Every way a track is made (a new song, Add track,
  the importers) goes through this, so none chooses a colour of its own.
- **A colour change is one undo step**, `changeTrackColour()`, "Change track
  colour". It changes neither the page nor the sound (`Changes{false, false}`).
- **The native file** writes each track's `"colour"`; a track without one
  takes the next free colour as it is read, and one that is not `#rrggbb` is
  an error.
- **Guitar Pro** (3 to 5 in the track header, 6 to 8 in `<Color>`): the
  colours read count only when two tracks' differ. Guitar Pro gives every
  track it adds the same colour until its author picks others, and taking
  that one would give every track of most files the same colour.
- **The other formats** carry no track colour (MusicXML, MIDI, text
  tablature): their tracks take the added tracks' colours.
- **`ghostnote-cli`**: the edit step `track-colour <i> <#rrggbb>`, and
  `"colour"` in each track of the JSON replies.
- **The window shows the stored colour adapted to its theme**: a colour that
  reads at 3 to 1 on the theme's surface and under the text written on a
  track's fill shows as it is; another keeps its hue and its OKLab lightness
  moves to the nearest that reads, its chroma lowered only where sRGB cannot
  hold it. One stored colour so works in the light, dark and high contrast
  themes, and the themes give no track hues of their own any more.
- **Choosing**: a click on the instrument tile at the head of a track's row,
  in the song panel or in the lower panel's Tracks tab, opens the colours:
  six palettes (the added tracks' twelve, vivid, pastel, earth, neon, and
  Okabe and Ito's for colour blindness), the song's other tracks' colours,
  to match one, and a `#rrggbb` code. Each swatch shows the colour as the
  theme will. The palettes are the window's; the file keeps only the colour
  chosen.

## Consequences

- A track keeps its colour when it moves, and the colour travels with the
  file and with Guitar Pro files whose author chose colours.
- The window adapts colours chosen anywhere (by another program, by hand in
  a file) to its theme, rather than pick from hues made for it; a pastel
  shows darker in a light theme than in the palette's own terms.
- A file opened from before this change shows its tracks in the added
  tracks' colours.
