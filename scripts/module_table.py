#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""The module graph of Ghostnote, declared once.

MODULES is the one place that says what each module may use. From it come:

- the architecture guard's include rules (verify_architecture.py);
- the tests `check --changed` runs for a change under src/ (ghostnote.py);
- the module table of CONTRIBUTING.md and the `src/...` path lists of the
  sanitize and fuzz workflows and the source pattern of the callgrind one,
  which `py scripts/module_table.py write` rewrites.

CMake's target_link_libraries stays the truth for what links what: `problems()`
compares it with this table (the guard runs it, so the gate fails on a
difference). Adding a module is one row here, a CMake target, and
`py scripts/module_table.py write`.
"""

from __future__ import annotations

import re
import sys
from collections.abc import Iterable
from dataclasses import dataclass
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


@dataclass(frozen=True)
class Module:
    path: str  # directory under src/; a sub-directory is a backend of its parent
    uses: tuple[str, ...] = ()  # the modules its CMake targets link (names of rows)
    third_party: tuple[str, ...] = ()  # libraries it may use, for CONTRIBUTING.md
    never: tuple[str, ...] = ()  # libraries its sources may not include (see verify_architecture)
    never_public: tuple[str, ...] = ()  # libraries its public headers may not include
    targets: tuple[str, ...] = ()  # CMake targets built from it besides ghostnote_<name>

    @property
    def directory(self) -> str:
        """The top-level directory under src/, the module's name in includes."""
        return self.path.split("/")[0]


# Rows in the order of CONTRIBUTING.md's table; a sub-directory before its parent
# does not matter, the guard sorts by length.
MODULES: dict[str, Module] = {
    "core": Module("core", never=("Qt", "JUCE")),
    "files": Module("files", never=("Qt", "JUCE", "FluidSynth", "libsndfile")),
    "audio": Module("audio", uses=("core", "files"), third_party=("pffft",),
                    never=("Qt", "JUCE", "FluidSynth", "libsndfile", "NeuralAmpModelerCore", "Eigen",
                           "nlohmann-json", "r8brain"),
                    never_public=("pffft",)),
    "audio_juce": Module("audio/backend_juce", uses=("audio",), third_party=("JUCE",), never=("Qt",),
                         never_public=("JUCE",)),
    "audio_fluid": Module("audio/backend_fluid", uses=("audio", "files"), third_party=("FluidSynth",),
                          never=("Qt", "JUCE"), never_public=("FluidSynth",)),
    "audio_nam": Module("audio/backend_nam", uses=("audio",),
                        third_party=("NeuralAmpModelerCore", "Eigen", "nlohmann-json", "r8brain-free-src"),
                        never=("Qt", "JUCE", "FluidSynth", "libsndfile"),
                        never_public=("NeuralAmpModelerCore", "Eigen", "nlohmann-json", "r8brain"),
                        targets=("ghostnote_nam_core",)),
    "audio_sndfile": Module("audio/backend_sndfile", uses=("audio", "files"), third_party=("libsndfile",),
                            never=("Qt", "JUCE", "FluidSynth"), never_public=("libsndfile",)),
    "io": Module("io", uses=("core", "files"), third_party=("miniz", "pugixml", "yyjson"), never=("Qt", "JUCE")),
    "notation": Module("notation", uses=("core", "files"), third_party=("yyjson",), never=("Qt", "JUCE")),
    "update": Module("update", uses=("core",), third_party=("yyjson",), never=("Qt", "JUCE", "FluidSynth")),
    "steps": Module("steps", uses=("core", "files", "io", "notation"), never=("Qt", "JUCE")),
    "chat": Module("chat", uses=("core", "notation", "steps"), third_party=("yyjson",), never=("Qt", "JUCE")),
    "cli": Module("cli", uses=("core", "files", "audio", "audio_juce", "audio_fluid", "audio_nam", "audio_sndfile", "io",
                               "notation", "update", "steps", "chat"),
                  never=("Qt", "JUCE", "FluidSynth"),
                  targets=("ghostnote-cli", "ghostnote_cli_json")),
    "app": Module("app", uses=("files", "audio", "audio_juce", "audio_fluid", "audio_nam", "audio_sndfile", "io", "notation",
                               "update", "chat"),
                  third_party=("Qt",), never=("JUCE", "FluidSynth"),
                  targets=("ghostnote", "ghostnote_app_qml", "ghostnote_app_view", "ghostnote_app_icon")),
}


@dataclass(frozen=True)
class FolderTests:
    links: tuple[str, ...]  # the modules its test programs link (names of rows)
    runs_cli: bool = False  # some of its tests run ghostnote-cli
    dirs: tuple[str, ...] = ()  # other folders under tests/ that only it uses
    targets: tuple[str, ...] = ()  # its CMake targets besides ghostnote_<folder>_tests


# The folders under tests/ whose tests are named `<folder>.` in CTest.
TEST_FOLDERS: dict[str, FolderTests] = {
    "core": FolderTests(("core",)),
    "audio": FolderTests(("audio", "audio_fluid", "audio_nam", "audio_sndfile")),
    "io": FolderTests(("io", "audio")),
    "notation": FolderTests(("notation", "io")),
    "update": FolderTests(("update",)),
    "files": FolderTests(("files",)),
    "chat": FolderTests(("chat",)),
    "cli": FolderTests(("cli", "steps"), runs_cli=True, dirs=("snapshots",)),
    "app": FolderTests(("app",), runs_cli=True),
    "fuzz": FolderTests(("io", "audio", "audio_nam", "chat"),
                        targets=("ghostnote_fuzz_harnesses", "ghostnote_fuzz_corpus_tests")),
}

# The workflow that builds without the app builds every module that forbids Qt.
# The callgrind one counts ghostnote-cli's instructions, the fuzz one builds the
# harnesses: what they build is what their links reach.
SANITIZE_WORKFLOW, FUZZ_WORKFLOW, CALLGRIND_WORKFLOW = "sanitize.yml", "fuzz.yml", "callgrind.yml"


def closure(names: Iterable[str]) -> set[str]:
    """The modules `names` use, directly or not, and the modules themselves."""
    found: set[str] = set()
    pending = list(names)
    while pending:
        name = pending.pop()
        if name not in found:
            found.add(name)
            pending.extend(MODULES[name].uses)
    return found


def directories(names: Iterable[str]) -> list[str]:
    """The top-level directories of `names`, in the table's order, once each."""
    wanted = {MODULES[name].directory for name in names}
    return [d for d in dict.fromkeys(m.directory for m in MODULES.values()) if d in wanted]


def allowed_includes(name: str) -> set[str]:
    """The modules (directories) whose headers `name` may include."""
    return {MODULES[used].directory for used in closure([name]) - {name}}


def folder_reach(folder: str) -> set[str]:
    """The modules whose code a test folder runs: what its programs link and,
    for ghostnote-cli, everything the executable links."""
    spec = TEST_FOLDERS[folder]
    return closure([*spec.links, *(["cli"] if spec.runs_cli else [])])


def source_directories() -> list[str]:
    """The top-level directories under src/ the table declares."""
    return directories(MODULES)


def tests_reached_by(directory: str) -> set[str]:
    """The test folders that run code from src/<directory>."""
    inside = {name for name, module in MODULES.items() if module.directory == directory}
    return {folder for folder in TEST_FOLDERS if inside & folder_reach(folder)}


def tests_reached_by_tests_dir(directory: str) -> set[str] | None:
    """The test folders a change under tests/<directory> reaches, None if unknown."""
    if directory in TEST_FOLDERS:
        return {directory}
    return next(({f} for f, spec in TEST_FOLDERS.items() if directory in spec.dirs), None)


# --- CMake is the truth: reading it ---------------------------------------------------

_CALL = re.compile(r"\b(target_link_libraries|ghostnote_add_unit_tests|add_test)\(([^)]*)\)", re.DOTALL)
_KEYWORDS = {"PUBLIC", "PRIVATE", "INTERFACE", "SOURCES", "LIBRARIES", "MAIN", "DL_PATHS"}


def _calls(path: Path) -> list[tuple[str, list[str]]]:
    text = "\n".join(line.split("#", 1)[0] for line in path.read_text(encoding="utf-8").splitlines())
    return [(m.group(1), m.group(2).replace('"', " ").split()) for m in _CALL.finditer(text)]


def _module_of_target(token: str, home: str | None = None) -> str | None:
    """The module a CMake target belongs to: ghostnote::<name>, ghostnote_<name>
    or a target the table lists; `home` is the module of the CMake file's own
    directory, for a target the table does not know (a tool built there)."""
    if token.startswith("ghostnote::") and token[11:] in MODULES:
        return token[11:]
    for name, module in MODULES.items():
        if token == f"ghostnote_{name}" or token in module.targets:
            return name
    return home


def _links(tokens: list[str]) -> set[str]:
    return {name for token in tokens[1:] if token not in _KEYWORDS and (name := _module_of_target(token))}


def cmake_module_links(root: Path = ROOT) -> dict[str, set[str]]:
    """What each module's CMake targets link, from src/**/CMakeLists.txt."""
    links: dict[str, set[str]] = {name: set() for name in MODULES}
    for path in sorted((root / "src").glob("*/CMakeLists.txt")):
        home = next((n for n, m in MODULES.items() if m.path == path.parent.name), None)
        for command, tokens in _calls(path):
            if command == "target_link_libraries" and (owner := _module_of_target(tokens[0], home)):
                links[owner] |= _links(tokens) - {owner}
    return links


def cmake_test_links(root: Path = ROOT) -> dict[str, set[str]]:
    """What each test folder's programs link, from tests/**/CMakeLists.txt."""
    owners = {f"ghostnote_{folder}_tests": folder for folder in TEST_FOLDERS}
    owners |= {target: folder for folder, spec in TEST_FOLDERS.items() for target in spec.targets}
    links: dict[str, set[str]] = {folder: set() for folder in TEST_FOLDERS}
    for path in sorted((root / "tests").rglob("CMakeLists.txt")):
        for command, tokens in _calls(path):
            if command == "ghostnote_add_unit_tests" and tokens[0] in links:
                links[tokens[0]] |= _links(tokens)
            elif command == "target_link_libraries" and tokens[0] in owners:
                links[owners[tokens[0]]] |= _links(tokens)
    return links


def cmake_test_runs_cli(root: Path = ROOT) -> dict[str, bool]:
    """Whether some test of each folder runs ghostnote-cli: an add_test in the
    folder's own CMake file, or one named for the folder in tests/CMakeLists.txt."""
    runs = {folder: False for folder in TEST_FOLDERS}
    for path in sorted((root / "tests").rglob("CMakeLists.txt")):
        own = path.parent.name if path.parent.name in TEST_FOLDERS else None
        for command, tokens in _calls(path):
            if command != "add_test" or not any("ghostnote-cli" in token for token in tokens):
                continue
            named = next((t.split(".")[0] for t in tokens[1:2] if "." in t), None)
            folder = own or named
            if folder in runs:
                runs[folder] = True
    return runs


# --- the table against CMake and the files it feeds -----------------------------------

def _names(modules: Iterable[str]) -> str:
    return ", ".join(sorted(modules)) or "nothing"


def cmake_problems(root: Path = ROOT) -> list[str]:
    problems = []
    for name, module in MODULES.items():
        if not (root / "src" / module.path).is_dir():
            problems.append(f"module_table: {name} says src/{module.path}, which does not exist")
    declared = {m.directory for m in MODULES.values()}
    for path in sorted((root / "src").iterdir()):
        if path.is_dir() and path.name not in declared:
            problems.append(f"module_table: src/{path.name} has no row in MODULES")
    cmake = cmake_module_links(root)
    for name, module in MODULES.items():
        want, found = closure(module.uses) - {name}, closure(cmake[name]) - {name}
        if want != found:
            problems.append(f"module_table: {name} uses {_names(want)}, CMake links {_names(found)} "
                            f"(src/{module.directory}/CMakeLists.txt)")
    tests, runs = cmake_test_links(root), cmake_test_runs_cli(root)
    for folder, spec in TEST_FOLDERS.items():
        want, found = closure(spec.links), closure(tests[folder])
        if want != found:
            problems.append(f"module_table: tests/{folder} links {_names(want)}, CMake links {_names(found)}")
        if spec.runs_cli != runs[folder]:
            problems.append(f"module_table: tests/{folder} runs_cli is {spec.runs_cli}, "
                            f"CMake has {'a' if runs[folder] else 'no'} test that runs ghostnote-cli")
    return problems


def _contributing_row(name: str) -> str:
    module = MODULES[name]
    others = {m.directory for m in MODULES.values()} - {module.directory}
    allowed = allowed_includes(name)
    if allowed == others:
        used = ["all modules"]
    elif allowed == others - {"app"}:
        used = ["all modules but app"]
    else:
        used = [d for d in directories(MODULES) if d in allowed]
    never = ", ".join(module.never)
    if module.never_public:
        never += f"; {', '.join(module.never_public)} in its public header"
    return f"   | `src/{module.path}` | {', '.join(['std', *used, *module.third_party])} | {never} |"


_CONTRIBUTING_TABLE = re.compile(r"(   \| Module \| May use \| Never \|\n   \|---\|---\|---\|\n)((?:   \|.*\n)+)")
_PATH_LIST = re.compile(r"(?:^      - src/[a-z_]+/\*\*\n)+", re.MULTILINE)
_CALLGRIND_SOURCES = re.compile(r"src/\([a-z_|]+\)/")


def expected_files(root: Path = ROOT) -> dict[Path, str]:
    """The files the table feeds, as they should read; only those that differ."""
    wanted: dict[Path, str] = {}

    def feed(path: Path, pattern: re.Pattern[str], new: str) -> None:
        text = path.read_text(encoding="utf-8")
        if not pattern.search(text):
            raise SystemExit(f"module_table: {path} has no place for what the table feeds it ({pattern.pattern})")
        keep = 1 if pattern.groups else 0  # CONTRIBUTING's table keeps its header
        fixed = pattern.sub(lambda m: (m.group(keep) if keep else "") + new, text, count=1)
        if fixed != text:
            wanted[path] = fixed

    feed(root / "CONTRIBUTING.md", _CONTRIBUTING_TABLE,
         "".join(_contributing_row(name) + "\n" for name in MODULES))

    def paths(dirs: Iterable[str]) -> str:
        return "".join(f"      - src/{d}/**\n" for d in dirs)

    without_qt = [n for n, m in MODULES.items() if "Qt" in m.never]
    feed(root / ".github/workflows" / SANITIZE_WORKFLOW, _PATH_LIST, paths(directories(without_qt)))
    feed(root / ".github/workflows" / FUZZ_WORKFLOW, _PATH_LIST, paths(directories(folder_reach("fuzz"))))
    feed(root / ".github/workflows" / CALLGRIND_WORKFLOW, _CALLGRIND_SOURCES,
         f"src/({'|'.join(directories(closure(['cli'])))})/")
    return wanted


def problems(root: Path = ROOT) -> list[str]:
    found = cmake_problems(root)
    for path in expected_files(root):
        found.append(f"module_table: {path.relative_to(root).as_posix()} does not match the table "
                     "(run `py scripts/module_table.py write`)")
    return found


def main(argv: list[str]) -> int:
    if argv[1:] == ["write"]:
        for path, text in expected_files().items():
            path.write_text(text, encoding="utf-8", newline="\n")
            print(f"wrote {path.relative_to(ROOT).as_posix()}")
        return 0
    if argv[1:] in ([], ["check"]):
        found = problems()
        print("\n".join(found))
        return 1 if found else 0
    print("usage: module_table.py [check|write]", file=sys.stderr)
    return 2


if __name__ == "__main__":
    sys.exit(main(sys.argv))
