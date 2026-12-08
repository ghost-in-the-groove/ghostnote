# SPDX-License-Identifier: AGPL-3.0-or-later
"""Holds ghostnote-cli to leaving its console's code page as it found it.

    console_code_page.py BUILD

The code page belongs to the whole console: when the command line switched it
to UTF-8 and left it there, compilers started later in the same console printed
their header lines in UTF-8, Ninja recorded no header dependencies for them,
and a later header change left stale objects behind. Runs the command line
with its output to a pipe, which must leave the code page untouched, and to
the console itself, which may switch it while it runs but must give it back.
Prints one line per run and exits with 1 when the code page was left changed.
Elsewhere than on Windows, or with no console to share, there is nothing to
hold and it says so."""

import ctypes
import pathlib
import subprocess
import sys


def cli_path(build: pathlib.Path) -> pathlib.Path:
    for name in ("ghostnote-cli.exe", "ghostnote-cli"):
        path = build / "bin" / name
        if path.is_file():
            return path
    raise SystemExit(f"no ghostnote-cli in {build / 'bin'}")


def main(build: str) -> int:
    cli = cli_path(pathlib.Path(build))
    if sys.platform != "win32":
        print("no console code page outside Windows")
        return 0
    kernel32 = ctypes.windll.kernel32
    before = kernel32.GetConsoleOutputCP()
    if before == 0:
        print("no console to share")
        return 0
    # Any code page but UTF-8 shows a switch the command line left behind.
    start = kernel32.GetOEMCP() if kernel32.GetOEMCP() != 65001 else 1252
    kernel32.SetConsoleOutputCP(start)
    failed = False
    try:
        subprocess.run([str(cli), "version"], capture_output=True, check=True)
        left = kernel32.GetConsoleOutputCP()
        print(f"to a pipe: code page {left}")
        failed |= left != start
        with open("CONOUT$", "w", encoding="ascii") as console:
            subprocess.run([str(cli), "version"], stdout=console, stderr=console, check=True)
        left = kernel32.GetConsoleOutputCP()
        print(f"to the console: code page {left}")
        failed |= left != start
    finally:
        kernel32.SetConsoleOutputCP(before)
    if failed:
        print(f"FAIL: the code page was {start} and was left changed")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(*sys.argv[1:]))
