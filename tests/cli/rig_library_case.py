# SPDX-License-Identifier: AGPL-3.0-or-later
"""Runs ghostnote-cli on a rig library that starts empty.

    rig_library_case.py BUILD FOLDER ARGS...

Deletes FOLDER, so that a case that fills it gives the same answer however many
times the tests run, then runs `ghostnote-cli ARGS` and passes on its standard
output, standard error and exit code."""

import pathlib
import shutil
import subprocess
import sys


def cli_path(build: pathlib.Path) -> pathlib.Path:
    for name in ("ghostnote-cli.exe", "ghostnote-cli"):
        path = build / "bin" / name
        if path.is_file():
            return path
    raise SystemExit(f"no ghostnote-cli in {build / 'bin'}")


def main() -> int:
    build, folder, *args = sys.argv[1:]
    shutil.rmtree(folder, ignore_errors=True)
    done = subprocess.run([str(cli_path(pathlib.Path(build))), *args], capture_output=True,
                          check=False)
    sys.stdout.buffer.write(done.stdout)
    sys.stderr.buffer.write(done.stderr)
    return done.returncode


if __name__ == "__main__":
    sys.exit(main())
