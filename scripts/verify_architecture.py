#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Fail if a module includes something its layer may not depend on.

The rules mirror docs/architecture.md. CMake target links enforce the same
boundaries at link time; this guard catches header-only leaks early and gives
a precise file:line message. The rules come from scripts/module_table.py,
which it also checks against CMake and the files built from it.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

import module_table

ROOT = Path(__file__).resolve().parent.parent
INCLUDE = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]')

QT = re.compile(r"^(Q[A-Za-z]|Qt[A-Za-z]*/|qqml)")
JUCE = re.compile(r"^juce_")
FLUID = re.compile(r"^fluidsynth")
SNDFILE = re.compile(r"^sndfile")
PFFFT = re.compile(r"^pffft")
NAM = re.compile(r"^NAM/")
EIGEN = re.compile(r"^(Eigen|unsupported/Eigen)/")
JSON = re.compile(r"^(nlohmann/|json\.hpp$)")
R8BRAIN = re.compile(r"^(CDSP|r8b)")

THIRD_PARTY = {"Qt": QT, "JUCE": JUCE, "FluidSynth": FLUID, "libsndfile": SNDFILE, "pffft": PFFFT,
               "NeuralAmpModelerCore": NAM, "Eigen": EIGEN, "nlohmann-json": JSON, "r8brain": R8BRAIN,
               "pugixml": re.compile(r"^pugixml"), "yyjson": re.compile(r"^yyjson")}

# (path prefix relative to src/, allowed Ghostnote modules, forbidden third-party patterns),
# from the module table (module_table.py). The first matching prefix wins, so
# sub-directories come before their parents.
RULES: list[tuple[str, set[str], list[tuple[str, re.Pattern[str]]]]] = [
    (f"{m.path}/", module_table.allowed_includes(name), [(label, THIRD_PARTY[label]) for label in m.never])
    for name, m in sorted(module_table.MODULES.items(), key=lambda item: -len(item[1].path))
]

# Public headers of the backends stay free of the library their sources use.
PUBLIC_HEADER_EXTRA = {
    f"{m.path}/include/": [(label, THIRD_PARTY[label]) for label in m.never_public]
    for m in module_table.MODULES.values()
    if m.never_public
}


# A path turned into narrow text: on Windows it goes through the ANSI code page
# and throws or garbles a name outside it. ghostnote::files::utf8() says it in
# UTF-8 on every system (ADR-0391).
NARROW_PATH = re.compile(r"\.(generic_)?string\(\)")


# A property read on a line of its own, for a binding to run again with it:
# once compiled, the read is dropped and the binding never runs again. The
# value has to be used, or handed to the function that answers.
BARE_READ = re.compile(r"^\s*(void\s+)?[A-Za-z_]\w*(\.[A-Za-z_]\w*)+;$")


def bare_reads(src: Path) -> list[str]:
    """Where the QML under `src` reads a property for nothing but being told of it."""
    return [f"src/{path.relative_to(src).as_posix()}:{number}: a property read whose value nothing uses; a "
            "compiled binding does not run again for it"
            for path in sorted(src.rglob("*.qml"))
            for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1)
            if BARE_READ.match(line.split("//", 1)[0].rstrip())]


# A Label that elides leaves no way to read what it cut: PlainLabel says it in
# a tip. One of styled text stays a Label, as the tip would show its markup.
QML_NOISE = re.compile(r"""//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*'|`(?:\\.|[^`\\])*`""", re.S)
QML_TOKEN = re.compile(r"(?<![\w.])(\w+)\s*\{|\{|\}|\belide\s*:|\btextFormat\s*:\s*Text\.StyledText\b")


def cut_labels(src: Path) -> list[str]:
    """Where the QML under `src` cuts the text of a bare Label."""
    found = []
    for path in sorted(src.rglob("*.qml")):
        code = QML_NOISE.sub(lambda noise: "\n" * noise[0].count("\n"), path.read_text(encoding="utf-8"))
        labels = {"Label", *re.findall(r"\bcomponent\s+(\w+)\s*:\s*Label\b", code)}
        # The objects open at this point: a label or not, where, cut, styled.
        objects: list[list] = []
        for token in QML_TOKEN.finditer(code):
            if token[0].endswith("{"):
                objects.append([token[1] in labels, token.start(), False, False])
            elif token[0] == "}":
                if objects:
                    label, start, cut, styled = objects.pop()
                    if label and cut and not styled:
                        line = code.count("\n", 0, start) + 1
                        found.append(f"src/{path.relative_to(src).as_posix()}:{line}: a Label with elide; "
                                     "use PlainLabel, which tells what it cuts")
            elif objects:
                objects[-1][2 if token[0].startswith("elide") else 3] = True
    return found


def module_of(include: str) -> str | None:
    match = re.match(r"^ghostnote/([a-z_]+)/", include)
    return match.group(1) if match else None


def main() -> int:
    src = ROOT / "src"
    violations = []
    checked = 0
    for path in sorted(src.rglob("*")):
        if path.suffix not in {".cpp", ".hpp", ".h", ".mm"} or not path.is_file():
            continue
        rel = path.relative_to(src).as_posix()
        rule = next((r for r in RULES if rel.startswith(r[0])), None)
        if rule is None:
            violations.append(f"src/{rel}: no architecture rule covers this directory "
                              "(add one to scripts/verify_architecture.py)")
            continue
        prefix, allowed, forbidden = rule
        own_module = prefix.split("/")[0]
        extra = next((v for k, v in PUBLIC_HEADER_EXTRA.items() if rel.startswith(k)), [])
        checked += 1
        for number, line in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
            if NARROW_PATH.search(line.split("//", 1)[0]):
                violations.append(f"src/{rel}:{number}: a path as narrow text "
                                  "(.string(), .generic_string()); use ghostnote::files::utf8()")
            match = INCLUDE.match(line)
            if not match:
                continue
            target = match.group(1)
            module = module_of(target)
            if module is not None and module != own_module and module not in allowed:
                violations.append(f"src/{rel}:{number}: '{own_module}' may not include "
                                  f"<{target}> (allowed: {sorted(allowed) or 'none'})")
            for label, pattern in [*forbidden, *extra]:
                if pattern.match(target):
                    violations.append(f"src/{rel}:{number}: {label} include <{target}> "
                                      f"is not allowed in src/{prefix}")
    violations += bare_reads(src)
    violations += cut_labels(src)
    violations += module_table.problems(ROOT)
    for violation in violations:
        print(violation)
    print(f"guard: {checked} files checked, {len(violations)} violation(s)")
    return 1 if violations else 0


if __name__ == "__main__":
    sys.exit(main())
