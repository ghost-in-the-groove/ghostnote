# 0391. A file's name and its publication in one module below the others

- Status: Accepted
- Date: 2026-12-09

## Context

`std::filesystem::path::string()` converts a name through the ANSI code page
on Windows: a name with letters outside it (Japanese, an emoji) throws
`std::system_error`, and other names come out garbled. ADR-0360 stopped the
readers of `io` from naming paths that way, but the fix, `detail::displayPath`,
was private to `io`, and `audio` and `notation` may not use `io`. So the fault
stayed below it, about 60 times:

- `SfzBank::open` named the instrument with `path.stem().string()` on its
  way to success: an SFZ file named `ギター.sfz` did not load in the app.
- `readRecordingPeaks` built its messages with `path.string()`: on a
  recording's first attach, without peaks yet, the "not a regular file"
  message threw, and a recording with such a name never loaded.
- A failed export reported the conversion's error instead of its cause; the
  WAV writer, libsndfile's files, the SMuFL metadata and the font outlines
  did the same.

A path was turned into UTF-8 text in five places (io, the CLI twice, audio,
the app) and UTF-8 text into a path in four, each its own way; the app's
went through `QString`. "Write under a temporary name, then rename it over
the target, tried again while Windows refuses" was written out twice in
`audio`, word for word. ghostnote-cli runs with UTF-8 as its active code
page (its manifest), the app did not.

## Decision

- A module `src/files` (`ghostnote_files`, `namespace ghostnote::files`),
  on the standard library only, below every module but `core`, which keeps
  to the musical model. It owns two recipes:
  - `file_name.hpp`: `utf8(path)` and `genericUtf8(path)`, a name as UTF-8
    text for messages, JSON, settings and C libraries, and
    `pathFromUtf8(text)`, text as a name. They never throw but for memory: on
    Windows a lone surrogate, or a byte that is not UTF-8, becomes U+FFFD;
    elsewhere the bytes are the name.
  - `publication.hpp`: `temporaryBeside(target, suffix)`, a name beside the
    target no other thread or process uses at the same time, and
    `renameOver(from, to)`, which replaces the target, tried again for two
    seconds while Windows refuses, and on other systems syncs the folder
    after.
- Every module but `core` and `update` uses it: `io`'s `displayPath`, the
  CLI's `utf8` and `displayPath`, `audio`'s `utf8FromPath` and its two
  `renameOver`, and the app's `pathToUtf8` and `pathFromUtf8` are gone.
- `io`'s `writeFileAtomically` keeps its own temporary file: it renames
  through the handle it wrote with, which no other writer can take between
  the write and the rename, and a path cannot do that.
- The module is a row of `scripts/module_table.py` (ADR-0395), and every
  module that links it may include it. `scripts/verify_architecture.py`
  refuses `.string()` and `.generic_string()` anywhere under `src/`.
- The app runs with UTF-8 as its active code page, as ghostnote-cli does, so
  that a C library given a UTF-8 name opens it.

## Consequences

- A name outside the code page loads, saves and is reported the same on
  every system; `tests/files` holds the conversions and the publication, and
  `tests/audio/test_file_names.cpp` and the SMuFL tests hold their callers.
- A new message that names a file writes `files::utf8(path)`; the guard
  catches the narrow conversion before review does.
- The peaks' temporary file is now `<name>.<process>-<n>.tmp` rather than
  `<name>.tmp.<process>.<n>`; nothing looks for either.
- `std::filesystem::path(std::string)`, the conversion the other way, is not
  caught by the guard: callers use `files::pathFromUtf8()`.
- Left for later: the app's recovery copies publish through Qt with a
  `renameOver` of their own (`src/app/src/recovery_store.cpp`).
