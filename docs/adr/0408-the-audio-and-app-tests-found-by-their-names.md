# 0408. The audio and app tests are found by their names

- Status: Accepted
- Date: 2026-12-09

## Context

ADR-0260 found each module's tests by their names, `test_*.cpp`, except the
`audio` and `app` tests, which kept their lists in `tests/CMakeLists.txt`
until three pull requests then open had landed. They landed on 2026-12-02,
but the lists stayed. Since then, most commits to that file have edited these
two lists, many of them changing nothing else. The app tests also needed a
runner of their own (`app/main.cpp`, on the offscreen platform), their
benchmarks (`bench_*.cpp`) and the folder of Qt's libraries to list their
tests. Since ADR-0390 they link the app's QML module and no longer list any
source of the app.

Candidate 90 of the eighth pass of `docs/architecture-review.md`.

## Decision

- `ghostnote_add_unit_tests(<module>)` finds the folder's `test_*.cpp` and
  `bench_*.cpp` files. `audio` and `app` use it like the other modules do.
- `MAIN <file>` gives a folder its own runner, linked with Catch2 without
  Catch2's `main`. `DL_PATHS <folders>` tells test discovery where the
  libraries are. The app tests use both. They still set AUTOMOC and their
  definitions on `ghostnote_app_tests`.

## Consequences

- A new audio or app test is one file and no line in a CMakeLists, as
  elsewhere. Pull requests that add tests no longer conflict on those lines.
- A file in a test folder that is not a test or a benchmark must not be named
  `test_*.cpp` or `bench_*.cpp`. Benchmarks in a module's folder run with that
  module's tests, as the app's two already did.
