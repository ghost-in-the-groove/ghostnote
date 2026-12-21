# Contributing to Ghostnote

How to build, test and change Ghostnote. Keep this file short and true; details live
in `docs/`.

## What Ghostnote is

A free, open-source (AGPL-3.0) desktop app combining a guitar tablature editor,
a score editor and, later, a DAW. C++23, Qt 6.12 (QML) for the UI, JUCE 9 for
audio. Scope and milestones: `docs/SCOPE.md`, `docs/roadmap.md`.

## Commands

Always go through the task runner (use `py` instead of `python` on Windows):

| Command | What it does |
|---|---|
| `python scripts/ghostnote.py doctor` | Check the toolchain; run first if anything fails to configure |
| `python scripts/ghostnote.py check` | **The gate.** Format check, architecture guard, the scripts' tests and version, build, on Windows the changed C++ files read with clang-cl and CI's GCC/Clang warnings, the benchmarks built (not run), all tests |
| `python scripts/ghostnote.py clang` | On Windows, read the C++ files the branch changes (and up to 24 files that include a changed header) with clang-cl and the warnings CI's GCC and Clang build with, as errors, without building (ADR-0423) |
| `python scripts/ghostnote.py check --changed` | The gate with only the tests the branch's changes can reach, from where it left `origin/main` (all of them when it touches `src/core`, the build files or anything unknown). Enough before a push: CI runs the whole gate on three systems, and nothing merges without it |
| `python scripts/ghostnote.py build` | Configure (first time) and build the `dev` preset |
| `python scripts/ghostnote.py test -R audio` | Build, then run tests whose name matches a regex |
| `python scripts/ghostnote.py test --preset sanitize` | Build and run every test but the app's with AddressSanitizer and UndefinedBehaviorSanitizer (GCC or Clang; CI's `sanitize` job, ADR-0105) |
| `python scripts/ghostnote.py test --preset rtsan -R realtime` | Build and run the real-time audio tests with RealtimeSanitizer (Clang 20 or later; CI's `rtsan-tsan` job) |
| `python scripts/ghostnote.py test --preset tsan` | Build and run every test but the app's with ThreadSanitizer (Clang or GCC; CI's `rtsan-tsan` job) |
| `python scripts/run_fuzzers.py --build build/fuzz` | Run the coverage-guided libFuzzer targets (`cmake --preset fuzz` with Clang; CI's `fuzz` job) |
| `python scripts/ghostnote.py bench` | Build and run the benchmarks in the optimised `release` preset (results: `docs/performance.md`) |
| `python scripts/ghostnote.py usage` | Pack the app, then measure it and the CLI under heavy use on large songs: time, processor, peak memory, disk traffic, sizes (`scripts/usage.py`; results: `docs/performance.md`) |
| `python scripts/ghostnote.py package` | Build the app and the CLI in the `release` preset, install, smoke-test and pack them, with the MSI installer or AppImage where their tools are found, and MuseScore General and a guitar SFZ instrument downloaded once and included (`--no-soundfont`, `--no-guitar-sfz` to leave them out; `build/package/`, ADR-0048, ADR-0065, ADR-0069, ADR-0072) |
| `python scripts/ghostnote.py format` | Apply clang-format 23 |
| `python scripts/ghostnote.py cli -- --json version` | Run the headless CLI |
| `python scripts/ghostnote.py app` | Launch the desktop app |
| `python scripts/ghostnote.py translations` | Refresh the UI translation files after changing UI strings |
| `python scripts/ghostnote.py release version` | Print the version the sources carry; `release prepare X.Y.Z` sets a new one and dates the changelog's Unreleased section, never tagging or pushing (`docs/releasing.md`, ADR-0138) |
| `python scripts/ghostnote.py adr` | List the ADRs in `docs/adr/` by number: status and title, read from each file (the folder keeps no index) |

The runner loads MSVC on Windows by itself; do not hand-roll `cmake`/`vcvars` calls.
Build output: `build/dev/` (executables in `build/dev/bin/`). Toolchain setup:
`docs/development.md`.

## Golden rules

1. **One musical model.** Tablature, notation, piano roll and timeline are views of
   `ghostnote_core`. Never store musical data in UI or audio code.
2. **Module boundaries** (declared in `scripts/module_table.py`, enforced by `scripts/verify_architecture.py` and CMake):

   | Module | May use | Never |
   |---|---|---|
   | `src/core` | std | Qt, JUCE |
   | `src/files` | std | Qt, JUCE, FluidSynth, libsndfile |
   | `src/audio` | std, core, files, pffft | Qt, JUCE, FluidSynth, libsndfile, NeuralAmpModelerCore, Eigen, nlohmann-json, r8brain; pffft in its public header |
   | `src/audio/backend_juce` | std, core, files, audio, JUCE | Qt; JUCE in its public header |
   | `src/audio/backend_fluid` | std, core, files, audio, FluidSynth | Qt, JUCE; FluidSynth in its public header |
   | `src/audio/backend_nam` | std, core, files, audio, NeuralAmpModelerCore, Eigen, nlohmann-json, r8brain-free-src | Qt, JUCE, FluidSynth, libsndfile; NeuralAmpModelerCore, Eigen, nlohmann-json, r8brain in its public header |
   | `src/audio/backend_sndfile` | std, core, files, audio, libsndfile, pugixml, yyjson | Qt, JUCE, FluidSynth; libsndfile, pugixml, yyjson in its public header |
   | `src/io` | std, core, files, miniz, pugixml, yyjson | Qt, JUCE |
   | `src/notation` | std, core, files, yyjson | Qt, JUCE |
   | `src/update` | std, core, yyjson | Qt, JUCE, FluidSynth |
   | `src/steps` | std, core, files, io, notation | Qt, JUCE |
   | `src/chat` | std, core, files, io, notation, steps, yyjson | Qt, JUCE |
   | `src/cli` | std, all modules but app | Qt, JUCE, FluidSynth |
   | `src/app` | std, core, files, audio, io, notation, update, steps, chat, Qt | JUCE, FluidSynth |

   A new directory under `src/` needs a row in `scripts/module_table.py`, which declares
   the graph once (ADR-0395); `py scripts/module_table.py write` rewrites this table and
   the `src/` lists of the sanitize, fuzz and callgrind workflows. The guard also checks
   the table against CMake's links.
   A file's name becomes text through `ghostnote::files::utf8()` and text a name
   through `files::pathFromUtf8()`, never `path.string()`, which the guard
   refuses (ADR-0391).
3. **Real-time audio.** Code on the audio thread never allocates, locks, logs, throws
   or does I/O. Talk to it with atomics or lock-free queues.
4. **Everything verifiable headlessly** (ADR-0003). CI has no speakers or screen,
   so every feature gets: a `ghostnote-cli` subcommand with `--json` output, and tests
   (Catch2 unit tests and/or cases driving the CLI, written as data in
   `tests/cli/cases/`, ADR-0213). UI changes must keep
   `app.smoke` passing (QML loads with zero warnings). The smoke test checks
   only what needs the window; the document's behaviour is tested through its
   own interface in `tests/app` (ADR-0181).
5. **Tests first for behaviour.** Add or extend a test that fails, then make it pass.
   Test names are prefixed by module (`core.`, `io.`, `audio.`, `cli.`, `app.`).
   Tests run in parallel, one per core: a test writes only files of its own
   (a name no other test uses, or a `FIXTURES_SETUP` the tests that read it
   require; a `ghostnote-cli` case lists the files it `makes` for others).
6. **Licences.** Never copy code or assets from Guitar Pro, MuseScore or other
   projects unless the licence is compatible *and* recorded in
   `THIRD_PARTY_NOTICES.md`.
   Test corpus files must be self-made or CC0 (`tests/corpus/README.md`).
7. **Record decisions.** A choice that constrains future work (dependency, format,
   threading model) gets an ADR in `docs/adr/`.

## Conventions

- Code, comments, docs and commit messages in English. UI strings are English
  source strings wrapped in `tr()`/`qsTr()`, translated into Spanish in
  `src/app/i18n/` (refresh with `ghostnote.py translations`; ADR-0030).
- Musical vocabulary: use the names in `docs/glossary.md` (e.g. `Measure`, not `Bar`).
- The interface follows `docs/interface.md`: colours and sizes come from
  `Theme.qml`, icons from `Icons.qml`, and every command has a name in a menu.
- C++23 without modules. Allowed: `std::expected`, `std::span`, `std::format`,
  designated initializers. Avoid `std::print` (not yet on the macOS toolchain).
- Naming: types `CamelCase`, functions/variables `camelBack`, private members
  `trailing_`, constants `kName`, namespaces and files `snake_case`.
  Everything lives in `namespace ghostnote::<module>`.
- Every source file starts with `// SPDX-License-Identifier: AGPL-3.0-or-later`.
- Public headers: `src/<module>/include/ghostnote/<module>/*.hpp`; sources in `src/<module>/src/`.
- Do not commit `build/`, downloaded SDKs or generated files.

## Pull requests

- One branch and one pull request per roadmap task, with a test that proves it.
- Commit messages: imperative subject line (`Add rational durations`), a body that
  says why when it is not obvious.
- `windows` and `linux` are the required checks; `macos` runs on every pull
  request but does not hold the merge (ADR-0422).
- **When `main` is red, fix it first.** CI keeps an issue labelled `main-red` open
  while `main` fails (`gh issue list --label main-red`). While it is open, queue
  no merge but the one that fixes `main`: the change that broke it is fixed or
  reverted first.

## Definition of done

`python scripts/ghostnote.py check` passes (in CI; `check --changed` before you
push), new behaviour has tests, docs touched by the change are updated (module
README, `docs/architecture.md`, roadmap checkbox).
