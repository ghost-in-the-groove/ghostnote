# 0293. Unique temporaries for each audio export

- Status: Accepted
- Date: 2026-12-06

## Context

`exportAudio()` writes each output file to a temporary `.part` path beside the
destination and, when normalising, first renders floats to a `.part.f32` scratch
file beside it (ADR-0252). On cancellation or failure, `MadeFiles` removes those
paths by name; on completion, `.part` is renamed over the destination.

Each open document in the app runs its own one-thread `exportQueue_`, and
`ghostnote-cli render-audio` can run beside the app or another CLI process. Two
exports to the same destination at the same time therefore open, truncate,
delete on cancel or failure, and rename the same `.part` and `.part.f32` paths.
Cancelling one can remove the other's file in progress, or one export can
publish blocks written by the other while reporting success.

ADR-0291 solved the same collision for `writeFileAtomically()` by keeping a
fixed `<file>.saving` path and holding it exclusively (an unshared Windows
handle renamed through `SetFileInformationByHandle`, or `flock` plus an inode
check on POSIX). Three ways were weighed for `exportAudio()`:

- **Unique temporary names per export** (`<file>.<pid>-<seq>.part` and
  `<file>.<pid>-<seq>.part.f32`): every export owns distinct paths across
  threads and processes, both exports proceed without blocking or timing out,
  and `SinkMaker` and `ScratchSink` stay unchanged. The drawback is that a hard
  crash leaves stray files that a subsequent export of the same destination
  will not reuse and overwrite, whereas fixed names let the next export
  truncate and replace them.
- **Opening the temporary files in `exportAudio()` and passing handles to the
  sinks**: `WavFileWriter` and `ScratchSink` use `std::ofstream` (which has no
  portable constructor from an OS handle), and `createAudioFile()` opens
  encoders through `libsndfile` (`sf_wchar_open`/`sf_open`; passing a CRT file
  descriptor across a DLL boundary on Windows is unsafe, so `libsndfile` would
  need custom `SF_VIRTUAL_IO` callbacks), requiring changes across `SinkMaker`
  and every encoder backend. Moreover, holding fixed names exclusively would
  still block or fail concurrent exports that can run for minutes.
- **A hold on the fixed names that the sinks' own opens do not conflict with**:
  on Windows, `CreateFileW` sharing modes apply to all opens regardless of
  caller, so allowing the export's own `std::ofstream` or `libsndfile` call to
  open and write the file also allows a second export to open and truncate it.
  On POSIX, `flock` is advisory and does not stop a second writer's
  `open(..., O_TRUNC)`. Using a separate lock file reintroduces the removal
  race noted in ADR-0291 and still serialises or times out multi-minute
  renders.

Because audio exports can take minutes (rendering through SoundFonts or SFZ
instruments) and open their files through `SinkMaker` and `std::ofstream`,
serialising behind a short wait like ADR-0291 would stall or spuriously fail
concurrent exports, while changing every sink to accept raw handles adds
cross-platform and DLL complexity for little gain.

## Decision

- `exportAudio()` gives each output file a unique tag `<pid>-<seq>` from the
  current process id and a process-wide atomic counter, naming its temporaries
  `<file>.<pid>-<seq>.part` and, when normalising, `<file>.<pid>-<seq>.part.f32`
  in the same directory as `<file>`.
- `MadeFiles` tracks only the paths generated for that `exportAudio()` call and
  removes them on stop or error; on completion, the scratch file is removed as
  soon as scaling finishes, and `.part` is renamed over `<file>`.
- Streaming, bounded memory, the `SinkMaker` signature, and the final
  same-directory rename of ADR-0252 stay unchanged.

## Consequences

- Concurrent exports to the same destination, whether from two documents in one
  app or from separate processes, never share, truncate, remove, or mix each
  other's temporary files. Cancelling one leaves the other's output whole and
  equal to its reference.
- If two concurrent exports to the same destination both run to completion,
  both succeed and the destination holds the file of whichever renamed last.
  On Windows, a rename onto a file that another rename is replacing at that
  moment, or that a reader holds open without leave to delete it (a virus
  scanner, a player), is refused with "access denied" for as long as it
  lasts: the final rename is tried again every 10 ms for up to 2 seconds
  before the export fails.
- Cancellation and errors still remove all temporary files via `MadeFiles`. A
  hard crash mid-export leaves `<file>.<pid>-<seq>.part` (or `.part.f32`) beside
  the destination without a later export reusing those exact names.
- Tests in `tests/audio/test_export_choices.cpp` verify concurrent exports to
  one destination with one cancelled while the other writes (plain and
  normalised: the cancelled one removes its files before the other goes on), and
  when both finish.

## Publishing a set of stems

Rendering and encoding still run independently. Ghostnote holds one
cross-process lock only during publication, including rollback, so a failed
export cannot restore a destination over another Ghostnote export's result.
A single output uses the direct replacement. A set of stems first saves the
prior names beside each destination by rename, then installs the rendered
files. A publication failure restores prior names in reverse order and
removes any new stems. If the file system refuses restoration, the error
names the path and the prior file is kept.

Stop and publication compete for one state transition. A stop accepted
during the last encoder flush leaves the destinations untouched. Once
publication starts, the Stop control disables. The encoder's block writer
passes exceptions back to the export thread before the job settles.
