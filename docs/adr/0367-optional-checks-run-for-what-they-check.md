# 0367. Optional checks run only for the files they check

- Status: Accepted
- Date: 2026-12-08

## Context

Besides the three required checks (ADR-0134), a pull request starts optional
ones: `callgrind` (the CLI's instruction counts, LAB-13), `sanitize` (every
test but the app's under AddressSanitizer, UndefinedBehaviorSanitizer,
RealtimeSanitizer and ThreadSanitizer) and `fuzz` (the readers under
libFuzzer, SEC-14). Each builds Ghostnote again on its own Linux runner.

On 2026-12-08 the repository started about 400 workflow runs in 23 hours, as
several contributors push at once, and every job takes one of the account's
concurrent runners while it lasts. Yet `callgrind` ran on every pull request
but the documentation-only ones (ADR-0282), and `sanitize` and `fuzz` on any
change under `tests/`, although:

- the instruction counts are `ghostnote-cli`'s, which neither the app nor any
  test but the CLI's workloads and corpus changes;
- `sanitize` builds with `GHOSTNOTE_BUILD_APP=OFF`, so `tests/app/` is never
  configured, built or run there;
- the fuzzers build `tests/fuzz/` and the libraries alone.

A pull request on the app alone, the most common kind while the interface is
being built, therefore spent three Linux builds proving nothing new.

## Decision

- `callgrind.yml` keeps its first step (ADR-0282) but turns the list round: it
  builds when the pull request changes something the CLI is built from or runs
  on (`src/` but the app, the test CMake files, the test SoundFont maker, the
  instruction-count baseline, `tests/corpus/`, the build files, its scripts,
  its workflow, the shared actions), and passes in seconds otherwise.
- `sanitize.yml` runs on `tests/**` but `!tests/app/**`.
- `fuzz.yml` runs on `tests/fuzz/**` and `tests/**/CMakeLists.txt` instead of
  `tests/**`.
- A push to `main` still runs all of them.

## Consequences

- A pull request on the app alone starts the three required checks, CodeQL
  and zizmor, and no extra Linux build.
- A new input of the CLI's workloads (a file `scripts/callgrind_costs.py`
  reads, a directory the CLI is built from) must join `callgrind.yml`'s list
  in the same pull request, or its changes are counted only after they merge.
- A test the sanitizers or the fuzzers should run must live outside
  `tests/app/` (which, with the app off, they cannot build anyway).
