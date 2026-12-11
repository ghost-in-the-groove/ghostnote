# 0106. Recovery copies

- Status: Accepted
- Date: 2026-11-26

## Context

The window asks to save unsaved changes before it closes, opens another file or
makes a new song, but a crash, a killed process or a power cut skips the
question and loses every change since the last save. Saving writes the whole
song (a few milliseconds to some tens for a long score), so an editor can
afford to copy the song often; what it must not do is make typing wait for the
disk, or offer a copy back while the run that wrote it is still going, or
offer a copy that is no longer needed.

## Decision

- While the song has unsaved changes, the app keeps a copy of it, in the native
  format, in a recovery folder: the app's local data folder, `recovery`. Checks
  use a temporary folder, or the one `--recovery-folder` names.
- `RecoveryStore` (in `ghostnote_app_view`) owns the folder. Each run writes one
  copy, `<id>.ghost`, beside `<id>.json` (the song's own file and the title the
  window showed), and holds `<id>.lock` from its first write until it ends. The
  lock is a `QLockFile` that goes stale only once the process that took it is
  gone, or the computer restarted, however long the app runs.
- `ScoreDocument` writes the copy five seconds after the first unsaved change,
  and again five seconds after the first change since, so that a crash loses at
  most the last few seconds of edits. The song is shared, not copied, with a
  worker that encodes and writes it, so an edit never waits for the disk. One
  write runs at a time. It prepares the files beside their places
  (`<id>.ghost.part`, `<id>.json.part`) and renames them there, so removing the
  copy on the interface thread waits for two renames at most, never for the
  disk to hold the data. A write that fails is tried again five seconds later.
- The copy goes as soon as the song has no unsaved changes: it was saved, its
  changes were undone, or another song replaced it. A write that started
  before the removal is dropped: the store counts removals, and a write passes
  the count it read. When the window closes, its changes were saved or
  discarded, so the copy goes then too.
- At start the window lists the copies whose lock nobody holds, the newest
  first, and takes their locks, so that two runs started together do not both
  offer them. Discovery and cleanup use the recovery UUID and the suffixes it
  writes, so other files in the folder are left alone. For each copy the
  window offers Recover or Discard. Closing the dialog keeps the copies for
  the next start. A recovered song opens with its title
  and its own file, if it had one, and with unsaved changes
  (`core::Document::markUnsaved()`). Its copy goes once this run's own copy
  holds the song.

## Consequences

- A crash keeps the work. `app.smoke_recovery_crash` edits a new song and quits
  without cleaning up once its copy is written; `app.smoke_recovery` then
  starts with the same folder, finds the copy offered and recovers it.
- Every few seconds of editing write a small file the way Save writes one:
  in full beside it, synced to the disk, then renamed over it. Nothing is
  written while there are no unsaved changes.
- Two windows of the app keep a copy each. A copy is offered to whichever run
  starts first after its own has ended.
- A copy written by a later version of the format than the app reads fails to
  open like any other such file; it stays in the folder until discarded.

## Publishing and claiming a copy

Before replacing a recovery copy, the store moves the current generation
aside. The worker synchronizes the published names before acknowledging the
new copy and clearing the previous generation. If startup finds the previous
generation without a completed replacement, it offers that copy. Files with
only a preparation name can be cleared as before.

The recovery dialog keeps its original listing store while other tabs open.
A recovered tab takes its copy's lock directly from that store. A failed
load returns the claim to the listing so the person can retry or discard it.
A successful Save As updates the source of a dirty recovery copy even if
the current revision is already backed up. A metadata-only refresh leaves
the native song bytes in place.

When another tab already holds the original path, the recovered song opens
as an unsaved copy that needs its own path. Loading a recovered song reserves
its source path until the load settles, and Save As protects paths held by
other tabs, including saves still in progress.

A failed replacement can leave an older recovery copy on disk. A successful
save or undo back to the saved revision still removes every generation.
