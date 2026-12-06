# 0296. Supported systems for Ghostnote 1.0

- Status: Accepted
- Date: 2026-12-06

## Context

`docs/SCOPE.md` and `README.md` say Ghostnote runs on "Windows, macOS and
Linux" without naming which versions or distributions (`docs/lab-study.md`,
LAB-9). Before checking the packages on the systems players run (LAB-8, LAB-9,
LAB-10), Ghostnote 1.0 must name the oldest systems and processors it is
offered for (`docs/roadmap.md`, `docs/lab-study.md` section 10).

Processor architectures are decided in ADR-0285: `x86_64` on all three systems,
and a native `arm64` build for Apple Silicon tried weekly by
`.github/workflows/apple-silicon.yml` until GitHub's arm64 macOS runners take
jobs reliably (Intel `x86_64` disk images run through Rosetta 2 meanwhile).
Windows on ARM and Linux on arm64 are not built or offered.

What operating systems the packages actually run on is fixed by Qt 6.12.1's
prebuilt kits (`scripts/install_qt.py`), the toolchains and runners that build
Ghostnote (`.github/workflows/ci.yml`, `.github/workflows/package.yml`,
`.github/actions/toolchain/action.yml`), and what the packages leave to the
host system (`CMakeLists.txt`, `cmake/GhostnotePackaging.cmake`,
`src/app/CMakeLists.txt`, ADR-0048, ADR-0065, ADR-0145):

- **Windows.** CI and packaging build on `windows-2022` with MSVC 2022 (19.44,
  vcpkg's `x64-windows` triplet) against Qt 6.12.1's `win64_msvc2022_64`
  prebuilt kit. Qt 6.12 supports Windows 10 (version 1809 or later, `x86_64`)
  and Windows 11 (`x86_64`), and is the last Qt release to support Windows 10.
  `cmake/GhostnotePackaging.cmake` (`InstallRequiredSystemLibraries`) ships
  the MSVC 2022 runtime DLLs (`msvcp140*.dll`, `vcruntime140*.dll`,
  `concrt140.dll`) next to the executables and leaves the Universal CRT to
  Windows 10 and later (ADR-0048). `src/app/CMakeLists.txt` runs `windeployqt`
  with `--no-system-d3d-compiler`, relying on `d3dcompiler_47.dll` in Windows
  10 and later for Direct3D 11 (ADR-0145). `CMakeLists.txt` sets no higher
  `_WIN32_WINNT` or `WINVER` floor; `src/cli/ghostnote-cli.manifest` requests
  `<activeCodePage>UTF-8</activeCodePage>`, which Windows honours from
  Windows 10 version 1903 (build 18362) onward (earlier builds ignore it and
  keep the system ANSI code page).
- **macOS.** CI and packaging build on `macos-15-intel` (macOS 15.7.9, Xcode
  16.4 / AppleClang 17, vcpkg's `x64-osx` triplet), and `apple-silicon.yml`
  targets `macos-15` (`arm64-osx`), using Qt 6.12.1's universal `clang_64` kit
  thinned to the runner's architecture (`install_qt.py --thin`, ADR-0134).
  Qt 6.12.1 defines `QT_SUPPORTED_MIN_MACOS_VERSION` as `14.4` (requiring Xcode
  16 / macOS 15 SDK or higher). However, `CMakeLists.txt`, `CMakePresets.json`
  (which uses vcpkg's toolchain rather than `qt.toolchain.cmake`), vcpkg's
  `x64-osx` and `arm64-osx` triplets, and `src/app/Info.plist.in`
  (`LSMinimumSystemVersion` unset) do not set `CMAKE_OSX_DEPLOYMENT_TARGET`.
  With it unset, Apple Clang and vcpkg target the build runner's macOS
  version (macOS 15), not 14.4. GitHub also no longer offers `macos-14`
  runners (ADR-0285), leaving no runner to build or smoke-test macOS 14.
- **Linux.** `scripts/install_qt.py` downloads Qt 6.12.1's `linux_gcc_64`
  prebuilt kit (`qt.qt6.6121.linux_gcc_64`), whose repository metadata lists
  archives built on RHEL 9.6 (`Linux-RHEL_9_6-GCC-Linux-RHEL_9_6-X86_64.7z`)
  and whose Linux documentation gives a glibc 2.34+ requirement for Qt 6.10+
  (alongside a separate note citing Ubuntu 24.04 / glibc 2.39). However,
  Ghostnote's `ci.yml` and `package.yml` compile Ghostnote and its static vcpkg
  dependencies (`x64-linux`) directly on `ubuntu-24.04` with `g++-14` (GCC
  14.2, `.github/actions/toolchain/action.yml`), because Ghostnote requires
  C++23 (`std::expected`, `std::format`, `std::to_underlying`; GCC 13+ in
  `CONTRIBUTING.md`) which Ubuntu 22.04's and RHEL 9.6's default GCC 11
  toolchains lack, and CI keeps to Ubuntu's archive only (ADR-0134). Neither
  the tarball nor the AppImage (`type2-runtime` `20251108`, ADR-0065) bundles
  `libc.so.6`, `libstdc++.so.6`, `libgcc_s.so.1`, or system libraries (X11/XCB,
  Wayland, OpenGL/EGL, Fontconfig, FreeType, `libxkbcommon`, ALSA); deployment
  bundles only Qt 6.12.1's shared libraries, plugins (`xcb`, `wayland`,
  `offscreen`) and ICU 73 (`libicudata.so.73`, `libicui18n.so.73`,
  `libicuuc.so.73`). As a result, Ghostnote's binaries built on Ubuntu 24.04
  require glibc 2.39 and GCC 14's `libstdc++`, and are expected not to start on
  systems with an older C library such as Ubuntu 22.04 (glibc 2.35), Debian 12
  (glibc 2.36) or RHEL 9.6 (glibc 2.34) (`docs/lab-study.md`, LAB-9).

## Decision

For Ghostnote 1.0, the systems and oldest distributions offered are:

- **Windows:** **Windows 10 (version 1809 or later, `x86_64`; version 1903 or
  later for UTF-8 command-line paths in `ghostnote-cli`)** and **Windows 11
  (`x86_64`)**, as an MSI installer and a portable ZIP archive (ADR-0048,
  ADR-0065). Windows on ARM is not offered.
- **macOS:** **macOS 15 (Sequoia) or later**, as an Intel (`x86_64`) disk image
  today (which Apple Silicon runs through Rosetta 2), and natively for Apple
  Silicon (`arm64`) once `apple-silicon.yml` passes reliably and promotes to
  `ci.yml` and `package.yml` (ADR-0285). macOS 14 and earlier are not offered.
- **Linux:** **`x86_64` distributions with glibc 2.39 or newer, a matching
  `libstdc++` (GCC 14 ABI) and the system desktop and audio libraries (X11/XCB
  or Wayland, OpenGL/EGL, Fontconfig, FreeType, `libxkbcommon`, ALSA)** —
  making **Ubuntu 24.04 LTS** the oldest Ubuntu LTS offered, alongside
  contemporary distributions at or above glibc 2.39 (such as Debian 13, Fedora
  40+, RHEL 10.0 and openSUSE 16.0). Offered as an AppImage and a tarball
  (ADR-0048, ADR-0065). Ubuntu 22.04, Debian 12, RHEL 9.x and Linux on arm64
  are not offered for 1.0.
- **Processor architectures:** `x86_64` across Windows, macOS and Linux, plus
  Apple Silicon (`arm64`) on macOS per ADR-0285.
- **LAB-9 container checks on Linux:** Because `package.yml` builds on
  `ubuntu-24.04` (glibc 2.39), the container checks on the Linux runner
  (`docs/roadmap.md`, LAB-9) start both the tarball and the AppImage in:
  1. a clean **Ubuntu 24.04** container carrying only baseline runtime packages
     (no development headers, `g++-14`, or Qt kit from the build runner); and
  2. a clean container of a second, non-Ubuntu distribution at the glibc 2.39+
     floor (such as Fedora 40+ or Debian 13) to catch distribution-specific
     library or path assumptions.
- **To decide again:**
  - When GitHub moves macOS runners to `macos-26` (or when `macos-15-intel`
    retires in fall 2027, ADR-0285), set `CMAKE_OSX_DEPLOYMENT_TARGET` and
    `VCPKG_OSX_DEPLOYMENT_TARGET` to `15.0` explicitly if macOS 15 is to stay
    supported; lowering to Qt 6.12's 14.4 floor would also require setting both
    to `14.4` and verifying on macOS 14 outside GitHub Actions.
  - If support for older Linux LTS distributions (Ubuntu 22.04 / glibc 2.35,
    Debian 12 / glibc 2.36, RHEL 9.6 / glibc 2.34, matching Qt 6.12.1's
    `RHEL_9_6` kit) is wanted later, `package.yml` must build inside a
    matching older container with a C++23 compiler whose runtime stays
    compatible, and add that distribution's container to LAB-9.

## Consequences

- `docs/SCOPE.md` names the offered systems and processors instead of bare
  "Windows, macOS and Linux", pointing to ADR-0285 and ADR-0296.
- LAB-8 checks MSI install, launch, upgrade and uninstall on `windows-2022`;
  clean Windows 10 virtual machines remain left out before 1.0
  (`docs/lab-study.md`, section 9).
- LAB-9 checks Linux packages against the glibc 2.39+ baseline in clean
  containers without attempting to run Ubuntu 24.04 binaries on older glibc
  2.34–2.36 distributions.
- Users on Ubuntu 22.04, Debian 12, RHEL 9 or macOS 14 cannot run the 1.0
  packages directly and must build from source (`docs/development.md`) unless a
  later decision lowers the build targets.
- Qt 6.12 is the last Qt version supporting Windows 10; upgrading Qt after 1.0
  will drop Windows 10 support.
