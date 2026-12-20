# SPDX-License-Identifier: AGPL-3.0-or-later
"""Writes personal song templates, then runs ghostnote-cli on them.

    template_library_case.py BUILD DIR KIND ARGS...

Makes DIR hold the personal templates KIND names (one of KINDS) as the app
keeps them, one .ghosttemplate file each, so that every run starts from the
same folder, then runs `ghostnote-cli ARGS` and passes on its standard output,
standard error and exit code. The songs inside come from the built-in
templates, taken through `ghostnote-cli new`."""

import json
import pathlib
import shutil
import subprocess
import sys
import tempfile
import zipfile

# Personal template id, name and the built-in template its song comes from.
GOOD = [
    ("my-quartet", "My quartet", "string-quartet"),
    ("my-rock", "My rock", "rock-band"),
]

KINDS = {
    # Two templates that load, one file that does not, and a file that is not a template.
    "folder": GOOD,
    # Only the first template.
    "file": GOOD[:1],
    # One template that loads, none that does not: a damaged one alone.
    "damaged": [],
}


def cli_path(build: pathlib.Path) -> pathlib.Path:
    for name in ("ghostnote-cli.exe", "ghostnote-cli"):
        path = build / "bin" / name
        if path.is_file():
            return path
    raise SystemExit(f"no ghostnote-cli in {build / 'bin'}")


def song_json(cli: pathlib.Path, builtin: str, scratch: pathlib.Path) -> str:
    score = scratch / f"{builtin}.ghost"
    subprocess.run([str(cli), "new", str(score), "--template", builtin, "--force"],
                   check=True, capture_output=True)
    with zipfile.ZipFile(score) as archive:
        return archive.read("song.json").decode("utf-8")


def main() -> int:
    build, folder, kind, *args = sys.argv[1:]
    cli = cli_path(pathlib.Path(build))
    directory = pathlib.Path(folder)
    directory.mkdir(parents=True, exist_ok=True)
    for old in directory.iterdir():
        if old.is_file():
            old.unlink()
    scratch = pathlib.Path(tempfile.mkdtemp(prefix="template-library-"))
    for ident, name, builtin in KINDS[kind]:
        template = {
            "formatVersion": 1,
            "id": ident,
            "name": name,
            "description": f"{name}, kept by the app",
            "song": json.loads(song_json(cli, builtin, scratch)),
        }
        (directory / f"{ident}.ghosttemplate").write_text(json.dumps(template),
                                                          encoding="utf-8")
    if kind != "file":
        (directory / "broken.ghosttemplate").write_text("{ this is not JSON", encoding="utf-8")
    (directory / "notes.txt").write_text("not a template", encoding="utf-8")
    shutil.rmtree(scratch, ignore_errors=True)
    done = subprocess.run([str(cli), *args], capture_output=True, check=False)
    sys.stdout.buffer.write(done.stdout)
    sys.stderr.buffer.write(done.stderr)
    return done.returncode


if __name__ == "__main__":
    sys.exit(main())
