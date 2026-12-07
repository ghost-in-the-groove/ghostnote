# 0298. Tab close and quit coordination inside DocumentSet

- Status: Accepted
- Date: 2026-12-07

## Context

`Main.qml` coordinated closing tabs and quitting across untyped QML
JavaScript state (`pendingAction`, `savedActions` `WeakMap`, `closing`,
`closeUnsaved()`, `closeSongAt()`, `whenSaved()`, `runPendingAction()`,
`saveThen()`, `saveDialog.afterSave`, and per-tab `Connections` on
`saveFinished`). Concurrent saves, edits arriving during an in-flight save,
and save failures across tabs could not be tested through `DocumentSet` in
`tests/app/test_document_set.cpp` and lived outside the module that already
owns the open `ScoreDocument` list and its `unsaved()` state (ADR-0160).

## Decision

- Move tab-close and quit coordination into `DocumentSet`
  (`src/app/src/document_set.hpp`):
  - `requestClose(index)` and `requestCloseAll()` inspect the target
    document(s), deferring when a save is in flight (`closeAfterSave` /
    `quitAfterClose` per entry), prompting when modified (`promptUnsaved()`),
    or closing immediately when clean and emitting `readyToQuit()` once no
    unsaved documents remain.
  - `saveClosing()`, `discardClosing()`, `cancelClosing()`, `saveTo()`, and
    `cancelSavePath()` receive the user's dialog choices and path selection
    (`savePathRequested()`).
  - `DocumentSet` connects each child `ScoreDocument::saveFinished` directly
    to settle deferred closes per document, clearing them on save failure and
    re-prompting if edits arrived while the save ran.
- `Main.qml` keeps only the dialog presentations (`unsavedDialogLoader` and
  `saveDialog`) and window-close hook (`closing` / `close()`), forwarding
  user choices to `DocumentSet`.

## Consequences

- Concurrent save-and-close transitions, edit-during-save re-prompting, and
  multi-tab quit flows are directly unit-tested in
  `tests/app/test_document_set.cpp` without loading the QML window.
- `Main.qml` drops its `WeakMap` and six-site JavaScript close plumbing.
