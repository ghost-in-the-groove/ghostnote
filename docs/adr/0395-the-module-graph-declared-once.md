# 0395. The module graph, declared once

- Status: Accepted
- Date: 2026-12-09
- Amends ADR-0367 for the hand-kept lists only; its path filters stay.

## Context

The graph of what each module may use was written down by hand in many places,
and nothing compared them with CMake, where `target_link_libraries` is the
truth: the architecture guard's include rules, CONTRIBUTING's table, the
runner's rule for which tests a change reaches (`check --changed`), and the
`src/...` lists of the sanitize, fuzz and callgrind workflows (ADR-0367).
Three had drifted: the runner's list lacked `io` for a change under
`src/audio` although the io tests link the audio module, and lacked the app's
tests for a change under `src/cli` although `app.make_long_song` runs
`ghostnote-cli`; CONTRIBUTING had no row for `backend_sndfile`. A change that
reached a test the runner skipped was found only by CI, on three systems.

## Decision

`scripts/module_table.py` declares each module once: where it lives, the
modules it links, the libraries its sources and its public headers may not
include. It declares the test folders the same way: the modules their programs
link, and whether they run `ghostnote-cli`.

- The guard's rules, the runner's reach (a directory reaches the test folders
  that link it, or the modules it links, or run the CLI) and the workflows'
  lists are derived from it. `py scripts/module_table.py write` rewrites
  CONTRIBUTING's table and the `src/` lists of the three workflows; the guard
  fails when they differ from it, and when the table differs from CMake (the
  modules' links, the test folders' links, the tests that run the CLI), by
  comparing the transitive closures.
- Adding a module is a row in the table, its CMake target, and `write`.
- The documentation-only filter of `ci.yml` names no module and stays by hand.

## Consequences

- `check --changed` runs the io tests when audio changes and the app's when
  the CLI changes; the cost is a few more tests on such branches.
- A table row for the same directory as another (a backend) is checked
  before its parent by the guard, longest path first.
