# 0250. Audio exported from the window on the export queue

- Status: Accepted. Amended by ADR-0401 (`writeSongAudio()` is `audio::runExport()`).
- Date: 2026-12-02

## Context

ADR-0210 made the export as audio a render written to the file as it is
made, a second at a time, and left the window for later: `renderInto()`
already asks after each block whether to go on. ADR-0238 put every export
of the window on one queue, a worker thread taking them in order, and said
the audio export would run there too. An audio export is not like the
others: the large song of the benchmarks (20 tracks, 1000 s) takes seconds
through the built-in synthesizer and minutes through a SoundFont, so the
window has to go on, show how far it got and let it be stopped. A file left
half written by a stop is worse than none: its header announces frames it
does not hold.

## Decision

- File > Export as audio… asks for a WAV file and renders the song into it
  through the sound the tracks play with now (`AudioController::exportAudio()`
  hands its bank to `ScoreDocument::exportAudio()`): the SoundFont or the SFZ
  instruments chosen, or the built-in synthesizer.
- The song is rendered as written, at its own tempo and without the
  metronome, its tracks as the mixer has them: the practice speed and the
  metronome are for practising. The song shown when it was asked for goes to
  the worker as it is (ADR-0238); edits made meanwhile are not in the file.
- It runs on the export queue (`writeSongAudio()`): sequenced and rendered
  there, a second at a time, into a 16-bit, 48 kHz stereo WAV file, dithered,
  the bytes the command line writes for the same song and sound.
- It is written under a temporary name beside the file (`.part`) and renamed
  over it once whole: a stopped or failed export leaves nothing.
- The worker and the window share only the frames rendered and the stop
  asked for, as atomics (`AudioExportProgress`). The window reads them five
  times a second while an export runs (`audioExportProgress`), and the status
  bar shows the file, how far it got and a button that stops it
  (`stopAudioExport()`): heard after the second being rendered, or before the
  export starts when it waits behind another.
- One audio export at a time: the menu item waits for the one rendered, and
  another asked for meanwhile fails at once, saying which file is being
  written. Closing the song stops it.
- After it, as for the other exports: `report()` when it is written,
  `notice()` when it was stopped, `editFailed()` when it could not be, then
  `exportFinished(file, written)`.

## Consequences

- The window goes on while a song renders: the call holds the interface
  thread for a few hundredths of a millisecond (`docs/performance.md`,
  2026-12-02), and memory stays the same however long the song (ADR-0210).
- The other exports wait behind an audio export, which can be long; the stop
  button is the way out.
- A timer that ticks while an export runs costs nothing otherwise; a worker
  telling the window of each block itself would need the document to outlive
  it.
- The file is the mix of the whole song as WAV. Its other formats, its
  range, sample rate, stems and normalisation are decisions of their own.
