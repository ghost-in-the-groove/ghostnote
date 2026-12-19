# SPDX-License-Identifier: AGPL-3.0-or-later
"""Writes a personal library file, then runs ghostnote-cli on it.

    personal_library_case.py BUILD FILE KIND ARGS...

Writes the library KIND names (one of LIBRARIES) to FILE, so that every run
starts from the same file, then runs `ghostnote-cli ARGS` and passes on its
standard output, standard error and exit code."""

import pathlib
import subprocess
import sys

LIBRARIES = {
    # Two chords that load, one that cannot, and a favourite built-in.
    "chords": """{
  "formatVersion": 1,
  "items": [
    {"id": "personal-open-g", "name": "Open G", "chordSymbol": "G",
     "relativeFrets": [3, 0, 0, 0, 2, 3], "tuning": "E2 A2 D3 G3 B3 E4",
     "stringCount": 6, "favourite": true, "tags": ["campfire"]},
    {"id": "personal-c", "name": "C", "chordSymbol": "C"},
    {"id": "personal-broken", "name": "Broken", "chordSymbol": "C",
     "relativeFrets": "x32010"}
  ],
  "builtinFavourites": ["builtin:am-open"]
}
""",
    # Not a chord library at all.
    "damaged": "{ this is not JSON",
}


def cli_path(build: pathlib.Path) -> pathlib.Path:
    for name in ("ghostnote-cli.exe", "ghostnote-cli"):
        path = build / "bin" / name
        if path.is_file():
            return path
    raise SystemExit(f"no ghostnote-cli in {build / 'bin'}")


def main() -> int:
    build, file, kind, *args = sys.argv[1:]
    path = pathlib.Path(file)
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(LIBRARIES[kind], encoding="utf-8")
    done = subprocess.run([str(cli_path(pathlib.Path(build))), *args], capture_output=True,
                          check=False)
    sys.stdout.buffer.write(done.stdout)
    sys.stderr.buffer.write(done.stderr)
    return done.returncode


if __name__ == "__main__":
    sys.exit(main())
