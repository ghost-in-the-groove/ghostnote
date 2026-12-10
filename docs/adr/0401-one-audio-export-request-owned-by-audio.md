# 0401. One audio export request, owned by audio

- Status: Accepted
- Date: 2026-12-09

## Context

An audio export asks for a format, a range (the whole song, a named loop, a
selection, the A-B loop), which tracks, normalising and, with Milestone 6, a
recording to mix. ADR-0210 built that for the command line, ADR-0250 and
ADR-0252 again for the window, and each front end kept its own copy of the
policy: the CLI chose the format (`chosenFormat`), resolved the range
(`renderRange`) and built the render options in `audio_commands.cpp`; the
window did the same in `writeSongAudio()` and `AudioController::exportAudioAs()`.
The copies had drifted:

- A loop name the song does not have was refused by the CLI, which listed the
  loop names, and silently exported the whole song by the window, whose range
  stayed empty.
- A format that disagreed with the file's name was an error for the CLI and
  quietly the name's for the window.
- The recording's fields were copied field for field into a third struct.

## Decision

- `ghostnote_audio_sndfile` (it already writes the files an export makes)
  owns `ExportRequest` (`export_request.hpp`): the file, the format, the
  range (`WholeSong`, `WrittenMeasures`, `LoopNamed`, `PlayedSeconds`), the
  sample rate, the tail, the sound bank, stems, the master's chain,
  normalising, dither, quality and the optional `ExportRecording`.
- `runExport()` resolves it against the song (the format from the file's name
  or the request, a loop's name into the seconds its measures play, the
  recording into the renderer's options) and runs it (`exportAudio()`),
  returning an `ExportResult`: the report, each file with what it rendered,
  the format as chosen and the seconds rendered. A refusal is an
  `ExportFailure` with a kind: a loop the song has not (with the names it
  has), measures never played, a format that disagrees with the file's name,
  a quality for a format without one, no audible track, or a write failure.
- `ExportRequest::strict` is the command line's: a conflicting format or a
  useless quality is refused. Without it (the window's remembered format) the
  file's name decides and an unusable quality is ignored, as before.
- The window and the CLI only parse their own input into a request and show
  the result. The CLI words the failures with its flags; the window words
  them through `tr()` (translated into Spanish) from the failure's kind, so
  that an unknown loop is refused in both, with the same words.
- The window's `writeSongAudio()` and its `AudioExportChoice` are gone; the
  CLI's `chosenFormat()` and `renderRange()` too. Nothing about the render
  changes: it still runs on a worker, never on the audio thread, and the CLI's
  `--json` output is as it was.

## Consequences

- An export policy change (a new format, a new range, a new refusal) is one
  place and one test file (`tests/audio/test_export_request.cpp`).
- The CLI builds its practice sequence itself and passes it in (`runExport()`
  takes the sequence it reports on), so that no pass over the song is added.
- The export dialog's own constants (sample rates, the targets of the
  normalisations) still live in QML and `AudioController`; moving them is for a
  later change.
