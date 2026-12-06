# 0291. One writer at a time for a file being saved

- Status: Accepted
- Date: 2026-12-06

## Context

Every file Ghostnote writes whole, a `.ghost` song, a recovery copy or a
MusicXML or MIDI export, goes through `writeFileAtomically()`: the data is
written to `<file>.saving`, put on the disk, and that temporary file is renamed
over the file, so that a failure or a power cut never leaves half a file under
its name.

The temporary name is the same for every write of one file. Within one run that
is safe: the app saves on a queue of one thread and exports on another
(ADR-0238). Two processes are not ordered: two Ghostnote windows, or two
`ghostnote-cli edit --out` runs a script starts side by side, can write the
same file at the same instant. Then:

- On Linux and macOS the second writer opened the first one's temporary file
  and emptied it while it was being written. Both wrote into it, and the first
  renamed the mix over the file; the second went on writing into what was now
  the file itself, then failed to rename a name that no longer existed. The
  file could end up made of both.
- On Windows the temporary file was opened without sharing, so two writers
  never wrote it at once. But between closing it and renaming it, another
  writer could open, write and close it: the first then renamed the second's
  file and reported its own save as done, while the second reported a failure.

Three ways were weighed:

- A temporary name of each writer's own (a process id and a count, or a random
  part). Writers no longer meet, but the file a crash leaves is no longer taken
  over by the next save, which today empties and renames it. Such files would
  pile up beside the song, each as large as it (274 MiB for a `.musicxml` of the
  huge song), and removing them would need a look through the folder on every
  save and a guess, by age, at which ones nobody is still writing.
- A lock file beside the song, held during the save. It either stays on the
  disk for good, or removing it brings back the race it guards against.
- The one temporary name, held by one writer at a time.

## Decision

- `<file>.saving` is held by one writer from the moment it is opened to the
  moment it is renamed over the file, or removed after a failure. A writer that
  finds it held waits its turn, looking again every 10 ms, for up to 30 s
  (`kOtherWriterWait`); then it fails with "another save of the same file has
  not finished".
- Windows: the file is opened without sharing and with the right to rename or
  remove it, and is renamed through the open handle (`SetFileInformationByHandle`,
  replacing the file), then flushed again so that the rename is on the disk, as
  `MOVEFILE_WRITE_THROUGH` made it. Nobody can open it between the write and the
  rename. A failed write removes it through the same handle.
- Linux and macOS: the file is opened without emptying it and locked (`flock`).
  Once the lock is held, the writer checks that the name still leads to the
  file it locked, since the writer it waited for may have renamed that file over
  the song meanwhile, and starts again if not. It empties the file only then,
  and lets the lock go only after the rename. On a file system without locks
  the write goes on as before.
- A file a crash left is taken over and emptied by the next write of the same
  file, as before: no new kind of file appears beside a song.

## Consequences

- Two processes saving one file take turns: each save is whole, the file is the
  last one's, and no writer is told it saved when it did not.
- A writer that hangs for more than 30 s holding the file makes the others fail,
  with a message that says why.
- Two `ghostnote-cli edit` runs that read one file and write it back still keep
  only the last one's edits: each save is whole, but nothing tells the second
  that the file changed after it read it. A check of that, made under the same
  hold, is left for later.
- A Ghostnote from before this change, running at the same time, does not wait
  for the hold.
- Tests: `io.Atomic writes: ...` run six writers of one file at once and check
  that each succeeds and that the file is one of theirs, whole; that a write
  waits while another writer holds the temporary file and takes it over when
  that writer dies; and that it gives up, saying why, when the other never ends.
