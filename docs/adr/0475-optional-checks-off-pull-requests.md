# 0475. Optional CI checks run on main and nightly schedules, not pull requests

- Status: Accepted; amends ADR-0105, ADR-0367, ADR-0402 and ADR-0422
- Date: 2026-12-21

## Context

Each pull request runs the two required checks (`windows` and `linux`, ADR-0422)
along with four optional checks: `macos` in `ci.yml`, `sanitize` and
`rtsan-tsan` in `sanitize.yml`, `callgrind` in `callgrind.yml`, and `fuzz` in
`fuzz.yml`.

None of those four checks gates a merge, yet together they consume extra
Linux and scarce Intel macOS runners on every pull request update. With rapid
parallel integration on `main`, runner contention and redundant builds add
latency to pull requests while the required checks (`windows` release build
with Direct3D smoke test, and `linux` debug build with GCC and Xvfb/Mesa)
already verify every pull request before merge.

## Decision

- **`ci.yml`** runs only `windows` and `linux` on both `pull_request` and
  `push` to `main`. The nightly schedule and manual `workflow_dispatch` runs
  keep all three systems including `macos` and continue refreshing the macOS
  ccache.
- **`sanitize.yml`** removes the `pull_request` trigger and keeps its path
  filter under `push` to `main` (plus `workflow_dispatch`).
- **`callgrind.yml`** removes the `pull_request` trigger and its pull-request
  diff step, keeping its CLI input path filter under `push` to `main` (plus
  `workflow_dispatch`).
- **`fuzz.yml`** removes the `pull_request` trigger and runs nightly (`0 4 * * *`)
  with a 45-second budget per target (plus `workflow_dispatch`).
- **`scripts/module_table.py`** maintains the `src/**` path lists for
  `sanitize.yml` and `callgrind.yml` directly under their `push` triggers, and
  no longer rewrites `fuzz.yml`.

## Consequences

- Pull requests run only the two required CI checks (`windows` and `linux`),
  reducing CI contention and turnaround time.
- macOS builds, sanitizers (ASan/UBSan/RTSan/TSan), Callgrind instruction
  counts, and coverage-guided fuzzing continue running automatically on `main`
  and nightly schedules; regressions they catch are reported and fixed on `main`.
- Pre-push local checks (`ghostnote.py check`, including `clang-cl` warning
  checks on Windows per ADR-0423) remain unchanged.
