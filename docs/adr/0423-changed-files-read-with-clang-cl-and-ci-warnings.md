# 0423. The changed files read with clang-cl and CI's warnings before a push

- Status: Accepted
- Date: 2026-12-10

## Context

Most changes to Ghostnote are made and checked on Windows, where the gate
(`ghostnote.py check`, `check --changed` before each push) builds with MSVC. CI
also builds with GCC on Linux and Clang on macOS and in the sanitizer jobs, with
warnings MSVC has no match for (`cmake/GhostnoteWarnings.cmake`), as errors.

Over 2026-12-08 to 2026-12-10, eight pull requests passed the gate on Windows
and failed CI on code only GCC or Clang reject:

- `-Wdouble-promotion` (three: `icon_surface_item.cpp`, `test_transient_shaper.cpp`,
  `meter_bars_item.cpp`), `-Wshadow` (`test_tuner_controller.cpp`),
  `-Wsign-conversion` (`instrument_view.cpp`);
- a function with a deduced return type used before its definition
  (`native_format.cpp`), a `std::span` made from a temporary `std::vector`
  (`test_effect_preview.cpp`), and a string literal cut by a line end
  (`effect_commands.cpp`), which MSVC accepted.

Each one cost a CI round of half an hour or more on three systems, and a red pull
request. Contributors had checked some files by hand with LLVM's `clang-cl`,
with a script each wrote again.

## Decision

- **`check` gets a `clang` step on Windows**, after the build: LLVM's
  `clang-cl` (20 or later) reads each C++ file of `src/` and `tests/` the branch
  changes from `origin/main` (`/Zs`: parsed and checked, nothing compiled), with
  the `-W` flags of GhostnoteWarnings.cmake's GCC and Clang list and
  `-Werror`, and `NDEBUG` defined as in CI's release builds on Windows and
  macOS (a variable that only an `assert` reads is unused there). It takes each file's macros, include folders (third-party ones as
  external, so their warnings stay quiet), exceptions and conformance switches
  from `compile_commands.json`, and leaves MSVC's own options out.
- For a changed header it reads the file of the same name and those that
  include it, up to 24, and says how many more it left to CI.
- `-Wshadow-field-in-constructor` is added: Clang reports a constructor's
  parameter named as a member only with it, and GCC's `-Wshadow` does.
- `ghostnote.py clang` runs the step alone. On Linux and macOS it does nothing,
  as the build's own compiler reports these warnings. Without clang-cl it is
  skipped with a line saying so; `doctor` lists clang-cl as optional.

## Consequences

- A check before a push catches what most often failed CI after one. Of the
  480 sources of `main` read on 2026-12-10, one header gave an error CI does not:
  a nested class's constructor parameter named as a field of the class around
  it, which `-Wshadow-field-in-constructor` reports and GCC's `-Wshadow` does
  not (`tests/audio/counting_bank.hpp`, renamed). The same warning found
  the real `-Wshadow` failure of `test_tuner_controller.cpp`, so it stays.
- clang-cl parses against MSVC's standard library, not libstdc++ or libc++ (it
  does reject the `std::span` above), and code under `#ifdef` for Linux or macOS
  is not read. GCC also reports a few warnings Clang does not (a `size_t +=` of
  a condition under `-Wsign-conversion`). CI stays the reference.
- The step costs a few seconds a file, in parallel with the build's job count;
  a header included by many files is capped at 24 of them.
