#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Ghostnote task runner - the single entry point for developers and CI.

    python scripts/ghostnote.py doctor               check the toolchain
    python scripts/ghostnote.py build [--preset P]   configure if needed, then build
    python scripts/ghostnote.py test  [--preset P] [-R REGEX] [--no-build]
    python scripts/ghostnote.py check                fast gate: format, guard, overlays, build, benchmarks built, tests
    python scripts/ghostnote.py bench [-- ARGS]      benchmarks in the release preset
    python scripts/ghostnote.py usage [-- ARGS]      pack, then measure the app and CLI under heavy use
    python scripts/ghostnote.py format [--check]     clang-format every C++ source
    python scripts/ghostnote.py guard                module-boundary check
    python scripts/ghostnote.py overlays             overlay port version-drift check
    python scripts/ghostnote.py tidy [FILES...]      clang-tidy (default: changed .cpp files)
    python scripts/ghostnote.py cli -- ARGS...       run the built ghostnote-cli
    python scripts/ghostnote.py app [-- ARGS...]     run the built desktop app
    python scripts/ghostnote.py translations         refresh the UI translation files (lupdate)
    python scripts/ghostnote.py release version|notes|prepare   versions and the changelog
    python scripts/ghostnote.py ci                  what CI runs (fresh configure)

On Windows the MSVC developer environment is loaded automatically (vswhere +
vcvarsall.bat), and VCPKG_ROOT / QT_ROOT_DIR are read from the user
environment when the current shell was started before they were set.
Output is kept short: commands are echoed, tool output is shown as-is.
"""

from __future__ import annotations

import argparse
import concurrent.futures
import contextlib
import datetime
import functools
import hashlib
import json
import os
import platform
import re
import shutil
import subprocess
import sys
import tempfile
import time
import urllib.parse
import urllib.request
from collections.abc import Iterable, Iterator, Mapping, Sequence
from pathlib import Path

import module_table
import package_identity
import usage

ROOT = Path(__file__).resolve().parent.parent
IS_WINDOWS = platform.system() == "Windows"
IS_MAC = platform.system() == "Darwin"
EXE = ".exe" if IS_WINDOWS else ""
CPP_DIRS = ("src", "tests")
CPP_SUFFIXES = {".cpp", ".hpp", ".h", ".cc", ".mm"}
CLANG_FORMAT_MAJOR = 23
MIN_CMAKE = (3, 28)
DEFAULT_PRESET = "dev"


def log(message: str) -> None:
    print(f"[ghostnote] {message}", flush=True)


# --------------------------------------------------------------------------- environment


def _user_env_var(name: str) -> str | None:
    value = os.environ.get(name)
    if value:
        return value
    if IS_WINDOWS:
        import winreg

        try:
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER, "Environment") as key:
                raw, _ = winreg.QueryValueEx(key, name)
                return os.path.expandvars(str(raw))
        except OSError:
            return None
    return None


def _registry_path_entries() -> list[str]:
    """Machine + user PATH from the registry (tools installed after this shell started)."""
    import winreg

    entries: list[str] = []
    for hive, subkey in (
        (winreg.HKEY_LOCAL_MACHINE, r"SYSTEM\CurrentControlSet\Control\Session Manager\Environment"),
        (winreg.HKEY_CURRENT_USER, "Environment"),
    ):
        try:
            with winreg.OpenKey(hive, subkey) as key:
                raw, _ = winreg.QueryValueEx(key, "Path")
        except OSError:
            continue
        entries += [os.path.expandvars(p) for p in str(raw).split(os.pathsep) if p]
    return entries


def _add_registry_path(env: dict[str, str]) -> None:
    """Appends to env's PATH the registry's entries it lacks."""
    current = env.get("PATH", "").split(os.pathsep)
    known = {p.lower().rstrip("\\") for p in current}
    extra = [p for p in _registry_path_entries() if p.lower().rstrip("\\") not in known]
    env["PATH"] = os.pathsep.join(current + extra)


def find_vcvars() -> Path | None:
    vswhere = (
        Path(os.environ.get("ProgramFiles(x86)", r"C:\Program Files (x86)"))
        / "Microsoft Visual Studio"
        / "Installer"
        / "vswhere.exe"
    )
    if not vswhere.exists():
        return None
    result = subprocess.run(
        [str(vswhere), "-latest", "-products", "*", "-requires",
         "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "-property", "installationPath"],
        capture_output=True, text=True, check=False)
    lines = result.stdout.strip().splitlines()
    if not lines:
        return None
    vcvars = Path(lines[0]) / "VC" / "Auxiliary" / "Build" / "vcvarsall.bat"
    return vcvars if vcvars.exists() else None


def _msvc_env() -> dict[str, str] | None:
    vcvars = find_vcvars()
    if vcvars is None:
        return None
    # A string (not a list) keeps cmd's quoting intact; /s strips the outer quotes.
    result = subprocess.run(f'cmd /d /s /c ""{vcvars}" x64 >nul && set"',
                            capture_output=True, text=True, errors="replace", check=False)
    if result.returncode != 0:
        return None
    env = {}
    for line in result.stdout.splitlines():
        key, sep, value = line.partition("=")
        if sep and key:
            env[key.upper()] = value
    # vcvarsall points VCPKG_ROOT at the copy bundled with Visual Studio; Ghostnote
    # pins its own clone (vcpkg.json builtin-baseline), so never take that one.
    env.pop("VCPKG_ROOT", None)
    return env


_ENV: dict[str, str] | None = None


def build_env() -> dict[str, str]:
    """Environment for build tools: MSVC (Windows), VCPKG_ROOT, QT_ROOT_DIR, LLVM."""
    global _ENV
    if _ENV is not None:
        return _ENV
    env = {k.upper() if IS_WINDOWS else k: v for k, v in os.environ.items()}
    for name in ("VCPKG_ROOT", "QT_ROOT_DIR"):
        value = _user_env_var(name)
        if value:
            env[name] = value
    if IS_WINDOWS:
        _add_registry_path(env)
    if IS_WINDOWS and not shutil.which("cl", path=env.get("PATH")):
        msvc = _msvc_env()
        if msvc:
            env.update(msvc)
            # vcvarsall builds its PATH from this process's, without what the
            # registry added: tools installed since the shell started.
            _add_registry_path(env)
    if IS_WINDOWS:
        english_compiler_messages(env)
    if IS_WINDOWS:
        llvm = Path(os.environ.get("ProgramFiles", r"C:\Program Files")) / "LLVM" / "bin"
        if llvm.is_dir() and str(llvm).lower() not in env.get("PATH", "").lower():
            env["PATH"] = env.get("PATH", "") + os.pathsep + str(llvm)
    _ENV = env
    return env


def which(tool: str) -> str | None:
    return shutil.which(tool, path=build_env().get("PATH"))


@functools.cache
def clang_format_version(path: str) -> str:
    """The "X.Y.Z" a clang-format reports, or "" when it does not run; one probe per path."""
    try:
        out = subprocess.run([path, "--version"], capture_output=True, text=True, check=False).stdout
    except OSError:
        return ""
    match = re.search(r"version (\d+(?:\.\d+)*)", out)
    return match.group(1) if match else ""


def find_clang_format() -> tuple[str, str] | None:
    """The first clang-format on the build PATH whose major version is CLANG_FORMAT_MAJOR.

    Older ones are skipped: Visual Studio's LLVM and the runner images' own sit
    on the PATH ahead of the pinned one and format differently, so the check
    would fail on a tree the pinned version accepts.
    """
    seen: set[str] = set()
    for folder in build_env().get("PATH", "").split(os.pathsep):
        found = shutil.which("clang-format", path=folder) if folder else None
        if not found or found.lower() in seen:
            continue
        seen.add(found.lower())
        version = clang_format_version(found)
        if version.split(".")[0] == str(CLANG_FORMAT_MAJOR):
            return found, version
    return None


# --------------------------------------------------------------------------- MSVC header dependencies
#
# Under a non-English MSVC, /showIncludes lines start with a localized prefix
# ("Nota: inclusión del archivo:"). CMake writes that prefix into rules.ninja
# encoded for the console code page it generates under, cl prints it in the code
# page it compiles under, and Ninja compares bytes. When the two differ (a tree
# generated from a cmd window and built from a UTF-8 terminal), Ninja records no
# header dependencies, and a later header change leaves stale objects behind.
# The runner therefore runs every tool with the console's OEM code page, and
# regenerates a tree whose prefix was written for another one.
#
# That is not enough within one build: after linking each executable, vcpkg's
# applocal step (`vcpkg z-applocal`) switches the console to UTF-8 for a few
# milliseconds, and a cl started in that moment prints its prefix in UTF-8. A
# full build loses a few objects that way, at random. So before every build
# the runner deletes the objects of the project's own sources that Ninja holds
# no header for (each of them includes one), and they are compiled again.
#
# None of that is needed when MSVC's English UI is installed (the Visual Studio
# Installer's English language pack): the runner then asks cl for English
# messages, whose prefix is ASCII, and regenerates a tree that holds a
# localized one. Compiler caches such as sccache also need it, since they pass
# cl's output on as UTF-8.


def _console_code_pages() -> tuple[int, int]:
    """(current output code page, OEM code page); the first is 0 without a console."""
    import ctypes
    kernel32 = ctypes.windll.kernel32
    return kernel32.GetConsoleOutputCP(), kernel32.GetOEMCP()


@contextlib.contextmanager
def oem_console() -> Iterator[None]:
    """Sets the console's output code page to the OEM one while build tools run."""
    if not IS_WINDOWS:
        yield
        return
    import ctypes
    kernel32 = ctypes.windll.kernel32
    previous, oem = _console_code_pages()
    changed = previous not in (0, oem) and bool(kernel32.SetConsoleOutputCP(oem))
    try:
        yield
    finally:
        if changed:
            kernel32.SetConsoleOutputCP(previous)


def _written_deps_prefix(build: Path) -> bytes | None:
    """The MSVC dependency prefix rules.ninja holds, as its bytes."""
    rules = build / "CMakeFiles" / "rules.ninja"
    written = re.search(rb"msvc_deps_prefix = ([^\r\n]*)", rules.read_bytes()) if rules.exists() else None
    return written.group(1) if written else None


def english_compiler_messages(env: dict[str, str]) -> None:
    """Asks MSVC for English messages (VSLANG=1033) when its English UI is
    installed and nothing chose a language: its /showIncludes prefix is then
    ASCII, the same bytes in every code page, and no header dependency is lost
    to a console code page. Without the English UI the prefix stays localized,
    and the repairs below cover it."""
    if "VSLANG" in env:
        return
    cl = shutil.which("cl", path=env.get("PATH"))
    if cl and (Path(cl).parent / "1033" / "clui.dll").exists():
        env["VSLANG"] = "1033"


def _deps_prefix_is_stale(preset: str) -> bool:
    """True when rules.ninja holds a localized prefix that cl no longer prints:
    cl now answers in English, or the prefix was encoded for a code page other
    than the OEM one. Ninja would not recognise what cl prints."""
    if not IS_WINDOWS:
        return False
    build = build_dir(preset)
    written = _written_deps_prefix(build)
    if written is None:
        return False
    if build_env().get("VSLANG") == "1033":
        return not written.isascii()  # generated for a localized cl
    if written.isascii() or _console_code_pages()[0] == 0:
        return False  # an English prefix reads the same in every code page
    for compiler in build.glob("CMakeFiles/*/CMakeCXXCompiler.cmake"):
        found = re.search(r'set\(CMAKE_CXX_CL_SHOWINCLUDES_PREFIX "([^"]*)"\)',
                          compiler.read_text(encoding="utf-8", errors="replace"))
        if found:
            try:
                expected = found.group(1).encode(f"cp{_console_code_pages()[1]}")
            except (LookupError, UnicodeEncodeError):
                return False
            return written != expected
    return False


# Objects that may include no header at all: sources generated by rcc and
# AUTOMOC, resource scripts, fetched dependencies, and the project's sources
# that include only system headers, which Ninja leaves out. A new source of
# that kind belongs here, or every build compiles it again.
_MAY_HAVE_NO_HEADER = re.compile(r"(^|/)_deps/|/\.qt/|_autogen/|\.res$|/no_error_dialogs\.cpp\.obj$")


def objects_without_dependencies(deps: str, *, generated: bool = False) -> list[str]:
    """The outputs `ninja -t deps` lists with no header dependency: only those
    of the project's own sources, which always include one, unless
    `generated` asks for every output."""
    lost = []
    for line in deps.splitlines():
        if line and not line[0].isspace() and ": #deps 0," in line:
            path = line.split(": #deps", 1)[0]
            if generated or not _MAY_HAVE_NO_HEADER.search(path.replace("\\", "/")):
                lost.append(path)
    return lost


def _ninja_deps(build: Path) -> str:
    ninja = which("ninja")
    if not ninja or not (build / ".ninja_deps").exists():
        return ""
    return subprocess.run([ninja, "-C", str(build), "-t", "deps"], capture_output=True, text=True,
                          errors="replace", env=build_env(), check=False).stdout


def _forget(build: Path, objects: Sequence[str]) -> None:
    for path in objects:
        (build / path).unlink(missing_ok=True)


def _forget_objects_without_dependencies(preset: str) -> None:
    """Deletes every object Ninja recorded no header dependencies for, so the
    next build compiles them again and records them."""
    build = build_dir(preset)
    _forget(build, objects_without_dependencies(_ninja_deps(build), generated=True))


def recompile_objects_without_dependencies(preset: str) -> int:
    """Deletes the project's objects whose header dependencies Ninja lost (see
    the vcpkg note above), so that the build compiles them against today's
    headers. Only a tree with a localized prefix can lose them. Returns how
    many it deleted."""
    if not IS_WINDOWS:
        return 0
    build = build_dir(preset)
    written = _written_deps_prefix(build)
    if written is None or written.isascii():
        return 0
    lost = objects_without_dependencies(_ninja_deps(build))
    _forget(build, lost)
    if lost:
        log(f"compiling again {len(lost)} object(s) whose header dependencies Ninja lost")
    return len(lost)


def cmake_build(preset: str, *targets: str) -> int:
    """Builds the preset (all of it, or the targets named), after deleting the
    objects that could be stale for want of header dependencies."""
    recompile_objects_without_dependencies(preset)
    cmd = ["cmake", "--build", "--preset", preset]
    if targets:
        cmd += ["--target", *targets]
    return run(cmd)


def run(cmd: Sequence[str], *, env: dict[str, str] | None = None, cwd: Path = ROOT) -> int:
    print("$ " + " ".join(cmd), flush=True)
    with oem_console():
        return subprocess.run(list(cmd), env=env or build_env(), cwd=cwd, check=False).returncode


def build_dir(preset: str) -> Path:
    return ROOT / "build" / preset


# --------------------------------------------------------------------------- sources


def cpp_sources() -> list[Path]:
    files = []
    for top in CPP_DIRS:
        for path in sorted((ROOT / top).rglob("*")):
            if path.suffix in CPP_SUFFIXES and path.is_file():
                files.append(path)
    return files


# The tracked files that are text: Markdown and the sources. They are read as
# UTF-8 everywhere (the compilers are told so, the docs hold "µ" and "é").
UTF8_SUFFIXES = (".md", ".cpp", ".hpp", ".qml", ".py", ".cmake")


def not_utf8_files(root: Path | None = None) -> list[str]:
    """The tracked Markdown and source files under `root` that are not valid
    UTF-8, as paths from it (a "µ" saved as the one byte B5, for instance)."""
    root = root or ROOT
    listed = subprocess.run(["git", "ls-files", "-z"], cwd=root, capture_output=True,
                            check=False).stdout.decode("utf-8", errors="replace")
    bad = []
    for name in listed.split("\0"):
        path = root / name
        if name.endswith(UTF8_SUFFIXES) and path.is_file():
            try:
                path.read_bytes().decode("utf-8")
            except UnicodeDecodeError:
                bad.append(name)
    return bad


def changed_cpp_files() -> list[Path]:
    out = subprocess.run(["git", "status", "--porcelain", "--untracked-files=all"],
                         cwd=ROOT, capture_output=True, text=True, check=False).stdout
    files = []
    for line in out.splitlines():
        name = line[3:].split(" -> ")[-1].strip('"')
        path = ROOT / name
        if path.suffix == ".cpp" and path.exists():
            files.append(path)
    return files


# --------------------------------------------------------------------------- commands


def cmd_doctor(_: argparse.Namespace) -> int:
    env = build_env()
    failures = 0

    def report(ok: bool, what: str, hint: str = "", required: bool = True) -> None:
        nonlocal failures
        tag = "ok  " if ok else ("FAIL" if required else "warn")
        print(f"[{tag}] {what}" + ("" if ok or not hint else f"\n       -> {hint}"))
        if not ok and required:
            failures += 1

    py_ok = sys.version_info >= (3, 11)
    report(py_ok, f"python {platform.python_version()}", "install Python 3.11 or newer")

    cmake = which("cmake")
    cmake_version = ""
    if cmake:
        match = re.search(r"(\d+)\.(\d+)\.(\d+)",
                          subprocess.run([cmake, "--version"], capture_output=True, text=True,
                                         check=False).stdout)
        cmake_version = match.group(0) if match else "?"
        cmake_ok = bool(match) and (int(match.group(1)), int(match.group(2))) >= MIN_CMAKE
    else:
        cmake_ok = False
    report(cmake_ok, f"cmake {cmake_version or 'not found'}", "install CMake 3.28 or newer")

    report(bool(which("ninja")), "ninja", "install Ninja (winget install Ninja-build.Ninja)")

    if IS_WINDOWS:
        vcvars = find_vcvars()
        report(vcvars is not None or bool(which("cl")),
               f"MSVC {'(' + str(vcvars.parent.parent.parent.parent) + ')' if vcvars else 'not found'}",
               "install Visual Studio 2022 Build Tools with the C++ workload "
               "(Microsoft.VisualStudio.Workload.VCTools)")
        report(env.get("VSLANG") == "1033", "MSVC English messages (an ASCII /showIncludes prefix)",
               "add the English language pack in the Visual Studio Installer: without it header "
               "dependencies can be lost and the compiler cache stays off (docs/development.md)",
               required=False)
    else:
        compiler = which("c++") or which("clang++") or which("g++")
        report(bool(compiler), f"C++ compiler {compiler or 'not found'}", "install GCC 13+ or Clang 17+")

    qt = env.get("QT_ROOT_DIR")
    qt_ok = bool(qt) and (Path(qt) / "lib" / "cmake" / "Qt6" / "Qt6Config.cmake").exists()
    report(qt_ok, f"Qt kit {qt or 'QT_ROOT_DIR not set'}",
           "python scripts/install_qt.py --version 6.12.1, then set QT_ROOT_DIR to the printed path")

    vcpkg = env.get("VCPKG_ROOT")
    vcpkg_ok = bool(vcpkg) and (Path(vcpkg) / f"vcpkg{EXE}").exists()
    report(vcpkg_ok, f"vcpkg {vcpkg or 'VCPKG_ROOT not set'}",
           "git clone https://github.com/microsoft/vcpkg, run bootstrap-vcpkg, set VCPKG_ROOT")

    cache = compiler_cache_launcher(env)
    report(bool(cache) or bool(env.get("CMAKE_CXX_COMPILER_LAUNCHER")),
           f"compiler cache for new build trees: {cache[0] if cache else env.get('CMAKE_CXX_COMPILER_LAUNCHER', 'none')}",
           "install sccache (winget install Mozilla.sccache) so worktrees share what they compile",
           required=False)

    chosen = find_clang_format()
    cf_ok = chosen is not None
    cf_version = f"{chosen[1]} ({chosen[0]})" if chosen else ""
    report(cf_ok, f"clang-format {cf_version or 'no 23.x on PATH'} (need {CLANG_FORMAT_MAJOR}.x)",
           "install LLVM 23 (winget install LLVM.LLVM) or pip install 'clang-format>=23,<24'")

    report(bool(which("clang-tidy")), "clang-tidy (optional)", "comes with LLVM", required=False)

    if IS_WINDOWS:
        linker = fast_linker(env)
        report(bool(linker) or bool(env.get("CMAKE_LINKER")),
               f"fast linker for new build trees: {linker or env.get('CMAKE_LINKER', 'none (link.exe)')}",
               "install LLVM (winget install LLVM.LLVM) so Windows links use lld-link",
               required=False)
        clang_cl = find_clang_cl()
        report(clang_cl is not None,
               f"clang-cl {clang_cl[1] if clang_cl else 'not found'} (reads changed files with GCC's and Clang's warnings)",
               f"install LLVM {CLANG_CL_MIN_MAJOR} or later (winget install LLVM.LLVM)", required=False)

    print("doctor: " + ("all required tools found" if failures == 0 else f"{failures} problem(s)"))
    return 0 if failures == 0 else 1


def compiler_cache_launcher(env: Mapping[str, str]) -> list[str] | None:
    """The compiler launcher a new build tree gets: sccache when it is found,
    no launcher is chosen already (CI chooses ccache) and
    GHOSTNOTE_COMPILER_CACHE is not 0. Worktrees then share what they compile:
    a new one builds in about a minute instead of three to five, and a change
    to code costs some 13 % more to compile. On Windows only with MSVC's
    English messages (VSLANG=1033, which the runner sets): sccache passes
    cl's output on as UTF-8, which breaks a localized /showIncludes prefix.
    The launcher is sccache alone, since JUCE hands it to a nested configure
    that splits a list."""
    if env.get("GHOSTNOTE_COMPILER_CACHE") == "0" or env.get("CMAKE_CXX_COMPILER_LAUNCHER"):
        return None
    sccache = shutil.which("sccache", path=env.get("PATH"))
    if not sccache or (IS_WINDOWS and env.get("VSLANG") != "1033"):
        return None
    return [sccache]


def _tree_launcher(build: Path) -> str | None:
    """The compiler launcher a configured tree holds, as CMake caches it."""
    cache = build / "CMakeCache.txt"
    found = re.search(r"^CMAKE_CXX_COMPILER_LAUNCHER:\w+=(.+)$",
                      cache.read_text(encoding="utf-8", errors="replace"), re.MULTILINE) if cache.exists() else None
    return found.group(1).strip() if found else None


def fast_linker(env: Mapping[str, str]) -> str | None:
    """The faster Windows linker a new build tree gets: lld-link when it is
    found, no linker is chosen already and GHOSTNOTE_LINKER is not msvc."""
    if not IS_WINDOWS or env.get("GHOSTNOTE_LINKER", "").strip().lower() == "msvc" or env.get("CMAKE_LINKER"):
        return None
    return shutil.which("lld-link", path=env.get("PATH"))


def _tree_linker(build: Path) -> str | None:
    """The lld-link path a configured tree holds, as CMake caches it."""
    cache = build / "CMakeCache.txt"
    found = re.search(r"^CMAKE_LINKER:\w+=(.+)$",
                      cache.read_text(encoding="utf-8", errors="replace"), re.MULTILINE) if cache.exists() else None
    if not found:
        return None
    linker = found.group(1).strip()
    return linker if Path(linker).stem.lower() == "lld-link" else None


def configure(preset: str, fresh: bool = False) -> int:
    """Configures a build tree. A new one gets the compiler cache and fast
    Windows linker when there are any; a fresh configure keeps what it had."""
    cmd = ["cmake", "--preset", preset]
    build = build_dir(preset)
    launcher = None
    linker = None
    if not (build / "CMakeCache.txt").exists():
        env = build_env()
        chosen = compiler_cache_launcher(env)
        # Forward slashes: CMake's compiler checks break on backslashes in a launcher.
        launcher = ";".join(arg.replace("\\", "/") for arg in chosen) if chosen else None
        if launcher:
            log(f"compiler cache: {chosen[-1]} (GHOSTNOTE_COMPILER_CACHE=0 for none)")
        chosen_linker = fast_linker(env)
        if chosen_linker:
            linker = chosen_linker.replace("\\", "/")
            log(f"linker: {chosen_linker} (GHOSTNOTE_LINKER=msvc for link.exe)")
    elif fresh:
        launcher = _tree_launcher(build)
        linker = _tree_linker(build)
    if fresh:
        cmd.append("--fresh")
    if launcher:
        cmd += [f"-DCMAKE_C_COMPILER_LAUNCHER={launcher}", f"-DCMAKE_CXX_COMPILER_LAUNCHER={launcher}"]
    if linker:
        cmd.append(f"-DCMAKE_LINKER={linker}")
    return run(cmd)


def ensure_configured(preset: str) -> int:
    """Configures a new build tree, and regenerates one whose MSVC dependency
    prefix was written for another console code page (see oem_console)."""
    if not (build_dir(preset) / "CMakeCache.txt").exists():
        return configure(preset)
    if _deps_prefix_is_stale(preset):
        # A localized prefix cl no longer prints in English is cached with the
        # compiler's details: only a fresh configure detects the new one.
        english = build_env().get("VSLANG") == "1033"
        log("regenerating: the MSVC dependency prefix was written for "
            + ("a localized compiler" if english else "another console code page"))
        if (code := configure(preset, fresh=english)) != 0:
            return code
        _forget_objects_without_dependencies(preset)
    return 0


def cmd_build(args: argparse.Namespace) -> int:
    if (code := ensure_configured(args.preset)) != 0:
        return code
    return cmake_build(args.preset)


def test_parallel_level(env: Mapping[str, str] | None = None) -> int:
    """Parallelism for CTest: CTEST_PARALLEL_LEVEL when set to a positive
    integer, otherwise one job per core."""
    source = os.environ if env is None else env
    raw = source.get("CTEST_PARALLEL_LEVEL", "").strip()
    if raw:
        try:
            level = int(raw)
            if level > 0:
                return level
        except ValueError:
            pass
    return os.cpu_count() or 1


_SHARDED_UNIT_MODULES: dict[str, tuple[str, int]] = {
    "audio": ("ghostnote_audio_tests", 16),
    "notation": ("ghostnote_notation_tests", 8),
    "io": ("ghostnote_io_tests", 8),
    "core": ("ghostnote_core_tests", 8),
    "cli": ("ghostnote_cli_tests", 4),
    "update": ("ghostnote_update_tests", 1),
    "chat": ("ghostnote_chat_tests", 1),
    "files": ("ghostnote_files_tests", 1),
}
_MODULE_REGEX = re.compile(r"^\^\(([a-z_]+(?:\|[a-z_]+)*)\)\\\.$")


def sharded_unit_modules(regex: str | None) -> list[str] | None:
    """Pure Catch2 unit-test modules that `cmd_test` may run in shards instead
    of spawning one CTest process per test case; None for narrow filters."""
    if regex is None:
        return list(_SHARDED_UNIT_MODULES)
    match = _MODULE_REGEX.match(regex)
    if not match:
        return None
    wanted = set(match.group(1).split("|"))
    return [name for name in _SHARDED_UNIT_MODULES if name in wanted]


def _run_sharded_units(preset: str, modules: Sequence[str], parallel: int) -> tuple[int, list[str]]:
    """Runs the selected Catch2 unit-test executables in parallel shards.
    Returns (exit_code, modules_that_ran)."""
    bin_dir = build_dir(preset) / "bin"
    tests_dir = build_dir(preset) / "tests"
    cwd = tests_dir if tests_dir.is_dir() else bin_dir
    ran_modules: list[str] = []
    tasks: list[tuple[str, int, int, list[str]]] = []
    for name in modules:
        stem, max_shards = _SHARDED_UNIT_MODULES[name]
        exe = bin_dir / f"{stem}{EXE}"
        if not exe.exists():
            continue
        ran_modules.append(name)
        shards = max_shards if parallel > 1 else 1
        if shards == 1:
            tasks.append((name, 0, 1, [str(exe)]))
        else:
            for index in range(shards):
                tasks.append((name, index, shards, [
                    str(exe), "--shard-count", str(shards), "--shard-index", str(index),
                    "--order", "rand", "--rng-seed", "1",
                ]))
    if not tasks:
        return 0, []
    env = build_env()
    started = time.monotonic()

    def execute(item: tuple[str, int, int, list[str]]) -> tuple[str, int, int, subprocess.CompletedProcess[str]]:
        mod, idx, total, cmd = item
        done = subprocess.run(cmd, cwd=cwd, env=env, capture_output=True, text=True,
                              encoding="utf-8", errors="replace", check=False)
        return mod, idx, total, done

    failures: list[tuple[str, int, int, subprocess.CompletedProcess[str]]] = []
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(1, parallel)) as pool:
        for result in pool.map(execute, tasks):
            if result[3].returncode != 0:
                failures.append(result)
    elapsed = time.monotonic() - started
    if failures:
        for mod, idx, total, done in failures:
            log(f"unit shard failed: {mod} ({idx + 1}/{total}, exit {done.returncode})")
            if done.stdout:
                sys.stdout.write(done.stdout)
            if done.stderr:
                sys.stderr.write(done.stderr)
        return 1, ran_modules
    log(f"unit shards: {', '.join(ran_modules)} ({len(tasks)} shard(s)) passed in {elapsed:.1f} s")
    return 0, ran_modules


def cmd_test(args: argparse.Namespace) -> int:
    # Build first so a test run never exercises stale binaries.
    if not getattr(args, "no_build", False) and (code := cmd_build(args)) != 0:
        return code
    # Every test is a process of its own and writes only its own files, so
    # they run side by side, one per core unless CTEST_PARALLEL_LEVEL asks
    # for another count (CONTRIBUTING.md).
    parallel = test_parallel_level()
    regex = getattr(args, "regex", None)
    cmd = ["ctest", "--preset", args.preset, "--parallel", str(parallel)]
    if regex:
        cmd += ["-R", regex]
    # A whole suite, or a gate's, waits for the machine's one slot; a run the
    # caller narrowed with -R does not.
    whole = not regex or getattr(args, "suite", False)
    with suite_slot() if whole else contextlib.nullcontext():
        if args.preset in ("dev", "release") and os.environ.get("GHOSTNOTE_SHARD_TESTS") != "0":
            modules = sharded_unit_modules(regex)
            if modules:
                code, ran = _run_sharded_units(args.preset, modules, parallel)
                if code != 0:
                    return code
                if ran:
                    cmd += ["-LE", "^(" + "|".join(f"unit_{name}" for name in ran) + ")$", "--no-tests=ignore"]
        return run(cmd)


# One test suite at a time on a machine. Checkouts that run whole suites side
# by side (worktrees, several contributors) share the cores: each suite runs
# two to four times slower, and tests that pass alone time out. A suite waits
# for the one already running instead. The slot is a lock on a file in the
# repository's shared git directory, which every worktree sees; the system
# frees it when its holder exits, however it exits.
def suite_slot_path() -> Path:
    out = subprocess.run(["git", "rev-parse", "--git-common-dir"], cwd=ROOT, capture_output=True, text=True,
                         check=False)
    folder = Path(out.stdout.strip()) if out.returncode == 0 and out.stdout.strip() else Path(tempfile.gettempdir())
    return (folder if folder.is_absolute() else ROOT / folder) / "ghostnote-test-suite.lock"


def _try_lock(handle) -> bool:
    try:
        if IS_WINDOWS:
            import msvcrt
            handle.seek(0)
            msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(handle.fileno(), fcntl.LOCK_EX | fcntl.LOCK_NB)
        return True
    except OSError:
        return False


def _unlock(handle) -> None:
    if IS_WINDOWS:
        import msvcrt
        handle.seek(0)
        msvcrt.locking(handle.fileno(), msvcrt.LK_UNLCK, 1)
    else:
        import fcntl
        fcntl.flock(handle.fileno(), fcntl.LOCK_UN)


@contextlib.contextmanager
def suite_slot(path: Path | None = None, poll: float = 2.0) -> Iterator[None]:
    """Holds the machine's slot for a test suite, waiting for it if another
    suite holds it. GHOSTNOTE_SUITE_SLOT=0 runs without it."""
    if os.environ.get("GHOSTNOTE_SUITE_SLOT") == "0":
        yield
        return
    path = path or suite_slot_path()
    holder = path.with_suffix(".holder")
    with open(path, "a+b") as handle:
        waited = 0.0
        while not _try_lock(handle):
            if waited % 60 < poll:
                held_by = holder.read_text(encoding="utf-8") if holder.exists() else "another checkout"
                log(f"waiting for the test suite running on this machine ({held_by})")
            time.sleep(poll)
            waited += poll
        if waited:
            log(f"waited {waited:.0f} s for another test suite")
        holder.write_text(f"pid {os.getpid()} in {ROOT.name}, since {time.strftime('%H:%M')}", encoding="utf-8")
        try:
            yield
        finally:
            _unlock(handle)


def cmd_format(args: argparse.Namespace) -> int:
    chosen = find_clang_format()
    if not chosen:
        log(f"no clang-format {CLANG_FORMAT_MAJOR}.x on PATH (run: python scripts/ghostnote.py doctor)")
        return 1
    clang_format = chosen[0]
    if args.check and (bad := not_utf8_files()):
        for name in bad:
            log(f"{name} is not valid UTF-8 (a byte saved in another encoding)")
        return 1
    log(f"formatting with clang-format {chosen[1]} ({clang_format})")
    files = [str(p) for p in cpp_sources()]
    mode = ["--dry-run", "--Werror"] if args.check else ["-i"]

    # One clang-format per core, each on its own share of the files; the
    # reports are printed in file order once they have all finished.
    def format_chunk(chunk: list[str]) -> subprocess.CompletedProcess[str]:
        return subprocess.run([clang_format, *mode, *chunk], cwd=ROOT, capture_output=True,
                              text=True, errors="replace", check=False)

    chunks = [files[start:start + 25] for start in range(0, len(files), 25)]
    with concurrent.futures.ThreadPoolExecutor(max_workers=os.cpu_count() or 1) as pool:
        results = list(pool.map(format_chunk, chunks))
    status = 0
    for result in results:
        sys.stdout.write(result.stdout)
        sys.stderr.write(result.stderr)
        status = status or result.returncode
    if args.check and status:
        log("formatting differs - run: python scripts/ghostnote.py format")
    return status


# --------------------------------------------------------------------------- GCC's and Clang's warnings on Windows
#
# On Windows the gate builds with MSVC, while CI's Linux and macOS jobs compile
# with GCC and Clang, which report warnings MSVC has no match for
# (-Wdouble-promotion, -Wshadow, -Wsign-conversion, -Wswitch...) and reject some
# code MSVC accepts. The `clang` step reads the C++ files a branch changes with
# clang-cl, CI's warnings as errors, and builds nothing (ADR-0423).

CLANG_CL_MIN_MAJOR = 20
# What GCC's -Wshadow reports and Clang's leaves to a warning of its own: a
# constructor's parameter named as a member.
CLANG_EXTRA_WARNINGS = ("-Wshadow-field-in-constructor",)
# The parts of an MSVC command line clang-cl reads the same way: macros,
# include folders, exceptions, the runtime and the conformance switches. The
# rest (optimisation, outputs, MSVC's own warnings) is left out.
_CLANG_CL_KEEP = ("-D", "/D", "-U", "/U", "-I", "/I", "-external:I", "/external:I", "-EH", "/EH",
                  "-GR", "/GR", "-MD", "/MD", "-MT", "/MT", "-Zc:", "/Zc:", "-permissive", "/permissive",
                  "-utf-8", "/utf-8", "-TP", "/TP", "-FI", "/FI")
# The changed headers' includers read at most, as a header many files include
# would otherwise have the step read half the project.
CLANG_HEADER_INCLUDERS = 24


def gcc_warning_flags(cmake_text: str) -> list[str]:
    """The warnings GCC and Clang build Ghostnote's code with: the -W flags of
    the `set(flags ...)` holding -Wall in cmake/GhostnoteWarnings.cmake."""
    for block in re.findall(r"set\(flags\s+([^)]*)\)", cmake_text):
        flags = re.findall(r"-W[\w=+-]+", block)
        if "-Wall" in flags:
            return flags
    return []


def split_windows_command(command: str) -> list[str]:
    """A Windows command line split as the C runtime splits it: blanks part
    arguments outside quotes, and backslashes escape a quote, not one another
    unless a quote follows."""
    args: list[str] = []
    current: list[str] = []
    quoted = started = False
    i = 0
    while i < len(command):
        char = command[i]
        if char == "\\":
            count = 0
            while i < len(command) and command[i] == "\\":
                count += 1
                i += 1
            if i < len(command) and command[i] == '"':
                current.append("\\" * (count // 2))
                if count % 2:
                    current.append('"')
                    i += 1
            else:
                current.append("\\" * count)
            started = True
        elif char == '"':
            quoted = not quoted
            started = True
            i += 1
        elif char in " \t" and not quoted:
            if started:
                args.append("".join(current))
                current, started = [], False
            i += 1
        else:
            current.append(char)
            started = True
            i += 1
    if started:
        args.append("".join(current))
    return args


def clang_cl_command(clang_cl: str, entry: Mapping[str, str], warnings: Sequence[str]) -> list[str]:
    """clang-cl reading an entry of compile_commands.json without compiling it,
    with `warnings` as errors. NDEBUG as in CI's release builds on Windows and
    macOS, where a variable only an assert reads is unused."""
    kept = [arg for arg in split_windows_command(entry["command"])[1:] if arg.startswith(_CLANG_CL_KEEP)]
    return [clang_cl, "/nologo", "/Zs", "/std:c++latest", "/clang:-Werror",
            *(f"/clang:{flag}" for flag in warnings), *kept, "-DNDEBUG", entry["file"]]


def _entry_path(entry: Mapping[str, str]) -> Path:
    path = Path(entry["file"])
    return (path if path.is_absolute() else Path(entry["directory"]) / path).resolve()


def clang_entries(paths: Iterable[str], database: Sequence[Mapping[str, str]],
                  root: Path = ROOT) -> tuple[list[Mapping[str, str]], int]:
    """The compile_commands.json entries the `clang` step reads for the changed
    `paths`: the changed .cpp files of src/ and tests/, and for a changed header
    the files of the same name and those that include it, at most
    CLANG_HEADER_INCLUDERS. Also how many includers were left out."""
    own = {}
    for entry in database:
        path = _entry_path(entry)
        if path.suffix == ".cpp" and any(path.is_relative_to(root / top) for top in CPP_DIRS):
            own.setdefault(path, entry)
    chosen: dict[Path, Mapping[str, str]] = {}
    headers = []
    for name in paths:
        path = (root / name).resolve()
        if path in own:
            chosen[path] = own[path]
        elif path.suffix in (".hpp", ".h") and path.is_file() and any(
                path.is_relative_to(root / top) for top in CPP_DIRS):
            headers.append(path)
    from_headers: dict[Path, Mapping[str, str]] = {}
    texts: dict[Path, str] = {}
    for header in headers:
        include = re.compile(r'^\s*#\s*include\s*[<"](?:[^">]*/)?' + re.escape(header.name) + r'[">]', re.MULTILINE)
        for path, entry in own.items():
            if path in chosen or path in from_headers:
                continue
            if path.stem != header.stem and path not in texts:
                texts[path] = path.read_text(encoding="utf-8", errors="replace")
            if path.stem == header.stem or include.search(texts[path]):
                from_headers[path] = entry
    extra = sorted(from_headers, key=lambda p: (p.stem not in {h.stem for h in headers}, str(p)))
    for path in extra[:CLANG_HEADER_INCLUDERS]:
        chosen[path] = from_headers[path]
    return [chosen[path] for path in sorted(chosen)], max(0, len(extra) - CLANG_HEADER_INCLUDERS)


def find_clang_cl() -> tuple[str, str] | None:
    """The first clang-cl on the build PATH of major version CLANG_CL_MIN_MAJOR
    or later: LLVM's, not an older one Visual Studio puts ahead of it."""
    seen: set[str] = set()
    for folder in build_env().get("PATH", "").split(os.pathsep):
        found = shutil.which("clang-cl", path=folder) if folder else None
        if not found or found.lower() in seen:
            continue
        seen.add(found.lower())
        version = clang_format_version(found)
        if version and int(version.split(".")[0]) >= CLANG_CL_MIN_MAJOR:
            return found, version
    return None


def cmd_clang(args: argparse.Namespace) -> int:
    """Read the C++ files the branch changes with clang-cl and CI's warnings."""
    if not IS_WINDOWS:
        log("clang: nothing to do, this build's compiler reports CI's warnings itself")
        return 0
    chosen = find_clang_cl()
    if not chosen:
        log(f"clang: no clang-cl {CLANG_CL_MIN_MAJOR} or later (winget install LLVM.LLVM): "
            "GCC's and Clang's warnings are left to CI")
        return 0
    database_path = build_dir(args.preset) / "compile_commands.json"
    if not database_path.exists():
        log(f"clang: no {database_path} (configure first)")
        return 1
    paths = changed_paths()
    if paths is None:
        log("clang: git cannot tell what changed from origin/main, nothing read")
        return 0
    database = json.loads(database_path.read_text(encoding="utf-8"))
    entries, left_out = clang_entries(paths, database)
    if not entries:
        log("clang: no C++ file of src/ or tests/ changed")
        return 0
    warnings = [*gcc_warning_flags((ROOT / "cmake" / "GhostnoteWarnings.cmake").read_text(encoding="utf-8")),
                *CLANG_EXTRA_WARNINGS]
    log(f"clang: reading {len(entries)} file(s) with clang-cl {chosen[1]}, CI's warnings as errors"
        + (f" ({left_out} more that include a changed header left to CI)" if left_out else ""))

    def read(entry: Mapping[str, str]) -> subprocess.CompletedProcess[str]:
        return subprocess.run(clang_cl_command(chosen[0], entry, warnings), cwd=entry["directory"],
                              capture_output=True, text=True, errors="replace", check=False)

    jobs = int(os.environ.get("CMAKE_BUILD_PARALLEL_LEVEL") or 0) or os.cpu_count() or 1
    with concurrent.futures.ThreadPoolExecutor(max_workers=jobs) as pool:
        results = list(pool.map(read, entries))
    failed = 0
    for result in results:
        if result.returncode != 0:
            failed += 1
            sys.stdout.write(result.stdout)
            sys.stderr.write(result.stderr)
    if failed:
        log(f"clang: {failed} file(s) with errors that CI's GCC or Clang would stop on")
    return 1 if failed else 0


def cmd_guard(_: argparse.Namespace) -> int:
    return run([sys.executable, str(ROOT / "scripts" / "verify_architecture.py")])


_ADR_HEADING = re.compile(r"^# (\d{4})\. (.+)$", re.MULTILINE)
_ADR_STATUS = re.compile(r"^- Status: ([^;\n]+)", re.MULTILINE)


def adr_records(folder: Path) -> list[tuple[str, str, str, str]]:
    """Each ADR in `folder` as (number, status, title, file name), by number:
    the title from its `# NNNN. Title` heading, the status from its
    `- Status:` line up to the first `;`. A part it lacks is empty."""
    records = []
    for path in sorted(folder.glob("[0-9][0-9][0-9][0-9]-*.md")):
        text = path.read_text(encoding="utf-8")
        heading = _ADR_HEADING.search(text)
        status = _ADR_STATUS.search(text)
        number = heading.group(1) if heading and heading.group(1) == path.name[:4] else ""
        records.append((number, status.group(1).strip() if status else "",
                        heading.group(2).strip() if heading else "", path.name))
    return records


def cmd_adr(_: argparse.Namespace) -> int:
    """Lists the ADRs (docs/adr), which keep no index of their own."""
    records = adr_records(ROOT / "docs" / "adr")
    width = max((len(status) for _, status, _, _ in records), default=0)
    for number, status, title, name in records:
        print(f"{number or name:4}  {status:{width}}  {title}")
    return 0


def cmd_overlays(_: argparse.Namespace) -> int:
    return run([sys.executable, str(ROOT / "scripts" / "verify_vcpkg_overlays.py")])


def cmd_tidy(args: argparse.Namespace) -> int:
    clang_tidy = which("clang-tidy")
    if not clang_tidy:
        log("clang-tidy not found")
        return 1
    db = build_dir(args.preset) / "compile_commands.json"
    if not db.exists():
        log(f"{db} missing - build the '{args.preset}' preset first")
        return 1
    files = args.files or [str(p) for p in changed_cpp_files()]
    if not files:
        log("no changed .cpp files")
        return 0
    return run([clang_tidy, "-p", str(db.parent), "--quiet", *files])


def _strip_dashes(extra: list[str]) -> list[str]:
    return extra[1:] if extra and extra[0] == "--" else extra


def cmd_cli(args: argparse.Namespace) -> int:
    exe = build_dir(args.preset) / "bin" / f"ghostnote-cli{EXE}"
    if not exe.exists():
        log(f"{exe} not built - run: python scripts/ghostnote.py build")
        return 1
    return subprocess.run([str(exe), *_strip_dashes(args.args)], cwd=ROOT,
                          env=build_env(), check=False).returncode


def cmd_bench(args: argparse.Namespace) -> int:
    """Build and run the micro-benchmarks in the optimised release preset."""
    preset = "release"
    if (code := ensure_configured(preset)) != 0:
        return code
    if (code := cmake_build(preset, "ghostnote_benchmarks")) != 0:
        return code
    filters = _strip_dashes(args.args)
    exe = build_dir(preset) / "bin" / f"ghostnote_benchmarks{EXE}"
    code = subprocess.run([str(exe), *filters, "--allow-running-no-tests"], cwd=ROOT,
                          env=build_env(), check=False).returncode
    if code != 0:
        return code
    # The oversampling and the convolution against JUCE's (ADR-0344,
    # ADR-0410): the benchmarks that see JUCE, in a program of their own.
    if (code := cmake_build(preset, "ghostnote_juce_benchmarks")) != 0:
        return code
    juce_exe = build_dir(preset) / "bin" / f"ghostnote_juce_benchmarks{EXE}"
    code = subprocess.run([str(juce_exe), *filters, "--allow-running-no-tests"], cwd=ROOT,
                          env=build_env(), check=False).returncode
    if code != 0:
        return code
    # The painting benchmarks live with the app tests (they need Qt).
    cache = (build_dir(preset) / "CMakeCache.txt").read_text(encoding="utf-8", errors="replace")
    if "GHOSTNOTE_BUILD_APP:BOOL=ON" not in cache:
        return 0
    if (code := cmake_build(preset, "ghostnote_app_tests")) != 0:
        return code
    env = dict(build_env())
    qt = env.get("QT_ROOT_DIR")
    if IS_WINDOWS and qt:
        env["PATH"] = str(Path(qt) / "bin") + os.pathsep + env.get("PATH", "")
    app_tests = build_dir(preset) / "bin" / f"ghostnote_app_tests{EXE}"
    app_filters = filters or ["[!benchmark]"]
    return subprocess.run([str(app_tests), *app_filters, "--allow-running-no-tests"], cwd=ROOT,
                          env=env, check=False).returncode


def cmd_usage(args: argparse.Namespace) -> int:
    """Packs the app as `package` does, then measures what it installed under
    heavy use (scripts/usage.py): what a person runs, with the SoundFont and
    the guitar SFZ that come with it."""
    stage = ROOT / "build" / "package" / "stage"
    if not args.no_package:
        package = argparse.Namespace(no_smoke_test=True, installers=False, no_soundfont=False,
                                     no_guitar_sfz=False)
        if (code := cmd_package(package)) != 0:
            return code
    programs = usage.find_programs(stage=stage)
    if not programs.tools_dir.is_dir() or not programs.cli.exists():
        log(f"{programs.cli} missing - run: python scripts/ghostnote.py package")
        return 1
    return subprocess.run([sys.executable, str(ROOT / "scripts" / "usage.py"),
                           "--bin", str(programs.tools_dir), "--stage", str(stage),
                           *_strip_dashes(args.args)],
                          cwd=ROOT, env=_without_qt_on_path(build_env()), check=False).returncode


def cmd_app(args: argparse.Namespace) -> int:
    exe = usage.find_programs(build_dir(args.preset) / "bin").app
    if not exe.exists():
        log(f"{exe} not built - run: python scripts/ghostnote.py build")
        return 1
    env = dict(build_env())
    qt = env.get("QT_ROOT_DIR")
    if IS_WINDOWS and qt:
        env["PATH"] = str(Path(qt) / "bin") + os.pathsep + env.get("PATH", "")
    return subprocess.run([str(exe), *_strip_dashes(args.args)], cwd=ROOT, env=env,
                          check=False).returncode


def _without_qt_on_path(env: dict[str, str]) -> dict[str, str]:
    """`env` with no Qt kit on PATH, so a run finds only the libraries a package
    brought along."""
    qt = env.get("QT_ROOT_DIR")
    clean = dict(env)
    clean.pop("QT_PLUGIN_PATH", None)
    clean.pop("QML_IMPORT_PATH", None)
    clean.pop("QML2_IMPORT_PATH", None)
    if qt:
        qt_dir = os.path.normcase(os.path.abspath(qt))
        entries = clean.get("PATH", "").split(os.pathsep)
        clean["PATH"] = os.pathsep.join(
            e for e in entries if not os.path.normcase(os.path.abspath(e)).startswith(qt_dir))
    return clean


# The SoundFont that comes with the packages (ADR-0069): MuseScore General 0.2
# (MIT) and its licence, from MuseScore's own mirror, checked against these
# SHA-256 digests.
SOUNDFONT_URL = "https://ftp.osuosl.org/pub/musescore/soundfont/MuseScore_General/"
SOUNDFONT_FILES = {
    "MuseScore_General.sf3": "5b85b6c2c61d10b2b91cddd41efcce7b25cd31c8271d511c73afafbef20b6fa3",
    "MuseScore_General_License.md":
        "5ad8d737e13c7f01f5b9674872a82a92b4ba253603e8ed14b9db12293550b4b9",
}

# The guitar SFZ instrument that comes with the packages (ADR-0072): the small
# bridge pickup set of FreePats' FSBS clean electric guitar (CC0), its licence
# and its samples, from the library's repository at a fixed commit, checked
# against these SHA-256 digests. The instrument is saved under a plainer name,
# the one the app shows (GUITAR_SFZ_RENAMED).
GUITAR_SFZ_URL = ("https://raw.githubusercontent.com/freepats/electric-guitar-FSBS-clean/"
                  "192cf0d9bf2c4ba6ead8e3524ba3f78818e4fe91/")
GUITAR_SFZ_FILES = {
    "EGuitarFSBS-clean bridge small 20260807.sfz":
        "aa74229ecf4a7ea8dc5773bb0a943481e146c767304222d8210a3b5fc368f095",
    "LICENSE.txt": "a2010f343487d3f7618affe54f789f5487602331c0a8d03f49e9a7c547cf0499",
    "samples/bridge/small/A2_s2_01.flac":
        "c63270dbb8d4600600662abf55d94a63123a68ff26bc04f1f560ae209817c76e",
    "samples/bridge/small/B3_s5_01.flac":
        "3a02f89dcd9a2431ddd2f91391f2b9f1b39a4fa335a4db09bb387f0a5a8b8b24",
    "samples/bridge/small/B4_s6_01.flac":
        "56823645bde6d2d4571d9827800c5e6002bb9729918f63eebbbaa10036a9f78d",
    "samples/bridge/small/C#6_s6_01.flac":
        "1c4ab2abeb962c8b4e96bc72b67bacdbc803d3c07649f08a88b0bf81500ec143",
    "samples/bridge/small/C2_s1_01.flac":
        "769cef1cb056680d05ad093baf01ee1a3fbca521371290fe9a81cb2706c615ce",
    "samples/bridge/small/C3_s2_02.flac":
        "4f6a0f6411e6ccf0cbde6bbe6148d916d8e513a16484237245be2095b00c3169",
    "samples/bridge/small/D5_s6_01.flac":
        "2c718b0225600266bec188dc9d520d26169338b52e336404ad61eaff49043cce",
    "samples/bridge/small/E3_s3_01.flac":
        "80f77c9ba5845ac0e827187b8e3b3952b5fb8a818a1a1d2e65cd5d1d690a8213",
    "samples/bridge/small/E4_s6_01.flac":
        "d3797573c4eb28429484c923d3bf12157c7f409a64ad354601061134055d4f9f",
    "samples/bridge/small/F2_s1_01.flac":
        "1ec869eb4cc3e2f1c1751f6e495c551a2f542122a9d1ef6cf064ad37c2a3a1b5",
    "samples/bridge/small/G#5_s6_03.flac":
        "4027b0d7f6cab7df8398d161ed3f86a51cb621bf9a9e01f922455285bd91a4f6",
    "samples/bridge/small/G3_s4_01.flac":
        "37cdcff86d3d666dde739d96fe25f64ec864adbbf8adb6d131e2f24ea13dd200",
    "samples/bridge/small/G4_s6_01.flac":
        "33366b0a25842dc439b3be5d1b31b31ba44674d3c39348fa6eff6e39d5bc6314",
}
GUITAR_SFZ_RENAMED = {"EGuitarFSBS-clean bridge small 20260807.sfz": "FreePats Clean Guitar.sfz"}

# The AppImage's runtime, the program at the head of the AppImage that mounts
# or extracts the rest (ADR-0065): AppImage's type2-runtime at a fixed
# release, checked against these SHA-256 digests and given to appimagetool,
# which would otherwise download the latest build itself, unchecked (SEC-16).
APPIMAGE_RUNTIME_URL = "https://github.com/AppImage/type2-runtime/releases/download/20251108/"
APPIMAGE_RUNTIMES = {
    "x86_64": "2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d",
    "aarch64": "00cbdfcf917cc6c0ff6d3347d59e0ca1f7f45a6df1a428a0d6d8a78664d87444",
}


def _sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as file:
        for chunk in iter(lambda: file.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _fetch(kind: str, url: str, files: dict[str, str],
           renamed: dict[str, str] | None = None) -> Path | None:
    """Downloads `files` (paths under `url`, with their digests) into
    build/downloads/`kind` the first time, under the names `renamed` gives
    them, checks them, and returns that folder; None when a file cannot be
    downloaded or does not match its digest."""
    folder = ROOT / "build" / "downloads" / kind
    for name, digest in files.items():
        path = folder / (renamed or {}).get(name, name)
        if path.exists() and _sha256(path) == digest:
            continue
        path.parent.mkdir(parents=True, exist_ok=True)
        partial = folder.parent / f"{kind}.part"  # outside the installed folder
        source = url + urllib.parse.quote(name)  # spaces, and `#` in sample names
        log(f"downloading {source}")
        try:
            # The host refuses some now and then, as cmake/GhostnoteFetchFile.cmake says.
            for left in reversed(range(10)):
                try:
                    with urllib.request.urlopen(source, timeout=60) as response, \
                            partial.open("wb") as out:
                        shutil.copyfileobj(response, out)
                    break
                except OSError as error:
                    if left == 0:
                        raise
                    log(f"downloading {name} again: {error}")
                    time.sleep(5)
            if _sha256(partial) != digest:
                log(f"{name} does not match its SHA-256 digest")
                return None
            partial.replace(path)
        except OSError as error:
            log(f"could not download {name}: {error}")
            return None
        finally:
            partial.unlink(missing_ok=True)
    return folder


def _fetch_soundfont() -> Path | None:
    """The included SoundFont and its licence, in build/downloads/soundfont."""
    return _fetch("soundfont", SOUNDFONT_URL, SOUNDFONT_FILES)


def _fetch_guitar_sfz() -> Path | None:
    """The included guitar SFZ instrument, its licence and its samples, in
    build/downloads/guitar-sfz."""
    return _fetch("guitar-sfz", GUITAR_SFZ_URL, GUITAR_SFZ_FILES, GUITAR_SFZ_RENAMED)


def _fetch_appimage_runtime(arch: str) -> Path | None:
    """The AppImage runtime for `arch`, in build/downloads/appimage-runtime;
    None for an architecture without one, or when it cannot be downloaded or
    does not match its digest."""
    digest = APPIMAGE_RUNTIMES.get(arch)
    if digest is None:
        log(f"no AppImage runtime for {arch}")
        return None
    name = f"runtime-{arch}"
    folder = _fetch("appimage-runtime", APPIMAGE_RUNTIME_URL, {name: digest})
    return None if folder is None else folder / name


def _included_soundfont(stage: Path) -> Path | None:
    """The SoundFont `stage` installed, where the app looks for it."""
    folder = usage.find_programs(stage=stage).soundfonts_dir
    fonts = sorted(folder.glob("*.sf[23]")) if folder and folder.is_dir() else []
    return fonts[0] if fonts else None


def _included_guitar_sfz(stage: Path) -> Path | None:
    """The guitar SFZ instrument `stage` installed, where the app looks for it."""
    folder = usage.find_programs(stage=stage).sfz_dir
    instruments = sorted(folder.glob("*/*.sfz")) if folder and folder.is_dir() else []
    return instruments[0] if instruments else None


def _smoke_test_install(stage: Path) -> int:
    """Runs what `stage` installed the way a user would: the app's smoke test,
    a CLI render that needs its fonts, a capture that comes with them and, when
    the SoundFont and the guitar SFZ instrument came along, the app playing a
    song through each of them, with no Qt kit on PATH."""
    programs = usage.find_programs(stage=stage)
    app = programs.app
    cli = programs.cli
    env = _without_qt_on_path(build_env())
    if not IS_MAC:
        env["QT_QPA_PLATFORM"] = "offscreen"  # macOS: the cocoa plugin it ships
    work = stage.parent / "smoke"
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    song = work / "song.ghost"
    steps = [
        [str(app), "--smoke-test"],
        [str(cli), "--json", "version"],
        [str(cli), "edit", "--out", str(song), "add-track electric-guitar", "append-measures 1",
         "note 0 0 6 3 1"],
        [str(cli), "--json", "render", str(song), "--svg", str(work / "song.svg")],
        [str(cli), "edit", "--out", str(work / "capture.ghost"), "add-track electric-guitar", "rig-add 0 Amp",
         "block-add 0 1 capture", "block-file 0 1 1 1 builtin:british-lead"],
    ]
    if _included_soundfont(stage) is not None:
        steps.append([str(app), "--smoke-test", str(song), "--included-soundfont"])
    if _included_guitar_sfz(stage) is not None:
        steps.append([str(app), "--smoke-test", str(song), "--included-guitar-sfz"])
    for step in steps:
        log("smoke: " + " ".join(Path(step[0]).name if i == 0 else a for i, a in enumerate(step)))
        result = subprocess.run(step, cwd=work, env=env, check=False, capture_output=True,
                                text=True, encoding="utf-8", errors="replace", timeout=120)
        if result.returncode != 0:
            sys.stdout.write(result.stdout)
            sys.stderr.write(result.stderr)
            log(f"smoke test failed (exit code {result.returncode})")
            return 1
    if not (work / "song.svg").stat().st_size:
        log("smoke test failed: the CLI wrote an empty SVG")
        return 1
    log("smoke: the installed app and CLI run without a Qt kit")
    return 0


APP_ID = "io.github.ghost_in_the_groove.Ghostnote"


def _write_checksum(package: Path) -> None:
    """Writes `package`.sha256 the way CPack does for its packages."""
    digest = hashlib.sha256(package.read_bytes()).hexdigest()
    package.with_name(package.name + ".sha256").write_text(f"{digest}  {package.name}\n")


def _smoke_test_msi(out: Path, required: bool) -> int:
    """Unpacks the MSI package CPack made in `out` with an administrative
    install (the files, nothing registered) and smoke-tests that tree
    (ADR-0065)."""
    packages = sorted(out.glob("Ghostnote-*.msi"))
    if not packages:
        log("no MSI installer (the WiX Toolset 3 was not found)")
        return 1 if required else 0
    target = out / "msi"
    shutil.rmtree(target, ignore_errors=True)
    if (code := run(["msiexec", "/a", str(packages[-1]), "/qn", f"TARGETDIR={target}",
                     "/l*v", str(out / "msi.log")])) != 0:
        log(f"the MSI installer did not install (exit code {code}); see {out / 'msi.log'}")
        return code
    apps = list(target.rglob(f"ghostnote{EXE}"))
    if len(apps) != 1:
        log(f"the MSI installer holds {len(apps)} copies of the app, not one")
        return 1
    return _smoke_test_install(apps[0].parent.parent)


def _make_appimage(stage: Path, out: Path, required: bool) -> int:
    """Makes the Linux AppImage from the install tree with appimagetool (the
    APPIMAGETOOL variable or PATH), next to CPack's tarball, and runs the app's
    smoke test through it (ADR-0065)."""
    tool = os.environ.get("APPIMAGETOOL") or shutil.which("appimagetool")
    if not tool:
        log("no AppImage (appimagetool was not found)")
        return 1 if required else 0
    tarballs = sorted(out.glob("Ghostnote-*.tar.gz"))
    if not tarballs:
        log("no tarball to name the AppImage after")
        return 1
    appimage = out / (tarballs[-1].name.removesuffix(".tar.gz") + ".AppImage")
    appdir = out / "Ghostnote.AppDir"
    shutil.rmtree(appdir, ignore_errors=True)
    shutil.copytree(stage, appdir / "usr", symlinks=True)
    shutil.copy2(appdir / "usr" / "share" / "applications" / f"{APP_ID}.desktop", appdir)
    shutil.copy2(appdir / "usr" / "share" / "icons" / "hicolor" / "256x256" / "apps" /
                 f"{APP_ID}.png", appdir)
    (appdir / ".DirIcon").symlink_to(f"{APP_ID}.png")
    (appdir / "AppRun").symlink_to("usr/bin/ghostnote")
    runtime = _fetch_appimage_runtime(platform.machine())
    if runtime is None:
        return 1
    env = dict(build_env())
    env["ARCH"] = platform.machine()
    # appimagetool is an AppImage itself, and CI machines have no FUSE.
    env["APPIMAGE_EXTRACT_AND_RUN"] = "1"
    appimage.unlink(missing_ok=True)
    if (code := run([tool, "--no-appstream", "--runtime-file", str(runtime), str(appdir),
                     str(appimage)], env=env)) != 0:
        return code
    _write_checksum(appimage)

    log(f"smoke: {appimage.name} --smoke-test")
    env = _without_qt_on_path(build_env())
    env["QT_QPA_PLATFORM"] = "offscreen"
    env["APPIMAGE_EXTRACT_AND_RUN"] = "1"
    # With the SoundFont that came along, a song (the install's smoke test
    # made it) plays through it.
    song = out / "smoke" / "song.ghost"
    extra = ([str(song), "--included-soundfont"]
             if _included_soundfont(stage) is not None and song.exists() else [])
    result = subprocess.run([str(appimage), "--smoke-test", *extra], cwd=out, env=env,
                            check=False, capture_output=True, text=True, encoding="utf-8",
                            errors="replace", timeout=120)
    if result.returncode != 0:
        sys.stdout.write(result.stdout)
        sys.stderr.write(result.stderr)
        log(f"smoke test of the AppImage failed (exit code {result.returncode})")
        return 1
    log("smoke: the AppImage runs the app")
    return 0


def _record_package_identity(out: Path, *, checks: Sequence[dict[str, str]]) -> Path:
    """Computes, writes, and logs the JSON identity summary for `out`."""
    import release

    identity_file = package_identity.write_package_identity(
        out,
        version=release.sources_version(ROOT),
        checks=checks,
    )
    log(f"package identity recorded in {identity_file}")
    sys.stdout.write(identity_file.read_text(encoding="utf-8"))
    return identity_file


def cmd_package(args: argparse.Namespace) -> int:
    """Builds the app and the CLI in the release preset, installs them into
    build/package/stage, smoke-tests that install and packs it with CPack
    (ADR-0048), then makes and smoke-tests the installers: the MSI package on
    Windows, the AppImage on Linux (ADR-0065), and records each package's
    identity alongside its check results."""
    preset = "release"
    soundfont = None
    if not args.no_soundfont and (soundfont := _fetch_soundfont()) is None:
        log("no SoundFont to include (pack without one with --no-soundfont)")
        return 1
    guitar = None
    if not args.no_guitar_sfz and (guitar := _fetch_guitar_sfz()) is None:
        log("no guitar SFZ instrument to include (pack without one with --no-guitar-sfz)")
        return 1
    if (code := ensure_configured(preset)) != 0:
        return code
    soundfont_dir = soundfont.as_posix() if soundfont else ""
    guitar_dir = guitar.as_posix() if guitar else ""
    if (code := run(["cmake", "--preset", preset, f"-DGHOSTNOTE_SOUNDFONT_DIR={soundfont_dir}",
                     f"-DGHOSTNOTE_GUITAR_SFZ_DIR={guitar_dir}"])) != 0:
        return code
    if (code := cmake_build(preset, "ghostnote", "ghostnote-cli")) != 0:
        return code
    out = ROOT / "build" / "package"
    stage = out / "stage"
    shutil.rmtree(stage, ignore_errors=True)
    install = ["cmake", "--install", str(build_dir(preset)), "--prefix", str(stage)]
    if not IS_WINDOWS and not IS_MAC:
        # The release preset builds with debug information; on Linux it would
        # stay inside the programs (ADR-0145). Windows keeps it in .pdb files
        # beside the build, macOS in the object files.
        install.append("--strip")
    if (code := run(install)) != 0:
        return code
    checks: list[dict[str, str]] = []
    if not args.no_smoke_test:
        if (code := _smoke_test_install(stage)) != 0:
            return code
        checks.append({
            "name": "stage-smoke-test",
            "status": "passed",
            "details": "installed tree passed app --smoke-test and CLI render",
        })
    for old in out.glob("Ghostnote-*"):
        if old.is_file():
            old.unlink()
    (out / package_identity.DEFAULT_IDENTITY_FILE).unlink(missing_ok=True)
    if (code := run(["cpack", "--config", str(build_dir(preset) / "CPackConfig.cmake"),
                     "-B", str(out)])) != 0:
        return code
    if IS_WINDOWS and not args.no_smoke_test:
        if (code := _smoke_test_msi(out, args.installers)) != 0:
            return code
        if sorted(out.glob("Ghostnote-*.msi")):
            checks.append({
                "name": "windows-msi-admin-extract",
                "status": "passed",
                "details": "msiexec /a unpacked MSI layout and passed smoke tests",
            })
    elif not IS_WINDOWS and not IS_MAC:
        if (code := _make_appimage(stage, out, args.installers)) != 0:
            return code
        if sorted(out.glob("Ghostnote-*.AppImage")):
            checks.append({
                "name": "linux-appimage-host",
                "status": "passed",
                "details": "AppImage passed --smoke-test with APPIMAGE_EXTRACT_AND_RUN=1",
            })
    _record_package_identity(out, checks=checks)
    return 0


def cmd_translations(args: argparse.Namespace) -> int:
    """Refreshes the app's .ts files from its sources (lupdate). Translate the
    new or changed strings in Qt Linguist, or by hand, afterwards."""
    if (code := ensure_configured(args.preset)) != 0:
        return code
    return cmake_build(args.preset, "update_translations")


def cmd_release(args: argparse.Namespace) -> int:
    """Versions and the changelog (ADR-0138, docs/releasing.md). `version`
    prints the version the sources carry, `notes` a version's section of
    CHANGELOG.md (Unreleased by default), `prepare` sets a version in the
    sources and turns Unreleased into its section. Never tags or pushes."""
    import release
    try:
        if args.action == "version":
            print(release.sources_version(ROOT))
        elif args.action == "notes":
            text = (ROOT / "CHANGELOG.md").read_text(encoding="utf-8")
            sys.stdout.write(release.changelog_section(text, args.version))
        else:
            if args.version is None:
                log("release prepare needs a version, as 0.2.0")
                return 2
            day = datetime.date.fromisoformat(args.date) if args.date else datetime.date.today()
            for name in release.prepare(ROOT, args.version, day):
                log(f"changed {name}")
            log(f"next: review CHANGELOG.md, then merge \"Release {args.version}\" through a pull "
                f"request; tagging v{args.version} on main drafts the release (docs/releasing.md)")
    except release.ReleaseError as error:
        log(str(error))
        return 1
    return 0


def cmd_scripts(_: argparse.Namespace) -> int:
    """The scripts' own tests, and the version the sources carry."""
    if (code := run([sys.executable, "-m", "unittest", "discover", "--start-directory",
                     str(ROOT / "scripts"), "--pattern", "test_*.py", "--quiet"])) != 0:
        return code
    return cmd_release(argparse.Namespace(action="version", version=None, date=None))


def _gate(steps: list[tuple[str, callable]]) -> int:
    results = []
    for name, step in steps:
        log(f"--- {name}")
        code = step()
        results.append((name, code))
        if code != 0:
            break
    print()
    for name, code in results:
        print(f"[{'ok  ' if code == 0 else 'FAIL'}] {name}")
    failed = [name for name, code in results if code != 0]
    print("check: " + ("passed" if not failed else f"failed at '{failed[0]}'"))
    return 0 if not failed else 1


def build_benchmarks(preset: str) -> int:
    """Build the benchmarks, which the default target leaves out, so that the
    gate catches code that would keep `bench` from building."""
    return cmake_build(preset, "ghostnote_benchmarks")


# `check --changed` runs only the tests a change can reach; CI runs them all on
# three systems, and nothing merges into main without that. What a source
# directory reaches comes from the module table (module_table.py): the test
# folders that link it or run ghostnote-cli, which links most modules.
_TEST_FOLDERS = set(module_table.TEST_FOLDERS)
# A script a test runs, in a test's CMake or case file outside a comment.
_SCRIPT_A_TEST_RUNS = re.compile(r"/scripts/([\w.-]+\.py)")


def scripts_tests_run(tests: Path) -> dict[str, set[str] | None]:
    """The scripts under scripts/ that tests run, each with the tests that run
    it: the prefixes of the test folder whose files name it, or None when the
    top tests/CMakeLists.txt does."""
    runs: dict[str, set[str] | None] = {}
    for path in sorted(tests.rglob("*")):
        if path.name != "CMakeLists.txt" and path.suffix not in (".cmake", ".toml"):
            continue
        folder = path.relative_to(tests).parts[0] if len(path.relative_to(tests).parts) > 1 else None
        for line in path.read_text(encoding="utf-8", errors="replace").splitlines():
            if line.lstrip().startswith("#"):
                continue
            for name in _SCRIPT_A_TEST_RUNS.findall(line):
                if folder not in _TEST_FOLDERS:
                    runs[name] = None
                elif name not in runs or runs[name] is not None:
                    runs[name] = runs.get(name, set()) | {folder}
    return runs


def tests_for_changes(paths: Iterable[str], scripts_run: Mapping[str, set[str] | None]) -> set[str] | None:
    """The test prefixes (`core`, `app`...) a change to `paths` can reach, or
    None for every test. A path not known to be out of the tests' reach runs
    them all."""
    reached: set[str] = set()
    for path in paths:
        parts = path.replace("\\", "/").split("/")
        top = parts[0]
        if top in ("docs", ".github") or (len(parts) == 1 and (path.endswith(".md") or path == "LICENSE")):
            continue
        if top == "src" and len(parts) > 2 and parts[1] in module_table.source_directories():
            folders = module_table.tests_reached_by(parts[1])
            if folders == _TEST_FOLDERS:
                return None  # a module every test reaches (core)
            reached |= folders
        elif top == "tests" and len(parts) > 2 and (folders := module_table.tests_reached_by_tests_dir(parts[1])):
            reached |= folders
        elif top == "tests" and len(parts) > 2 and parts[1] == "bench":
            continue  # the gate builds the benchmarks; CTest never runs them
        elif top == "scripts" and len(parts) == 2:
            if parts[1] in scripts_run:
                if scripts_run[parts[1]] is None:
                    return None
                reached |= scripts_run[parts[1]]
            # Any other script is tested by the gate's scripts step.
        else:
            return None
    return reached


def changed_paths(base: str = "origin/main") -> list[str] | None:
    """The files that differ from where the branch left `base`, committed or
    not, untracked ones included; None when git cannot tell."""
    def git(*cmd: str) -> list[str] | None:
        out = subprocess.run(["git", *cmd], cwd=ROOT, capture_output=True, text=True, check=False)
        return out.stdout.splitlines() if out.returncode == 0 else None

    fork = git("merge-base", "HEAD", base)
    committed = git("diff", "--name-only", fork[0], "HEAD") if fork else None
    uncommitted = git("status", "--porcelain", "--untracked-files=all")
    if committed is None or uncommitted is None:
        return None
    # Porcelain lines are "XY path", or "XY old -> new" for a rename.
    pending = [p for line in uncommitted for p in line[3:].split(" -> ")]
    return sorted({p.strip('"') for p in committed + pending if p})


def changed_tests_regex() -> str | None:
    """The CTest regex `check --changed` runs: None for every test, "" for
    none."""
    paths = changed_paths()
    if paths is None:
        log("tests: all (git cannot tell what changed from origin/main)")
        return None
    reached = tests_for_changes(paths, scripts_tests_run(ROOT / "tests"))
    if reached is None:
        log("tests: all (the change can reach every test)")
        return None
    if not reached:
        log("tests: none (no test reads what changed)")
        return ""
    log(f"tests: {', '.join(sorted(reached))} (CI runs them all)")
    regex = r"^(" + "|".join(sorted(reached)) + r")\."
    # The one test outside app. that reads the window's QML.
    return regex + r"|^cli\.app_commands_match_the_window$" if "app" in reached else regex


def cmd_check(args: argparse.Namespace) -> int:
    ns = argparse.Namespace(check=True, preset=args.preset, regex=None, no_build=True, suite=True)
    run_tests = True
    if getattr(args, "changed", False):
        ns.regex = changed_tests_regex()
        run_tests = ns.regex != ""
    return _gate([
        ("format", lambda: cmd_format(ns)),
        ("guard", lambda: cmd_guard(ns)),
        ("overlays", lambda: cmd_overlays(ns)),
        ("scripts", lambda: cmd_scripts(ns)),
        ("build", lambda: cmd_build(ns)),
        ("clang", lambda: cmd_clang(ns)),
        ("benchmarks", lambda: build_benchmarks(args.preset)),
        ("test", lambda: cmd_test(ns) if run_tests else 0),
    ])


def cmd_ci(args: argparse.Namespace) -> int:
    ns = argparse.Namespace(check=True, preset=args.preset, regex=None, no_build=True, suite=True)
    return _gate([
        ("format", lambda: cmd_format(ns)),
        ("guard", lambda: cmd_guard(ns)),
        ("overlays", lambda: cmd_overlays(ns)),
        ("scripts", lambda: cmd_scripts(ns)),
        ("configure", lambda: configure(args.preset, fresh=True)),
        ("build", lambda: cmake_build(args.preset)),
        ("benchmarks", lambda: build_benchmarks(args.preset)),
        ("test", lambda: cmd_test(ns)),
    ])


def main() -> int:
    parser = argparse.ArgumentParser(prog="ghostnote.py", description=__doc__,
                                     formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = parser.add_subparsers(dest="command", required=True)

    def add(name: str, func, help_text: str, preset: bool = True) -> argparse.ArgumentParser:
        p = sub.add_parser(name, help=help_text)
        if preset:
            p.add_argument("--preset", default=DEFAULT_PRESET,
                           help="CMake preset (dev, release, sanitize, rtsan, tsan, fuzz)")
        p.set_defaults(func=func)
        return p

    add("doctor", cmd_doctor, "check the toolchain", preset=False)
    add("build", cmd_build, "configure if needed, then build")
    test = add("test", cmd_test, "build, then run CTest")
    test.add_argument("-R", dest="regex", help="test name regex")
    test.add_argument("--no-build", action="store_true", help="run the existing binaries")
    check = add("check", cmd_check, "fast gate: format check, guard, build, GCC/Clang warnings on Windows, "
                                     "benchmarks built, tests")
    check.add_argument("--changed", action="store_true",
                       help="run only the tests the branch's changes can reach (CI runs them all)")
    add("format", cmd_format, "clang-format C++ sources", preset=False).add_argument(
        "--check", action="store_true", help="only report differences")
    add("guard", cmd_guard, "verify module boundaries", preset=False)
    add("clang", cmd_clang, "read the C++ files the branch changes with clang-cl and CI's GCC/Clang warnings (Windows)")
    add("adr", cmd_adr, "list the ADRs: number, status, title", preset=False)
    add("overlays", cmd_overlays, "verify overlay ports have not fallen behind vcpkg", preset=False)
    add("tidy", cmd_tidy, "clang-tidy changed or given files").add_argument("files", nargs="*")
    add("cli", cmd_cli, "run ghostnote-cli").add_argument("args", nargs=argparse.REMAINDER)
    add("app", cmd_app, "run the desktop app").add_argument("args", nargs=argparse.REMAINDER)
    add("translations", cmd_translations, "refresh the UI translation files from the sources")
    release = add("release", cmd_release, "versions and the changelog (never tags or pushes)",
                  preset=False)
    release.add_argument("action", choices=["version", "notes", "prepare"])
    release.add_argument("version", nargs="?", help="X.Y.Z (notes: Unreleased when left out)")
    release.add_argument("--date", help="the release's date for prepare, as 2027-01-15 "
                                        "(default: today)")
    add("ci", cmd_ci, "full CI sequence with a fresh configure")
    add("bench", cmd_bench, "build and run benchmarks (release preset)", preset=False).add_argument(
        "args", nargs=argparse.REMAINDER)
    usage = add("usage", cmd_usage, "pack the app, then measure it under heavy use",
                preset=False)
    usage.add_argument("--no-package", action="store_true",
                       help="measure the install folder the last package left")
    usage.add_argument("args", nargs=argparse.REMAINDER,
                       help="passed to scripts/usage.py after --")
    package = add("package", cmd_package, "build, smoke-test and pack the app (release preset)",
        preset=False)
    package.add_argument("--no-smoke-test", action="store_true",
                         help="pack without running what was installed")
    package.add_argument("--installers", action="store_true",
                         help="fail when an installer cannot be made (MSI, AppImage)")
    package.add_argument("--no-soundfont", action="store_true",
                         help="pack without the SoundFont that comes with Ghostnote (no download)")
    package.add_argument("--no-guitar-sfz", action="store_true",
                         help="pack without the guitar SFZ instrument that comes with Ghostnote "
                              "(no download)")

    args = parser.parse_args()
    return args.func(args)


if __name__ == "__main__":
    sys.exit(main())
