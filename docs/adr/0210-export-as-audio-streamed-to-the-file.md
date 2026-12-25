# 0210. Export as audio, streamed to the file

- Status: Accepted
- Date: 2026-12-01

## Context

Export as audio (roadmap, Milestone 4) writes what the app plays to a file,
through the same code as playback. `ghostnote-cli render-audio` already rendered
with the offline renderer (ADR-0018) a second at a time into a 16-bit WAV
file, but it logged every event it dispatched whether or not they were asked
for, so its memory grew with the song, and it could write neither another
bit depth, nor part of the song, nor one file per track. The app's menu and
its worker need the same pieces, and the audio module must stay free of Qt
and JUCE.

## Decision

- `renderInto(renderer, writer, blockFrames, keepGoing)` renders what an
  `OfflineRenderer` has left into a `WavFileWriter` a block at a time (one
  second by default) and returns the frames, peak and RMS. Only one block of
  samples and one of bytes are held, so memory is the same for a minute or an
  hour. `keepGoing(position)` is asked after each block: the app's worker
  shows its progress with it and stops when told to. The renderer is the one
  playback's tests compare with, unchanged: a render streamed to a float file
  is the render held in memory, sample for sample.
- The renderer logs events only when asked (`logEvents`); `eventCount()`
  counts them either way, for the CLI's report.
- WAV files are 16-bit or 24-bit integers or 32-bit floats
  (`WavEncoding`), always with the canonical 44-byte header (format 1 for
  integers, 3 for floats; every reader we know takes 24 bits and floats
  without `WAVE_FORMAT_EXTENSIBLE`). Rounding to integers adds triangular
  (TPDF) dither of up to one step either way, from a fixed seed, so the same
  song makes the same file; `Dither::Off` rounds as before, for exact tests.
  Floats are written as they are. The CLI dithers by default and takes
  `--no-dither`.
- A range is the seconds from and to (`RenderOptions::range`), rendered as
  playback plays them when it starts at the first and pauses at the second:
  each track starts on the program in force there with the events from there
  on, so a note struck before the start is not heard; at the end every note
  still sounding is let go and rings out in the tail. The CLI takes written
  measures (`--measures FIRST LAST`) or a saved loop (`--loop-named`), both
  where they first play (`Sequence::passage()`, ADR-0197).
- A stem is one track rendered alone at its place in the mix
  (`RenderOptions::track`): its volume, pan and mix changes, the headroom of
  the whole song, the limiter. The other tracks are not rendered at all, so
  the stems of a song cost about one render of it. While the mix stays under
  the limiter's knee (0.75) the stems sum to it; past it each is limited on
  its own. `--stems` writes one file per track heard (mute and solo), and
  the metronome's when it clicks, beside `--out` and named after it and the
  track: `song.wav` gives `song-2-Bass.wav`.

## Consequences

- The app's File ▸ Export as audio… can run `renderInto()` on a worker with
  its progress and a stop, and pass the range of a selection or the A-B loop
  as seconds.
- A range does not chase notes struck before its start, as playback does not.
  If players expect an export of measure 9 to include a chord held from
  measure 8, both should change together. Since 2026-12-25 both do strike, at
  the start, a note of a measure from there on played before its own bar line (a
  rushed or humanised first note): it is of the passage, and was left out.
- Left for later: FLAC, MP3 and Ogg Vorbis, normalisation to a peak or a
  loudness, the master's chain once there is one, and the app's menu and
  worker.
