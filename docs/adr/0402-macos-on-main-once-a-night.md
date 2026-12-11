# 0402. macOS on main once a night, and main packaged once a night

- Status: Accepted; amended by ADR-0422 (macOS no longer required on a pull request, and a push no longer cancels the one before)
- Date: 2026-12-09

## Context

macOS is one of the three required checks (ADR-0134) and runs on GitHub's free
`macos-15-intel` runners, as the arm64 ones take no jobs (ADR-0285). A macOS job
takes 25 to 45 minutes, and the account gets few macOS runners at a time.

Until now each push to `main` started two macOS jobs: `ci.yml`'s and
`package.yml`'s. With several contributors merging all day:

- the pushes to `main` competed for macOS runners with the pull requests, whose
  required `macos` check holds their merge;
- of `package.yml`'s last 19 runs on `main`, 10 were cancelled by the next push,
  some after holding a macOS runner for half an hour;
- on 2026-12-09 at 19:00 UTC, ten macOS jobs waited and none ran, while
  Linux and Windows jobs started at once.

The macOS job of a push to `main` proves little: the pull request merged has
just passed the same job on macOS, against a base at most a few merges older.
What it also does is save the ccache that macOS pull requests restore.

## Decision

- **`ci.yml` leaves macOS out of a push to `main`.** The matrix is Windows and
  Linux on a push, and all three systems on a pull request.
- **`ci.yml` runs on `main` each night** (02:23 UTC) on all three systems, and
  can be started by hand. This run catches what two pull requests break on
  macOS only once both are merged, and saves the macOS cache. A day-old cache
  still serves almost every object of a pull request.
- **A push to `main` never cancels the night's run.** The concurrency group
  names the event as well as the ref.
- **`package.yml` packages `main` once a night** (04:47 UTC, after the night's
  CI has refreshed the cache), not on each push. Pull requests that change how
  Ghostnote installs still build the packages, and `release.yml` still calls it.

## Consequences

- A merge to `main` starts no macOS job. Each pull request still starts one,
  and two when it changes the packaging.
- A break on macOS that only the combination of two merged pull requests
  causes shows up in the night's run, or in the next pull request's `macos`
  check, rather than on the push.
- The packages kept as artifacts are at most a day behind `main`.
- If GitHub's arm64 runners start taking jobs (ADR-0285), the same split
  applies to them.
