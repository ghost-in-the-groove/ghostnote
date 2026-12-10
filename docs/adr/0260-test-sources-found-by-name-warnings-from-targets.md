# 0260. Test sources are found by their names, our sources' warnings from their targets

- Status: Accepted; the audio and app tests found by their names too since 0408
- Date: 2026-12-02

## Context

Every Catch2 source was listed by hand in `tests/CMakeLists.txt`, a list for
each module, so a new test file was a second change in a file every feature
touches: of the 22 commits that changed it between c4a5b88 and 1903ff5b, 14
added a test source to a list and 11 of those changed nothing else in it.

In the app, each of our sources was named twice: in its target and again in a
`ghostnote_source_warnings()` call, which gives it the project's warnings and
sanitizer flags (ADR-0105) without giving them to the moc and qmlcache output
of the same target. Six of the nine commits that touched `src/app/CMakeLists.txt`
in that time named a new file twice, and the second list had drifted:
`src/document_set.cpp`, in the app since #273, was missing from it, so the app
built it without the project's warnings, which only the app tests' own copy of
it had. No ADR spoke of globbing; `tests/cli` already finds its case files
with `file(GLOB CONFIGURE_DEPENDS)` (ADR-0213).

Candidate 8 of the second pass of `docs/architecture-review.md`.

## Decision

- **A module's tests are its folder's `test_*.cpp` files.**
  `ghostnote_add_unit_tests(<module> LIBRARIES ...)` finds them with
  `file(GLOB CONFIGURE_DEPENDS)`, so the build configures again when one is
  added or removed. Every test source was already named so; the helpers and
  programs that are not tests (`audio/check_flac.cpp`, the `make_test_*`
  writers, the headers shared by tests) do not match. `SOURCES` still names
  them by hand where a module needs it.
- **Our sources get the warnings from their target.**
  `ghostnote_own_source_warnings(<target>)` gives the warnings and sanitizer
  flags to the `.cpp` files of a target that are in its source folder, read
  from the target's sources once they are all added; files generated in the
  build folder are left out, as before. The app's two targets use it.
- For now the `audio` and `app` tests keep their lists, and the audio
  back-end its own: changes open when this was decided (#417, #421, #425) add
  to those lines. They move to the names when those have landed.

## Consequences

- A new test file is one file and no line in a CMakeLists, and a new source
  of the app is named once, in its target; a file in a test folder that is
  not to be a test must not be named `test_*.cpp`.
- `document_set.cpp` is now built by the app with the project's warnings.
- The build checks the five test folders before each build, as it checks the
  CLI's case folders (ADR-0213): 39 globs in all, 83 to 91 ms; the figures are
  in `docs/performance.md`.
