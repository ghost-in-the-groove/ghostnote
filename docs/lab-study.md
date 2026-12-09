# Lab study: Ghostnote checked on machines like the players'

Date: 2026-12-02. The owner brought an outside study, in Spanish, of an
automated lab to test and measure Ghostnote's packages on other machines
("Ghostnote: laboratorio automatizado de pruebas y distribución", its second
revision, nine files), and asked whether it belonged in the roadmap as a
milestone of its own, with tools such as the gem5 simulator. This file keeps
what of it applies to Ghostnote, each of its findings read again against the
code. It gives the roadmap its section "The lab" (`docs/roadmap.md`) and the
scope two lines (`docs/SCOPE.md`, "Platforms" and "Not in 1.0").

## 1. Method and limits

- The outside study read the repository at `c871dd1` (2026-12-02, 10:38) and
  its packaging again at `09993fa` (12:49). It reproduced three faults of
  `scripts/usage.py` with fake processes, and built, ran and measured
  nothing of Ghostnote.
- This file read each of its findings again against `main` at `5ff5ad2`, by
  reading the code: nothing was built, run or measured here either. Every
  `file:line` is at `5ff5ad2`.
- What is said of other projects (Apple, GitHub, Clang, Valgrind, gem5) comes
  from their own pages (section 11) and is to be checked again before
  Ghostnote depends on it.
- The outside study is not kept in the repository: it is in Spanish, tied to
  two snapshots, and most of its 177 KB is a catalogue of tools. What of it
  is left out, and why, is in section 9.

## 2. Conclusion

1. **A lab, built small, out of what exists.** The scripts, CTest and GitHub
   Actions already build, test, package and measure Ghostnote on three
   systems. The lab adds checks to them. A queue, a service, a fleet of
   machines or a simulator come only when a need shows, each with the
   problem it solves named first. The packages never need the lab, and the
   lab never needs an agent.
2. **The measuring tool first.** Every "as light as" of the roadmap is
   measured with `scripts/usage.py`, and three of its faults the outside
   study found still stand: a failed run hidden behind good ones, no
   deadline on Linux and macOS, the macOS package not found (LAB-1 to
   LAB-3). Until they are fixed its figures can be wrong without saying so.
3. **The packages as a person gets them.** CI unpacks the MSI instead of
   installing it, runs the Linux packages only on the system that built
   them, and builds macOS for Intel only, which Apple Silicon runs through
   Rosetta 2 while Apple keeps it (LAB-8 to LAB-10).
4. **The audio thread checked, not only promised.** The rule that the audio
   thread never allocates, locks, logs, throws or does I/O
   (`CONTRIBUTING.md`, rule 3) is held by review alone, and no block is timed
   against its budget (LAB-12). RealtimeSanitizer and a timing of each block
   check it before the effects and the rigs make that thread far busier.
5. **Costs counted, not timed, on each pull request.** Shared runners are too
   noisy to time (`docs/performance.md`), so the roadmap's limits are
   measured by hand, on one machine, when a task is done. The instructions
   Callgrind counts repeat from one run to the next on any runner, and can
   hold the costs of the command line as the tests already hold its reply
   bytes (ADR-0234; section 6).
6. **gem5 is not adopted.** It has no supported way to run Windows or macOS,
   models no graphics for Qt Quick, runs its detailed processor models
   thousands of times slower than the processor, and has no calibrated
   model of the processors players own (section 7). What it would bring, a
   cost that repeats exactly and a model of the caches, comes from Callgrind
   and Cachegrind at a fraction of the price.
7. **Agents use the lab as people do**, through `ghostnote-cli --json`, the
   scripts and GitHub; never deciding whether a check passed, never changing
   a limit to let a change through, never driving a sequence being timed. A
   server of the lab's own over MCP is not needed while those suffice, and is
   unrelated to the chat's (`docs/chat-study.md`; section 8).

## 3. Findings

Fifteen findings, LAB-1 to LAB-15. The first three are the outside study's
reproductions, still in the code; the rest are its observations, read again
here, and two of them (LAB-11, LAB-12) were narrowed by that reading.

**LAB-1. A failed run hidden behind good ones.** `run_scenarios` stops a
scenario at its first run that fails (`scripts/usage.py:573-576`) but marks
it `failed` only when no run passed (`:580-581`): a scenario whose third run
crashed is reported with the medians of the first two, as if `--runs 2` had
been asked, and `usage` exits 0 (`:1057`). Wanted: every run kept, the runs
asked for, done and failed with the reason, and a scenario with one failed
run failed.

**LAB-2. No deadline on Linux and macOS.** `measure` waits with
`os.wait4(pid, 0)` (`scripts/usage.py:301`), which blocks until the process
ends. Its `timeout`, 900 s by default, is only used there while waiting for
the app's `hold:` line (`:264`), so a run that hangs holds the measurement
until CI's job limit cuts it, without saying which scenario hung. On Windows
the process is killed after the timeout (`:289-293`), but not the processes
it started. The outside study saw a process sleeping 250 ms outlive a
timeout of 20 ms on Linux. Wanted: a deadline on every system that stops the
process and everything it started, and a run that timed out told apart from
one that failed.

**LAB-3. The macOS package not measured.** `ghostnote.py usage` measures
`build/package/stage/bin` (`scripts/ghostnote.py:476-489`), which the macOS
package does not have: its programs are in `ghostnote.app/Contents/MacOS`,
where the package's smoke test already looks for them (`:643`). `usage.py`
also expects `ghostnote` beside `ghostnote-cli` in one folder
(`scripts/usage.py:821-822`). Wanted: the programs found where each package
installs them, in one place that the smoke test and the measurement share.

**LAB-4. Counters named alike that measure different things.** `private_mib`
is the committed private bytes on Windows (`PrivateUsage`,
`scripts/usage.py:183`) and the resident anonymous memory on Linux
(`RssAnon`, `:203`), and a Linux process without `RssAnon` reads as 0 MiB.
On macOS nothing is sampled while the process runs (`process_counters`
returns `None`) and the peak is the resident set. The processor's share
counts one core as 100 %, which the report does not say. Wanted: each
counter named for what it measures and where it comes from; one a system
does not give left empty with the reason, never 0; comparisons made within
one system.

**LAB-5. The tests' parallelism fixed by the runner.** `ghostnote.py test`
passes `--parallel` with the machine's core count
(`scripts/ghostnote.py:377`), which wins over `CTEST_PARALLEL_LEVEL: 4` in
`.github/workflows/sanitize.yml:38`. No effect today: the Linux runners of a
public repository have four cores. It matters once a check asks for fewer
on a larger machine. Wanted: the level taken from `CTEST_PARALLEL_LEVEL`
when it is set.

**LAB-6. The measuring tool's own logic untested.** `scripts/test_usage.py`
tests how the app's lines are read, how marks are merged and the counters of
a live process, but not `measure` or `run_scenarios`: neither a run that
fails, nor one that hangs, nor an output cut short. Wanted: those cases
tested with small fake programs, as the outside study reproduced them.

**LAB-7. An empty measurement passes.** `--only` with a text no scenario
holds leaves none, and `usage` prints an empty table and exits 0
(`scripts/usage.py:1033-1034`, `:1057`). Wanted: running no scenario is a
failure.

**LAB-8. The MSI never installed.** The package's check unpacks the MSI with
an administrative install (`msiexec /a`, `scripts/ghostnote.py:699`;
ADR-0065): its files, nothing registered. A normal install, its Start menu
entry, an upgrade over the version before (the upgrade code is fixed so that
it replaces it, ADR-0065) and the uninstall are never run. Wanted: on the
Windows runner, the MSI installed, the app started from where it installed,
the version before upgraded with the player's settings kept, and the whole
removed.

**LAB-9. Linux packages run only where they were built.** The tarball and the
AppImage are built and smoke-tested on Ubuntu 24.04
(`.github/workflows/package.yml`), whose C library is 2.39. Programs built
against it are expected not to start on systems with an older one, such as
Ubuntu 22.04 (2.35) or Debian 12 (2.36); not checked here. `docs/SCOPE.md`
says "Linux" without naming which. Wanted: the distributions offered named,
and each package started on the oldest of them, in a container on the Linux
runner.

**LAB-10. macOS for Intel only.** CI and the packages build macOS on
`macos-15-intel` with the `x64-osx` triplet (`.github/workflows/ci.yml`,
`package.yml`, `.github/actions/toolchain/action.yml:102`), so on Apple
Silicon the app runs through Rosetta 2. Apple says macOS 27 is the last
release with full Rosetta 2 support, and GitHub stops offering Intel macOS
runners when its macOS 15 image retires, in fall 2027. Wanted: a decision in
an ADR, either a native build for Apple Silicon (built, packaged and
smoke-tested on an arm64 runner, as a universal binary or a package of its
own) or Intel only, with the date it stops working said.

**LAB-11. The graphics the checks see are not a person's.** The smoke tests
of Windows and Linux run Qt's `offscreen` platform
(`scripts/ghostnote.py:648`, `:742`), macOS its Cocoa one, and the backend
Qt Quick chose (Direct3D 11, Metal, OpenGL or Vulkan) is written nowhere. A
package that cannot draw on a person's machine is not caught. Wanted: the
backend written in the smoke test's output and in `usage`'s report, and the
smoke test run once on a real backend where the runner gives one (Direct3D
on Windows, OpenGL through Mesa under a virtual display on Linux).
Narrowed: the outside study asked for physical GPUs and drivers; that waits
for machines (section 9).

**LAB-12. The audio thread's rule held by review only.** Nothing fails when
`Player::render` (`src/audio/src/player.cpp:498`), which the device's
callback calls (`src/audio/backend_juce/src/system_audio.cpp:118`),
allocates or locks, in Ghostnote's code or in FluidSynth's; and no block is
timed against its budget, its frames over the sample rate (2.67 ms for 128
frames at 48 kHz). The offline render goes through other code
(`OfflineRenderer`, `src/audio/src/offline_renderer.cpp`), so it does not
stand for playback here. Wanted: `Player::render` run by a test with no
device under RealtimeSanitizer, and each block timed while playing.
Narrowed: the outside study's calibration of the audio device and its
search for the smallest buffer are not taken up; nothing measured asks for
them.

**LAB-13. No check of cost on pull requests.** The benchmarks never run in CI
because shared runners are too noisy to compare timings
(`docs/performance.md`, "Running"), and the roadmap's limits ("as light as
the score", "a read under 5 ms") are measured by hand when a task is done. A
pull request that doubles the work of an import passes CI. Wanted: a cost
that repeats on any runner, counted on each pull request (section 6).

**LAB-14. Damaged files tried at random, not guided.** The importers have
tests on damaged and cut files (`tests/io/`), and the text tablature reader a
fuzz test that damages the corpus at random (ADR-0209). No fuzzer guided by
coverage reads the binary formats (Guitar Pro 3 to 5, GPX, MIDI), where a
crafted file reaches the most code. Wanted after 1.0: libFuzzer targets for
those readers, each crash kept as a case of the corpus.

**LAB-15. No ThreadSanitizer.** The `sanitize` job runs AddressSanitizer and
UndefinedBehaviorSanitizer (ADR-0105). The worker pool, the layout and
sequencing jobs and the hand-over of a new player between threads are not
checked for data races. Wanted after 1.0: the tests without a window under
ThreadSanitizer, in a job of their own.

Already done, of what the outside study proposes: a key timed to the frame
that shows it, memory over cycles of open and close, wake-ups while idle,
the start split moment by moment, cold and warm (`docs/resource-study/`,
DESIGN-4 to DESIGN-6, START-2, START-5); every control named and reached by
the keyboard, held by `app.smoke` (ADR-0235); releases drafted with the
packages' SHA-256 and published by hand (ADR-0138); the packages checked
with Qt's kit taken off the path (`_without_qt_on_path`).

## 4. The lab, as Ghostnote needs it

**One runner, grown in place.** `scripts/usage.py` and `scripts/ghostnote.py`
grow; no framework is added. Scenarios become data, as the command line's
cases are (ADR-0213), once there are more than a handful of them.

**What a result holds.** Its state: passed, failed, timed out, skipped with
the reason, inconclusive (too few samples, or a reference that is not
comparable), or a failure of the lab itself (a machine, a device, the
runner), which says nothing about Ghostnote. Every run, not only the
medians. And what was measured, so that two results are compared only when
they measured the same thing:

- the commit, the package and its SHA-256, the build's preset;
- the system and its version, the processor, the memory;
- the graphics backend Qt chose, the screen's scale and the window's size;
- the audio device, and the sample rate and block size it gave, not those
  asked for;
- the song and its hash, the sound bank and the sounds chosen.

A figure the system does not give is empty, with the reason; never 0.

**When each check runs.**

| When | What | Where |
|---|---|---|
| Each pull request | the tests, the command line's cases, the instruction counts, the audio thread under RealtimeSanitizer | CI's runners |
| Each night on `main` | the packages built and smoke-tested, and the macOS build and tests (ADR-0402) | CI's runners |
| Before a release | each package installed, upgraded, started and removed on the systems named; the whole app measured | CI's runners, the reference machine |
| By hand, when a task asks | `ghostnote.py usage` and `bench`, before and after | the reference machine (`docs/performance.md`) |

**Time is measured on one machine.** `docs/performance.md`'s rules stand: the
same machine, old and new builds run alternately, a difference smaller than
the spread taken as noise. The runners count, they do not time.

## 5. The packages as a person gets them

| Package | What CI does today | What a person does | Added |
|---|---|---|---|
| Windows MSI | unpacks it (`msiexec /a`) and runs the app's and the CLI's checks on its files | installs it, starts it from the Start menu, upgrades it, removes it | install, start, upgrade over the version before with the settings kept, uninstall (LAB-8) |
| Windows ZIP | runs the checks on the install tree | unzips it anywhere and starts it | nothing more |
| macOS disk image | runs the checks on the bundle, Cocoa platform | copies the app to Applications and starts it, on Intel or Apple Silicon | a native build if the ADR asks for it (LAB-10) |
| Linux tarball, AppImage | runs the checks on Ubuntu 24.04, `offscreen`, the AppImage unpacked in place | starts it on their distribution | the oldest distributions named, in containers (LAB-9) |

What every package is to be held to, of the outside study's twelve criteria,
the ones that apply now:

1. Its identity recorded with its results: version, system, processor,
   SHA-256.
2. It runs with no build tree and no Qt kit on the path (done).
3. It installs, starts and goes away as its format does on that system.
4. An upgrade opens the player's songs and keeps their settings.
5. It runs natively on each processor it is offered for.
6. The graphics backend it got is written down.
7. With no audio output, it starts, says so and lets another be chosen; the
   song is never lost.
8. It needs no lab, agent or simulator to start or to do what it offers.

The other four (memory that adapts to the machine, calibrated audio, figures
compared only when equivalent, the cost of measuring inside the app) are
either not built or already rules of `docs/performance.md` and ADR-0214.

## 6. Counting instructions on each pull request

**What Callgrind gives.** Callgrind, part of Valgrind, runs a program on a
synthetic processor and counts the instructions each function executes. The
same build given the same input counts nearly the same on any Linux machine
of the same architecture, so a shared runner gives what a quiet machine
does. It runs the program tens of times slower, so the workloads are small:
seconds each. SQLite measures its processor use this way, with Cachegrind,
and finds the counts repeat to seven significant digits where timings do
not.

**The workloads.** A release build of `ghostnote-cli` for Linux, which CI
does not make today (Linux CI builds `dev`, ADR-0134): its own job, compiled
through ccache. Over the self-made corpus and a generated song: importing
each format, `render --svg` of a few pages, `sequence`, `render-audio` of a
few measures with the built-in synthesizer and with the SoundFont, an `edit`
that transposes, `read` and `find`.

**The limits.** As the reply bytes are held (ADR-0234): the counts in a
reviewed file, a rise beyond a margin failing with the functions that rose,
the file raised with `--record`, and the commit that raises it saying why.

**What the counts do not see.** Time spent waiting for memory, the disk or
other threads; how well the work spreads over cores; the window, which runs
on no Linux runner with a GPU. Cachegrind's model of the caches
(`--cache-sim=yes`) covers part of the first. The worker pool's threads are
counted together, so a workload whose count moves between two runs of the
same build is not held until it stops moving. Valgrind runs on Linux only
among the three systems, which is enough for code shared by all three. The
timings on the reference machine still decide whether a task keeps to its
limits; the counts catch what a pull request changed between two of them.

## 7. gem5

**What it is.** A simulator of processors and memory, run in two ways: one
program with its system calls emulated (SE), or a whole system booting a
Linux kernel on modelled hardware (FS). Its detailed models (O3CPU) are out
of order cores whose sizes and latencies are parameters.

**Why the lab does not use it.**

1. **Not Ghostnote's systems.** Its documented full systems boot Linux; there
   is no supported way to run Windows 11 or macOS. In SE it runs
   `ghostnote-cli` for Linux, never the window.
2. **No graphics.** Its GPU models are AMD's, for compute; nothing models
   what Qt Quick draws with.
3. **Too slow.** Its detailed models run thousands of times slower than the
   processor: a second of the command line takes hours.
4. **No players' processors.** An O3 core given an Intel N100's sizes is not
   an N100; matching a model to a real processor is a research project of
   measuring, fitting and validating, and no calibrated model of the
   processors players own is published.
5. **A model's time.** Cycles divided by a frequency are the model's time,
   not a person's: whether a block of audio meets its deadline depends on a
   real device and its driver.

**When it would be used.** For a question about the processor itself that a
measurement on a real machine cannot answer: whether a layout structure
keeps its advantage with a smaller cache, or whether parallel import fights
for memory bandwidth. A region of the command line on Linux, in SE, with the
model stated and named by its parameters, never by a product's name; never
a check of a release. No such question is open today.

**What replaces what it would bring.** Callgrind for a cost that repeats
exactly, Cachegrind for a simple model of the caches, and `perf stat` on a
real machine for the misses and stalls a real processor has.

## 8. Agents

- **Enough already.** `ghostnote-cli --json` (ADR-0230 to ADR-0234), the
  scripts, and GitHub's command line or its MCP server to read runs and logs
  and start workflows. Whatever an agent runs, a person can run the same way
  with no agent.
- **Rules.** An agent never decides whether a check passed: the checks do. It
  never drops a failed run, nor raises a limit to let a change through; a
  limit changes in a reviewed commit that says why, as ADR-0234's do. A
  sequence being timed never waits on a model. Results reach an agent
  bounded and paged, as the command line's replies do.
- **A server of the lab's own over MCP** (start a run, read it, compare two,
  cancel one) only once machines are shared and coordinating them costs
  more than the scripts do. It would serve the lab's runs, not the open song
  as the chat's tools do (`docs/chat-study.md`).

## 9. Left out, and why

- **A queue, a service of the lab's own, a fleet of machines.** Nothing is
  shared yet; the scripts and CI are enough.
- **Virtual machines with profiles of resources** (two processors and 4 GiB,
  four and 8 GiB...). A profile is not a person's processor: four virtual
  processors stand for that guest on that host, not for any machine with
  four cores. Containers for Linux distributions and `usage` under limits of
  memory answer the questions before 1.0; virtual machines from clean images
  (QEMU and libvirt, Hyper-V, Tart or UTM on a Mac) after it, when a need
  shows.
- **Physical machines** chosen by what they add (another processor maker, an
  integrated GPU, a USB audio interface), after 1.0, each one recording its
  GPU, driver and audio device.
- **gem5** (section 7).
- **Squish, Appium and their MCP servers.** `app.smoke` and the tests of
  `tests/app` cover the window (ADR-0181); an outside driver only if a
  stable suite needs one.
- **openQA, labgrid, Packer, Ansible**: for fleets.
- **Energy** (Linux powercap, an external meter): no question asks for it.
- **Memory that adapts to the machine, detection of the processor with
  paths of SIMD to choose from, calibration of the audio device.** The
  outside study itself makes them conditional; no measurement asks for
  them.
- **Combinatorial matrices** (NIST's ACTS, pairwise coverage): the matrix is
  three systems.
- **Perfetto or Tracy.** WPR on Windows, `perf` on Linux, `xctrace` on macOS
  and the QML Profiler come first, when a question needs a trace.

## 10. Order

1. The measuring tool (LAB-1 to LAB-7), before more is measured with it.
2. The systems and processors offered, in an ADR (LAB-9, LAB-10), before the
   packages are checked on them.
3. The instruction counts (LAB-13), before the piano roll and the effects
   are built, so that each is held to them from its first pull request.
4. The audio thread (LAB-12), before the first effect.
5. The packages as a person gets them (LAB-8 to LAB-11), before 1.0.
6. After 1.0, by need: ThreadSanitizer, fuzzing, limits of memory, machines.

## 11. Sources

The outside study: "Ghostnote: laboratorio automatizado de pruebas y
distribución", revision v2, 2026-12-02, nine files (decisions and scope,
the project's state, architecture and environments, scenarios and
measurement, interface and diagnosis, distribution and releases, agents and
MCP, plan and costs, sources), its findings pinned to `c871dd1` and
`09993fa`.

Platforms:

- Apple, upcoming changes to Rosetta:
  https://developer.apple.com/news/?id=w5ngl9k2
- GitHub, the last Intel macOS runner image:
  https://github.blog/changelog/2025-09-19-github-actions-macos-13-runner-image-is-closing-down/
- GitHub, security of self-hosted runners:
  https://docs.github.com/en/actions/reference/security/secure-use
- Qt Quick's scene graph and its graphics backends:
  https://doc.qt.io/qt-6/qtquick-visualcanvas-scenegraph-renderer.html

Checks:

- RealtimeSanitizer: https://clang.llvm.org/docs/RealtimeSanitizer.html
- ThreadSanitizer: https://clang.llvm.org/docs/ThreadSanitizer.html
- libFuzzer: https://llvm.org/docs/LibFuzzer.html
- Callgrind: https://valgrind.org/docs/manual/cl-manual.html
- Cachegrind: https://valgrind.org/docs/manual/cg-manual.html
- SQLite, measuring and reducing its processor use:
  https://sqlite.org/cpu.html
- CTest: https://cmake.org/cmake/help/latest/manual/ctest.1.html

Limits of resources:

- Linux control groups v2: https://docs.kernel.org/admin-guide/cgroup-v2.html
- Windows job objects:
  https://learn.microsoft.com/en-us/windows/win32/api/winnt/ns-winnt-jobobject_extended_limit_information

gem5:

- Full system on x86:
  https://www.gem5.org/documentation/gem5-stdlib/x86-full-system-tutorial
- Kernels and disks supported:
  https://www.gem5.org/documentation/general_docs/fullsystem/supported_disks_and_kernels
- The O3 processor model:
  https://www.gem5.org/documentation/general_docs/cpu_models/O3CPU
- GPU models: https://www.gem5.org/documentation/general_docs/gpu_models/gpufs
- Validating a simulator against real processors, "Semi-automatic Validation
  of Cycle-Accurate Simulators":
  https://upcommons.upc.edu/server/api/core/bitstreams/78484793-2e1d-47db-91e6-5b34e881ac4f/content
