# 0485. A track is drafted before it is added

- Status: Accepted
- Date: 2026-12-23

## Context

The Add track window listed 31 instruments in a column and set them up in
another that scrolled. The rest of General MIDI could be had only by adding some
other instrument and changing its sound. A capo, the abbreviation, the number of
strings or one staff for a piano waited until the track was in the song, each an
edit of its own. What the choices looked like in the score was not shown, and
hearing them went through a synthesizer path of its own on the audio thread. The
values set up lived in the window as a loose map that the document read.

## Decision

- **One object for the track to come.** `TrackDraft` holds an instrument and what
  was chosen about it and gives a `core::Track`. The window shows, plays and adds
  that same track; the document takes it whole (`ScoreDocument::appendTrack()`),
  in one undo step. Name, abbreviation and colour follow the instrument and the
  song until they are given, and then stay from one instrument to another.
- **Only what the instrument has is asked.** Strings, capo, tuning and notation
  show for one with frets, the number of staves for a keyboard, no sound for a
  drum kit.
- **It is seen and heard on a measure of its own.** `trackSampleSong()` writes one
  that suits the instrument, on its own strings, tuning and capo, in the key
  whose written notes have no sharps or flats. `TrackSample` lays it out with the
  score's own layout. The player plays it as any other phrase (ADR-0478), so the
  separate preview path of the audio thread is gone.
- **More instruments, and all the sounds.** The catalogue has 27 more presets.
  "Other instruments" is now "Folk" (`folk`): the rest had moved to families of
  their own. The 128 General MIDI sounds are presets too, `midi-0` to
  `midi-127`, found by id wherever one is taken but outside the catalogue, whose
  names, aliases and drawings are written by hand.
- **Written offsets follow common practice.** Piccolo and xylophone sound an
  octave above what they read, the glockenspiel two, the baritone saxophone an
  octave and a sixth below.
- **One search over all of it.** `searchInstrumentCatalogue()` ranks instruments
  by any of their names in English and Spanish, then the instrument in a tuning
  called so ("drop d"), then the sounds no instrument has. A slip in a word
  counts only when nothing else is found.
- **The window stays open for the next track** when asked to ("Add and go on"),
  shows the tracks of the song at its foot and takes back those just added. The
  command bar has a button for it.

## Consequences

- A property of a track that is worth choosing before it is added goes in
  `TrackDraft`, and the sample shows it and plays it without more work.
- A new preset needs a name, aliases, an abbreviation and a drawing in
  `instrument_catalogue.cpp`; a test fails without them.
- A favourite or a file never refers to a `midi-` id: a track keeps its program,
  not its preset, and only catalogue instruments can be starred.
- The sample is rendered off the audio thread, so it starts some tens of
  milliseconds after it is asked for.
