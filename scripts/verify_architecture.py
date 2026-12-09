#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-or-later
"""Fail if a module includes something its layer may not depend on.

The rules mirror docs/architecture.md. CMake target links enforce the same
boundaries at link time; this guard catches header-only leaks early and gives
a precise file:line message. Add a rule here when you add a module.
"""

from __future__ import annotations

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
INCLUDE = re.compile(r'^\s*#\s*include\s*[<"]([^>"]+)[>"]')

QT = re.compile(r"^(Q[A-Za-z]|Qt[A-Za-z]*/|qqml)")
JUCE = re.compile(r"^juce_")
FLUID = re.compile(r"^fluidsynth")
SNDFILE = re.compile(r"^sndfile")

# (path prefix relative to src/, allowed Ghostnote modules, forbidden third-party patterns)
# The first matching prefix wins, so list sub-directories before their parents.
RULES: list[tuple[str, set[str], list[tuple[str, re.Pattern[str]]]]] = [
    ("audio/backend_juce/", {"core", "audio"}, [("Qt", QT)]),
    ("audio/backend_fluid/", {"core", "audio"}, [("Qt", QT), ("JUCE", JUCE)]),
    ("audio/backend_sndfile/", {"core", "audio"}, [("Qt", QT), ("JUCE", JUCE), ("FluidSynth", FLUID)]),
    ("core/", set(), [("Qt", QT), ("JUCE", JUCE)]),
    ("files/", set(), [("Qt", QT), ("JUCE", JUCE), ("FluidSynth", FLUID), ("libsndfile", SNDFILE)]),
    ("audio/", {"core"}, [("Qt", QT), ("JUCE", JUCE), ("FluidSynth", FLUID), ("libsndfile", SNDFILE)]),
    ("io/", {"core"}, [("Qt", QT), ("JUCE", JUCE)]),
    ("notation/", {"core"}, [("Qt", QT), ("JUCE", JUCE)]),
    ("update/", {"core"}, [("Qt", QT), ("JUCE", JUCE), ("FluidSynth", FLUID)]),
    ("cli/", {"core", "audio", "io", "notation", "update"}, [("Qt", QT), ("JUCE", JUCE), ("FluidSynth", FLUID)]),
    ("app/", {"core", "audio", "io", "notation", "update"}, [("JUCE", JUCE), ("FluidSynth", FLUID)]),
]

# Public headers of the backends stay free of the library their sources use.
PUBLIC_HEADER_EXTRA = {
    "audio/backend_juce/include/": [("JUCE", JUCE)],
    "audio/backend_fluid/include/": [("FluidSynth", FLUID)],
    "audio/backend_sndfile/include/": [("libsndfile", SNDFILE)],
}


# Std-only modules below every module but core (ADR-0391): files' names and
# their publication.
BELOW_EVERY_MODULE = {"files"}

# A path turned into narrow text: on Windows it goes through the ANSI code page
# and throws or garbles a name outside it. ghostnote::files::utf8() says it in
# UTF-8 on every system (ADR-0391).
NARROW_PATH = re.compile(r"\.(generic_)?string\(\)")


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
            if module is not None and module != own_module and module not in allowed and not (
                module in BELOW_EVERY_MODULE and own_module != "core"
            ):
                violations.append(f"src/{rel}:{number}: '{own_module}' may not include "
                                  f"<{target}> (allowed: {sorted(allowed) or 'none'})")
            for label, pattern in [*forbidden, *extra]:
                if pattern.match(target):
                    violations.append(f"src/{rel}:{number}: {label} include <{target}> "
                                      f"is not allowed in src/{prefix}")
    for violation in violations:
        print(violation)
    print(f"guard: {checked} files checked, {len(violations)} violation(s)")
    return 1 if violations else 0


if __name__ == "__main__":
    sys.exit(main())
