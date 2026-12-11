# Development setup

`python scripts/ghostnote.py doctor` tells you what is missing. Versions in use:

| Tool | Version | Notes |
|---|---|---|
| CMake | 3.28+ | presets v6 |
| Ninja | any recent | generator used by every preset |
| Compiler | MSVC 2022 (17.x), GCC 13+, Clang 17+ | C++23, no modules |
| Qt | 6.12.1 | `QT_ROOT_DIR` = kit folder containing `lib/cmake/Qt6` |
| vcpkg | baseline in `vcpkg.json` | `VCPKG_ROOT` = clone of microsoft/vcpkg |
| Python | 3.11+ | task runner and scripts |
| clang-format | 23.x | formatting is checked in CI |
| clang-cl | 20+ (Windows) | LLVM's; `check` reads the changed files with CI's GCC/Clang warnings (ADR-0423) |

## Windows

```powershell
winget install Microsoft.VisualStudio.2022.BuildTools --override "--wait --passive --add Microsoft.VisualStudio.Workload.VCTools --includeRecommended"
winget install Kitware.CMake Ninja-build.Ninja LLVM.LLVM Python.Python.3.13
git clone https://github.com/microsoft/vcpkg C:\vcpkg; C:\vcpkg\bootstrap-vcpkg.bat -disableMetrics
py -m pip install --user py7zr
py scripts\install_qt.py --version 6.12.1 --outdir C:\Qt
[Environment]::SetEnvironmentVariable('VCPKG_ROOT','C:\vcpkg','User')
[Environment]::SetEnvironmentVariable('QT_ROOT_DIR','C:\Qt\6.12.1\msvc2022_64','User')
```

You do not need a "Developer PowerShell": `scripts/ghostnote.py` finds Visual Studio
with `vswhere` and loads `vcvarsall.bat x64` itself.

MSVC accepts code that CI's GCC and Clang reject, and lacks some of their
warnings (`-Wdouble-promotion`, `-Wshadow`, `-Wsign-conversion`...). So on
Windows `check` also reads the C++ files the branch changes with LLVM's
`clang-cl` (from `LLVM.LLVM` above) and those warnings as errors, without
building; `ghostnote.py clang` runs that step alone (ADR-0423). Without
clang-cl the step is skipped and the warnings are left to CI.

Two optional extras make builds faster and safer:

- **MSVC's English messages**: in the Visual Studio Installer, *Modify* the
  Build Tools, *Language packs*, English (or
  `setup.exe modify --installPath <Build Tools folder> --addProductLang en-US --passive`
  from an elevated prompt). The runner then sets `VSLANG=1033`, cl's
  `/showIncludes` prefix is ASCII, and no header dependency can be lost to a
  console code page (see Troubleshooting).
- **sccache** (`winget install Mozilla.sccache`), with the English messages:
  every new build tree then compiles through it, and worktrees share what they
  compile. A new worktree's first build took 57 s instead of 3 to 5 minutes; a
  change that every dependent misses compiles some 13 % slower (84 s became
  94 to 97 s for a core header). `GHOSTNOTE_COMPILER_CACHE=0` turns it off;
  `ghostnote.py doctor` says whether both are in place. Build through the
  runner: a `cmake --build` without `VSLANG=1033` would store localized
  messages in the shared cache.

## macOS

```sh
xcode-select --install
brew install cmake ninja llvm python
git clone https://github.com/microsoft/vcpkg ~/vcpkg && ~/vcpkg/bootstrap-vcpkg.sh -disableMetrics
python3 -m pip install py7zr
python3 scripts/install_qt.py --version 6.12.1 --outdir ~/Qt
export VCPKG_ROOT=~/vcpkg QT_ROOT_DIR=<path printed by install_qt.py>
```

## Linux (Ubuntu 24.04)

```sh
sudo apt install build-essential g++-14 cmake ninja-build python3-pip \
  libasound2-dev libfreetype-dev libfontconfig1-dev libx11-dev libxrandr-dev \
  libxinerama-dev libxcursor-dev libxcomposite-dev libgl1-mesa-dev libxkbcommon-dev
```

Then vcpkg and Qt as on macOS. Use `CXX=g++-14` (GCC 13 also works).

## Why `scripts/install_qt.py`

Qt 6.12 changed the layout of its online repository; aqtinstall 3.3.0 cannot
read it and the official MaintenanceTool requires an interactive Qt account.
The script downloads the same official archives from `download.qt.io`, checks
their SHA-256 against the digests pinned in `scripts/install_qt.py` and extracts
them to `<outdir>/<version>/<kit>`. CI uses it too.
`--thin x86_64` (or `arm64`) keeps one architecture of the universal macOS kit,
about half its size; CI does that for the runner's (ADR-0134).

## Build trees

| Path | Content |
|---|---|
| `build/dev/` | Debug build (`dev` preset), `bin/` holds every executable |
| `build/release/` | RelWithDebInfo build |
| `build/_downloads/` | Cached third-party downloads (JUCE, the Bravura and Arimo fonts) shared by build trees |
| `build/downloads/` | Files `ghostnote.py package` downloads and checks once: the included SoundFont and its licence (ADR-0069), the included guitar SFZ instrument with its samples and licence (ADR-0072) |
| `build/package/` | `ghostnote.py package` output: the install tree (`stage/`), the packages and installers with their SHA-256, and what the installers' smoke tests unpacked (`msi/`, `Ghostnote.AppDir/`) |

The first configure downloads JUCE (~25 MB), builds JUCE's helper tool and
builds the vcpkg packages; later builds are incremental.

## Several checkouts on one machine

Whole test suites run one at a time on a machine: `ghostnote.py test` without
`-R`, and the `check` and `ci` gates, wait for a suite another worktree is
running ("waiting for the test suite running on this machine"). Side by side,
each would run two to four times slower and time out tests that pass alone.
The slot is a lock on `ghostnote-test-suite.lock` in the repository's git
directory, freed when its holder exits however it exits. Runs narrowed with
`-R` never wait; `GHOSTNOTE_SUITE_SLOT=0` turns the slot off.

## Troubleshooting

- **`MSVC not found`**: install the Build Tools workload above.
- **Windows Installer error 1618 while installing**: another installation is
  running (often a driver installer). Let it finish or reboot, then retry.
- **`Qt6Config.cmake` not found**: `QT_ROOT_DIR` must point at the kit folder
  (`.../6.12.1/msvc2022_64`), not at `C:\Qt`.
- **A test crashes after a header changed (Windows)**: with MSVC's English
  messages installed (above) this cannot happen. Under a non-English
  MSVC, Ninja records header dependencies only when cl prints its
  `/showIncludes` lines in the code page the build tree was generated under. It
  prints them in the console's code page at the moment it starts, and that
  changes under it: a tree generated from `cmd` and built from a UTF-8
  terminal loses them all. Within one build, vcpkg's applocal step switches the
  console to UTF-8 for a few milliseconds after each link, and a cl started
  then loses them too (a few objects per full build, at random). An object
  with no dependencies is not compiled again when its headers change, and a
  class that grew a member then corrupts the heap. The task runner uses the
  OEM code page, regenerates a tree written for another one, and before every
  build deletes the project's objects that have no dependencies, so that they
  are compiled again: go through it. After calling `cmake --build` directly,
  list those objects with `ninja -C build/dev -t deps | findstr "#deps 0"` and
  delete the ones of `src/` and `tests/` sources.
