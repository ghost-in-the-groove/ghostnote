# 0370. English compiler messages and a shared compiler cache

- Status: Accepted
- Date: 2026-12-08

## Context

Contributors build Ghostnote in many worktrees on one Windows machine. Each new
worktree compiled all 481 objects from scratch: 169 to 292 s depending on load.
A compiler cache shared by the worktrees would reuse them, but the machine's
MSVC had only its Spanish interface. Its `/showIncludes` prefix
(`Nota: inclusión del archivo:`) is not ASCII, and Ninja records header
dependencies only when the prefix's bytes match the ones in `rules.ninja`.
Those bytes follow the console's code page, which tools change under a build
(the runner repairs what that loses, see `docs/development.md`). sccache makes
it worse: it passes cl's output on as UTF-8, so the `ó` always arrives
replaced, and 95 of 102 objects lost their dependencies in a trial.

## Decision

- When MSVC's English interface is installed (the Visual Studio Installer's
  English language pack) and nothing chose a language, the runner sets
  `VSLANG=1033`. cl then prints `Note: including file:`, the same bytes in every
  code page. A tree generated for a localized prefix is configured afresh, so
  CMake detects the English one.
- A new build tree compiles through sccache when it is found, no launcher is
  chosen already (CI chooses ccache), `GHOSTNOTE_COMPILER_CACHE` is not `0`
  and, on Windows, the messages are English. The launcher is sccache alone:
  JUCE hands it to a nested configure that splits a list. A fresh configure
  keeps the launcher the tree had.
- JUCE gets CMake's policy CMP0141 by default, so it no longer adds `/Zi` to
  its targets: the project's debug-information format (`/Z7` with a compiler
  cache) applies to it too. Without a cache the format stays `/Zi`.
- `ghostnote.py doctor` reports both, as warnings when missing.

## Consequences

- A new worktree's first build took 57 s instead of 169 to 292 s (478 of 484
  compiles from the cache), with no object left without dependencies.
- A change that every dependent misses compiles about 13 % slower: a new
  declaration in `fraction.hpp` rebuilt 264 objects in 94 to 97 s instead of
  84 s. A change to comments only hits the cache, since sccache hashes the
  preprocessed source.
- With English messages, header dependencies cannot be lost to the console's
  code page; the runner's repairs stay for machines without them.
- Builds must go through the runner, which sets `VSLANG=1033`. A
  `cmake --build` without it would store localized messages in the shared
  cache, and objects built from those entries would have no dependencies.
- CI's ccache can now cache JUCE's objects on Windows as well.
