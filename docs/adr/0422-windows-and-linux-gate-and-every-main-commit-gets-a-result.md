# 0422. Windows and Linux gate a merge, and every commit of main gets a result

- Status: Accepted; amends ADR-0134 (macOS no longer a required check) and
  ADR-0402 (a push to main no longer cancels the one before)
- Date: 2026-12-10

## Context

On 2026-12-10 most open pull requests showed a red `macos` check without a
line of their code being wrong:

- From 16:12 UTC GitHub gave the `macos-15-intel` jobs no runner. Each one
  waited 15 to 30 minutes and was cancelled with "The job was not acquired by
  Runner of type hosted even after multiple attempts": about 28 macOS jobs in
  three hours, two of which got a runner. GitHub's status page reported nothing,
  and the account never had more than two macOS jobs running. The arm64 runners
  did the same on 2026-11-23 (ADR-0134).
- `macos` was a required check, so a dozen pull requests green on Windows and
  Linux could not merge, and none did for hours.
- Over the two days before, macOS found no error in the code that the Linux job
  had not found as well, but one stricter Clang warning in a packaging job,
  which is not required either.

The same day `main` was red for eight hours. #615 added three drive pedals to an
enumeration while the last CI run of #617, which adds a `switch` over it, had
started one second before: #617 passed against the `main` before #615 and merged
on top of it (`rig.cpp:33: enumeration value 'Overdrive' not handled in switch`).
Branches need not be up to date with `main` (since 2026-12-08), so two pull
requests that pass apart can break `main` together. Four pull requests and both
night runs failed on it before #622 fixed it. Nothing said `main` was red, and
the push runs could not say which merge broke it: a push to `main` cancelled the
run before it, so 23 of the last 37 pushes never got a result.

## Decision

- **Windows and Linux are the required checks.** On a pull request macOS still
  runs, and its result shows, but it does not hold the merge. The night's run
  builds `main` on macOS (ADR-0402); Clang's warnings, which macOS was the only
  full build to show, are checked locally before a push (ADR-0423).
- **Every commit of `main` keeps its own CI run, to the end.** The concurrency
  group of a push or a night's run is the commit, not the branch, and only a
  pull request's runs cancel the one before. A break is found at the merge that
  made it.
- **`main`'s health is an issue labelled `main-red`.** A job after the build, on
  `main` only, opens it when a job of the run failed (or adds to it when it is
  open) and closes it when a later commit's jobs all pass. A job cancelled or
  given no runner says nothing either way. An older commit whose run ends late
  does not close it: the commit must be at or after the one that went red.
- **While `main` is red no merge is queued but the one that fixes it**
  (CONTRIBUTING.md).

## Consequences

- A pull request can merge while GitHub has no macOS runner. A break that shows
  only on macOS reaches `main` and appears in the night's run, which opens the
  issue; it costs a day at most rather than holding every merge.
- Each merge now runs Windows and Linux to the end. They ran anyway and were
  cancelled part way, and each run saved its ccache then too, so the cache use
  is about the same; the runner minutes are free for a public repository.
- A merge queue would test each pull request on top of the ones before it, but
  GitHub offers it only to repositories of an organization; this one belongs to
  a user. Requiring branches to be up to date was dropped on 2026-12-08 for the
  rebases it forces on every open pull request at each merge.
